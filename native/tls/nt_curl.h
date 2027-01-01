/* The part of libcurl's interface that nt_net.c uses, written out so that building needs no curl
 * headers and starting the browser doesn't load the library. The numbers are curl's stable ABI.
 * nt_net.c checks them at compile time wherever <curl/curl.h> exists, as it does in Apple's SDK. */
#ifndef NT_CURL_H
#define NT_CURL_H
#include <stddef.h>

#define NT_CURL_NUMBERS(X) \
  X(CURLE_AGAIN, 81) \
  X(CURLE_COULDNT_CONNECT, 7) \
  X(CURLE_COULDNT_RESOLVE_HOST, 6) \
  X(CURLE_COULDNT_RESOLVE_PROXY, 5) \
  X(CURLE_FAILED_INIT, 2) \
  X(CURLE_GOT_NOTHING, 52) \
  X(CURLE_HTTP2, 16) \
  X(CURLE_HTTP2_STREAM, 92) \
  X(CURLE_OK, 0) \
  X(CURLE_OPERATION_TIMEDOUT, 28) \
  X(CURLE_PARTIAL_FILE, 18) \
  X(CURLE_PEER_FAILED_VERIFICATION, 60) \
  X(CURLE_PROXY, 97) \
  X(CURLE_RECV_ERROR, 56) \
  X(CURLE_SEND_ERROR, 55) \
  X(CURLE_SSL_CIPHER, 59) \
  X(CURLE_SSL_CONNECT_ERROR, 35) \
  X(CURLE_UNSUPPORTED_PROTOCOL, 1) \
  X(CURLE_URL_MALFORMAT, 3) \
  X(CURLE_WEIRD_SERVER_REPLY, 8) \
  X(CURLOPT_BUFFERSIZE, 98) \
  X(CURLOPT_CAINFO, 10065) \
  X(CURLOPT_CLOSESOCKETDATA, 10209) \
  X(CURLOPT_CLOSESOCKETFUNCTION, 20208) \
  X(CURLOPT_CONNECTTIMEOUT, 78) \
  X(CURLOPT_CONNECT_ONLY, 141) \
  X(CURLOPT_CUSTOMREQUEST, 10036) \
  X(CURLOPT_ERRORBUFFER, 10010) \
  X(CURLOPT_FRESH_CONNECT, 74) \
  X(CURLOPT_FOLLOWLOCATION, 52) \
  X(CURLOPT_HEADERDATA, 10029) \
  X(CURLOPT_HEADERFUNCTION, 20079) \
  X(CURLOPT_HTTPHEADER, 10023) \
  X(CURLOPT_HTTPPROXYTUNNEL, 61) \
  X(CURLOPT_HTTP_VERSION, 84) \
  X(CURLOPT_NOBODY, 44) \
  X(CURLOPT_NOPROXY, 10177) \
  X(CURLOPT_NOSIGNAL, 99) \
  X(CURLOPT_PIPEWAIT, 237) \
  X(CURLOPT_POSTFIELDS, 10015) \
  X(CURLOPT_POSTFIELDSIZE_LARGE, 30120) \
  X(CURLOPT_PREREQDATA, 10313) \
  X(CURLOPT_PREREQFUNCTION, 20312) \
  X(CURLOPT_PRIVATE, 10103) \
  X(CURLOPT_PROTOCOLS_STR, 10318) \
  X(CURLOPT_PROXY, 10004) \
  X(CURLOPT_SOCKOPTDATA, 10149) \
  X(CURLOPT_SOCKOPTFUNCTION, 20148) \
  X(CURLOPT_SSLVERSION, 32) \
  X(CURLOPT_SSL_VERIFYHOST, 81) \
  X(CURLOPT_SSL_VERIFYPEER, 64) \
  X(CURLOPT_SUPPRESS_CONNECT_HEADERS, 265) \
  X(CURLOPT_URL, 10002) \
  X(CURLOPT_WRITEDATA, 10001) \
  X(CURLOPT_WRITEFUNCTION, 20011) \
  X(CURLINFO_ACTIVESOCKET, 5242924) \
  X(CURLINFO_APPCONNECT_TIME_T, 6291512) \
  X(CURLINFO_CONNECT_TIME_T, 6291508) \
  X(CURLINFO_HTTP_VERSION, 2097198) \
  X(CURLINFO_NAMELOOKUP_TIME_T, 6291507) \
  X(CURLINFO_NUM_CONNECTS, 2097178) \
  X(CURLINFO_OS_ERRNO, 2097177) \
  X(CURLINFO_PRETRANSFER_TIME_T, 6291509) \
  X(CURLINFO_PRIMARY_IP, 1048608) \
  X(CURLINFO_PRIMARY_PORT, 2097192) \
  X(CURLINFO_PRIVATE, 1048597) \
  X(CURLINFO_SIZE_DOWNLOAD_T, 6291464) \
  X(CURLINFO_STARTTRANSFER_TIME_T, 6291510) \
  X(CURLINFO_TLS_SSL_PTR, 4194349) \
  X(CURLINFO_TOTAL_TIME_T, 6291506) \
  X(CURLMOPT_MAXCONNECTS, 6) \
  X(CURLMOPT_MAX_HOST_CONNECTIONS, 7) \
  X(CURLMOPT_MAX_TOTAL_CONNECTIONS, 13) \
  X(CURLMOPT_SOCKETDATA, 10002) \
  X(CURLMOPT_SOCKETFUNCTION, 20001) \
  X(CURLMOPT_TIMERDATA, 10005) \
  X(CURLMOPT_TIMERFUNCTION, 20004) \
  X(CURLMSG_DONE, 1) \
  X(CURLM_OK, 0) \
  X(CURLPAUSE_CONT, 0) \
  X(CURLPAUSE_RECV, 1) \
  X(CURL_CSELECT_ERR, 4) \
  X(CURL_CSELECT_IN, 1) \
  X(CURL_CSELECT_OUT, 2) \
  X(CURL_ERROR_SIZE, 256) \
  X(CURL_GLOBAL_DEFAULT, 3) \
  X(CURL_HTTP_VERSION_1_0, 1) \
  X(CURL_HTTP_VERSION_1_1, 2) \
  X(CURL_HTTP_VERSION_2_0, 3) \
  X(CURL_HTTP_VERSION_2TLS, 4) \
  X(CURL_PREREQFUNC_OK, 0) \
  X(CURL_POLL_IN, 1) \
  X(CURL_POLL_OUT, 2) \
  X(CURL_POLL_REMOVE, 4) \
  X(CURL_SOCKET_TIMEOUT, -1) \
  X(CURL_SSLVERSION_TLSv1_2, 6) \
  X(CURL_WRITEFUNC_ERROR, 4294967295) \
  X(CURL_WRITEFUNC_PAUSE, 268435457)

