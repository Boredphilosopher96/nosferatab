#define _GNU_SOURCE
#include "nt_net_internal.h"
#ifndef __APPLE__
#include "nt_curl_find.h"
#endif

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __linux__
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif
#include <time.h>
#include <unistd.h>

/* How long what came waits for the engine before the network thread takes it. */
#define NAP_NS 4000000
#define NAP_MAX_NS 50000000

/* libcurl's functions, loaded by the first request. */
#define NT_CURL_FIELD(type, name, args) type(*name) args;
static struct { NT_CURL_FUNCTIONS(NT_CURL_FIELD) } curl;
static const char *curl_missing;

void *nt_need(void *p) {
  if (!p) FAIL_OUT_OF_MEMORY();
  return p;
}

void nt_push(buffer *b, const void *data, size_t len) {
  if (b->cap - b->len < len) {
    size_t cap = b->cap ? b->cap : 512;
    while (cap - b->len < len) cap *= 2;
    b->data = nt_need(realloc(b->data, cap));
    b->cap = cap;
  }
  if (len) memcpy(b->data + b->len, data, len);
  b->len += len;
}

static char *text(const uint8_t *data, size_t len) {
  char *s = nt_need(malloc(len + 1));
  if (len) memcpy(s, data, len);
  s[len] = 0;
  return s;
}

static void event_free(event *e) {
  if (!e) return;
  free(e->body.data);
  free(e);
}
/* What nt_net_take gave this thread last. A lane and its workers share a transport. */
static _Thread_local event *lent;

/* What an event counts for in the queue. A server can also send any number of empty ones. */
static size_t weight(const event *e) { return sizeof *e + e->body.len; }

event *nt_emit(nt_net *net, uint64_t key, uint32_t kind, buffer body) {
  event *e = nt_need(calloc(1, sizeof *e));
  e->e.kind = kind;
  e->key = key;
  e->e.id = (uint32_t)key;
  e->body = body;
  net->queued += weight(e);
  if (net->last) net->last->next = e;
  else net->first = e;
  net->last = e;
  return e;
}

static void emit_failure(nt_net *net, uint64_t key, const char *name, const char *detail) {
  buffer b = {0};
  nt_push(&b, name, strlen(name));
  if (detail && *detail) {
    nt_push(&b, ": ", 2);
    /* The detail may quote bytes of a server, and events hold UTF-8. */
    for (const char *p = detail; *p; p++) nt_push(&b, *p >= ' ' && *p < 127 ? p : "?", 1);
  }
  nt_emit(net, key, NT_NET_FAILED, b);
}

static void leave_site(job *j);

static void job_free(job *j) {
  leave_site(j);
  if (j->curl) curl.easy_cleanup(j->curl);
  if (j->list) curl.slist_free_all(j->list);
  nt_http_free(j->http);
  free(j->headers.data);
  free(j->url);
  free(j->method);
  free(j->proxy);
  free(j->challenge);
  free(j->body);
  free(j->head.data);
  free(j->reason.data);
  nt_unpack_free(j->unpack);
  free(j->out.data);
  free(j);
}

/* ---- What to wait for. */

int64_t nt_now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

/* Lets those who sleep on `set` know whether events wait. */
static void tell(nt_net *net) {
  int on = net->first != NULL;
  if (on == net->held || !net->set) return;
  nt_poll_hold(net->set, on);
  net->held = on;
}

watch *nt_watch_of(nt_net *net, int fd) {
  size_t need_len = (size_t)fd + 1;
  if (need_len > net->watches_len) {
    size_t len = net->watches_len ? net->watches_len : 32;
    while (len < need_len) len *= 2;
    net->watches = nt_need(realloc(net->watches, len * sizeof *net->watches));
    memset(net->watches + net->watches_len, 0, (len - net->watches_len) * sizeof *net->watches);
    net->watches_len = len;
  }
  return net->watches + fd;
}

static void set_watch(nt_net *net, int fd, watch *w, unsigned on) {
  if (w->on == on) return;
  nt_poll_watch(net->set, fd, (uint64_t)fd, w->on, on);
  w->on = (uint8_t)on;
}

void nt_want(nt_net *net, int fd, unsigned what) {
  watch *w = nt_watch_of(net, fd);
  w->wants = (uint8_t)what;
  /* Only for sockets of which on_close tells. The system forgets a closed one, and its number can come back. */
  if (what || !w->is_ours || w->on != NT_POLL_READ) set_watch(net, fd, w, what);
}

static int on_socket(CURL *c, curl_socket_t fd, int what, void *user, void *unused) {
  (void)c, (void)unused;
  crowd *all = user;
  nt_watch_of(all->net, fd)->crowd = all;
  nt_want(all->net, fd, what == CURL_POLL_REMOVE ? 0 : (what & CURL_POLL_IN ? NT_POLL_READ : 0) | (what & CURL_POLL_OUT ? NT_POLL_WRITE : 0));
  return 0;
}

static int on_open(void *user, curl_socket_t fd, int purpose) {
  (void)purpose;
  *nt_watch_of(user, fd) = (watch){.is_ours = 1};
  return 0;
}

static int on_close(void *user, curl_socket_t fd) {
  /* The system forgets a closed descriptor by itself. */
  *nt_watch_of(user, fd) = (watch){0};
  return close(fd);
}

static int on_timer(CURLM *multi, long ms, void *user) {
  (void)multi;
  ((crowd *)user)->due = ms < 0 ? NEVER : ms == 0 ? 0 : nt_now() + (int64_t)ms * 1000000;
  return 0;
}

/* ---- Callbacks of curl for one request. */

static void deliver(job *j, const uint8_t *data, size_t len, uint64_t more) {
  nt_net *net = j->net;
  event *last = net->last;
  if (last && last->e.kind == NT_NET_DATA && last->key == j->key && last->body.len + len <= JOIN_MAX) {
    nt_push(&last->body, data, len);
    net->queued += len;
  } else {
    buffer b = {0};
    /* Room for all that will be joined, so that nothing is copied again. */
    b.cap = len + (more < JOIN_MAX - len ? (size_t)more : len < JOIN_MAX ? JOIN_MAX - len : 0);
    if (more == UINT64_MAX) b.cap = len;
    b.data = nt_need(malloc(b.cap ? b.cap : 1));
    nt_push(&b, data, len);
    nt_emit(net, j->key, NT_NET_DATA, b);
  }
}

static void deliver_part(void *user, const uint8_t *data, size_t len) {
  if (len) deliver(user, data, len, UINT64_MAX);
}

int nt_deliver(job *j, const uint8_t *data, size_t len, uint64_t more) {
  if (j->drain_until) j->drained += len;
  else if (nt_unpack_has_work(j->unpack)) return nt_unpack_run(j->unpack, data, len, deliver_part, j);
  else deliver(j, data, len, more);
  return 1;
}

static size_t on_body(char *data, size_t size, size_t n, void *user) {
  job *j = user;
  nt_net *net = j->net;
  if (net->queued >= QUEUE_MAX || j->held) {
    /* A held one must not keep the others waiting. */
    if (!j->held) net->full = 1;
    j->paused = 1;
    /* Curl loses a piece that it is told to keep when the connection ends meanwhile, and calls that a success. So
     * the piece is taken, and only the socket waits, from the end of curl's turn. */
    j->is_eager = net->has_eager = 1;
  }
  if (!nt_deliver(j, (const uint8_t *)data, size * n, UINT64_MAX)) {
    j->is_garbled = 1;
    return CURL_WRITEFUNC_ERROR;
  }
  return j->drained > DRAIN_MAX ? CURL_WRITEFUNC_ERROR : size * n;
}

