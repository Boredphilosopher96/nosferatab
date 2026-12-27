/* HTTP/1.1 without TLS to servers on this machine, which is what tests mostly load.
 *
 * libcurl takes about 150,000 instructions for one such request and asks the system several times whether
 * a socket has something. This takes a tenth of that. Whatever is out of the ordinary goes to libcurl:
 * see nt_http_takes. What the page gets is the same either way. */
#define _GNU_SOURCE
#include "nt_net_internal.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define CONNECT_NS 60000000000
/* Connections without a request that stay open, for all servers together. */
#define IDLE_MAX 32
#define HOST_MAX 80

enum state { HEAD, LENGTH, UNTIL_CLOSE, CHUNK_SIZE, CHUNK, CHUNK_END, TRAILER };
enum coding { PLAIN, GZIP, DEFLATE, UNKNOWN };

/* Zlib's stream, written out so that building needs no headers. The layout is its stable ABI. */
typedef struct {
  const uint8_t *next_in;
  unsigned avail_in;
  unsigned long total_in;
  uint8_t *next_out;
  unsigned avail_out;
  unsigned long total_out;
  const char *msg;
  void *state;
  void *(*alloc)(void *, unsigned, unsigned);
  void (*free)(void *, void *);
  void *opaque;
  int data_type;
  unsigned long adler, reserved;
} z_stream;

struct nt_http {
  nt_conn *conn; /* NULL while the request waits for one. */
  /* Host and port, as in the header. The path begins behind them in the URL. */
  char origin[HOST_MAX];
  size_t path;
  int port;
  struct sockaddr_in6 v6;
  struct sockaddr_in v4;
  int has_v6, has_v4;
  /* Of the answer. */
  enum state state;
  enum coding coding;
  int version, is_close, is_chunked, has_length;
  uint64_t left, received;
  buffer line; /* The start of a line whose end hasn't come. */
  size_t head_len;
  z_stream z;
  int is_inflating, is_over;
  int retried;
  int64_t connect_at, connected_at, sent_at, first_at;
};

struct nt_conn {
  nt_conn *next;
  nt_net *net;
  job *job; /* NULL while it is idle. */
  char origin[HOST_MAX];
  int fd, is_v6, is_open, has_served;
  int64_t give_up_at;
  buffer out;
  size_t out_at;
};

static struct {
  int (*init)(z_stream *, int bits, const char *version, int size);
  int (*run)(z_stream *, int flush);
  int (*end)(z_stream *);
} zlib;

static void load_zlib(void) {
#ifdef __APPLE__
  void *lib = dlopen("/usr/lib/libz.1.dylib", RTLD_NOW | RTLD_LOCAL);
#else
  void *lib = dlopen("libz.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
  if (!lib) return;
  *(void **)&zlib.run = dlsym(lib, "inflate");
  *(void **)&zlib.end = dlsym(lib, "inflateEnd");
  *(void **)&zlib.init = dlsym(lib, "inflateInit2_");
}

/* ---- Which requests. */

static int is_curls(const char *name) {
  /* Headers that change how a request is sent or how the answer is read. */
  static const char *const all[] = {"Host", "Accept-Encoding", "Connection", "Content-Length", "Expect", "TE", "Trailer", "Transfer-Encoding", "Upgrade"};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++)
    if (!strcasecmp(name, all[i])) return 1;
  return 0;
}

