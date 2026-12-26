#define _GNU_SOURCE
#include "nt_curl.h"
#include "nt_net.h"
#include "../poll/nt_poll.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

/* Chunks of a body are joined up to this size, so that one event carries much data. */
#define JOIN_MAX (256u << 10)
/* Downloads pause while this much waits for the engine, and go on at half of it. */
#define QUEUE_MAX (8u << 20)
/* What Chromium allows for HTTP/1.1. */
#define HOST_CONNECTIONS 6L
#define TOTAL_CONNECTIONS 256L

/* How long what came waits for the engine before the network thread takes it. */
#define NAP_NS 4000000
#define NAP_MAX_NS 50000000
#define NEVER INT64_MAX

#define FAIL_OUT_OF_MEMORY() (fputs("nt_net: out of memory\n", stderr), abort())

typedef struct buffer { uint8_t *data; size_t len, cap; } buffer;

typedef struct event {
  struct event *next;
  nt_net_event e;
  uint64_t key; /* the client in the upper half, its id in the lower */
  buffer body;
} event;

typedef struct job {
  struct job *next;
  nt_net *net;
  CURL *curl;
  struct curl_slist *headers;
  char *url, *method;
  uint8_t *body;
  size_t body_len;
  buffer head, reason;
  size_t head_bytes;
  /* Of a stream: `out` from `out_at` waits for the socket. */
  buffer out;
  size_t out_at;
  uint64_t sent;
  curl_socket_t socket;
  /* `readable`: a read may find something, because the last one did or the socket says so. */
  int is_open, readable, writable;
  uint64_t key;
  uint32_t status, flags;
  int answered, paused;
  char detail[CURL_ERROR_SIZE];
} job;

/* What `set` knows of a descriptor. `wants` is what curl or a stream asked for last. The socket of an
 * idle connection stays registered, so that using it again costs no system call. */
typedef struct watch { uint8_t on, wants, is_ours; } watch;

/* Whoever has the lock runs curl, and never waits meanwhile. That is the engine's thread, each time it
 * looks for events, so a request needs no other thread. While a script holds that thread up, the network
 * thread does it. */
struct nt_net {
  pthread_mutex_t lock;
  pthread_t thread;
  /* Only for the end of a nap. */
  pthread_cond_t end;
  /* Everything that curl and the streams wait for. NULL when the system has no descriptors left. */
  nt_poll *set;
  watch *watches;
  size_t watches_len;
  CURLM *multi;
  /* When curl wants to be called again, and when the timer of `set` goes off, in ns. */
  int64_t due, alarm;
  job *running; /* Newest first. */
  event *first, *last;
  size_t queued;
  long streams;
  /* How often the engine came by. */
  uint32_t visits;
  int started, closing, full;
  /* `set` says that events wait. */
  int held;
  /* Of the thread that takes events. */
  event *lent;
  char *ca_file;
};

/* libcurl's functions, loaded by the first request. */
#define NT_CURL_FIELD(type, name, args) type(*name) args;
static struct { NT_CURL_FUNCTIONS(NT_CURL_FIELD) } curl;
static const char *curl_missing;

static void *need(void *p) {
  if (!p) FAIL_OUT_OF_MEMORY();
  return p;
}

static void push(buffer *b, const void *data, size_t len) {
  if (b->cap - b->len < len) {
    size_t cap = b->cap ? b->cap : 512;
    while (cap - b->len < len) cap *= 2;
    b->data = need(realloc(b->data, cap));
    b->cap = cap;
  }
  if (len) memcpy(b->data + b->len, data, len);
  b->len += len;
}

static char *text(const uint8_t *data, size_t len) {
  char *s = need(malloc(len + 1));
  if (len) memcpy(s, data, len);
  s[len] = 0;
  return s;
}

static void event_free(event *e) {
  if (!e) return;
  free(e->body.data);
  free(e);
}

/* Takes the buffer. */
static event *emit(nt_net *net, uint64_t key, uint32_t kind, buffer body) {
  event *e = need(calloc(1, sizeof *e));
  e->e.kind = kind;
  e->key = key;
  e->e.id = (uint32_t)key;
  e->body = body;
  net->queued += body.len;
  if (net->last) net->last->next = e;
  else net->first = e;
  net->last = e;
  return e;
}

