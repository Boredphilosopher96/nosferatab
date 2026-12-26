/* What Skia's PDF code needs of zlib.h, whose layout and values never change. The archive has Chromium's
 * copy of zlib, where every function has a prefix. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  const unsigned char *next_in; unsigned avail_in; unsigned long total_in;
  unsigned char *next_out; unsigned avail_out; unsigned long total_out;
  const char *msg; void *state;
  void *(*zalloc)(void *, unsigned, unsigned); void (*zfree)(void *, void *); void *opaque;
  int data_type; unsigned long adler, reserved;
} z_stream;
enum { Z_NO_FLUSH = 0, Z_FINISH = 4, Z_OK = 0, Z_STREAM_END = 1, Z_DEFAULT_STRATEGY = 0, Z_DEFLATED = 8 };
int Cr_z_deflateInit2_(z_stream *, int level, int method, int bits, int memory, int strategy, const char *version, int size);
int Cr_z_deflate(z_stream *, int flush);
int Cr_z_deflateEnd(z_stream *);
#ifdef __cplusplus
}
#endif
#define deflateInit2(z, level, method, bits, memory, strategy) Cr_z_deflateInit2_(z, level, method, bits, memory, strategy, "1", int(sizeof(z_stream)))
#define deflate Cr_z_deflate
#define deflateEnd Cr_z_deflateEnd