/* Header bytes are Latin-1 to a browser. */
static void push_latin1(buffer *b, const char *s, size_t len) {
  for (size_t i = 0; i < len; i++) {
    uint8_t c = (uint8_t)s[i];
    if (c == 0) continue;
    if (c < 0x80) nt_push(b, &c, 1);
    else {
      uint8_t two[2] = {(uint8_t)(0xc0 | c >> 6), (uint8_t)(0x80 | (c & 0x3f))};
      nt_push(b, two, 2);
    }
  }
}

static double phase(CURL *c, CURLINFO which) {
  curl_off_t us = 0;
  curl.easy_getinfo(c, which, &us);
  return us > 0 ? (double)us / 1000.0 : -1.0;
}

/* A connection that took longer has a network to cross, and an answer a server that has to think. */
#define FAR_US 5000

/* Fills what is known so far. A connection that was open already has no first three. */
static void read_timing(job *j, double t[6]) {
  if (j->http) {
    nt_http_timing(j, t);
    return;
  }
  long connections = 0;
  curl.easy_getinfo(j->curl, CURLINFO_NUM_CONNECTS, &connections);
  for (int i = 0; i < 6; i++) t[i] = -1;
  t[3] = phase(j->curl, CURLINFO_PRETRANSFER_TIME_T);
  t[4] = phase(j->curl, CURLINFO_STARTTRANSFER_TIME_T);
  if (connections > 0) {
    t[0] = phase(j->curl, CURLINFO_NAMELOOKUP_TIME_T);
    t[1] = phase(j->curl, CURLINFO_CONNECT_TIME_T);
    t[2] = phase(j->curl, CURLINFO_APPCONNECT_TIME_T);
  }
  for (int i = 0; i < 6; i++)
    if (t[i] >= 0) t[i] += (double)(j->launched - j->started) / 1e6;
}