static void emit_failure(nt_net *net, uint64_t key, const char *name, const char *detail) {
  buffer b = {0};
  push(&b, name, strlen(name));
  if (detail && *detail) {
    push(&b, ": ", 2);
    /* The detail may quote bytes of a server, and events hold UTF-8. */
    for (const char *p = detail; *p; p++) push(&b, *p >= ' ' && *p < 127 ? p : "?", 1);
  }
  emit(net, key, NT_NET_FAILED, b);
}

static void job_free(job *j) {
  if (j->curl) curl.easy_cleanup(j->curl);
  curl.slist_free_all(j->headers);
  free(j->url);
  free(j->method);
  free(j->body);
  free(j->head.data);
  free(j->reason.data);
  free(j->out.data);
  free(j);
}

/* ---- What to wait for. */

static int64_t now_ns(void) {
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

static watch *watch_of(nt_net *net, int fd) {
  size_t need_len = (size_t)fd + 1;
  if (need_len > net->watches_len) {
    size_t len = net->watches_len ? net->watches_len : 32;
    while (len < need_len) len *= 2;
    net->watches = need(realloc(net->watches, len * sizeof *net->watches));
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

static void want(nt_net *net, int fd, unsigned what) {
  watch *w = watch_of(net, fd);
  w->wants = (uint8_t)what;
  /* Only for sockets of which on_close tells. The system forgets a closed one, and its number can come back. */
  if (what || !w->is_ours || w->on != NT_POLL_READ) set_watch(net, fd, w, what);
}

static int on_socket(CURL *c, curl_socket_t fd, int what, void *user, void *unused) {
  (void)c, (void)unused;
  want(user, fd, what == CURL_POLL_REMOVE ? 0 : (what & CURL_POLL_IN ? NT_POLL_READ : 0) | (what & CURL_POLL_OUT ? NT_POLL_WRITE : 0));
  return 0;
}

static int on_open(void *user, curl_socket_t fd, int purpose) {
  (void)purpose;
  *watch_of(user, fd) = (watch){.is_ours = 1};
  return 0;
}

static int on_close(void *user, curl_socket_t fd) {
  watch *w = watch_of(user, fd);
  set_watch(user, fd, w, 0);
  *w = (watch){0};
  return close(fd);
}

static int on_timer(CURLM *multi, long ms, void *user) {
  (void)multi;
  ((nt_net *)user)->due = ms < 0 ? NEVER : ms == 0 ? 0 : now_ns() + (int64_t)ms * 1000000;
  return 0;
}

/* ---- Callbacks of curl for one request. */

static size_t on_body(char *data, size_t size, size_t n, void *user) {
  job *j = user;
  nt_net *net = j->net;
  size_t len = size * n;
  if (net->queued >= QUEUE_MAX) {
    net->full = 1;
    j->paused = 1;
    return CURL_WRITEFUNC_PAUSE;
  }
  event *last = net->last;
  if (last && last->e.kind == NT_NET_DATA && last->key == j->key && last->body.len + len <= JOIN_MAX) {
    push(&last->body, data, len);
    net->queued += len;
  } else {
    buffer b = {0};
    push(&b, data, len);
    emit(net, j->key, NT_NET_DATA, b);
  }
  return len;
}

/* Header bytes are Latin-1 to a browser. */
static void push_latin1(buffer *b, const char *s, size_t len) {
  for (size_t i = 0; i < len; i++) {
    uint8_t c = (uint8_t)s[i];
    if (c == 0) continue;
    if (c < 0x80) push(b, &c, 1);
    else {
      uint8_t two[2] = {(uint8_t)(0xc0 | c >> 6), (uint8_t)(0x80 | (c & 0x3f))};
      push(b, two, 2);
    }
  }
}

static double phase(CURL *c, CURLINFO which) {
  curl_off_t us = 0;
  curl.easy_getinfo(c, which, &us);
  return us > 0 ? (double)us / 1000.0 : -1.0;
}

/* Fills what is known so far. A connection that was open already has no first three. */
static void read_timing(job *j, double t[6]) {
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
}

static size_t on_header(char *line, size_t size, size_t n, void *user) {
  job *j = user;
  size_t whole = size * n, len = whole;
  if (j->answered) return whole; /* A trailer. */
  j->head_bytes += whole;
  while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
  if (len >= 5 && !memcmp(line, "HTTP/", 5)) {
    const char *p = memchr(line, ' ', len);
    j->head.len = j->reason.len = 0;
    j->head_bytes = whole;
    j->status = 0;
    for (p = p ? p + 1 : line + len; p < line + len && *p >= '0' && *p <= '9' && j->status < 1000; p++) j->status = j->status * 10 + (uint32_t)(*p - '0');
    if (p < line + len && *p == ' ') push_latin1(&j->reason, p + 1, (size_t)(line + len - p - 1));
    return whole;
  }
  if (len) {
    const char *colon = memchr(line, ':', len);
    if (!colon || colon == line) return whole;
    const char *end = line + len, *value = colon + 1;
    while (value < end && (*value == ' ' || *value == '\t')) value++;
    while (end > value && (end[-1] == ' ' || end[-1] == '\t')) end--;
    push_latin1(&j->head, line, (size_t)(colon - line));
    push(&j->head, "", 1);
    push_latin1(&j->head, value, (size_t)(end - value));
    push(&j->head, "", 1);
    return whole;
  }
  if (j->status < 200) return whole; /* 100 Continue and 103 Early Hints come before the answer. */
  j->answered = 1;
  long version = 0;
  curl.easy_getinfo(j->curl, CURLINFO_HTTP_VERSION, &version);
  char *ip = NULL;
  long port = 0;
  curl.easy_getinfo(j->curl, CURLINFO_PRIMARY_IP, &ip);
  curl.easy_getinfo(j->curl, CURLINFO_PRIMARY_PORT, &port);
  char remote[96];
  snprintf(remote, sizeof remote, ip && strchr(ip, ':') ? "[%s]:%ld" : "%s:%ld", ip ? ip : "", port);
  buffer all = {0};
  push(&all, remote, strlen(remote) + 1);
  push(&all, j->reason.data, j->reason.len);
  push(&all, "", 1);
  push(&all, j->head.data, j->head.len);
  double t[6];
  read_timing(j, t);
  event *e = emit(j->net, j->key, NT_NET_RESPONSE, all);
  memcpy(e->e.timing, t, sizeof t);
  e->e.received = j->head_bytes;
  e->e.status = j->status;
  e->e.http = version == CURL_HTTP_VERSION_2_0 ? 20 : version == CURL_HTTP_VERSION_1_0 ? 10 : 11;
  return whole;
}

/* ---- The end of a request. */

/* The names that Chromium reports, which tests and agents know. */
static const char *failure_name(job *j, CURLcode code) {
  long os = 0;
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
    case CURLE_BAD_CONTENT_ENCODING: return "net::ERR_CONTENT_DECODING_FAILED";
    case CURLE_HTTP2:
    case CURLE_HTTP2_STREAM: return "net::ERR_HTTP2_PROTOCOL_ERROR";
    case CURLE_WEIRD_SERVER_REPLY: return "net::ERR_INVALID_HTTP_RESPONSE";
    default: return "net::ERR_FAILED";
  }
}

/* Takes it off the list and frees it. */
static void drop(job *j) {
  nt_net *net = j->net;
  for (job **at = &net->running; *at; at = &(*at)->next)
    if (*at == j) {
      *at = j->next;
      break;
    }
  if (j->is_open) want(net, j->socket, 0);
  if (j->curl) curl.multi_remove_handle(net->multi, j->curl);
  job_free(j);
}

static void finish(job *j, CURLcode code) {
  nt_net *net = j->net;
  double t[6];
  read_timing(j, t);
  t[5] = phase(j->curl, CURLINFO_TOTAL_TIME_T);
  curl_off_t received = 0;
  curl.easy_getinfo(j->curl, CURLINFO_SIZE_DOWNLOAD_T, &received);
  if (code == CURLE_OK && (j->answered || j->is_open)) {
    event *e = emit(net, j->key, NT_NET_FINISHED, (buffer){0});
    memcpy(e->e.timing, t, sizeof t);
    e->e.received = (uint64_t)received;
  }
  else if (code == CURLE_OK) emit_failure(net, j->key, "net::ERR_EMPTY_RESPONSE", "");
  else emit_failure(net, j->key, failure_name(j, code), j->detail[0] ? j->detail : curl.easy_strerror(code));
  drop(j);
}

/* ---- Streams. */

/* Curl counts connections of streams too, and they must not keep requests from getting one. */
static void make_room(nt_net *net) {
  long streams = 0;
  for (job *j = net->running; j; j = j->next) streams += (j->flags & NT_NET_STREAM) != 0;
  if (streams == net->streams) return;
  net->streams = streams;
  curl.multi_setopt(net->multi, CURLMOPT_MAX_HOST_CONNECTIONS, HOST_CONNECTIONS + streams);
  curl.multi_setopt(net->multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, TOTAL_CONNECTIONS + streams);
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
    emit(net, j->key, NT_NET_SENT, (buffer){0})->e.received = j->sent;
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
  want(net, j->socket, (j->readable ? 0 : NT_POLL_READ) | (j->out_at < j->out.len ? NT_POLL_WRITE : 0));
}

static void stream_opened(job *j) {
  j->is_open = j->readable = j->writable = 1;
  j->socket = -1;
  curl.easy_getinfo(j->curl, CURLINFO_ACTIVESOCKET, &j->socket);
  /* The upgrade request, before anything that was sent meanwhile. */
  buffer all = {0};
  push(&all, j->body, j->body_len);
  push(&all, j->out.data, j->out.len);
  free(j->out.data);
  j->out = all;
}

/* ---- Requests. */

static int same_name(const char *line, const char *name) {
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

static void begin(nt_net *net, job *j) {
  CURL *c = j->curl = need(curl.easy_init());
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
  if (is_loopback(j->url)) SET(CURLOPT_PROXY, "");
  SET(CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
  SET(CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_2TLS);
  /* One HTTP/2 connection carries all requests to a server, so wait to see whether it does. The
   * connection of a stream never tells, so beside one a request would wait for good. */
  SET(CURLOPT_PIPEWAIT, net->streams ? 0L : 1L);
  SET(CURLOPT_ACCEPT_ENCODING, "");
  SET(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
  SET(CURLOPT_CONNECTTIMEOUT, 60L);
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
    for (struct curl_slist *h = j->headers; h && !given; h = h->next) given = same_name(h->data, own[i]);
    snprintf(off, sizeof off, "%s:", own[i]);
    if (!given) j->headers = need(curl.slist_append(j->headers, off));
  }
  SET(CURLOPT_HTTPHEADER, j->headers);
  if (j->flags & NT_NET_STREAM) {
    SET(CURLOPT_CONNECT_ONLY, 1L);
    SET(CURLOPT_HTTPPROXYTUNNEL, 1L);
    SET(CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
  }
#undef SET
  if (!ok || curl.multi_add_handle(net->multi, c) != CURLM_OK) finish(j, CURLE_FAILED_INIT);
}

/* Does what curl and the streams can do without waiting for a socket. */
static void settle(nt_net *net) {
  int active = 0, left = 0;
  /* Curl asks for another call right away when it has more to do. The limit only keeps a bug from holding up the page. */
  for (int i = 0; i < 1000; i++) {
    if (net->due == 0 || (net->due != NEVER && net->due <= now_ns())) {
      net->due = NEVER;
      curl.multi_socket_action(net->multi, CURL_SOCKET_TIMEOUT, 0, &active);
    }
    CURLMsg *m;
    while ((m = curl.multi_info_read(net->multi, &left)))
      if (m->msg == CURLMSG_DONE) {
        job *j = NULL;
        CURLcode code = m->data.result;
        curl.easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, &j);
        if (code == CURLE_OK && j->flags & NT_NET_STREAM) stream_opened(j);
        else finish(j, code);
      }
    if (net->due != 0) break;
  }
  if (net->streams)
    for (job *j = net->running, *next; j; j = next) {
      next = j->next;
      if (j->is_open && (j->readable || (j->writable && j->out.len))) stream_step(j);
    }
  /* An alarm that comes too early does no harm, so setting it back would only cost. */
  if (net->due < net->alarm) {
    int64_t wait = net->due - now_ns();
    nt_poll_timer(net->set, wait > 0 ? (uint64_t)wait : 1);
    net->alarm = net->due;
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
    job *stream = NULL;
    if (net->streams)
      for (job *j = net->running; j && !stream; j = j->next)
        if (j->is_open && j->socket == fd) stream = j;
    if (stream) {
      if (got[i].what & NT_POLL_WRITE) stream->writable = 1;
      /* Errors and hang-ups show in a read. */
      if (got[i].what & ~(unsigned)NT_POLL_WRITE) stream->readable = 1;
    } else if (!w->wants) set_watch(net, fd, w, 0); /* An idle connection that the server closed. Curl finds out when it wants to use it. */
    else {
      unsigned what = (unsigned)got[i].what;
      curl.multi_socket_action(net->multi, fd, (what & NT_POLL_READ ? CURL_CSELECT_IN : 0) | (what & NT_POLL_WRITE ? CURL_CSELECT_OUT : 0) | (what & NT_POLL_BROKEN ? CURL_CSELECT_ERR : 0), &active);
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
    int64_t until = now_ns() + nap;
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

static void load_curl(void) {
#ifdef __APPLE__
  void *lib = dlopen("/usr/lib/libcurl.4.dylib", RTLD_NOW | RTLD_LOCAL);
#else
  void *lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
#endif
  if (!lib) {
    curl_missing = "libcurl is not installed";
    return;
  }
#define NT_CURL_LOAD(type, name, args) \
  if (!(*(void **)&curl.name = dlsym(lib, "curl_" #name))) curl_missing = "libcurl is too old";
  NT_CURL_FUNCTIONS(NT_CURL_LOAD)
  if (!curl_missing && curl.global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) curl_missing = "libcurl does not start";
}

nt_net *nt_net_open(const uint8_t *ca_file, size_t ca_file_len) {
  nt_net *net = need(calloc(1, sizeof *net));
  if (ca_file_len) net->ca_file = text(ca_file, ca_file_len);
  net->set = nt_poll_open();
  net->due = net->alarm = NEVER;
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

/* The first request pays for libcurl and the thread, so a page from a file costs neither. */
static void start_thread(nt_net *net) {
  net->started = 1;
  net->multi = need(curl.multi_init());
  curl.multi_setopt(net->multi, CURLMOPT_SOCKETFUNCTION, on_socket);
  curl.multi_setopt(net->multi, CURLMOPT_SOCKETDATA, net);
  curl.multi_setopt(net->multi, CURLMOPT_TIMERFUNCTION, on_timer);
  curl.multi_setopt(net->multi, CURLMOPT_TIMERDATA, net);
  curl.multi_setopt(net->multi, CURLMOPT_MAX_HOST_CONNECTIONS, HOST_CONNECTIONS);
  curl.multi_setopt(net->multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, TOTAL_CONNECTIONS);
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
    curl.multi_cleanup(net->multi);
  }
  while (net->first) {
    event *next = net->first->next;
    event_free(net->first);
    net->first = next;
  }
  event_free(net->lent);
  pthread_cond_destroy(&net->end);
  pthread_mutex_destroy(&net->lock);
  if (net->set) nt_poll_close(net->set);
  free(net->watches);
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

/* Reads the pairs into curl's list. Returns 0 for a header that could smuggle in another one. */
static int read_headers(job *j, const uint8_t *at, size_t len) {
  const uint8_t *end = at + len;
  while (at < end) {
    const uint8_t *name = at, *name_end = memchr(at, 0, (size_t)(end - at));
    if (!name_end || !is_token(name, (size_t)(name_end - name))) return 0;
    const uint8_t *value = name_end + 1, *value_end = value < end ? memchr(value, 0, (size_t)(end - value)) : NULL;
    if (!value_end) return 0;
    for (const uint8_t *p = value; p < value_end; p++)
      if (*p == '\r' || *p == '\n') return 0;
    buffer line = {0};
    push(&line, name, (size_t)(name_end - name));
    /* curl's way to send a header without a value. */
    if (value == value_end) push(&line, ";", 2);
    else {
      push(&line, ": ", 2);
      push(&line, value, (size_t)(value_end - value) + 1);
    }
    j->headers = need(curl.slist_append(j->headers, (const char *)line.data));
    free(line.data);
    at = value_end + 1;
  }
  return 1;
}

void nt_net_start(nt_net *net, uint64_t key, const uint8_t *method, size_t method_len, const uint8_t *url, size_t url_len,
                  const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len, uint32_t flags) {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, load_curl);
  job *j = need(calloc(1, sizeof *j));
  const char *wrong = NULL, *name = "net::ERR_INVALID_ARGUMENT";
  j->net = net;
  j->key = key;
  j->flags = flags;
  j->method = text(method, method_len);
  j->url = text(url, url_len);
  j->body = (uint8_t *)text(body, body_len);
  j->body_len = body_len;
  if (curl_missing) {
    wrong = curl_missing;
    name = "net::ERR_FAILED";
  } else if (!net->set) {
    wrong = "too many open files";
    name = "net::ERR_INSUFFICIENT_RESOURCES";
  } else if (!is_token(method, method_len)) wrong = "bad method";
  else if (url_len && memchr(url, 0, url_len)) wrong = "bad URL";
  else if (!read_headers(j, headers, headers_len)) wrong = "bad header";
  pthread_mutex_lock(&net->lock);
  if (wrong) {
    emit_failure(net, key, name, wrong);
    job_free(j);
  } else {
    if (!net->started) start_thread(net);
    j->next = net->running;
    net->running = j;
    make_room(net);
    begin(net, j);
    settle(net);
  }
  tell(net);
  pthread_mutex_unlock(&net->lock);
}

void nt_net_send(nt_net *net, uint64_t key, const uint8_t *bytes, size_t len) {
  pthread_mutex_lock(&net->lock);
  for (job *j = net->running; j; j = j->next)
    if (j->key == key && j->flags & NT_NET_STREAM) {
      push(&j->out, bytes, len);
      if (j->is_open) stream_step(j);
      break;
    }
  tell(net);
  pthread_mutex_unlock(&net->lock);
}

/* Cancels every request whose key, without its lowest `shift` bits, is `key`. */
static void cancel(nt_net *net, uint64_t key, int shift) {
  int some = 0;
  pthread_mutex_lock(&net->lock);
  for (job *j = net->running, *next; j; j = next) {
    next = j->next;
    if (j->key >> shift != key) continue;
    drop(j);
    some = 1;
  }
  net->last = NULL;
  for (event **at = &net->first; *at;) {
    event *e = *at;
    if (e->key >> shift == key) {
      *at = e->next;
      net->queued -= e->body.len;
      event_free(e);
    } else {
      net->last = e;
      at = &e->next;
    }
  }
  if (some) {
    make_room(net);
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

/* Lets downloads go on that wait for room in the queue. */
static void resume(nt_net *net) {
  net->full = 0;
  for (job *j = net->running; j; j = j->next)
    if (j->paused) {
      j->paused = 0;
      curl.easy_pause(j->curl, CURLPAUSE_CONT);
    }
  settle(net);
}

int32_t nt_net_take(nt_net *net, uint32_t client, uint64_t wait_ns, nt_net_event *out) {
  event_free(net->lent);
  net->lent = NULL;
  pthread_mutex_lock(&net->lock);
  net->visits++;
  event **at = first_for(net, client);
  if (!at && net->started) {
    look(net);
    at = first_for(net, client);
  }
  if (!at && wait_ns && net->set) {
    if (wait_ns > 86400000000000u) wait_ns = 86400000000000u;
    int64_t end = now_ns() + (int64_t)wait_ns, left = (int64_t)wait_ns;
    while (!at && left > 0) {
      nt_poll_event got[AT_ONCE];
      pthread_mutex_unlock(&net->lock);
      int n = nt_poll_wait(net->set, left, got, AT_ONCE);
      pthread_mutex_lock(&net->lock);
      net->visits++;
      handle(net, got, n);
      at = first_for(net, client);
      left = end - now_ns();
    }
  }
  event *e = at ? *at : NULL;
  if (e) {
    *at = e->next;
    if (net->last == e) {
      net->last = NULL;
      for (event *k = net->first; k; k = k->next) net->last = k;
    }
    net->queued -= e->body.len;
    if (net->full && net->queued <= QUEUE_MAX / 2) resume(net);
  } else tell(net);
  pthread_mutex_unlock(&net->lock);
  if (!e) return 0;
  net->lent = e;
  *out = e->e;
  out->bytes = (nt_net_bytes){e->body.data, e->body.len};
  return 1;
}

void nt_net_copy(nt_net_bytes from, uint8_t *out, size_t cap) {
  size_t n = from.len < cap ? from.len : cap;
  if (n) memcpy(out, from.data, n);
}
