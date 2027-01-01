/* What nt_net.c and nt_http.c share. */
#ifndef NT_NET_INTERNAL_H
#define NT_NET_INTERNAL_H
#include "nt_curl.h"
#include "nt_net.h"
#include "nt_unpack.h"
#include "../poll/nt_poll.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

/* Chromium's limit for the headers of an answer. For all heads of a request together, with the trailers. */
#define HEAD_MAX (256u << 10)
/* What Chromium still reads of a body that nobody wants, so that the connection can be used again. */
#define DRAIN_MAX (16u << 10)
#define DRAIN_NS 5000000000

/* Chunks of a body are joined up to this size, so that one event carries much data. */
#define JOIN_MAX (256u << 10)
/* Downloads pause while this much waits for the engine, and go on at half of it. */
#define QUEUE_MAX (8u << 20)
/* What Chromium allows for HTTP/1.1. */
#define HOST_CONNECTIONS 6L
#define TOTAL_CONNECTIONS 256L

#define SCRATCH (64u << 10)
#define NEVER INT64_MAX

#define FAIL_OUT_OF_MEMORY() (fputs("nt_net: out of memory\n", stderr), abort())

typedef struct buffer { uint8_t *data; size_t len, cap; } buffer;

typedef struct event {
  struct event *next;
  nt_net_event e;
  uint64_t key; /* the client in the upper half, its id in the lower */
  buffer body;
} event;

typedef struct nt_http nt_http;
typedef struct nt_conn nt_conn;
typedef struct nt_host nt_host;
typedef struct site site;

typedef struct job {
  struct job *next, *before;
  nt_net *net;
  /* Of those that curl carries out, but for streams. In its line while `in_line`, and then curl knows nothing of it. */
  site *site;
  struct job *ahead, *behind;
  int in_line;
  /* It only makes a connection. */
  int is_warmer;
  /* One of the two carries it out. */
  CURL *curl;
  nt_http *http;
  struct curl_slist *list; /* The headers, for curl. */
  buffer headers; /* Name, 0, value, 0, and so on. Checked. */
  char *url, *method;
  char *proxy; /* May be empty. */
  /* Of a tunnel through it: how far it is, the status of the proxy's last answer, and its challenge. */
  enum { UNKNOWN_WAY, IN_TUNNEL, NO_TUNNEL } way;
  uint32_t proxy_status;
  char *challenge;
  uint8_t *body;
  size_t body_len;
  buffer head, reason;
  nt_unpack *unpack; /* By the headers in `head`. */
  /* Of the last head, and of all with their trailers. */
  size_t head_bytes, all_head_bytes;
  /* Of a stream: `out` from `out_at` waits for the socket. */
  buffer out;
  size_t out_at;
  uint64_t sent;
  curl_socket_t socket;
  /* `readable`: a read may find something, because the last one did or the socket says so. */
  int is_open, readable, writable;
  uint64_t key;
  uint32_t status, flags;
  int answered, paused, held;
  int is_eager; /* Whether its socket has yet to be told to wait. */
  int is_garbled; /* The body can't be unpacked. */
  /* Once nobody wants the answer any more: how much of it came since, and until when more may come. */
  size_t drained;
  int64_t drain_until;
  int64_t started, launched; /* In ns. */
  char detail[CURL_ERROR_SIZE];
} job;

/* What `set` knows of a descriptor. `wants` is what curl or a stream asked for last. The socket of an
 * idle connection stays registered, so that using it again costs no system call. */
typedef struct watch { uint8_t on, wants, is_ours; nt_conn *conn; struct crowd *crowd; } watch;

/* Handles that share connections, and when curl wants to be called again for them, in ns. `multi` is NULL
 * until one of them needs curl. */
typedef struct crowd { struct nt_net *net; CURLM *multi; int64_t due; } crowd;

/* One server as curl knows it: what makes a connection fit for a request. We decide which request goes next, because curl
 * takes turns among those that wait, whatever they are for. */
