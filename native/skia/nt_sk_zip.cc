// zlib for CompressionStream and DecompressionStream, after Blink's modules/compression. It comes with
// Skia, whose archive has Chromium's copy, so the output is the same byte for byte.
#include <cstdint>
#include <cstring>

#include "nt_sk.h"

// Of zlib.h, whose layout and values never change. Chromium's copy has a prefix.
extern "C" {
struct z_stream {
  const uint8_t *next_in; unsigned avail_in; unsigned long total_in;
  uint8_t *next_out; unsigned avail_out; unsigned long total_out;
  const char *msg; void *state;
  void *(*zalloc)(void *, unsigned, unsigned); void (*zfree)(void *, void *); void *opaque;
  int data_type; unsigned long adler, reserved;
};
int Cr_z_deflateInit2_(z_stream *, int level, int method, int bits, int memory, int strategy, const char *version, int size);
int Cr_z_deflate(z_stream *, int flush);
int Cr_z_inflateInit2_(z_stream *, int bits, const char *version, int size);
int Cr_z_inflate(z_stream *, int flush);
}

namespace {
enum { NO_FLUSH = 0, FINISH = 4 };
enum { OK = 0, STREAM_END = 1, DATA_ERROR = -3, BUF_ERROR = -5 };

// At the start of the memory that the caller keeps. zlib points into it, so it may not move.
struct State { z_stream z; uint8_t *at, *end; uint32_t opens; };

State *state_in(uint8_t *room) { return reinterpret_cast<State *>((reinterpret_cast<uintptr_t>(room) + 63) & ~uintptr_t(63)); }
void *take(void *of, unsigned count, unsigned size) {
  State &s = *static_cast<State *>(of);
  size_t n = (size_t(count) * size + 63) & ~size_t(63);
  if (n > size_t(s.end - s.at)) return nullptr;
  void *got = s.at;
  s.at += n;
  return got;
}
void give(void *, void *) {}
}

int32_t nt_sk_zip_open(uint8_t *room, size_t len, uint32_t format, uint32_t opens) {
  if (len < sizeof(State) + 128 || format > 2) return 0;
  State &s = *state_in(room);
  memset(&s, 0, sizeof s);
  s.at = reinterpret_cast<uint8_t *>(&s) + ((sizeof(State) + 63) & ~size_t(63));
  s.end = room + len;
  s.opens = opens;
  s.z.zalloc = take;
  s.z.zfree = give;
  s.z.opaque = &s;
  int bits = format == 0 ? 15 + 16 : format == 1 ? 15 : -15;
  int size = int(sizeof(z_stream));
  return (opens ? Cr_z_inflateInit2_(&s.z, bits, "1", size) : Cr_z_deflateInit2_(&s.z, -1, 8, bits, 8, 0, "1", size)) == OK;
}

int32_t nt_sk_zip_feed(uint8_t *room, size_t len, const uint8_t *data, size_t size, uint32_t ends, uint8_t *out, size_t cap, uint64_t *told, size_t numbers) {
  if (len < sizeof(State) + 128 || numbers < 2 || size > UINT32_MAX || cap > UINT32_MAX) return DATA_ERROR;
  z_stream &z = state_in(room)->z;
  z.next_in = data;
  z.avail_in = unsigned(size);
  z.next_out = out;
  z.avail_out = unsigned(cap);
  int flush = ends ? FINISH : NO_FLUSH;
  int got = state_in(room)->opens ? Cr_z_inflate(&z, flush) : Cr_z_deflate(&z, flush);
  told[0] = size - z.avail_in;
  told[1] = cap - z.avail_out;
  z.next_in = nullptr;
  z.next_out = nullptr;
  if (got == STREAM_END) return 1;
  // No room and no input are no mistake.
  if (got == OK || got == BUF_ERROR) return 0;
  const char *why = z.msg ? z.msg : "";
  size_t n = strnlen(why, cap);
  memcpy(out, why, n);
  told[1] = n;
  return -1;
}