int nt_http_takes(job *j) {
  if (*j->proxy || j->flags & NT_NET_STREAM || !strcmp(j->method, "CONNECT") || strncmp(j->url, "http://", 7)) return 0;
  const char *at = j->url + 7;
  size_t len = strcspn(at, "/?#");
  if (!len || len >= HOST_MAX) return 0;
  /* curl would tidy this up first. */
  for (const char *p = at; *p; p++)
    if (*p <= ' ' || *p >= 127 || *p == '\\' || *p == '#' || (*p == '/' && p[1] == '.')) return 0;
  char host[HOST_MAX];
  memcpy(host, at, len);
  host[len] = 0;
  char *colon = strrchr(host, ':'), *bracket = strchr(host, ']');
  int port = 80;
  if (colon && colon > bracket) {
    char *end;
    if (colon[1] < '0' || colon[1] > '9') return 0;
    long n = strtol(colon + 1, &end, 10);
    if (*end || n < 1 || n > 65535) return 0;
    port = (int)n;
    *colon = 0;
  }
  nt_http *h = nt_need(calloc(1, sizeof *h));
  h->v4.sin_family = AF_INET;
  h->v6.sin6_family = AF_INET6;
  h->v4.sin_port = h->v6.sin6_port = htons((uint16_t)port);
  size_t n = strlen(host);
  if (!strcasecmp(host, "localhost") || (n > 10 && !strcasecmp(host + n - 10, ".localhost"))) {
    h->has_v4 = h->has_v6 = 1;
    h->v4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    h->v6.sin6_addr = in6addr_loopback;
  } else if (!strcmp(host, "[::1]")) {
    h->has_v6 = 1;
    h->v6.sin6_addr = in6addr_loopback;
  } else if (!strncmp(host, "127.", 4) && inet_pton(AF_INET, host, &h->v4.sin_addr) == 1) h->has_v4 = 1;
  int own = h->has_v4 || h->has_v6;
  for (const char *p = (const char *)j->headers.data, *end = p + j->headers.len; own && p < end; p += strlen(p) + 1) {
    own = !is_curls(p);
    p += strlen(p) + 1;
  }
  if (!own) {
    free(h);
    return 0;
  }
  memcpy(h->origin, at, len);
  h->path = 7 + len;
  h->port = port;
  h->connect_at = h->connected_at = h->sent_at = h->first_at = -1;
  j->http = h;
  return 1;
}

void nt_http_free(nt_http *h) {
  if (!h) return;
  if (h->is_inflating) zlib.end(&h->z);
  free(h->line.data);
  free(h);
}

/* ---- Connections. */

static void close_conn(nt_conn *c) {
  nt_net *net = c->net;
  for (nt_conn **at = &net->conns; *at; at = &(*at)->next)
    if (*at == c) {
      *at = c->next;
      break;
    }
  /* The system forgets a closed descriptor by itself. */
  *nt_watch_of(net, c->fd) = (watch){0};
  close(c->fd);
  if (c->job) c->job->http->conn = NULL;
  free(c->out.data);
  free(c);
  net->has_room = 1;
}

static void trim_idle(nt_net *net) {
  int idle = 0;
  for (nt_conn *c = net->conns, *next; c; c = next) {
    next = c->next;
    if (!c->job && ++idle > IDLE_MAX) close_conn(c);
  }
}

static void ask_to_write(nt_conn *c) {
  nt_want(c->net, c->fd, c->out_at < c->out.len ? (c->is_open ? NT_POLL_READ | NT_POLL_WRITE : NT_POLL_WRITE) : NT_POLL_READ);
}

static void connect_next(job *j, int skip_v6);

/* The first server at this name refused, or there is none. */
static void not_connected(nt_conn *c, int error) {
  job *j = c->job;
  char detail[160];
  snprintf(detail, sizeof detail, "Failed to connect to %s: %s", j->http->origin, strerror(error));
  int was_v6 = c->is_v6;
  close_conn(c);
  if (was_v6 && j->http->has_v4) connect_next(j, 1);
  else nt_fail(j, error == ETIMEDOUT ? "net::ERR_CONNECTION_TIMED_OUT" : error == ECONNREFUSED ? "net::ERR_CONNECTION_REFUSED" : "net::ERR_CONNECTION_FAILED", detail);
}