struct site {
  site *next;
  /* Scheme, host and port. */
  char *url, *proxy;
  uint32_t flags;
  /* UNKNOWN until the first connection says whether it is HTTP/2, so nothing goes beside its first request. ANY: we can't
   * tell, or that failed, and curl decides alone. */
  enum { UNKNOWN, ONE, MANY, ANY } way;
  /* Requests that curl has and those in line, connections that are being made for later ones, and those that take many. */
  int running, waiting, warming, conns;
  /* An answer takes a while, so whatever waits for one less is worth a connection. */
  int is_far;
  /* Its connection took a while, so each packet does. Not so for a busy server on this machine. */
  int is_remote;
  /* How many connections to make as soon as curl is done with what it does. */
  int wants;
  job *first, *last;
};

/* Sockets that hold back small writes for the moment. */
#define CORKS 8

/* Whoever has the lock does the work, and never waits meanwhile. That is the engine's thread, each time it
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
  /* Requests, and streams while they connect. Beside requests, curl would close an open stream to make room
   * for the next one. */
  crowd crowds[2];
  nt_conn *conns;
  nt_host *hosts;
  site *sites;
  /* A request in line may go now. */
  int can_launch;
  int corks[CORKS], corked;
  /* How many requests have a `drain_until`. */
  int drains;
  /* A connection got free or was closed, and a request may wait for one. */
  int has_room;
  /* When the timer of `set` goes off, in ns. */
  int64_t alarm;
  /* When we give up on the first connection that isn't open yet. */
  int64_t patience;
  job *running; /* Newest first. */
  event *first, *last;
  size_t queued;
  uint8_t *scratch; /* SCRATCH bytes to read into. */
  long streams;
  /* How often the engine came by. */
  uint32_t visits;
  /* Requests have come since the last [settle]. */
  int has_new;
  int started, closing, full;
  int has_eager; /* Whether one of the requests is. */
  /* `set` says that events wait. */
  int held;
  /* Of the thread that takes events. */
  char *ca_file;
};

#pragma GCC visibility push(hidden)
void *nt_need(void *);
void nt_push(buffer *, const void *data, size_t len);
int64_t nt_now(void);
/* Takes the buffer. */
event *nt_emit(nt_net *, uint64_t key, uint32_t kind, buffer body);
watch *nt_watch_of(nt_net *, int fd);
void nt_want(nt_net *, int fd, unsigned what);
/* Whether `a` goes before `b`, which came first. */
static inline int nt_is_before(const job *a, const job *b) { return NT_NET_URGENCY(a->flags) < NT_NET_URGENCY(b->flags); }
int nt_same_name(const char *line, const char *name);
/* Bytes of a body as they came, of which `more` are still to come if that is known. Returns 0 when they can't
 * be unpacked. */
int nt_deliver(job *, const uint8_t *data, size_t len, uint64_t more);
/* One line of the head of an answer with its end. An empty one gives the event. */
void nt_header_line(job *, const char *line, size_t len);
/* Both free the request. */
void nt_done(job *, uint64_t received);
void nt_fail(job *, const char *name, const char *detail);

/* HTTP/1.1 to servers on this machine, in nt_http.c. */

/* Whether this request can do without curl. If so, `http` is set. */
int nt_http_takes(job *);
void nt_http_free(nt_http *);
/* Leaves the connection of a request that is given up. */
void nt_http_drop(job *);
void nt_http_ready(nt_conn *, unsigned what);
/* Sends requests that can go now, and gives up connecting after a while. */
void nt_http_settle(nt_net *);
void nt_http_resume(job *);
void nt_http_close(nt_net *);
/* For the event of an answer. */
void nt_http_timing(const job *, double t[6]);
int nt_http_version(const job *);
void nt_http_remote(const job *, char *out, size_t cap);
#pragma GCC visibility pop

#endif
