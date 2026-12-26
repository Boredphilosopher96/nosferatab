#define _GNU_SOURCE
#include "nt_curl.h"
#include "nt_net.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

/* Chunks of a body are joined up to this size, so that one event carries much data. */
#define JOIN_MAX (256u << 10)
/* Downloads pause while this much waits for the engine, and go on at half of it. */
#define QUEUE_MAX (8u << 20)
/* An event takes at least this much, so that many tiny chunks from two servers in turn count too. */
#define EVENT_COST 640u
/* What Chromium allows for HTTP/1.1. */
#define HOST_CONNECTIONS 6L
#define TOTAL_CONNECTIONS 256L
/* Chromium's limit for the headers of an answer. Ours counts its trailers and early hints too. */
#define HEAD_MAX (256u << 10)
/* What Chromium still reads of a body that nobody wants, so that the connection can be used again. */
#define DRAIN_MAX (16u << 10)
#define DRAIN_MS 5000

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
  size_t head_bytes, all_head_bytes;
  /* Once cancelled: how much came since, and until when more may come. */
  size_t drained;
  uint64_t drain_until;
  /* Of a stream: `more` waits under the lock, and `out` from `out_at` belongs to the network thread. */
  buffer more, out;
  size_t out_at;
  uint64_t sent;
  curl_socket_t socket;
  /* `readable`: a read may find something, because the last one did or poll says so. */
  int is_open, readable, writable;
  uint64_t key;
  uint32_t status, flags;
  int cancelled, held; /* under the lock */
  int answered, paused, goes_on;
  char detail[CURL_ERROR_SIZE];
} job;