/* Sends what the socket takes. */
static void flush(nt_conn *c) {
  job *j = c->job;
#ifdef MSG_NOSIGNAL
  const int quiet = MSG_NOSIGNAL;
#else
  const int quiet = 0;
#endif
  while (c->out_at < c->out.len) {
    ssize_t n = send(c->fd, c->out.data + c->out_at, c->out.len - c->out_at, quiet);
    if (n >= 0) {
      if (!c->is_open) {
        c->is_open = 1;
        j->http->connected_at = nt_now();
      }
      if (j->http->sent_at < 0) j->http->sent_at = nt_now();
      c->out_at += (size_t)n;
      continue;
    }
    if (errno == EINTR) continue;
    /* Some systems say the last one while a connection is being made. */
    if (errno == EAGAIN || errno == EWOULDBLOCK || (errno == ENOTCONN && !c->is_open)) break;
    if (!c->is_open) {
      int error = errno;
      if (error == EPIPE) error = ECONNREFUSED; /* Another word for it. */
      not_connected(c, error);
      return;
    }
    /* The server may have said something before it hung up. */
    c->out_at = c->out.len;
    j->http->is_close = 1;
  }
  ask_to_write(c);
}

static void write_request(nt_conn *c, job *j) {
  nt_http *h = j->http;
  buffer *b = &c->out;
  const char *path = j->url + h->path;
  b->len = c->out_at = 0;
  nt_push(b, j->method, strlen(j->method));
  nt_push(b, *path == '/' ? " " : " /", *path == '/' ? 1 : 2);
  nt_push(b, path, strlen(path));
  static const char version[] = " HTTP/1.1\r\nHost: ", coding[] = "\r\nConnection: keep-alive\r\nAccept-Encoding: gzip, deflate\r\n";
  nt_push(b, version, sizeof version - 1);
  nt_push(b, h->origin, strlen(h->origin));
  nt_push(b, coding, sizeof coding - 1);
  for (const char *p = (const char *)j->headers.data, *end = p + j->headers.len; p < end;) {
    size_t n = strlen(p);
    nt_push(b, p, n);
    p += n + 1;
    n = strlen(p);
    nt_push(b, ": ", n ? 2 : 1);
    nt_push(b, p, n);
    nt_push(b, "\r\n", 2);
    p += n + 1;
  }
  if (j->body_len || !strcmp(j->method, "POST") || !strcmp(j->method, "PUT") || !strcmp(j->method, "PATCH")) {
    char size[48];
    int n = snprintf(size, sizeof size, "Content-Length: %zu\r\n", j->body_len);
    nt_push(b, size, (size_t)n);
  }
  nt_push(b, "\r\n", 2);
  if (strcmp(j->method, "HEAD")) nt_push(b, j->body, j->body_len);
}

static void give(nt_conn *c, job *j) {
  c->job = j;
  j->http->conn = c;
  write_request(c, j);
  flush(c);
}

