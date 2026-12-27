/* Undoes `Content-Encoding`: gzip and deflate with the system's zlib, br and zstd with the decoders that
 * Chromium has, at its commits. native/deps/build.sh builds it as lib/libnt_unpack.a. */
#ifndef NT_UNPACK_H
#define NT_UNPACK_H
#include <stddef.h>
#include <stdint.h>

#define NT_API __attribute__((visibility("default")))

#ifdef __cplusplus
extern "C" {
#endif

/* NULL stands for a body that nobody packed. */
typedef struct nt_unpack nt_unpack;

/* Reads one header, and makes or changes `*u`. Several headers count as one list. As in Chromium, a coding
 * that we don't know leaves the whole body as it is. */
NT_API void nt_unpack_add(nt_unpack **u, const char *value, size_t len);
/* Whether it does anything to the body. */
NT_API int nt_unpack_has_work(const nt_unpack *u);
/* Hands what comes out to `give`, in pieces. Returns 0 when the data is broken, needs a window of more than
 * 8 MB, or grows out of all proportion. */
NT_API int nt_unpack_run(nt_unpack *u, const uint8_t *data, size_t len, void (*give)(void *user, const uint8_t *data, size_t len), void *user);
NT_API void nt_unpack_free(nt_unpack *u);

#ifdef __cplusplus
}
#endif
#endif