struct nt_net {
  pthread_mutex_t lock;
  pthread_cond_t ready;
  pthread_t thread;
  /* Requests wait for one of a server's connections, and streams must not wait behind them. So streams
   * have a pool of their own, as in Chromium, made by the first of them. */
  CURLM *multi, *stream_multi;
  /* Under the lock. */
  job *incoming, *running;
  event *first, *last;
  size_t queued;
  /* A pipe that holds a byte while events wait. Made when somebody asks for it. */
  int wake[2], has_wake;
  int started, closing, full;
  int released; /* a held job may go on */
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

static size_t cost(const event *e) { return e->body.len + EVENT_COST; }

static void event_free(event *e) {
  if (!e) return;
  free(e->body.data);
  free(e);
}

/* With the lock held. */
static void set_wake(nt_net *net, int on) {
  char byte = 0;
  if (!net->has_wake) return;
  while ((on ? write(net->wake[1], &byte, 1) : read(net->wake[0], &byte, 1)) < 0 && errno == EINTR) {}
}

/* With the lock held. Takes the buffer. */
static event *emit(nt_net *net, uint64_t key, uint32_t kind, buffer body) {
  event *e = need(calloc(1, sizeof *e));
  e->e.kind = kind;
  e->key = key;
  e->e.id = (uint32_t)key;
  e->body = body;
  net->queued += cost(e);
  if (net->last) net->last->next = e;
  else {
    net->first = e;
    set_wake(net, 1);
  }
  net->last = e;
  pthread_cond_broadcast(&net->ready);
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
  free(j->more.data);
  free(j->out.data);
  free(j);
}

static uint64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* The bodies of redirects and preflights are short, as a rule. */
static int may_drain(const job *j) {
  return j->answered && !j->paused && !(j->flags & NT_NET_STREAM) && ((j->status >= 300 && j->status < 400) || !strcmp(j->method, "OPTIONS"));
}

/* Whether a cancelled job stays until its body ends. */
static int drains(job *j) {
  if (!may_drain(j)) return 0;
  uint64_t now = now_ms();
  if (!j->drain_until) j->drain_until = now + DRAIN_MS;
  return now < j->drain_until;
}

/* ---- Callbacks of curl, on the network thread. */

static size_t on_body(char *data, size_t size, size_t n, void *user) {
  job *j = user;
  nt_net *net = j->net;
  size_t len = size * n;
  pthread_mutex_lock(&net->lock);
  if (j->cancelled) {
    pthread_mutex_unlock(&net->lock);
    j->drained += len;
    return may_drain(j) && j->drained <= DRAIN_MAX ? len : CURL_WRITEFUNC_ERROR;
  }
  if (net->queued >= QUEUE_MAX || j->held) {
    /* A held one must not keep the others waiting. */
    if (!j->held) net->full = 1;
    j->paused = 1;
    pthread_mutex_unlock(&net->lock);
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
  pthread_mutex_unlock(&net->lock);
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
  j->all_head_bytes += whole;
  if (j->all_head_bytes > HEAD_MAX) return 0;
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
  pthread_mutex_lock(&j->net->lock);
  if (!j->cancelled) {
    event *e = emit(j->net, j->key, NT_NET_RESPONSE, all);
    memcpy(e->e.timing, t, sizeof t);
    e->e.received = j->head_bytes;
    e->e.status = j->status;
    e->e.http = version == CURL_HTTP_VERSION_2_0 ? 20 : version == CURL_HTTP_VERSION_1_0 ? 10 : 11;
  } else free(all.data);
  pthread_mutex_unlock(&j->net->lock);
  return whole;
}

/* ---- The end of a request. */

/* The names that Chromium reports, which tests and agents know. */
static const char *failure_name(job *j, CURLcode code) {
  long os = 0;
  if (j->all_head_bytes > HEAD_MAX) return "net::ERR_RESPONSE_HEADERS_TOO_BIG";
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

static CURLM *multi_of(job *j) { return j->flags & NT_NET_STREAM ? j->net->stream_multi : j->net->multi; }

static void finish(job *j, CURLcode code) {
  nt_net *net = j->net;
  double t[6];
  read_timing(j, t);
  t[5] = phase(j->curl, CURLINFO_TOTAL_TIME_T);
  curl_off_t received = 0;
  curl.easy_getinfo(j->curl, CURLINFO_SIZE_DOWNLOAD_T, &received);
  pthread_mutex_lock(&net->lock);
  if (!j->cancelled) {
    if (code == CURLE_OK && (j->answered || j->is_open)) {
      event *e = emit(net, j->key, NT_NET_FINISHED, (buffer){0});
      memcpy(e->e.timing, t, sizeof t);
      e->e.received = (uint64_t)received;
    }
    else if (code == CURLE_OK) emit_failure(net, j->key, "net::ERR_EMPTY_RESPONSE", "");
    else emit_failure(net, j->key, failure_name(j, code), j->detail[0] ? j->detail : curl.easy_strerror(code));
  }
  for (job **at = &net->running; *at; at = &(*at)->next)
    if (*at == j) {
      *at = j->next;
      break;
    }
  pthread_mutex_unlock(&net->lock);
  curl.multi_remove_handle(multi_of(j), j->curl);
  job_free(j);
}

/* ---- Streams, on the network thread. */

/* Writes what waits and reads what is there. Returns 0 when the stream has ended, and frees it. */
static int stream_step(job *j) {
  nt_net *net = j->net;
  static _Thread_local uint8_t chunk[64 << 10];
  CURLcode code = CURLE_OK;
  pthread_mutex_lock(&net->lock);
  if (j->more.len) {
    push(&j->out, j->more.data, j->more.len);
    j->more.len = 0;
  }
  pthread_mutex_unlock(&net->lock);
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
    pthread_mutex_lock(&net->lock);
    if (!j->cancelled) emit(net, j->key, NT_NET_SENT, (buffer){0})->e.received = j->sent;
    pthread_mutex_unlock(&net->lock);
  }
  /* What the server said before it hung up still counts, so a failed write doesn't end it here. */
  while (j->readable) {
    pthread_mutex_lock(&net->lock);
    int full = net->queued >= QUEUE_MAX || j->cancelled;
    if (full) net->full = 1;
    pthread_mutex_unlock(&net->lock);
    if (full) return 1;
    size_t n = 0;
    code = curl.easy_recv(j->curl, chunk, sizeof chunk, &n);
    if (code == CURLE_AGAIN) {
      j->readable = 0;
      break;
    }
    if (code != CURLE_OK || n == 0) {
      /* This one means that curl has noticed the end and closed the connection already. */
      finish(j, code == CURLE_UNSUPPORTED_PROTOCOL ? CURLE_RECV_ERROR : code);
      return 0;
    }
    on_body((char *)chunk, 1, n, j);
  }
  return 1;
}

static void stream_opened(job *j) {
  j->is_open = j->readable = j->writable = 1;
  j->socket = -1;
  curl.easy_getinfo(j->curl, CURLINFO_ACTIVESOCKET, &j->socket);
  /* The upgrade request, before anything that was sent meanwhile. */
  push(&j->out, j->body, j->body_len);
}

/* ---- The network thread. */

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
  /* One HTTP/2 connection carries all requests to a server, so wait to see whether it does. Without TLS it
   * never is HTTP/2, and curl would wait until the first answer comes, however slow that is. */
  SET(CURLOPT_PIPEWAIT, strncasecmp(j->url, "https:", 6) ? 0L : 1L);
  SET(CURLOPT_ACCEPT_ENCODING, "");
  SET(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
  SET(CURLOPT_CONNECTTIMEOUT, 60L);
  SET(CURLOPT_WRITEFUNCTION, on_body);
  SET(CURLOPT_WRITEDATA, j);
  SET(CURLOPT_HEADERFUNCTION, on_header);
  SET(CURLOPT_HEADERDATA, j);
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
    if (!net->stream_multi) {
      net->stream_multi = need(curl.multi_init());
      curl.multi_setopt(net->stream_multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, TOTAL_CONNECTIONS);
    }
  }
#undef SET
  if (!ok || curl.multi_add_handle(multi_of(j), c) != CURLM_OK) finish(j, CURLE_FAILED_INIT);
}

/* Moves the transfers of one pool on, and answers how many are under way. */
static int perform(CURLM *multi) {
  int active = 0, left = 0;
  curl.multi_perform(multi, &active);
  CURLMsg *m;
  while ((m = curl.multi_info_read(multi, &left)))
    if (m->msg == CURLMSG_DONE) {
      job *j = NULL;
      CURLcode code = m->data.result;
      curl.easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, &j);
      if (code == CURLE_OK && j->flags & NT_NET_STREAM) stream_opened(j);
      else finish(j, code);
    }
  return active;
}