static void connect_next(job *j, int skip_v6) {
  nt_net *net = j->net;
  nt_http *h = j->http;
  if (h->connect_at < 0) h->connect_at = nt_now();
  for (int v6 = h->has_v6 && !skip_v6; v6 >= 0; v6--) {
    if (!v6 && !h->has_v4) break;
    int fd = socket(v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0), one = 1;
    if (fd < 0) {
      if (errno == EMFILE || errno == ENFILE) {
        nt_fail(j, "net::ERR_INSUFFICIENT_RESOURCES", "too many open files");
        return;
      }
      continue; /* A system without this kind of address. */
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    nt_conn *c = nt_need(calloc(1, sizeof *c));
    c->net = net;
    c->fd = fd;
    c->is_v6 = v6;
    c->job = j;
    h->conn = c;
    memcpy(c->origin, h->origin, sizeof c->origin);
    c->next = net->conns;
    net->conns = c;
    *nt_watch_of(net, fd) = (watch){.is_ours = 1, .conn = c};
    int failed = v6 ? connect(fd, (struct sockaddr *)&h->v6, sizeof h->v6) : connect(fd, (struct sockaddr *)&h->v4, sizeof h->v4);
    if (failed && errno != EINPROGRESS && errno != EINTR) {
      not_connected(c, errno);
      return;
    }
    c->give_up_at = nt_now() + CONNECT_NS;
    if (c->give_up_at < net->patience) net->patience = c->give_up_at;
    /* On the same machine the connection is usually there by now. */
    give(c, j);
    return;
  }
  nt_fail(j, "net::ERR_ADDRESS_UNREACHABLE", "");
}

void nt_http_settle(nt_net *net) {
  while (net->has_room) {
    net->has_room = 0;
    /* The oldest request goes first, and they are at the end. */
    job *next = NULL;
    nt_conn *with = NULL;
    for (job *j = net->running; j; j = j->next) {
      if (!j->http || j->http->conn) continue;
      int used = 0;
      nt_conn *idle = NULL;
      for (nt_conn *c = net->conns; c; c = c->next)
        if (!strcmp(c->origin, j->http->origin)) {
          used++;
          if (!c->job) idle = c;
        }
      if (!idle && used >= HOST_CONNECTIONS) continue;
      next = j;
      with = idle;
    }
    if (!next) break;
    net->has_room = 1; /* Perhaps for another one. */
    if (with) give(with, next);
    else connect_next(next, 0);
  }
  if (net->patience == NEVER) return;
  int64_t now = nt_now();
  if (now < net->patience) return;
  net->patience = NEVER;
  for (nt_conn *c = net->conns, *next; c; c = next) {
    next = c->next;
    if (c->is_open) continue;
    if (c->give_up_at > now) {
      if (c->give_up_at < net->patience) net->patience = c->give_up_at;
      continue;
    }
    not_connected(c, ETIMEDOUT);
    /* That can have closed others or opened new ones. */
    next = net->conns;
  }
}

void nt_http_drop(job *j) {
  if (j->http->conn) close_conn(j->http->conn);
}

void nt_http_close(nt_net *net) {
  while (net->conns) close_conn(net->conns);
}

/* ---- Answers. */

static void fail(nt_conn *c, const char *name, const char *detail) {
  nt_fail(c->job, name, detail); /* This closes the connection, too. */
}

/* The answer is complete. `is_clean`: nothing came after it. */
static void complete(nt_conn *c, int is_clean) {
  job *j = c->job;
  nt_http *h = j->http;
  int keep = is_clean && !h->is_close && c->out_at == c->out.len;
  uint64_t received = h->received;
  if (keep) {
    c->job = NULL;
    c->has_served = 1;
    h->conn = NULL;
    /* A large upload shouldn't stay. */
    if (c->out.cap > SCRATCH) {
      free(c->out.data);
      c->out = (buffer){0};
      c->out_at = 0;
    }
    c->net->has_room = 1;
    trim_idle(c->net);
  }
  nt_done(j, received);
}

/* Before anything of an answer came, a connection that has served before may just have been too old. */
static void hung_up(nt_conn *c, int error) {
  job *j = c->job;
  nt_http *h = j->http;
  if (h->state == HEAD && !h->head_len && !h->line.len && !j->status) {
    if (c->has_served && !h->retried) {
      h->retried = 1;
      h->is_close = 0;
      h->sent_at = -1;
      close_conn(c);
      connect_next(j, 0);
      return;
    }
    if (error) fail(c, "net::ERR_CONNECTION_RESET", strerror(error));
    else fail(c, "net::ERR_EMPTY_RESPONSE", "the server hung up without an answer");
  } else if (error) fail(c, "net::ERR_CONNECTION_RESET", strerror(error));
  else if (h->state == HEAD) fail(c, "net::ERR_EMPTY_RESPONSE", "the server hung up in the middle of the headers");
  else if (h->state == UNTIL_CLOSE) complete(c, 0);
  else if (h->state == LENGTH) fail(c, "net::ERR_CONTENT_LENGTH_MISMATCH", "the server hung up before the end");
  else fail(c, "net::ERR_INCOMPLETE_CHUNKED_ENCODING", "the server hung up before the end");
}

static int inflate_body(job *j, const uint8_t *data, size_t len) {
  nt_http *h = j->http;
  uint8_t out[16 << 10];
  if (!len || h->is_over) return 1;
  if (!h->is_inflating) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, load_zlib);
    /* Some servers send deflate without the header that it should have. */
    int has_header = (data[0] & 15) == 8 && (len < 2 || (data[0] << 8 | data[1]) % 31 == 0);
    if (!zlib.init || zlib.init(&h->z, h->coding == GZIP ? 31 : has_header ? 15 : -15, "1", (int)sizeof h->z)) return 0;
    h->is_inflating = 1;
  }
  h->z.next_in = data;
  h->z.avail_in = (unsigned)len;
  do {
    h->z.next_out = out;
    h->z.avail_out = sizeof out;
    int r = zlib.run(&h->z, 0);
    if (h->z.avail_out < sizeof out) nt_deliver(j, out, sizeof out - h->z.avail_out, UINT64_MAX);
    if (r == 1) { /* The end. What follows doesn't count. */
      h->is_over = 1;
      return 1;
    }
    if (r == -5) return 1; /* It needs more. */
    if (r) return 0;
  } while (h->z.avail_in || !h->z.avail_out);
  return 1;
}

