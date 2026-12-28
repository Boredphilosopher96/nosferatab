/* Finds the functions of the curl that the Linux program carries. Distributions have versions of their own, those of
 * 2022 too old for nt_net.c, and small containers have none. */
#include "nt_curl_find.h"

#include <curl/curl.h>
#include <string.h>

#include "nt_curl.h"

void *nt_unpack_curl(const char *name) {
#define NT_CURL_ENTRY(type, function, args) \
  if (!strcmp(name, "curl_" #function)) return (void *)curl_##function;
  NT_CURL_FUNCTIONS(NT_CURL_ENTRY)
  return NULL;
}
