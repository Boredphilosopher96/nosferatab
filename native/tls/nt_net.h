/* HTTP and HTTPS over the operating system's libcurl, shaped after the Fetcher service of nt.net.
 *
 * nt_http.c carries out plain HTTP to this machine itself. libcurl loads with the first request that needs it.
 *
 * The caller starts requests and takes events, and never waits unless it asks to. Both calls also do
 * the work, so a request usually needs no other thread. Every transport has one more all the same, started
 * by its first request: it goes on with downloads and TLS when the caller doesn't come by, as while a
 * script runs.
 * Certificates are checked against the system's trust store unless a request says otherwise. Redirects are not followed and
 * cookies are not kept: engine/net does both.
 *
 * One transport may be used from several threads. An event is lent to the thread that took it. */
#ifndef NT_NET_H
#define NT_NET_H
#include <stddef.h>
#include <stdint.h>

#define NT_API __attribute__((visibility("default")))

typedef struct nt_net nt_net;
typedef struct { const uint8_t *data; size_t len; } nt_net_bytes;

/* For `flags`. ANY_CERTIFICATE: accept every certificate, as Playwright's ignoreHTTPSErrors asks.
 * STREAM: only connect, with TLS for https, and then carry bytes both ways as they are, for WebSocket.
 * The body goes out first, the method and the headers count for nothing, and FINISHED means that the
 * server has closed the connection. */
enum { NT_NET_ANY_CERTIFICATE = 1, NT_NET_STREAM = 2 };
/* How urgent a request is: 0 to 7 as in RFC 9218, where 3 is usual and 0 comes first, and whether the browser can use the
 * beginning of the answer without the rest. Those that wait for a connection go in this order, and a server learns of
 * it over HTTP/2, both as with Chromium. */
#define NT_NET_RANK(urgency, grows) ((uint32_t)(urgency) << 8 | (uint32_t)(grows) << 11)
#define NT_NET_URGENCY(flags) ((flags) >> 8 & 7)
#define NT_NET_GROWS(flags) ((flags) >> 11 & 1)
/* SENT: a stream has handed all bytes that it was given to the system.
 * HINTS: headers of a 103 that came before the answer, over HTTP/2. They come like those of a RESPONSE. */
enum { NT_NET_RESPONSE, NT_NET_DATA, NT_NET_FINISHED, NT_NET_FAILED, NT_NET_SENT, NT_NET_HINTS };

typedef struct {
  uint32_t kind, id;
  /* RESPONSE: the status, and the HTTP version times ten. */
  uint32_t status, http;
  /* RESPONSE and FINISHED: milliseconds since the start, or -1: dns, connect, tls, send, first byte, finished. */
  double timing[6];
  /* RESPONSE: bytes of the status line and the headers. FINISHED: bytes of the body as they came, compressed or not. SENT: bytes since the stream began. */
  uint64_t received;
  /* RESPONSE: the server's address and port, 0, the words after the
   * status, 0, then each header as name, 0, value, 0, in UTF-8. DATA: the bytes, already decompressed.
   * FAILED: Chromium's name for the error, then the detail. Lent until the next nt_net_take. */
  nt_net_bytes bytes;
} nt_net_event;

/* `ca_file` names a PEM file of certificates to trust besides or, on some systems, instead of the
 * system's. It is usually empty. */
NT_API nt_net *nt_net_open(const uint8_t *ca_file, size_t ca_file_len);
/* Stops every request and waits for the network thread to end. */
NT_API void nt_net_close(nt_net *);
/* Several clients can share the connections. `key` has the client's number in its upper half and the
 * request's, which its events carry, in the lower. `headers` is like the bytes of a response, but may hold only what HTTP allows. A bad request
 * is reported by a FAILED event, like any other failure. `proxy` is an address as curl takes it, with a login
 * if there is one, or empty. When a proxy wants a login before it opens a tunnel, the request fails with
 * ERR_PROXY_AUTH_REQUESTED, and the detail is its challenge. */
NT_API void nt_net_start(nt_net *, uint64_t key, const uint8_t *method, size_t method_len, const uint8_t *url, size_t url_len,
                         const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len,
                         const uint8_t *proxy, size_t proxy_len, uint32_t flags);
/* Requests wait for this or for nt_net_take, so that those that belong together go out together. */
NT_API void nt_net_flush(nt_net *);
/* Makes a connection to the server of `url`, which somebody will need soon. Nobody hears how that goes. Of `key` only the
 * client counts. */
NT_API void nt_net_warm(nt_net *, uint64_t key, const uint8_t *url, size_t url_len, const uint8_t *proxy, size_t proxy_len, uint32_t flags);
/* More bytes for a stream. They wait until it is connected. */
NT_API void nt_net_send(nt_net *, uint64_t key, const uint8_t *bytes, size_t len);
/* Ends a request or a stream. No event for `key` follows. */
NT_API void nt_net_cancel(nt_net *, uint64_t key);
/* Reads no more of an answer's body from its connection until told to go on, so the server has to wait.
 * Events that are there already still come. */
NT_API void nt_net_hold(nt_net *, uint64_t key, uint32_t on);
/* The same as nt_net_cancel for all requests of a client. */
NT_API void nt_net_leave(nt_net *, uint32_t client);
/* A descriptor that is readable while nt_net_take has something to do, for those who sleep on several
 * things at once. It doesn't tell of events that nt_net_start or nt_net_send left behind, so take events
 * after those before sleeping. Leave reading it to this library. -1 when the system has none left. */
NT_API int32_t nt_net_wake_fd(nt_net *);
/* Takes the next event for a client, waiting at most `wait_ns` for one. Returns 0 when there is none. */
NT_API int32_t nt_net_take(nt_net *, uint32_t client, uint64_t wait_ns, nt_net_event *out);
NT_API void nt_net_copy(nt_net_bytes from, uint8_t *out, size_t cap);

/* A place outside this library that has equal texts once, see nt_v8_text_keep. Without one nothing is kept,
 * and nt_net_put_away answers 0. Set it before any other call. */
NT_API void nt_net_use_texts(uint64_t (*keep)(const uint8_t *, size_t), void (*read)(uint64_t, uint8_t *, size_t),
                             void (*drop)(uint64_t));
NT_API uint64_t nt_net_put_away(const uint8_t *bytes, size_t len);
NT_API void nt_net_put_back(uint64_t name, uint8_t *out, size_t cap);
NT_API void nt_net_forget(uint64_t name);

#endif