/* Returns 0 when the request has failed. */
static int body(nt_conn *c, const uint8_t *data, size_t len) {
  nt_http *h = c->job->http;
  h->received += len;
  if (!len) return 1;
  if (h->coding == PLAIN) nt_deliver(c->job, data, len, h->state == LENGTH ? h->left - len : UINT64_MAX);
  else if (!inflate_body(c->job, data, len)) {
    fail(c, "net::ERR_CONTENT_DECODING_FAILED", "");
    return 0;
  }
  if (c->job->drained > DRAIN_MAX) {
    fail(c, "", "");
    return 0;
  }
  return 1;
}

static int has_word(const char *s, const char *end, const char *word) {
  size_t n = strlen(word);
  while (s < end) {
    while (s < end && (*s == ' ' || *s == '\t' || *s == ',')) s++;
    const char *stop = s;
    while (stop < end && *stop != ',') stop++;
    const char *last = stop;
    while (last > s && (last[-1] == ' ' || last[-1] == '\t')) last--;
    if ((size_t)(last - s) == n && !strncasecmp(s, word, n)) return 1;
    s = stop;
  }
  return 0;
}

/* Notes how the body comes. Returns 0 when the request has failed. */
static int read_header(nt_conn *c, const char *line, size_t len) {
  nt_http *h = c->job->http;
  const char *colon = memchr(line, ':', len), *end = line + len;
  if (!colon) return 1;
  const char *value = colon + 1;
  while (value < end && (*value == ' ' || *value == '\t')) value++;
  while (end > value && (end[-1] == ' ' || end[-1] == '\t')) end--;
  /* The line ends in \n, so comparing can't run past it. */
  switch (*line | 32) {
    case 'c':
      if (nt_same_name(line, "Connection")) {
        if (has_word(value, end, "close")) h->is_close = 1;
        if (has_word(value, end, "keep-alive") && h->version == 10) h->is_close = 0;
      } else if (nt_same_name(line, "Content-Encoding") && end > value) {
        int is_gzip = has_word(value, end, "gzip") || has_word(value, end, "x-gzip");
        if (memchr(value, ',', (size_t)(end - value))) h->coding = UNKNOWN;
        else if (is_gzip) h->coding = GZIP;
        else if (has_word(value, end, "deflate")) h->coding = DEFLATE;
        else if (!has_word(value, end, "identity")) h->coding = UNKNOWN;
      } else if (nt_same_name(line, "Content-Length")) {
        uint64_t n = 0;
        const char *p = value;
        for (; p < end && *p >= '0' && *p <= '9' && n < (1ull << 60); p++) n = n * 10 + (uint64_t)(*p - '0');
        if (p != end || p == value) return 1; /* As if it weren't there. */
        if (h->has_length && h->left != n) {
          fail(c, "net::ERR_RESPONSE_HEADERS_MULTIPLE_CONTENT_LENGTH", "");
          return 0;
        }
        h->has_length = 1;
        h->left = n;
      }
      break;
    case 't':
      if (nt_same_name(line, "Transfer-Encoding") && has_word(value, end, "chunked")) h->is_chunked = 1;
      break;
  }
  return 1;
}