void nt_header_line(job *j, const char *line, size_t len) {
  size_t whole = len;
  if (j->answered) return; /* A trailer. */
  j->head_bytes += whole;
  while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
  if (len >= 5 && !memcmp(line, "HTTP/", 5)) {
    const char *p = memchr(line, ' ', len);
    j->head.len = j->reason.len = 0;
    j->head_bytes = whole;
    j->status = 0;
    nt_unpack_free(j->unpack);
    j->unpack = NULL;
    for (p = p ? p + 1 : line + len; p < line + len && *p >= '0' && *p <= '9' && j->status < 1000; p++) j->status = j->status * 10 + (uint32_t)(*p - '0');
    if (p < line + len && *p == ' ') push_latin1(&j->reason, p + 1, (size_t)(line + len - p - 1));
    return;
  }
  if (len) {
    const char *colon = memchr(line, ':', len);
    if (!colon || colon == line) return;
    const char *end = line + len, *value = colon + 1;
    while (value < end && (*value == ' ' || *value == '\t')) value++;
    while (end > value && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if (nt_same_name(line, "Content-Encoding")) nt_unpack_add(&j->unpack, value, (size_t)(end - value));
    push_latin1(&j->head, line, (size_t)(colon - line));
    nt_push(&j->head, "", 1);
    push_latin1(&j->head, value, (size_t)(end - value));
    nt_push(&j->head, "", 1);
    return;
  }
  if (j->status < 200) { /* 100 Continue and 103 Early Hints come before the answer. */
    long version = 0;
    if (j->status != 103 || !j->curl || curl.easy_getinfo(j->curl, CURLINFO_HTTP_VERSION, &version) != CURLE_OK || version != CURL_HTTP_VERSION_2_0) return;
    buffer all = {0};
    nt_push(&all, "\0", 2);
    nt_push(&all, j->head.data, j->head.len);
    nt_emit(j->net, j->key, NT_NET_HINTS, all);
    return;
  }
  j->answered = 1;
  char remote[96];
  int http;
  if (j->http) {
    nt_http_remote(j, remote, sizeof remote);
    http = nt_http_version(j);
  } else {
    long version = 0, port = 0;
    char *ip = NULL;
    curl.easy_getinfo(j->curl, CURLINFO_HTTP_VERSION, &version);
    curl.easy_getinfo(j->curl, CURLINFO_PRIMARY_IP, &ip);
    curl.easy_getinfo(j->curl, CURLINFO_PRIMARY_PORT, &port);
    snprintf(remote, sizeof remote, ip && strchr(ip, ':') ? "[%s]:%ld" : "%s:%ld", ip ? ip : "", port);
    http = version == CURL_HTTP_VERSION_2_0 ? 20 : version == CURL_HTTP_VERSION_1_0 ? 10 : 11;
  }
  buffer all = {0};
  nt_push(&all, remote, strlen(remote) + 1);
  nt_push(&all, j->reason.data, j->reason.len);
  nt_push(&all, "", 1);
  nt_push(&all, j->head.data, j->head.len);
  double t[6];
  read_timing(j, t);
  if (j->site && (t[4] - t[3]) * 1000 >= FAR_US) j->site->is_far = 1;
  event *e = nt_emit(j->net, j->key, NT_NET_RESPONSE, all);
  memcpy(e->e.timing, t, sizeof t);
  e->e.received = j->head_bytes;
  e->e.status = j->status;
  e->e.http = (uint32_t)http;
}

/* Whether the line is part of what a proxy says about a tunnel, and not of the server's answer. */
static int is_from_proxy(job *j, const char *line, size_t len) {
  if (!*j->proxy || j->way == NO_TUNNEL) return 0;
  if (j->way == UNKNOWN_WAY) {
    /* An old connection has its tunnel already. */
    long fresh = 0;
    curl.easy_getinfo(j->curl, CURLINFO_NUM_CONNECTS, &fresh);
    int has_tunnel = !strncasecmp(j->proxy, "http", 4) && (!strncasecmp(j->url, "https:", 6) || j->flags & NT_NET_STREAM);
    j->way = has_tunnel && fresh ? IN_TUNNEL : NO_TUNNEL;
    if (j->way == NO_TUNNEL) return 0;
  }
  const char *name = "Proxy-Authenticate:";
  size_t own = strlen(name);
  if (len > 12 && !strncasecmp(line, "HTTP/", 5)) {
    const char *space = memchr(line, ' ', len);
    j->proxy_status = 0;
    for (size_t i = 1; space && i < 4 && space + i < line + len && space[i] >= '0' && space[i] <= '9'; i++) j->proxy_status = j->proxy_status * 10 + (uint32_t)(space[i] - '0');
  } else if (len > own && !strncasecmp(line, name, own) && !j->challenge) {
    for (line += own, len -= own; len && (line[len - 1] == '\r' || line[len - 1] == '\n'); len--) {}
    j->challenge = text((const uint8_t *)line, len);
  } else if (len <= 2 && j->proxy_status / 100 == 2) j->way = NO_TUNNEL;
  return 1;
}

static size_t on_header(char *line, size_t size, size_t n, void *user) {
  job *j = user;
  j->all_head_bytes += size * n;
  if (j->all_head_bytes > HEAD_MAX) return 0;
  if (!is_from_proxy(user, line, size * n)) nt_header_line(j, line, size * n);
  return size * n;
}

/* ---- The end of a request. */

/* The names that Chromium reports, which tests and agents know. */
static const char *failure_name(job *j, CURLcode code) {
  long os = 0;
  if (j->all_head_bytes > HEAD_MAX) return "net::ERR_RESPONSE_HEADERS_TOO_BIG";
  if (j->is_garbled) return "net::ERR_CONTENT_DECODING_FAILED";
  if (*j->proxy) {
    if (j->proxy_status == 407) return j->challenge ? "net::ERR_PROXY_AUTH_REQUESTED" : "net::ERR_PROXY_AUTH_UNSUPPORTED";
    if (j->proxy_status && j->proxy_status / 100 != 2) return "net::ERR_TUNNEL_CONNECTION_FAILED";
    if (code == CURLE_COULDNT_CONNECT) return "net::ERR_PROXY_CONNECTION_FAILED";
  }
  switch (code) {
    case CURLE_COULDNT_RESOLVE_HOST: return "net::ERR_NAME_NOT_RESOLVED";
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_PROXY: return "net::ERR_PROXY_CONNECTION_FAILED";
    case CURLE_COULDNT_CONNECT:
      curl.easy_getinfo(j->curl, CURLINFO_OS_ERRNO, &os);
      if (os == ETIMEDOUT) return "net::ERR_CONNECTION_TIMED_OUT";
      if (os == EHOSTUNREACH || os == ENETUNREACH) return "net::ERR_ADDRESS_UNREACHABLE";
      return "net::ERR_CONNECTION_REFUSED";
    case CURLE_OPERATION_TIMEDOUT: return "net::ERR_CONNECTION_TIMED_OUT";
    case CURLE_PEER_FAILED_VERIFICATION:
      if (strstr(j->detail, "subject name") || strstr(j->detail, "host name") || strstr(j->detail, "hostname")) return "net::ERR_CERT_COMMON_NAME_INVALID";
      if (strstr(j->detail, "expired") || strstr(j->detail, "not yet valid")) return "net::ERR_CERT_DATE_INVALID";
      return "net::ERR_CERT_AUTHORITY_INVALID";
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_SSL_CIPHER: return "net::ERR_SSL_PROTOCOL_ERROR";
    case CURLE_GOT_NOTHING: return "net::ERR_EMPTY_RESPONSE";
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR: return "net::ERR_CONNECTION_RESET";
    case CURLE_PARTIAL_FILE: return "net::ERR_CONTENT_LENGTH_MISMATCH";
    case CURLE_UNSUPPORTED_PROTOCOL: return "net::ERR_UNKNOWN_URL_SCHEME";
    case CURLE_URL_MALFORMAT: return "net::ERR_INVALID_URL";
    case CURLE_HTTP2:
    case CURLE_HTTP2_STREAM: return "net::ERR_HTTP2_PROTOCOL_ERROR";
    case CURLE_WEIRD_SERVER_REPLY: return "net::ERR_INVALID_HTTP_RESPONSE";
    default: return "net::ERR_FAILED";
  }
}

static crowd *crowd_of(const job *j) { return &j->net->crowds[(j->flags & NT_NET_STREAM) != 0]; }

/* ---- Which of curl's requests goes next. */

/* What one connection takes at once. curl makes another when a server takes fewer. */
#define SHARERS 100
/* As many connections as curl would make when one doesn't take all requests. */
#define SHARED_MAX HOST_CONNECTIONS
#define SITES_MAX 64

static int has_room(const site *s) {
  switch (s->way) {
    case ONE: return s->running < HOST_CONNECTIONS;
    case UNKNOWN: return s->running < 1;
    case MANY: return s->running < SHARERS * s->conns;
    default: return 1;
  }
}

static void site_free(site *s) {
  free(s->url);
  free(s->proxy);
  free(s);
}

/* Forgets the server that was used longest ago of those that nothing runs for. */
static void trim_sites(nt_net *net) {
  int n = 0;
  site **oldest = NULL;
  for (site **at = &net->sites; *at; at = &(*at)->next, n++)
    if (!(*at)->running && !(*at)->warming && !(*at)->first) oldest = at;
  if (n < SITES_MAX || !oldest) return;
  site *s = *oldest;
  *oldest = s->next;
  site_free(s);
}

static site *site_of(nt_net *net, const char *url, const char *proxy, uint32_t flags) {
  const char *at = strstr(url, "://");
  size_t len = at ? (size_t)(at - url) + 3 : 0;
  len += strcspn(url + len, "/?#");
  flags &= NT_NET_ANY_CERTIFICATE;
  for (site **p = &net->sites; *p; p = &(*p)->next)
    if (!strncmp((*p)->url, url, len) && !(*p)->url[len] && (*p)->flags == flags && !strcmp((*p)->proxy, proxy)) {
      site *s = *p;
      *p = s->next;
      s->next = net->sites;
      return net->sites = s;
    }
  trim_sites(net);
  site *s = nt_need(calloc(1, sizeof *s));
  s->url = text((const uint8_t *)url, len);
  s->proxy = text((const uint8_t *)proxy, strlen(proxy));
  s->flags = flags;
  s->way = !strncasecmp(url, "http:", 5) ? ONE : UNKNOWN;
#ifdef __APPLE__
  if (s->way == UNKNOWN) s->way = ANY;
#endif
  s->next = net->sites;
  return net->sites = s;
}

static void stand_in_line(job *j) {
  site *s = j->site;
  j->in_line = 1;
  s->waiting++;
  j->ahead = s->last;
  while (j->ahead && nt_is_before(j, j->ahead)) j->ahead = j->ahead->ahead;
  job **place = j->ahead ? &j->ahead->behind : &s->first;
  j->behind = *place;
  *place = j;
  if (j->behind) j->behind->ahead = j;
  else s->last = j;
  j->net->can_launch = 1;
}

static void leave_line(job *j) {
  if (!j->in_line) return;
  j->site->waiting--;
  if (j->ahead) j->ahead->behind = j->behind;
  else j->site->first = j->behind;
  if (j->behind) j->behind->ahead = j->ahead;
  else j->site->last = j->ahead;
  j->ahead = j->behind = NULL;
  j->in_line = 0;
}

static void leave_site(job *j) {
  site *s = j->site;
  if (!s) return;
  if (j->in_line) leave_line(j);
  else if (j->is_warmer) s->warming--;
  else s->running--;
  j->site = NULL;
  if (s->first) j->net->can_launch = 1;
}

static void begin_curl(job *j);
#ifndef __APPLE__
/* What a connection for later has as its key, beside its client. */
#define WARM_KEY UINT32_MAX
static void warm(nt_net *net, uint64_t key, const char *url, const char *proxy, uint32_t flags);
#endif

#ifdef __linux__
/* Each request to an HTTP/2 server is a small write of its own. The system sends each as a packet, and a server gets no
 * more than ten of those before it has answered, so a page with fifty files would wait for one more round trip. */
static void cork(nt_net *net, int fd) {
  int on = 1;
  for (int i = 0; i < net->corked; i++)
    if (net->corks[i] == fd) return;
  if (net->corked < CORKS && !setsockopt(fd, IPPROTO_TCP, TCP_CORK, &on, sizeof on)) net->corks[net->corked++] = fd;
}
static void uncork(nt_net *net) {
  int off = 0;
  while (net->corked) setsockopt(net->corks[--net->corked], IPPROTO_TCP, TCP_CORK, &off, sizeof off);
}
#else
static void cork(nt_net *net, int fd) { (void)net, (void)fd; }
static void uncork(nt_net *net) { (void)net; }
#endif

/* curl has a connection for the request and is about to send it. */
static int on_connection(void *user, char *remote, char *local, int remote_port, int local_port) {
  (void)remote, (void)local, (void)remote_port, (void)local_port;
  job *j = user;
  site *s = j->site;
  nt_net *net = j->net;
  if (!s) return CURL_PREREQFUNC_OK;
  long fresh = 0;
  curl.easy_getinfo(j->curl, CURLINFO_NUM_CONNECTS, &fresh);
  if (!s->conns) s->conns = 1;
#ifndef __APPLE__
  if (!strncasecmp(j->url, "https:", 6)) {
    struct curl_tlssessioninfo *tls = NULL;
    curl.easy_getinfo(j->curl, CURLINFO_TLS_SSL_PTR, &tls);
    int is_many = tls && nt_unpack_is_h2(tls->internals);
    if (s->way != (is_many ? MANY : ONE)) {
      s->way = is_many ? MANY : ONE;
      s->conns = 1;
    } else if (is_many && fresh && s->conns < SHARED_MAX) s->conns++;
    if (s->first) net->can_launch = 1;
  }
#endif
  if (fresh) {
    curl_off_t found = 0, connected = 0;
    curl.easy_getinfo(j->curl, CURLINFO_NAMELOOKUP_TIME_T, &found);
    curl.easy_getinfo(j->curl, CURLINFO_CONNECT_TIME_T, &connected);
    if (connected - found >= FAR_US) s->is_far = s->is_remote = 1;
  }
  if (s->way == MANY && s->is_remote && s->running > 1) {
    curl_socket_t fd = -1;
    curl.easy_getinfo(j->curl, CURLINFO_ACTIVESOCKET, &fd);
    if (fd >= 0) cork(net, fd);
  }
#ifndef __APPLE__
  /* A document's files will need more than its own connection. */
  if (fresh && s->is_far && s->way == ONE && !*j->proxy && !j->is_warmer && !NT_NET_URGENCY(j->flags) && NT_NET_GROWS(j->flags)) {
    /* Not from here, which is inside of curl. */
    s->wants = HOST_CONNECTIONS - 1;
    net->can_launch = 1;
  }
#endif
  return CURL_PREREQFUNC_OK;
}

/* Gives curl what can go now. */
static void launch(nt_net *net) {
  while (net->can_launch) {
    net->can_launch = 0;
    for (site *s = net->sites, *next; s; s = next) {
      next = s->next;
      while (s->first && has_room(s)) {
        job *j = s->first;
        leave_line(j);
        s->running++;
        begin_curl(j);
      }
#ifndef __APPLE__
      /* Those that find no room get a connection of their own, but don't wait for it. */
      while (s->way == MANY && s->is_far && s->waiting > SHARERS * s->warming && s->conns + s->warming < SHARED_MAX) warm(net, s->first->key, s->first->url, s->first->proxy, s->first->flags);
      for (; s->wants; s->wants--) warm(net, WARM_KEY, s->url, s->proxy, s->flags);
#endif
    }
  }
}

/* Takes it off the list and frees it. */
static void drop(job *j) {
  nt_net *net = j->net;
  if (j->before) j->before->next = j->next;
  else net->running = j->next;
  if (j->next) j->next->before = j->before;
  if (j->drain_until) net->drains--;
  if (j->is_open) nt_want(net, j->socket, 0);
  if (j->curl) curl.multi_remove_handle(crowd_of(j)->multi, j->curl);
  if (j->http) nt_http_drop(j);
  job_free(j);
}

void nt_done(job *j, uint64_t received) {
  if (j->drain_until || j->is_warmer) {
    drop(j);
    return;
  }
  event *e = nt_emit(j->net, j->key, NT_NET_FINISHED, (buffer){0});
  read_timing(j, e->e.timing);
  e->e.timing[5] = j->http ? (double)(nt_now() - j->started) / 1e6 : phase(j->curl, CURLINFO_TOTAL_TIME_T) + (double)(j->launched - j->started) / 1e6;
  e->e.received = received;
  drop(j);
}

void nt_fail(job *j, const char *name, const char *detail) {
  if (!j->drain_until && !j->is_warmer) emit_failure(j->net, j->key, name, detail);
  drop(j);
}

static void finish(job *j, CURLcode code) {
  if (j->is_warmer) {
    drop(j);
    return;
  }
  /* The others find out the same side by side. Until one connects, curl would have each wait for the one before. */
  if (code != CURLE_OK && j->site && j->site->way == UNKNOWN) j->site->way = ONE;
  curl_off_t received = 0;
  curl.easy_getinfo(j->curl, CURLINFO_SIZE_DOWNLOAD_T, &received);
  if (code != CURLE_OK) {
    const char *name = failure_name(j, code), *detail = j->detail[0] ? j->detail : curl.easy_strerror(code);
    if (!strcmp(name, "net::ERR_PROXY_AUTH_REQUESTED")) detail = j->challenge;
    nt_fail(j, name, detail);
  }
  else if (j->answered || j->is_open) nt_done(j, (uint64_t)received);
  else nt_fail(j, "net::ERR_EMPTY_RESPONSE", "");
}

/* ---- Streams. */

static void count_streams(nt_net *net) {
  net->streams = 0;
  for (job *j = net->running; j; j = j->next) net->streams += (j->flags & NT_NET_STREAM) != 0;
}

/* Writes what waits and reads what is there. Frees the stream when it has ended. */
static void stream_step(job *j) {
  nt_net *net = j->net;
  static _Thread_local uint8_t chunk[64 << 10];
  CURLcode code = CURLE_OK;
  int had = j->out.len > 0;
  while (j->writable && j->out_at < j->out.len) {
    size_t n = 0;
    code = curl.easy_send(j->curl, j->out.data + j->out_at, j->out.len - j->out_at, &n);
    if (code == CURLE_AGAIN) j->writable = 0;
    else if (code != CURLE_OK) break;
    j->out_at += n;
    j->sent += n;
  }
  if (had && j->out_at == j->out.len) {
    j->out.len = j->out_at = 0;
    nt_emit(net, j->key, NT_NET_SENT, (buffer){0})->e.received = j->sent;
  }
  /* What the server said before it hung up still counts, so a failed write doesn't end it here. */
  while (j->readable) {
    if (net->queued >= QUEUE_MAX) {
      net->full = 1;
      break;
    }
    size_t n = 0;
    code = curl.easy_recv(j->curl, chunk, sizeof chunk, &n);
    if (code == CURLE_AGAIN) {
      j->readable = 0;
      break;
    }
    if (code != CURLE_OK || n == 0) {
      finish(j, code);
      return;
    }
    on_body((char *)chunk, 1, n, j);
  }
  /* A stream that is still readable waits for room in the queue, not for its socket. */
  nt_want(net, j->socket, (j->readable ? 0 : NT_POLL_READ) | (j->out_at < j->out.len ? NT_POLL_WRITE : 0));
}

static void stream_opened(job *j) {
  j->is_open = j->readable = j->writable = 1;
  j->socket = -1;
  curl.easy_getinfo(j->curl, CURLINFO_ACTIVESOCKET, &j->socket);
  /* The upgrade request, before anything that was sent meanwhile. */
  buffer all = {0};
  nt_push(&all, j->body, j->body_len);
  nt_push(&all, j->out.data, j->out.len);
  free(j->out.data);
  j->out = all;
}

/* ---- Requests. */

int nt_same_name(const char *line, const char *name) {
  size_t n = strlen(name);
  return !strncasecmp(line, name, n) && (line[n] == ':' || line[n] == ';');
}

/* Browsers never send requests for the own machine through a proxy. */
static int is_loopback(const char *url) {
  const char *at = strstr(url, "://");
  if (!at) return 0;
  at += 3;
  size_t len = strcspn(at, "/?#");
  for (size_t i = 0; i < len; i++)
    if (at[i] == '@') {
      at += i + 1;
      len -= i + 1;
      i = (size_t)-1;
    }
  if (len >= 5 && !memcmp(at, "[::1]", 5)) return 1;
  const char *port = memchr(at, ':', len);
  if (port) len = (size_t)(port - at);
  if (len > 4 && !memcmp(at, "127.", 4)) return strspn(at, "0123456789.") == len;
  const char *name = "localhost";
  return len >= 9 && !strncasecmp(at + len - 9, name, 9) && (len == 9 || at[len - 10] == '.');
}

#ifndef __APPLE__
/* Where the distributions keep the certificates that the machine trusts. */
static const char *trusted_file;
static void find_trusted(void) {
  static const char *const files[] = {
    "/etc/ssl/certs/ca-certificates.crt",                /* Debian, Ubuntu, Arch, Alpine */
    "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", /* Fedora, Red Hat, Amazon */
    "/etc/pki/tls/certs/ca-bundle.crt",
    "/etc/ssl/ca-bundle.pem", /* SUSE */
    "/etc/ssl/cert.pem",
  };
  /* As OpenSSL does, which the programs of a distribution use. */
  const char *named = getenv("SSL_CERT_FILE");
  if (named && *named) {
    trusted_file = named;
    return;
  }
  for (size_t i = 0; i < sizeof files / sizeof *files; i++)
    if (!access(files[i], R_OK)) {
      trusted_file = files[i];
      return;
    }
}
#endif

static void load_curl(void) {
#ifdef __APPLE__
  void *lib = dlopen("/usr/lib/libcurl.4.dylib", RTLD_NOW | RTLD_LOCAL);
  if (!lib) {
    curl_missing = "libcurl is not installed";
    return;
  }
#define NT_CURL_FIND(name) dlsym(lib, name)
#else
  find_trusted();
#define NT_CURL_FIND(name) nt_unpack_curl(name)
#endif
#define NT_CURL_LOAD(type, name, args) \
  if (!(*(void **)&curl.name = NT_CURL_FIND("curl_" #name))) curl_missing = "libcurl is too old";
  NT_CURL_FUNCTIONS(NT_CURL_LOAD)
  if (!curl_missing && curl.global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) curl_missing = "libcurl does not start";
}

static void open_crowd(nt_net *net, crowd *all) {
  *all = (crowd){net, nt_need(curl.multi_init()), NEVER};
  curl.multi_setopt(all->multi, CURLMOPT_SOCKETFUNCTION, on_socket);
  curl.multi_setopt(all->multi, CURLMOPT_SOCKETDATA, all);
  curl.multi_setopt(all->multi, CURLMOPT_TIMERFUNCTION, on_timer);
  curl.multi_setopt(all->multi, CURLMOPT_TIMERDATA, all);
  if (all != net->crowds) return;
  /* Otherwise curl closes connections as soon as there are more than four times the requests under way. */
  curl.multi_setopt(all->multi, CURLMOPT_MAXCONNECTS, TOTAL_CONNECTIONS);
  curl.multi_setopt(all->multi, CURLMOPT_MAX_HOST_CONNECTIONS, HOST_CONNECTIONS);
  curl.multi_setopt(all->multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, TOTAL_CONNECTIONS);
}

/* The headers as curl wants them, after those that are in `list` already. */
static struct curl_slist *header_list(struct curl_slist *list, const buffer *headers) {
  buffer line = {0};
  for (const char *at = (const char *)headers->data, *end = at + headers->len; at < end;) {
    size_t name = strlen(at), value = strlen(at + name + 1);
    line.len = 0;
    nt_push(&line, at, name);
    /* curl's way to send a header without a value. */
    if (!value) nt_push(&line, ";", 2);
    else {
      nt_push(&line, ": ", 2);
      nt_push(&line, at + name + 1, value + 1);
    }
    list = nt_need(curl.slist_append(list, (const char *)line.data));
    at += name + value + 2;
  }
  free(line.data);
  return list;
}

static void begin_curl(job *j) {
  nt_net *net = j->net;
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, load_curl);
  if (curl_missing) {
    nt_fail(j, "net::ERR_FAILED", curl_missing);
    return;
  }
  j->launched = nt_now();
  crowd *all = crowd_of(j);
  if (!all->multi) open_crowd(net, all);
  count_streams(net);
  /* Chromium names it to servers without TLS, and right after the host. A proxy would get another header. */
  int is_plain = !strncasecmp(j->url, "http:", 5) && !(j->proxy && *j->proxy) && !(j->flags & NT_NET_STREAM);
  j->list = is_plain ? nt_need(curl.slist_append(NULL, "Connection: keep-alive")) : NULL;
  j->list = header_list(j->list, &j->headers);
#ifndef __APPLE__
  if (j->site && !j->is_warmer) {
    /* With a tab, which our curl knows, see native/deps/build.sh. What a page says itself counts more. */
    int given = 0;
    for (struct curl_slist *h = j->list; h && !given; h = h->next) given = nt_same_name(h->data, "Priority");
    /* Chromium also says that the beginning of an answer is of use (`i`), to draw pictures as they come. Then a server mixes
     * all answers and all end last. One after the other, we can read the first while the others come. */
    char rank[32];
    uint32_t urgency = NT_NET_URGENCY(j->flags);
    snprintf(rank, sizeof rank, "priority:\tu=%u", urgency);
    if (!given && urgency != 3) j->list = nt_need(curl.slist_append(j->list, rank));
  }
#endif
  CURL *c = j->curl = nt_need(curl.easy_init());
  int ok = 1;
#define SET(option, value) ok &= curl.easy_setopt(c, option, value) == CURLE_OK
  SET(CURLOPT_PRIVATE, j);
  SET(CURLOPT_ERRORBUFFER, j->detail);
  SET(CURLOPT_NOSIGNAL, 1L);
  SET(CURLOPT_PROTOCOLS_STR, "http,https");
  SET(CURLOPT_URL, j->url);
  SET(CURLOPT_FOLLOWLOCATION, 0L);
  int trusting = (j->flags & NT_NET_ANY_CERTIFICATE) != 0;
  SET(CURLOPT_SSL_VERIFYPEER, trusting ? 0L : 1L);
  SET(CURLOPT_SSL_VERIFYHOST, trusting ? 0L : 2L);
  if (net->ca_file) SET(CURLOPT_CAINFO, net->ca_file);
#ifndef __APPLE__
  else if (trusted_file) SET(CURLOPT_CAINFO, trusted_file);
#endif
  if (*j->proxy) {
    SET(CURLOPT_PROXY, j->proxy);
    /* The engine has decided already, and the environment has no say. */
    SET(CURLOPT_NOPROXY, "");
  } else if (is_loopback(j->url)) SET(CURLOPT_PROXY, "");
  SET(CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
  /* Told of HTTP/2, curl looks for a server without TLS that has said whether it can, and so for none that it has yet to ask. */
  SET(CURLOPT_HTTP_VERSION, !strncasecmp(j->url, "http:", 5) ? (long)CURL_HTTP_VERSION_1_1 : (long)CURL_HTTP_VERSION_2TLS);
  /* One HTTP/2 connection carries all requests to a server, so wait to see whether it does. The
   * connection of a stream never tells, so beside one a request would wait for good. Without TLS there
   * is no HTTP/2, and waiting would only put a slow answer in the way of all others. */
  SET(CURLOPT_PIPEWAIT, net->streams || (j->site && j->site->way == ONE) ? 0L : 1L);
  SET(CURLOPT_SUPPRESS_CONNECT_HEADERS, *j->proxy ? 0L : 1L);
  SET(CURLOPT_CONNECTTIMEOUT, 60L);
  SET(CURLOPT_BUFFERSIZE, (long)SCRATCH);
  SET(CURLOPT_WRITEFUNCTION, on_body);
  SET(CURLOPT_WRITEDATA, j);
  SET(CURLOPT_HEADERFUNCTION, on_header);
  SET(CURLOPT_HEADERDATA, j);
  SET(CURLOPT_SOCKOPTFUNCTION, on_open);
  SET(CURLOPT_SOCKOPTDATA, net);
  SET(CURLOPT_CLOSESOCKETFUNCTION, on_close);
  SET(CURLOPT_CLOSESOCKETDATA, net);
  int with_body = j->body_len || !strcmp(j->method, "POST") || !strcmp(j->method, "PUT") || !strcmp(j->method, "PATCH");
  if (!strcmp(j->method, "HEAD")) SET(CURLOPT_NOBODY, 1L);
  else if (with_body) {
    SET(CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)j->body_len);
    SET(CURLOPT_POSTFIELDS, (const char *)j->body);
    SET(CURLOPT_CUSTOMREQUEST, j->method);
  } else if (strcmp(j->method, "GET")) SET(CURLOPT_CUSTOMREQUEST, j->method);
  /* Headers that curl would add, but the engine did not ask for. */
  const char *own[] = {"Accept", "Content-Type", "Expect"};
  for (size_t i = 0; i < 3; i++) {
    int given = 0;
    char off[16];
    for (struct curl_slist *h = j->list; h && !given; h = h->next) given = nt_same_name(h->data, own[i]);
    snprintf(off, sizeof off, "%s:", own[i]);
    if (!given) j->list = nt_need(curl.slist_append(j->list, off));
  }
  SET(CURLOPT_HTTPHEADER, j->list);
  if (j->flags & NT_NET_STREAM) {
    SET(CURLOPT_CONNECT_ONLY, 1L);
    SET(CURLOPT_HTTPPROXYTUNNEL, 1L);
    SET(CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
  }
  if (j->site) {
    SET(CURLOPT_PREREQFUNCTION, on_connection);
    SET(CURLOPT_PREREQDATA, j);
  }
  if (j->is_warmer) {
    SET(CURLOPT_CONNECT_ONLY, 1L);
    SET(CURLOPT_FRESH_CONNECT, 1L);
  }
#undef SET
  if (!ok || curl.multi_add_handle(all->multi, c) != CURLM_OK) finish(j, CURLE_FAILED_INIT);
}

#ifndef __APPLE__
static void warm(nt_net *net, uint64_t key, const char *url, const char *proxy, uint32_t flags) {
  job *j = nt_need(calloc(1, sizeof *j));
  j->net = net;
  j->key = key | WARM_KEY;
  j->flags = flags & NT_NET_ANY_CERTIFICATE;
  j->method = text((const uint8_t *)"GET", 3);
  j->url = text((const uint8_t *)url, strlen(url));
  j->proxy = text((const uint8_t *)proxy, strlen(proxy));
  j->started = nt_now();
  j->is_warmer = 1;
  j->site = site_of(net, url, proxy, flags);
  j->site->warming++;
  j->next = net->running;
  if (j->next) j->next->before = j;
  net->running = j;
  begin_curl(j);
}
#endif

/* Lets the sockets of answers wait that came faster than they are read. */
static void slow_down(nt_net *net) {
  net->has_eager = 0;
  for (job *j = net->running; j; j = j->next) {
    if (j->is_eager && j->paused) curl.easy_pause(j->curl, CURLPAUSE_RECV);
    j->is_eager = 0;
  }
}

/* Does what curl can do without waiting for a socket. */
static void settle_crowd(crowd *all) {
  int active = 0, left = 0;
  /* Curl asks for another call right away when it has more to do. The limit only keeps a bug from holding up the page. */
  for (int i = 0; all->multi && i < 1000; i++) {
    if (all->due == 0 || (all->due != NEVER && all->due <= nt_now())) {
      all->due = NEVER;
      curl.multi_socket_action(all->multi, CURL_SOCKET_TIMEOUT, 0, &active);
    }
    CURLMsg *m;
    while ((m = curl.multi_info_read(all->multi, &left)))
      if (m->msg == CURLMSG_DONE) {
        job *j = NULL;
        CURLcode code = m->data.result;
        curl.easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, &j);
        if (code == CURLE_OK && j->flags & NT_NET_STREAM) stream_opened(j);
        else finish(j, code);
      }
    if (all->net->has_eager) slow_down(all->net);
    if (all->due != 0) break;
  }
}

/* Does what curl and the streams can do without waiting for a socket. */
static void settle(nt_net *net) {
  do {
    launch(net);
    settle_crowd(&net->crowds[0]);
  } while (net->can_launch);
  uncork(net);
  settle_crowd(&net->crowds[1]);
  if (net->streams)
    for (job *j = net->running, *next; j; j = next) {
      next = j->next;
      if (j->is_open && (j->readable || (j->writable && j->out.len))) stream_step(j);
    }
  if (net->has_room || net->patience != NEVER) nt_http_settle(net);
  int64_t now = net->drains ? nt_now() : 0, drained = NEVER;
  if (net->drains)
    for (job *j = net->running, *next; j; j = next) {
      next = j->next;
      if (!j->drain_until) continue;
      if (j->drain_until <= now) drop(j);
      else if (j->drain_until < drained) drained = j->drain_until;
    }
  /* An alarm that comes too early does no harm, so setting it back would only cost. */
  int64_t next = net->patience < drained ? net->patience : drained;
  for (int i = 0; i < 2; i++)
    if (net->crowds[i].due < next) next = net->crowds[i].due;
  if (next < net->alarm) {
    int64_t wait = next - nt_now();
    nt_poll_timer(net->set, wait > 0 ? (uint64_t)wait : 1);
    net->alarm = next;
  }
}

/* Goes on with what came. Returns how much of it was from the network. */
static int handle(nt_net *net, const nt_poll_event *got, int n) {
  int active = 0, some = 0;
  if (!net->started) return 0;
  for (int i = 0; i < n; i++) {
    if (got[i].token == NT_POLL_TIMER) net->alarm = NEVER;
    if (got[i].token >= net->watches_len) continue;
    some++;
    int fd = (int)got[i].token;
    watch *w = net->watches + fd;
    if (w->conn) {
      nt_http_ready(w->conn, (unsigned)got[i].what);
      continue;
    }
    job *stream = NULL;
    if (net->streams)
      for (job *j = net->running; j && !stream; j = j->next)
        if (j->is_open && j->socket == fd) stream = j;
    if (stream) {
      if (got[i].what & NT_POLL_WRITE) stream->writable = 1;
      /* Errors and hang-ups show in a read. */
      if (got[i].what & ~(unsigned)NT_POLL_WRITE) stream->readable = 1;
    } else if (!w->wants) set_watch(net, fd, w, 0); /* An idle connection that the server closed. Curl finds out when it wants to use it. */
    else if (w->crowd) {
      unsigned what = (unsigned)got[i].what;
      curl.multi_socket_action(w->crowd->multi, fd, (what & NT_POLL_READ ? CURL_CSELECT_IN : 0) | (what & NT_POLL_WRITE ? CURL_CSELECT_OUT : 0) | (what & NT_POLL_BROKEN ? CURL_CSELECT_ERR : 0), &active);
    }
  }
  settle(net);
  return some;
}

#define AT_ONCE 32

/* Looks what is there, and goes on with it. */
static int look(nt_net *net) {
  nt_poll_event got[AT_ONCE];
  return handle(net, got, nt_poll_wait(net->set, 0, got, AT_ONCE));
}

/* The network thread. Something that came and that the engine has not looked at for a while means that
 * the engine is at work, so this goes on with it. */
static void *run(void *user) {
  nt_net *net = user;
  int64_t nap = NAP_NS;
#ifdef __APPLE__
  pthread_setname_np("nt network");
#else
  pthread_setname_np(pthread_self(), "nt network");
#endif
  pthread_mutex_lock(&net->lock);
  while (!net->closing) {
    nt_poll_event first;
    pthread_mutex_unlock(&net->lock);
    int n = nt_poll_wait(net->set, -1, &first, 1);
    pthread_mutex_lock(&net->lock);
    uint32_t visits = net->visits;
#ifdef __APPLE__
    struct timespec t = {0, (long)nap};
    if (!net->closing) pthread_cond_timedwait_relative_np(&net->end, &net->lock, &t);
#else
    int64_t until = nt_now() + nap;
    struct timespec t = {(time_t)(until / 1000000000), (long)(until % 1000000000)};
    if (!net->closing) pthread_cond_timedwait(&net->end, &net->lock, &t);
#endif
    if (net->closing) break;
    if (n > 0 && first.token == NT_POLL_TIMER) {
      net->alarm = NEVER;
      if (net->visits != visits) settle(net);
    }
    int some = 0;
    if (net->visits == visits) {
      some = look(net);
      tell(net);
    }
    /* Events that wait wake this thread as well, and it can do nothing about them. */
    nap = some || !net->held ? NAP_NS : nap < NAP_MAX_NS / 2 ? nap * 2 : NAP_MAX_NS;
  }
  pthread_mutex_unlock(&net->lock);
  return NULL;
}

/* ---- The engine's side. */

nt_net *nt_net_open(const uint8_t *ca_file, size_t ca_file_len) {
  nt_net *net = nt_need(calloc(1, sizeof *net));
  if (ca_file_len) net->ca_file = text(ca_file, ca_file_len);
  net->set = nt_poll_open();
  net->alarm = net->patience = net->crowds[0].due = net->crowds[1].due = NEVER;
  pthread_mutex_init(&net->lock, NULL);
#ifdef __APPLE__
  pthread_cond_init(&net->end, NULL);
#else
  pthread_condattr_t a;
  pthread_condattr_init(&a);
  pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
  pthread_cond_init(&net->end, &a);
  pthread_condattr_destroy(&a);
#endif
  return net;
}

/* The first request pays for the thread, so a page from a file costs none. */
static void start_thread(nt_net *net) {
  net->started = 1;
  if (pthread_create(&net->thread, NULL, run, net)) FAIL_OUT_OF_MEMORY();
}

void nt_net_close(nt_net *net) {
  if (net->started) {
    pthread_mutex_lock(&net->lock);
    net->closing = 1;
    pthread_cond_signal(&net->end);
    pthread_mutex_unlock(&net->lock);
    nt_poll_wake(net->set);
    pthread_join(net->thread, NULL);
    while (net->running) drop(net->running);
    nt_http_close(net);
    for (int i = 0; i < 2; i++)
      if (net->crowds[i].multi) curl.multi_cleanup(net->crowds[i].multi);
  }
  while (net->first) {
    event *next = net->first->next;
    event_free(net->first);
    net->first = next;
  }
  for (site *s; (s = net->sites);) {
    net->sites = s->next;
    site_free(s);
  }
  event_free(lent);
  lent = NULL;
  pthread_cond_destroy(&net->end);
  pthread_mutex_destroy(&net->lock);
  if (net->set) nt_poll_close(net->set);
  free(net->watches);
  free(net->scratch);
  free(net->ca_file);
  free(net);
}

/* RFC 9110's token, for methods and header names. */
static int is_token(const uint8_t *s, size_t len) {
  for (size_t i = 0; i < len; i++) {
    uint8_t c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c && strchr("!#$%&'*+-.^_`|~", c)))) return 0;
  }
  return len > 0;
}