/* Adds the sockets of the streams that are on their way to `to`, which has room for FD_SETSIZE, and
 * shortens the wait to curl's own timers for them. */
static unsigned watch_new_streams(nt_net *net, struct curl_waitfd *to, int *wait) {
  fd_set in, out, odd;
  FD_ZERO(&in);
  FD_ZERO(&out);
  FD_ZERO(&odd);
  int last = -1;
  long timer = -1;
  curl.multi_fdset(net->stream_multi, &in, &out, &odd, &last);
  curl.multi_timeout(net->stream_multi, &timer);
  /* Curl has no socket to show while it looks up a name, or when the number is too large for a set. */
  if (last < 0 && (timer < 0 || timer > 50)) timer = 50;
  if (timer >= 0 && timer < *wait) *wait = (int)timer;
  unsigned n = 0;
  for (int fd = 0; fd <= last && fd < FD_SETSIZE; fd++) {
    short events = (short)((FD_ISSET(fd, &in) ? CURL_WAIT_POLLIN : 0) | (FD_ISSET(fd, &out) ? CURL_WAIT_POLLOUT : 0));
    if (events) to[n++] = (struct curl_waitfd){.fd = fd, .events = events};
  }
  return n;
}

static void *run(void *user) {
  nt_net *net = user;
  struct curl_waitfd *polled = NULL;
#ifdef __APPLE__
  pthread_setname_np("nt network");
#else
  pthread_setname_np(pthread_self(), "nt network");
#endif
  for (;;) {
    pthread_mutex_lock(&net->lock);
    int closing = net->closing;
    int resume = net->full && net->queued <= QUEUE_MAX / 2;
    if (resume) net->full = 0;
    resume |= net->released;
    net->released = 0;
    job **end = &net->incoming;
    while (*end) end = &(*end)->next;
    *end = net->running;
    net->running = net->incoming;
    net->incoming = NULL;
    /* Only this thread changes the list, so walking it needs no lock, but `cancelled` does. */
    job *gone = NULL;
    for (job **at = &net->running; *at;) {
      job *j = *at;
      if ((j->cancelled && !drains(j)) || closing) {
        *at = j->next;
        j->next = gone;
        gone = j;
      } else {
        j->goes_on = resume && j->paused && !j->held;
        at = &j->next;
      }
    }
    pthread_mutex_unlock(&net->lock);
    while (gone) {
      job *next = gone->next;
      if (gone->curl) curl.multi_remove_handle(multi_of(gone), gone->curl);
      job_free(gone);
      gone = next;
    }
    if (closing) {
      free(polled);
      return NULL;
    }
    /* The list is newest first, and the oldest should get the first connection. */
    for (;;) {
      job *oldest = NULL;
      for (job *j = net->running; j && !j->curl; j = j->next) oldest = j;
      if (!oldest) break;
      begin(net, oldest);
    }
    if (resume)
      for (job *j = net->running; j; j = j->next)
        if (j->goes_on) {
          j->paused = 0;
          curl.easy_pause(j->curl, CURLPAUSE_CONT);
        }
    int active = perform(net->multi);
    if (net->stream_multi) perform(net->stream_multi);
    for (job *j = net->running, *next; j; j = next) {
      next = j->next;
      if (j->is_open) stream_step(j);
    }
    unsigned streams = 0, opening = 0;
    for (job *j = net->running; j; j = j->next)
      if (j->flags & NT_NET_STREAM) *(j->is_open ? &streams : &opening) += 1;
    int wait = active ? 1000 : 60000;
    if (streams || opening) polled = need(realloc(polled, (streams + (opening ? FD_SETSIZE : 0)) * sizeof *polled));
    streams = 0;
    for (job *j = net->running; j; j = j->next)
      if (j->is_open) {
        int writes = j->out_at < j->out.len;
        /* A stream that is still readable waits for room in the queue, not for its socket. */
        polled[streams++] = (struct curl_waitfd){.fd = j->socket, .events = (short)((j->readable ? 0 : CURL_WAIT_POLLIN) | (writes ? CURL_WAIT_POLLOUT : 0))};
      }
    if (opening) opening = watch_new_streams(net, polled + streams, &wait);
    curl.multi_poll(net->multi, polled, streams + opening, wait, NULL);
    streams = 0;
    for (job *j = net->running; j; j = j->next)
      if (j->is_open) {
        short got = polled[streams++].revents;
        if (got & CURL_WAIT_POLLOUT) j->writable = 1;
        /* Errors and hang-ups show in a read. */
        if (got & ~CURL_WAIT_POLLOUT) j->readable = 1;
      }
  }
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
  pthread_mutex_init(&net->lock, NULL);
#ifdef __APPLE__
  pthread_cond_init(&net->ready, NULL);
#else
  pthread_condattr_t a;
  pthread_condattr_init(&a);
  pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
  pthread_cond_init(&net->ready, &a);
  pthread_condattr_destroy(&a);
#endif
  return net;
}