/* One line of the head with its end. Returns 0 when the connection has nothing more to do with this request. */
static int head_line(nt_conn *c, const char *line, size_t whole) {
  job *j = c->job;
  nt_http *h = j->http;
  size_t len = whole;
  int is_first = !h->head_len;
  h->head_len += whole;
  while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
  if (is_first) {
    /* HTTP/1.1 200 */
    if (len < 12 || memcmp(line, "HTTP/1.", 7) || line[7] < '0' || line[7] > '9' || line[8] != ' ' || line[9] < '1' || line[9] > '9') {
      fail(c, "net::ERR_INVALID_HTTP_RESPONSE", "this is no HTTP/1.1");
      return 0;
    }
    h->version = line[7] == '0' ? 10 : 11;
    h->is_close = h->version == 10;
    h->is_chunked = h->has_length = 0;
    h->coding = PLAIN;
    nt_header_line(j, line, whole);
    return 1;
  }
  if (len) {
    nt_header_line(j, line, whole);
    return read_header(c, line, len);
  }
  if (j->status < 200) {
    if (j->status == 101) {
      fail(c, "net::ERR_INVALID_HTTP_RESPONSE", "nobody asked for another protocol");
      return 0;
    }
    h->head_len = 0; /* The answer itself is still to come. */
    return 1;
  }
  int is_empty = !strcmp(j->method, "HEAD") || j->status == 204 || j->status == 304;
  if (!is_empty && h->coding == UNKNOWN) {
    /* We didn't offer this. curl may know it, and asking twice for a page does no harm. */
    if (!strcmp(j->method, "GET")) {
      close_conn(c);
      nt_http_free(h);
      j->http = NULL;
      j->head.len = j->reason.len = j->head_bytes = 0;
      nt_begin_curl(j);
    } else fail(c, "net::ERR_CONTENT_DECODING_FAILED", "a content encoding that we didn't offer");
    return 0;
  }
  nt_header_line(j, line, whole);
  h->state = is_empty ? LENGTH : h->is_chunked ? CHUNK_SIZE : h->has_length ? LENGTH : UNTIL_CLOSE;
  if (is_empty || h->is_chunked) h->left = 0;
  return 1;
}

/* A line of a chunked body. Returns 0 when it makes no sense. */
static int chunk_line(nt_http *h, const char *line, size_t len) {
  while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
  if (h->state == CHUNK_END) {
    h->state = CHUNK_SIZE;
    return !len;
  }
  if (h->state == TRAILER) {
    if (!len) {
      h->state = LENGTH;
      h->left = 0;
    }
    return 1;
  }
  uint64_t n = 0;
  size_t i = 0;
  for (; i < len; i++) {
    int c = line[i], v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
    if (v < 0) break;
    if (n >> 56) return 0;
    n = n << 4 | (uint64_t)v;
  }
  if (!i || (i < len && line[i] != ';' && line[i] != ' ' && line[i] != '\t')) return 0;
  h->left = n;
  h->state = n ? CHUNK : TRAILER;
  return 1;
}