/* Whether the pairs are ones that HTTP allows, so that none can smuggle in another. */
static int are_headers(const uint8_t *at, size_t len) {
  const uint8_t *end = at + len;
  while (at < end) {
    const uint8_t *name = at, *name_end = memchr(at, 0, (size_t)(end - at));
    if (!name_end || !is_token(name, (size_t)(name_end - name))) return 0;
    const uint8_t *value = name_end + 1, *value_end = value < end ? memchr(value, 0, (size_t)(end - value)) : NULL;
    if (!value_end) return 0;
    for (const uint8_t *p = value; p < value_end; p++)
      if (*p == '\r' || *p == '\n') return 0;
    at = value_end + 1;
  }
  return 1;
}

static void send_new(nt_net *net) {
  if (!net->has_new) return;
  net->has_new = 0;
  settle(net);
}

void nt_net_start(nt_net *net, uint64_t key, const uint8_t *method, size_t method_len, const uint8_t *url, size_t url_len,
                  const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len,
                  const uint8_t *proxy, size_t proxy_len, uint32_t flags) {
  job *j = nt_need(calloc(1, sizeof *j));
  const char *wrong = NULL, *name = "net::ERR_INVALID_ARGUMENT";
  j->net = net;
  j->key = key;
  j->flags = flags;
  j->method = text(method, method_len);
  j->url = text(url, url_len);
  j->proxy = text(proxy, proxy_len);
  j->body = (uint8_t *)text(body, body_len);
  j->body_len = body_len;
  j->started = nt_now();
  if (!net->set) {
    wrong = "too many open files";
    name = "net::ERR_INSUFFICIENT_RESOURCES";
  } else if (!is_token(method, method_len)) wrong = "bad method";
  else if (url_len && memchr(url, 0, url_len)) wrong = "bad URL";
  else if (proxy_len && memchr(proxy, 0, proxy_len)) wrong = "bad proxy";
  else if (!are_headers(headers, headers_len)) wrong = "bad header";
  else nt_push(&j->headers, headers, headers_len);
  pthread_mutex_lock(&net->lock);
  if (wrong) {
    emit_failure(net, key, name, wrong);
    job_free(j);
  } else {
    if (!net->started) start_thread(net);
    j->next = net->running;
    if (j->next) j->next->before = j;
    net->running = j;
    if (nt_http_takes(j)) net->has_room = 1;
    else if (flags & NT_NET_STREAM) begin_curl(j);
    else {
      j->site = site_of(net, j->url, j->proxy, flags);
      stand_in_line(j);
    }
    net->has_new = 1;
    /* A near server that takes many at once begins with the first while the others are still being asked for. */
    if (j->site && j->site->way == MANY && !j->site->is_remote && has_room(j->site)) send_new(net);
  }
  pthread_mutex_unlock(&net->lock);
}

