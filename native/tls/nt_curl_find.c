/* Finds the functions of the curl that the Linux program carries. Distributions have versions of their own, those of
 * 2022 too old for nt_net.c, and small containers have none. */
#include "nt_curl_find.h"

#include <curl/curl.h>
#include <openssl/ssl.h>
#include <string.h>

#include "nt_curl.h"

void *nt_unpack_curl(const char *name) {
#define NT_CURL_ENTRY(type, function, args) \
  if (!strcmp(name, "curl_" #function)) return (void *)curl_##function;
  NT_CURL_FUNCTIONS(NT_CURL_ENTRY)
  return NULL;
}

int nt_unpack_is_h2(const void *ssl) {
  const uint8_t *name = NULL;
  unsigned len = 0;
  if (ssl) SSL_get0_alpn_selected(ssl, &name, &len);
  return len == 2 && !memcmp(name, "h2", 2);
}

/* curl calls this in place of SSL_get_error. Many servers end a connection without TLS's own goodbye. Chromium takes that
 * for the end of what has no stated length, and so does the curl of macOS, while curl with BoringSSL calls it an error. An
 * answer that states its length still fails when some of it is missing. */
int nt_ssl_get_error(const SSL *ssl, int result) {
  int error = SSL_get_error(ssl, result);
  return result == 0 && error == SSL_ERROR_SYSCALL && !SSL_in_init(ssl) ? SSL_ERROR_ZERO_RETURN : error;
}
