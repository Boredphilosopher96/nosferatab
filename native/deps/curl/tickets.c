/* Part of curl, see build_curl in ../build.sh. */
#include "curl_setup.h"

#include "urldata.h"
#include "cfilters.h"
#include "multiif.h"

/* Whether what waits on a connection without a request is nothing but TLS 1.3's own messages, which come after the
 * handshake. Reads them. */
bool nt_has_only_tickets(struct Curl_easy *data, struct connectdata *conn) {
  char one;
  size_t n = 0;
  CURLcode result = CURLE_OK;
  Curl_attach_connection(data, conn, FALSE);
  if (Curl_conn_is_ssl(conn)) result = Curl_conn_recv(data, &one, 1, &n);
  Curl_detach_connection(data);
  return result == CURLE_AGAIN;
}