void nt_net_flush(nt_net *net) {
  pthread_mutex_lock(&net->lock);
  send_new(net);
  pthread_mutex_unlock(&net->lock);
}

void nt_net_warm(nt_net *net, uint64_t key, const uint8_t *url, size_t url_len, const uint8_t *proxy, size_t proxy_len, uint32_t flags) {
#ifdef __APPLE__
  /* The system's curl can't. */
  (void)net, (void)key, (void)url, (void)url_len, (void)proxy, (void)proxy_len, (void)flags;
#else
  if (!net->set || memchr(url, 0, url_len) || (proxy_len && memchr(proxy, 0, proxy_len))) return;
  char *to = text(url, url_len), *by = text(proxy, proxy_len);
  int is_plain = !strncasecmp(to, "http:", 5);
  /* On this machine it takes no time, and a proxy needs no tunnel for http. */
  if (is_plain ? !*by && !is_loopback(to) : !strncasecmp(to, "https:", 6)) {
    pthread_mutex_lock(&net->lock);
    if (!net->started) start_thread(net);
    site *s = site_of(net, to, by, flags);
    if (!s->running && !s->warming && !s->conns && !s->first) {
      warm(net, key, to, by, flags);
      net->has_new = 1;
    }
    pthread_mutex_unlock(&net->lock);
  }
  free(to);
  free(by);
#endif
}