#if __has_include(<curl/curl.h>)
#include <curl/curl.h>
#define NT_CURL_CHECK(name, number) _Static_assert((long long)(name) == (number), #name " differs from curl's");
NT_CURL_NUMBERS(NT_CURL_CHECK)
#else
#define NT_CURL_DEFINE(name, number) name = number,
typedef long long curl_off_t;
typedef struct Curl_easy CURL;
typedef struct Curl_multi CURLM;
typedef int CURLcode, CURLMcode, CURLoption, CURLMoption, CURLINFO;
struct curl_slist { char *data; struct curl_slist *next; };
struct curl_tlssessioninfo { int backend; void *internals; };
typedef int curl_socket_t;
typedef struct { int msg; CURL *easy_handle; union { void *whatever; CURLcode result; } data; } CURLMsg;
enum { NT_CURL_NUMBERS(NT_CURL_DEFINE) };
#endif

/* Declares each function as a pointer in the table `curl`. */
#define NT_CURL_FUNCTIONS(X) \
  X(CURLcode, global_init, (long)) \
  X(CURL *, easy_init, (void)) \
  X(void, easy_cleanup, (CURL *)) \
  X(CURLcode, easy_setopt, (CURL *, CURLoption, ...)) \
  X(CURLcode, easy_getinfo, (CURL *, CURLINFO, ...)) \
  X(CURLcode, easy_pause, (CURL *, int)) \
  X(CURLcode, easy_recv, (CURL *, void *, size_t, size_t *)) \
  X(CURLcode, easy_send, (CURL *, const void *, size_t, size_t *)) \
  X(const char *, easy_strerror, (CURLcode)) \
  X(CURLM *, multi_init, (void)) \
  X(CURLMcode, multi_cleanup, (CURLM *)) \
  X(CURLMcode, multi_setopt, (CURLM *, CURLMoption, ...)) \
  X(CURLMcode, multi_add_handle, (CURLM *, CURL *)) \
  X(CURLMcode, multi_remove_handle, (CURLM *, CURL *)) \
  X(CURLMcode, multi_socket_action, (CURLM *, curl_socket_t, int, int *)) \
  X(CURLMsg *, multi_info_read, (CURLM *, int *)) \
  X(struct curl_slist *, slist_append, (struct curl_slist *, const char *)) \
  X(void, slist_free_all, (struct curl_slist *))

#endif