/* The first request pays for libcurl and the thread, so a page from a file costs neither. */
static void start_thread(nt_net *net) {
  net->started = 1;
  net->multi = need(curl.multi_init());
  curl.multi_setopt(net->multi, CURLMOPT_MAX_HOST_CONNECTIONS, HOST_CONNECTIONS);
  curl.multi_setopt(net->multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, TOTAL_CONNECTIONS);
  if (pthread_create(&net->thread, NULL, run, net)) FAIL_OUT_OF_MEMORY();
}

void nt_net_close(nt_net *net) {
  pthread_mutex_lock(&net->lock);
  net->closing = 1;
  int started = net->started;
  pthread_mutex_unlock(&net->lock);
  if (started) {
    curl.multi_wakeup(net->multi);
    pthread_join(net->thread, NULL);
    curl.multi_cleanup(net->multi);
    if (net->stream_multi) curl.multi_cleanup(net->stream_multi);
  }
  while (net->first) {
    event *next = net->first->next;
    event_free(net->first);
    net->first = next;
  }
  event_free(net->lent);
  pthread_cond_destroy(&net->ready);
  pthread_mutex_destroy(&net->lock);
  if (net->has_wake) {
    close(net->wake[0]);
    close(net->wake[1]);
  }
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
  const uint8_t *end = len ? at + len : at;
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
  } else if (!is_token(method, method_len)) wrong = "bad method";
  else if (url_len && memchr(url, 0, url_len)) wrong = "bad URL";
  else if (!read_headers(j, headers, headers_len)) wrong = "bad header";
  pthread_mutex_lock(&net->lock);
  if (wrong) {
    emit_failure(net, key, name, wrong);
    pthread_mutex_unlock(&net->lock);
    job_free(j);
    return;
  }
  j->next = net->incoming;
  net->incoming = j;
  if (!net->started) start_thread(net);
  pthread_mutex_unlock(&net->lock);
  curl.multi_wakeup(net->multi);
}

