/* HTTP and HTTPS over the operating system's libcurl, shaped after the Fetcher service of nt.net.
 *
 * libcurl loads with the first request, so a page from a file does not pay for it.
 *
 * Every transport has one network thread, started by its first request, so downloads and TLS go on
 * while scripts run. The caller starts requests and takes events, and never waits unless it asks to.
 * Certificates are checked against the system's trust store unless a request says otherwise. Redirects are not followed and
 * cookies are not kept: engine/net does both.
 *
 * One transport may be used from several threads, but only one of them may take events. */
#ifndef NT_NET_H
#define NT_NET_H
#include <stddef.h>
#include <stdint.h>

#define NT_API __attribute__((visibility("default")))

typedef struct nt_net nt_net;
typedef struct { const uint8_t *data; size_t len; } nt_net_bytes;

/* For `flags`: accept any certificate, as Playwright's ignoreHTTPSErrors asks. */
enum { NT_NET_ANY_CERTIFICATE = 1 };
enum { NT_NET_RESPONSE, NT_NET_DATA, NT_NET_FINISHED, NT_NET_FAILED };

typedef struct {
  uint32_t kind, id;
  /* RESPONSE: the status, and the HTTP version times ten. */
  uint32_t status, http;
  /* Milliseconds since the start, or -1: dns, connect, tls, send, first byte, finished. */
  double timing[6];
  /* FINISHED: bytes of the body as they came, compressed or not. */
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
 * is reported by a FAILED event, like any other failure. */
NT_API void nt_net_start(nt_net *, uint64_t key, const uint8_t *method, size_t method_len, const uint8_t *url, size_t url_len,
                         const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len, uint32_t flags);
/* No event for `key` follows. */
NT_API void nt_net_cancel(nt_net *, uint64_t key);
/* The same for all requests of a client. */
NT_API void nt_net_leave(nt_net *, uint32_t client);
/* A descriptor that is readable while events wait, for those who sleep on several things at once.
 * Leave reading it to this library. -1 when the system has none left. */
NT_API int32_t nt_net_wake_fd(nt_net *);
/* Takes the next event for a client, waiting at most `wait_ns` for one. Returns 0 when there is none. */
NT_API int32_t nt_net_take(nt_net *, uint32_t client, uint64_t wait_ns, nt_net_event *out);
NT_API void nt_net_copy(nt_net_bytes from, uint8_t *out, size_t cap);

#endif