void nt_net_send(nt_net *net, uint64_t key, const uint8_t *bytes, size_t len) {
  pthread_mutex_lock(&net->lock);
  for (job *j = net->running; j; j = j->next)
    if (j->key == key && j->flags & NT_NET_STREAM) {
      nt_push(&j->out, bytes, len);
      if (j->is_open) stream_step(j);
      break;
    }
  pthread_mutex_unlock(&net->lock);
}

/* The bodies of redirects and preflights are short, as a rule. */
static int may_drain(const job *j) {
  return j->answered && !j->paused && !j->held && !(j->flags & NT_NET_STREAM) && ((j->status >= 300 && j->status < 400) || !strcmp(j->method, "OPTIONS"));
}

/* Cancels every request whose key, without its lowest `shift` bits, is `key`. */
static void cancel(nt_net *net, uint64_t key, int shift) {
  int some = 0;
  pthread_mutex_lock(&net->lock);
  for (job *j = net->running, *next; j; j = next) {
    next = j->next;
    if (j->key >> shift != key) continue;
    if (!shift && may_drain(j)) {
      /* Its number may be somebody else's from now on. */
      j->key = UINT64_MAX;
      j->drain_until = nt_now() + DRAIN_NS;
      net->drains++;
    } else drop(j);
    some = 1;
  }
  net->last = NULL;
  for (event **at = &net->first; *at;) {
    event *e = *at;
    if (e->key >> shift == key) {
      *at = e->next;
      net->queued -= weight(e);
      event_free(e);
    } else {
      net->last = e;
      at = &e->next;
    }
  }
  if (some) {
    count_streams(net);
    /* Another request may get the connection. */
    settle(net);
  }
  tell(net);
  pthread_mutex_unlock(&net->lock);
}