void nt_net_send(nt_net *net, uint64_t key, const uint8_t *bytes, size_t len) {
  int found = 0;
  pthread_mutex_lock(&net->lock);
  job *lists[] = {net->incoming, net->running};
  for (int i = 0; i < 2 && !found; i++)
    for (job *j = lists[i]; j && !found; j = j->next)
      if (j->key == key && !j->cancelled && j->flags & NT_NET_STREAM) {
        push(&j->more, bytes, len);
        found = 1;
      }
  pthread_mutex_unlock(&net->lock);
  if (found) curl.multi_wakeup(net->multi);
}

/* Cancels every request whose key, without its lowest `shift` bits, is `key`. */
static void cancel(nt_net *net, uint64_t key, int shift) {
  pthread_mutex_lock(&net->lock);
  for (job *j = net->incoming; j; j = j->next)
    if (j->key >> shift == key) j->cancelled = 1;
  for (job *j = net->running; j; j = j->next)
    if (j->key >> shift == key) j->cancelled = 1;
  int waiting = net->first != NULL;
  net->last = NULL;
  for (event **at = &net->first; *at;) {
    event *e = *at;
    if (e->key >> shift == key) {
      *at = e->next;
      net->queued -= cost(e);
      event_free(e);
    } else {
      net->last = e;
      at = &e->next;
    }
  }
  if (waiting && !net->first) set_wake(net, 0);
  int started = net->started;
  pthread_mutex_unlock(&net->lock);
  if (started) curl.multi_wakeup(net->multi);
}

void nt_net_cancel(nt_net *net, uint64_t key) { cancel(net, key, 0); }
void nt_net_hold(nt_net *net, uint64_t key, uint32_t on) {
  pthread_mutex_lock(&net->lock);
  job *lists[] = {net->incoming, net->running};
  for (int i = 0; i < 2; i++)
    for (job *j = lists[i]; j; j = j->next)
      if (j->key == key) j->held = on != 0;
  if (!on) net->released = 1;
  int started = net->started;
  pthread_mutex_unlock(&net->lock);
  if (started && !on) curl.multi_wakeup(net->multi);
}
void nt_net_leave(nt_net *net, uint32_t client) { cancel(net, client, 32); }

int32_t nt_net_wake_fd(nt_net *net) {
  pthread_mutex_lock(&net->lock);
  if (!net->has_wake && !pipe(net->wake)) {
    for (int i = 0; i < 2; i++) fcntl(net->wake[i], F_SETFD, FD_CLOEXEC);
    net->has_wake = 1;
    if (net->first) set_wake(net, 1);
  }
  int fd = net->has_wake ? net->wake[0] : -1;
  pthread_mutex_unlock(&net->lock);
  return fd;
}

/* Where the first event for the client hangs, or NULL. */
static event **first_for(nt_net *net, uint32_t client) {
  for (event **at = &net->first; *at; at = &(*at)->next)
    if ((*at)->key >> 32 == client) return at;
  return NULL;
}

int32_t nt_net_take(nt_net *net, uint32_t client, uint64_t wait_ns, nt_net_event *out) {
  event_free(net->lent);
  net->lent = NULL;
  pthread_mutex_lock(&net->lock);
  event **at = first_for(net, client);
  if (!at && wait_ns) {
    struct timespec now, until;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (wait_ns > 86400000000000u) wait_ns = 86400000000000u;
    uint64_t end = (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec + wait_ns;
    while (!(at = first_for(net, client))) {
#ifdef __APPLE__
      clock_gettime(CLOCK_MONOTONIC, &now);
      uint64_t time = (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
      if (time >= end) break;
      until = (struct timespec){(time_t)((end - time) / 1000000000u), (long)((end - time) % 1000000000u)};
      pthread_cond_timedwait_relative_np(&net->ready, &net->lock, &until);
#else
      until = (struct timespec){(time_t)(end / 1000000000u), (long)(end % 1000000000u)};
      if (pthread_cond_timedwait(&net->ready, &net->lock, &until) == ETIMEDOUT) break;
#endif
    }
  }
  event *e = at ? *at : NULL;
  int resume = 0;
  if (e) {
    *at = e->next;
    if (net->last == e) {
      net->last = NULL;
      for (event *k = net->first; k; k = k->next) net->last = k;
    }
    if (!net->first) set_wake(net, 0);
    net->queued -= cost(e);
    resume = net->full && net->queued <= QUEUE_MAX / 2;
  }
  pthread_mutex_unlock(&net->lock);
  if (resume) curl.multi_wakeup(net->multi);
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
