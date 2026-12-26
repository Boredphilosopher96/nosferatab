// Makes images smaller as Skia's mipmaps do, but from one row at a time.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "include/core/SkBitmap.h"
#include "nt_sk_image.h"

namespace {

// SkMipmap's filters: 1 1 over an even side and 1 2 1 over an odd one, without rounding.
struct Taps {
  int n;
  uint32_t weight[3];
  int shift;
};
Taps taps(int size) { return size == 1 ? Taps{1, {1, 0, 0}, 0} : size % 2 == 0 ? Taps{2, {1, 1, 0}, 1} : Taps{3, {1, 2, 1}, 2}; }

}  // namespace

// Halves an image once, a row at a time.
class Halves::Step {
 public:
  Step(SkISize from) : across(taps(from.width())), down(taps(from.height())), size(from), sums(size_t(from.width()) * 4) {}
  SkISize out() const { return {std::max(1, size.width() / 2), std::max(1, size.height() / 2)}; }
  // Takes the next row, and answers whether `to` got one.
  bool take(const uint32_t *row, uint32_t *to) {
    int y = taken++;
    const uint8_t *in = reinterpret_cast<const uint8_t *>(row);
    if (y >= out().height() * 2 + (down.n == 3)) return false;  // not reached, as sizes agree
    if (y == 0 && down.n > 1) {
      begin(in);
      return false;
    }
    if (y % 2 && down.n == 3) {
      add_twice(in);
      return false;
    }
    if (down.n == 1) std::fill(sums.begin(), sums.end(), 0);
    else if (y % 2 == 0 && down.n == 2) {
      begin(in);
      return false;
    }
    finish(in, reinterpret_cast<uint8_t *>(to));
    // Of three rows, the last is also the first of the next three.
    if (down.n == 3) begin(in);
    return true;
  }

 private:
  using Bytes = uint8_t __attribute__((vector_size(8)));
  using Wide = uint16_t __attribute__((vector_size(16)));
  static Wide load(const uint16_t *p) {
    Wide v;
    memcpy(&v, p, sizeof v);
    return v;
  }
  static Wide widened(const uint8_t *p) {
    Bytes b;
    memcpy(&b, p, sizeof b);
    return __builtin_convertvector(b, Wide);
  }
  // The compiler turns these two into vectors by itself.
  void begin(const uint8_t *__restrict in) {
    uint16_t *__restrict s = sums.data();
    for (size_t i = 0, n = sums.size(); i < n; i++) s[i] = in[i];
  }
  void add_twice(const uint8_t *__restrict in) {
    uint16_t *__restrict s = sums.data();
    for (size_t i = 0, n = sums.size(); i < n; i++) s[i] = uint16_t(s[i] + 2 * in[i]);
  }
  // Adds the last row and writes the small one. A channel sums up to 16 * 255 at most.
  void finish(const uint8_t *in, uint8_t *to) {
    const uint16_t *s = sums.data();
    int shift = across.shift + down.shift;
    size_t w = size_t(out().width()), x = 0;
    auto at = [&](size_t i) { return load(s + 4 * i) + widened(in + 4 * i); };
    auto put = [&](Wide sum) {
      Bytes b = __builtin_convertvector(sum >> uint16_t(shift), Bytes);
      memcpy(to + 4 * x, &b, sizeof b);
    };
    if (across.n == 2) {
      for (; x + 2 <= w; x += 2) {
        Wide a = at(2 * x), b = at(2 * x + 2);
        put(__builtin_shufflevector(a, b, 0, 1, 2, 3, 8, 9, 10, 11) + __builtin_shufflevector(a, b, 4, 5, 6, 7, 12, 13, 14, 15));
      }
    } else if (across.n == 3 && w > 1) {
      Wide a = at(0);
      for (; x + 3 <= w; x += 2) {
        Wide b = at(2 * x + 2), c = at(2 * x + 4);
        Wide middle = __builtin_shufflevector(a, b, 4, 5, 6, 7, 12, 13, 14, 15);
        put(__builtin_shufflevector(a, b, 0, 1, 2, 3, 8, 9, 10, 11) + middle + middle + __builtin_shufflevector(b, c, 0, 1, 2, 3, 8, 9, 10, 11));
        a = c;
      }
    }
    for (; x < w; x++) {
      for (size_t c = 0; c < 4; c++) {
        uint32_t sum = 0;
        for (size_t k = 0; k < size_t(across.n); k++) sum += (s[8 * x + 4 * k + c] + in[8 * x + 4 * k + c]) * across.weight[k];
        to[4 * x + c] = uint8_t(sum >> shift);
      }
    }
  }
  Taps across, down;
  SkISize size;
  int taken = 0;
  std::vector<uint16_t> sums;
};

Halves::Halves(SkISize from, int times) {
  for (; times > 0 && from != SkISize{1, 1}; times--) {
    steps.emplace_back(from);
    from = steps.back().out();
    rows.emplace_back(size_t(from.width()));
  }
  size = from;
}
Halves::~Halves() = default;

bool Halves::take(const uint32_t *row, uint32_t *to) {
  for (size_t i = 0; i < steps.size(); i++) {
    uint32_t *next = i + 1 == steps.size() ? to : rows[i].data();
    if (!steps[i].take(row, next)) return false;
    row = next;
  }
  return true;
}

int times_to_halve(SkISize from, SkISize to) {
  // SkMipmap::ComputeLevel with SK_SUPPORT_LEGACY_ANISOTROPIC_MIPMAP_SCALE, which Chromium defines too.
  float across = 1 / (float(from.width()) / float(to.width())), down = 1 / (float(from.height()) / float(to.height()));
  float scale = std::sqrt(across * down);
  return scale > 0 && scale < 1 ? int(std::floor(std::max(-std::log2(scale) - .5f, 0.f) + .5f)) : 0;
}

bool scale_down(const SkPixmap &from, const SkPixmap &to) {
  SkSamplingOptions how(SkFilterMode::kLinear);
  Halves halves(from.dimensions(), times_to_halve(from.dimensions(), to.dimensions()));
  if (halves.size == from.dimensions()) return from.scalePixels(to, how);
  SkBitmap small;
  if (!small.tryAllocPixels(from.info().makeDimensions(halves.size))) return false;
  for (int y = 0, out = 0; y < from.height() && out < halves.size.height(); y++) out += halves.take(from.addr32(0, y), small.getAddr32(0, out));
  return small.pixmap().scalePixels(to, how);
}
