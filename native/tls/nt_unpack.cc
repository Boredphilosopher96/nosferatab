#include "nt_unpack.h"

#include <brotli/decode.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zstd.h>

namespace {

// Chromium's limit for codings on top of each other.
constexpr int kLayers = 10;
// What one piece of input, 64 KB at most, may turn into.
constexpr size_t kTooMuch = 256 << 20;
// Chromium's limit for zstd, by RFC 9659: 8 MB.
constexpr int kWindowLog = 23;

enum Coding { GZIP, DEFLATE, BR, ZSTD };

// Zlib's stream, written out so that building needs no headers. The layout is its stable ABI.
struct ZStream {
  const uint8_t *next_in;
  unsigned avail_in;
  unsigned long total_in;
  uint8_t *next_out;
  unsigned avail_out;
  unsigned long total_out;
  const char *msg;
  void *state;
  void *(*alloc)(void *, unsigned, unsigned);
  void (*free)(void *, void *);
  void *opaque;
  int data_type;
  unsigned long adler, reserved;
};

struct Zlib {
  int (*init)(ZStream *, int bits, const char *version, int size);
  int (*run)(ZStream *, int flush);
  int (*end)(ZStream *);
};

#ifndef __APPLE__
// Chromium's, which has this prefix.
extern "C" {
int Cr_z_inflateInit2_(ZStream *, int bits, const char *version, int size);
int Cr_z_inflate(ZStream *, int flush);
int Cr_z_inflateEnd(ZStream *);
}
const Zlib &zlib() {
  static const Zlib all = {Cr_z_inflateInit2_, Cr_z_inflate, Cr_z_inflateEnd};
  return all;
}
#else
const Zlib &zlib() {
  static const Zlib all = [] {
    Zlib z = {};
    void *lib = dlopen("/usr/lib/libz.1.dylib", RTLD_NOW | RTLD_LOCAL);
    if (lib) {
      z.run = reinterpret_cast<int (*)(ZStream *, int)>(dlsym(lib, "inflate"));
      z.end = reinterpret_cast<int (*)(ZStream *)>(dlsym(lib, "inflateEnd"));
      z.init = reinterpret_cast<int (*)(ZStream *, int, const char *, int)>(dlsym(lib, "inflateInit2_"));
    }
    return z;
  }();
  return all;
}
#endif

struct Layer {
  Coding coding;
  bool is_begun, is_over;
  ZStream z;
  BrotliDecoderState *br;
  ZSTD_DCtx *zstd;
  uint8_t out[32 << 10];
};

void end(Layer *l) {
  if (!l) return;
  if (l->is_begun && l->coding <= DEFLATE) zlib().end(&l->z);
  if (l->br) BrotliDecoderDestroyInstance(l->br);
  if (l->zstd) ZSTD_freeDCtx(l->zstd);
  free(l);
}

bool begin(Layer *l, const uint8_t *data, size_t len) {
  if (l->coding == BR) return (l->br = BrotliDecoderCreateInstance(nullptr, nullptr, nullptr));
  if (l->coding == ZSTD) return (l->zstd = ZSTD_createDCtx()) && !ZSTD_isError(ZSTD_DCtx_setParameter(l->zstd, ZSTD_d_windowLogMax, kWindowLog));
  // Some servers send deflate without the header that it should have.
  bool has_header = (data[0] & 15) == 8 && (len < 2 || (data[0] << 8 | data[1]) % 31 == 0);
  const Zlib &z = zlib();
  return z.init && z.run && z.end && !z.init(&l->z, l->coding == GZIP ? 31 : has_header ? 15 : -15, "1", sizeof l->z);
}

}  // namespace

struct nt_unpack {
  // In the order of the headers, so the last one goes first.
  Layer *layers[kLayers];
  int count;
  bool is_raw, is_too_deep;
  size_t given;
  void (*give)(void *, const uint8_t *, size_t);
  void *user;
};