/* Takes what came. Returns 0 when the connection has nothing more to do with this request. */
static int feed(nt_conn *c, const uint8_t *at, size_t len) {
  const uint8_t *end = at + len;
  nt_http *h = c->job->http;
  for (;;) {
    if (h->state == LENGTH && !h->left) {
      complete(c, at == end);
      return 0;
    }
    if (at == end) return 1;
    size_t n = (size_t)(end - at);
    if (h->state == UNTIL_CLOSE) return body(c, at, n);
    if (h->state == LENGTH || h->state == CHUNK) {
      if (n > h->left) n = (size_t)h->left;
      if (!body(c, at, n)) return 0;
      h->left -= n;
      at += n;
      if (h->state == CHUNK && !h->left) h->state = CHUNK_END;
      continue;
    }
    /* The rest comes in lines. */
    const uint8_t *stop = memchr(at, '\n', n);
    n = stop ? (size_t)(stop + 1 - at) : n;
    if (h->head_len + h->line.len + n > HEAD_MAX) {
      fail(c, "net::ERR_RESPONSE_HEADERS_TOO_BIG", "");
      return 0;
    }
    const uint8_t *line = at;
    at += n;
    if (!stop || h->line.len) {
      nt_push(&h->line, line, n);
      if (!stop) return 1;
      line = h->line.data;
      n = h->line.len;
      h->line.len = 0;
    }
    if (h->state != HEAD) {
      if (h->state == TRAILER) h->head_len += n;
      h->received += n; /* What frames the chunks counts, as in Chromium. */
      if (!chunk_line(h, (const char *)line, n)) {
        fail(c, "net::ERR_INVALID_CHUNKED_ENCODING", "");
        return 0;
      }
    } else if (!head_line(c, (const char *)line, n)) return 0;
  }
}

/* Reads at most this often, so that a large file doesn't hold up everything else. */
#define READS 4

static void read_some(nt_conn *c) {
  nt_net *net = c->net;
  job *j = c->job;
  if (!net->scratch) net->scratch = nt_need(malloc(SCRATCH));
  for (int i = 0; i < READS; i++) {
    int is_held = j->held && j->answered;
    if (net->queued >= QUEUE_MAX || is_held) {
      /* A held one must not keep the others waiting. */
      if (!is_held) net->full = 1;
      j->paused = 1;
      nt_want(net, c->fd, c->out_at < c->out.len ? NT_POLL_WRITE : 0);
      return;
    }
    ssize_t n = recv(c->fd, net->scratch, SCRATCH, 0);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (errno != EAGAIN && errno != EWOULDBLOCK) hung_up(c, errno);
      return;
    }
    if (!n) {
      hung_up(c, 0);
      return;
    }
    if (j->http->first_at < 0) j->http->first_at = nt_now();
    /* A short read emptied the socket. If the server hung up as well, the set still says so. */
    if (!feed(c, net->scratch, (size_t)n) || (size_t)n < SCRATCH) return;
  }
}

void nt_http_ready(nt_conn *c, unsigned what) {
  if (!c->job) {
    /* The server closed an idle connection, or says something that nobody asked for. */
    close_conn(c);
    return;
  }
  if (!c->is_open) {
    int error = 0;
    socklen_t size = sizeof error;
    getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &error, &size);
    if (error) not_connected(c, error);
    else flush(c);
    return;
  }
  if (what & ~(unsigned)NT_POLL_WRITE && !c->job->paused) {
    job *j = c->job;
    nt_net *net = c->net;
    read_some(c);
    /* It may be gone now. */
    for (c = net->conns; c && c->job != j; c = c->next) {}
    if (!c) return;
  }
  if (what & NT_POLL_WRITE && c->out_at < c->out.len) flush(c);
}

void nt_http_resume(job *j) {
  if (j->http->conn) ask_to_write(j->http->conn);
}

/* ---- What the events tell. */

static double since(const job *j, int64_t at) { return at < 0 ? -1 : (double)(at - j->started) / 1e6; }

void nt_http_timing(const job *j, double t[6]) {
  const nt_http *h = j->http;
  t[0] = since(j, h->connect_at);
  t[1] = since(j, h->connected_at);
  t[2] = t[5] = -1;
  t[3] = since(j, h->sent_at);
  t[4] = since(j, h->first_at);
}

int nt_http_version(const job *j) { return j->http->version; }

void nt_http_remote(const job *j, char *out, size_t cap) {
  const nt_http *h = j->http;
  char ip[INET6_ADDRSTRLEN] = "::1";
  int v6 = h->conn->is_v6;
  if (!v6) inet_ntop(AF_INET, &h->v4.sin_addr, ip, sizeof ip);
  snprintf(out, cap, v6 ? "[%s]:%d" : "%s:%d", ip, h->port);
}