void nt_net_cancel(nt_net *net, uint64_t key) { cancel(net, key, 0); }
void nt_net_leave(nt_net *net, uint32_t client) { cancel(net, client, 32); }

int32_t nt_net_wake_fd(nt_net *net) { return net->set ? nt_poll_fd(net->set) : -1; }

/* Where the first event for the client hangs, or NULL. */
static event **first_for(nt_net *net, uint32_t client) {
  for (event **at = &net->first; *at; at = &(*at)->next)
    if ((*at)->key >> 32 == client) return at;
  return NULL;
}

static void go_on(job *j) {
  j->paused = 0;
  if (j->http) nt_http_resume(j);
  else curl.easy_pause(j->curl, CURLPAUSE_CONT);
}

/* Lets downloads go on that wait for room in the queue. */
static void resume(nt_net *net) {
  net->full = 0;
  for (job *j = net->running; j; j = j->next)
    if (j->paused && !j->held) go_on(j);
  settle(net);
}

void nt_net_hold(nt_net *net, uint64_t key, uint32_t on) {
  pthread_mutex_lock(&net->lock);
  for (job *j = net->running; j; j = j->next)
    if (j->key == key && !(j->flags & NT_NET_STREAM)) {
      j->held = on != 0;
      if (!on && j->paused && !net->full) {
        go_on(j);
        settle(net);
      }
      break;
    }
  tell(net);
  pthread_mutex_unlock(&net->lock);
}