namespace {

// Runs the layers up to `i`.
bool run(nt_unpack *u, int i, const uint8_t *data, size_t len) {
  if (i < 0) {
    u->given += len;
    if (u->given > kTooMuch) return false;
    u->give(u->user, data, len);
    return true;
  }
  Layer *l = u->layers[i];
  if (!len || l->is_over) return true;  // What follows the end doesn't count.
  if (!l->is_begun && !(l->is_begun = begin(l, data, len))) return false;
  if (l->coding == BR) {
    for (;;) {
      size_t room = sizeof l->out;
      uint8_t *out = l->out;
      BrotliDecoderResult r = BrotliDecoderDecompressStream(l->br, &len, &data, &room, &out, nullptr);
      if (r == BROTLI_DECODER_RESULT_ERROR || !run(u, i - 1, l->out, sizeof l->out - room)) return false;
      l->is_over = r == BROTLI_DECODER_RESULT_SUCCESS;
      if (r != BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) return true;
    }
  }
  if (l->coding == ZSTD) {
    ZSTD_inBuffer in = {data, len, 0};
    for (;;) {
      ZSTD_outBuffer out = {l->out, sizeof l->out, 0};
      if (ZSTD_isError(ZSTD_decompressStream(l->zstd, &out, &in)) || !run(u, i - 1, l->out, out.pos)) return false;
      // A full buffer may mean that more is waiting inside.
      if (in.pos == in.size && out.pos < out.size) return true;
    }
  }
  l->z.next_in = data;
  l->z.avail_in = static_cast<unsigned>(len);
  do {
    l->z.next_out = l->out;
    l->z.avail_out = sizeof l->out;
    int r = zlib().run(&l->z, 0);
    if (!run(u, i - 1, l->out, sizeof l->out - l->z.avail_out)) return false;
    if (r == 1) l->is_over = true;
    if (r == 1 || r == -5) return true;  // The end, or it needs more.
    if (r) return false;
  } while (l->z.avail_in || !l->z.avail_out);
  return true;
}

bool is_word(const char *s, size_t len, const char *word) { return strlen(word) == len && !strncasecmp(s, word, len); }

template <class T>
T *made() {
  T *t = static_cast<T *>(calloc(1, sizeof(T)));
  if (!t) {
    fputs("nt_unpack: out of memory\n", stderr);
    abort();
  }
  return t;
}

}  // namespace

void nt_unpack_add(nt_unpack **all, const char *value, size_t len) {
  if (!*all) *all = made<nt_unpack>();
  nt_unpack *u = *all;
  const char *end = value + len;
  auto is_gap = [](char c) { return c == ' ' || c == '\t' || c == ','; };
  while (value < end) {
    while (value < end && is_gap(*value)) value++;
    const char *stop = value;
    while (stop < end && *stop != ',') stop++;
    size_t n = static_cast<size_t>(stop - value);
    while (n && is_gap(value[n - 1])) n--;
    if (n) {
      Coding coding = GZIP;
      if (is_word(value, n, "deflate")) coding = DEFLATE;
      else if (is_word(value, n, "br")) coding = BR;
      else if (is_word(value, n, "zstd")) coding = ZSTD;
      else if (!is_word(value, n, "gzip") && !is_word(value, n, "x-gzip")) u->is_raw = true;
      if (u->count == kLayers) u->is_too_deep = true;
      else if (!u->is_raw) (u->layers[u->count++] = made<Layer>())->coding = coding;
    }
    value = stop;
  }
}

int nt_unpack_has_work(const nt_unpack *u) { return u && !u->is_raw && u->count; }

int nt_unpack_run(nt_unpack *u, const uint8_t *data, size_t len, void (*give)(void *, const uint8_t *, size_t), void *user) {
  if (u->is_too_deep) return 0;
  u->given = 0;
  u->give = give;
  u->user = user;
  return run(u, u->count - 1, data, len);
}

void nt_unpack_free(nt_unpack *u) {
  if (!u) return;
  for (Layer *l : u->layers) end(l);
  free(u);
}