int32_t nt_net_take(nt_net *net, uint32_t client, uint64_t wait_ns, nt_net_event *out) {
  event_free(lent);
  lent = NULL;
  pthread_mutex_lock(&net->lock);
  net->visits++;
  send_new(net);
  event **at = first_for(net, client);
  if (!at && net->started) {
    look(net);
    at = first_for(net, client);
  }
  if (!at && wait_ns && net->set) {
    if (wait_ns > 86400000000000u) wait_ns = 86400000000000u;
    int64_t end = nt_now() + (int64_t)wait_ns, left = (int64_t)wait_ns;
    while (!at && left > 0) {
      nt_poll_event got[AT_ONCE];
      pthread_mutex_unlock(&net->lock);
      int n = nt_poll_wait(net->set, left, got, AT_ONCE);
      pthread_mutex_lock(&net->lock);
      net->visits++;
      handle(net, got, n);
      at = first_for(net, client);
      left = end - nt_now();
    }
  }
  event *e = at ? *at : NULL;
  if (e) {
    *at = e->next;
    if (net->last == e) {
      net->last = NULL;
      for (event *k = net->first; k; k = k->next) net->last = k;
    }
    net->queued -= weight(e);
    if (net->full && net->queued <= QUEUE_MAX / 2) resume(net);
  } else tell(net);
  pthread_mutex_unlock(&net->lock);
  if (!e) return 0;
  lent = e;
  *out = e->e;
  out->bytes = (nt_net_bytes){e->body.data, e->body.len};
  return 1;
}

void nt_net_copy(nt_net_bytes from, uint8_t *out, size_t cap) {
  size_t n = from.len < cap ? from.len : cap;
  if (n) memcpy(out, from.data, n);
}

static uint64_t (*texts_keep)(const uint8_t *, size_t);
static void (*texts_read)(uint64_t, uint8_t *, size_t);
static void (*texts_drop)(uint64_t);
void nt_net_use_texts(uint64_t (*keep)(const uint8_t *, size_t), void (*read)(uint64_t, uint8_t *, size_t), void (*drop)(uint64_t)) {
  texts_keep = keep;
  texts_read = read;
  texts_drop = drop;
}
uint64_t nt_net_put_away(const uint8_t *bytes, size_t len) { return texts_keep ? texts_keep(bytes, len) : 0; }
void nt_net_put_back(uint64_t name, uint8_t *out, size_t cap) { if (name) texts_read(name, out, cap); }
void nt_net_forget(uint64_t name) { if (name) texts_drop(name); }
