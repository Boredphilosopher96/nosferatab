// Scaling of images as Chromium's build of Skia does it.
//
// Chromium builds Skia with SK_ENABLE_LEGACY_SHADERCONTEXT, and a prebuilt Skia comes without it. The
// legacy code blends pixels with 4 bits of precision instead of floats, which changes most pixels of
// most scaled images by a few steps. So this is a port of it, from SkBitmapProcState.cpp and
// SkBitmapProcState_matrixProcs.cpp (Copyright 2011 Google Inc., BSD, see THIRD-PARTY-NOTICES.md). It
// works out the pixels for a part of the device, which Skia then only has to clip and blend.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "include/core/SkBitmap.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "nt_sk_image.h"

// Which side of a sixteenth a coordinate falls on depends on the last bit of these sums.
#pragma STDC FP_CONTRACT OFF

namespace {

int64_t fixed32(float v) { return int64_t(v * 4294967296.f); }  // the caller keeps v within bounds
int32_t fixed16(int64_t v) { return int32_t(v >> 16); }

struct Axis {
  float scale, offset;  // from device pixels, or to one per copy when copies repeat
  int size;
  bool repeats, blends;
  int32_t one() const { return repeats ? 65536 / size : 65536; }
  int64_t at(int device) const { return fixed32((float(device) + .5f) * scale + offset) - (int64_t(blends ? one() >> 1 : 1) << 16); }
  int pixel(int32_t f) const { return repeats ? int(uint32_t(f & 0xffff) * uint32_t(size) >> 16) : std::clamp(f >> 16, 0, size - 1); }
  uint32_t weight(int32_t f) const { return (repeats ? uint32_t(f & 0xffff) * uint32_t(size) >> 12 : uint32_t(f) >> 12) & 15; }
};
struct Pick { uint32_t first, second, weight; };
Pick pick(const Axis &a, int64_t f) {
  int32_t v = fixed16(std::clamp(f, int64_t(-32768) << 32, int64_t(32767) << 32));
  return {uint32_t(a.pixel(v)), uint32_t(a.pixel(int32_t(uint32_t(v) + uint32_t(a.one())))), a.weight(v)};
}

uint32_t blend(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t x, uint32_t y) {
  constexpr uint32_t kHalf = 0xff00ff;
  uint32_t xy = x * y, wa = 256 - 16 * y - 16 * x + xy, wb = 16 * x - xy, wc = 16 * y - xy;
  uint32_t low = (a & kHalf) * wa + (b & kHalf) * wb + (c & kHalf) * wc + (d & kHalf) * xy;
  uint32_t high = (a >> 8 & kHalf) * wa + (b >> 8 & kHalf) * wb + (c >> 8 & kHalf) * wc + (d >> 8 & kHalf) * xy;
  return (low >> 8 & kHalf) | (high & ~kHalf);
}

// The tiles in which cc's software raster draws a page: 256 pixels with a border of 1 on each side.
// Coordinates count from a tile's corner, and rounding shows where that is.
constexpr int kTile = 254;
int tile_of(int page) { return page <= 0 ? 0 : (page - 1) / kTile; }

// SkMipmap's filters: 1 1 over an even side and 1 2 1 over an odd one, without rounding.
struct Taps {
  int n;
  uint32_t weight[3];
  int shift;
};
Taps taps(int size) { return size == 1 ? Taps{1, {1, 0, 0}, 0} : size % 2 == 0 ? Taps{2, {1, 1, 0}, 1} : Taps{3, {1, 2, 1}, 2}; }
bool is_near(float a, float b, float room) { return std::fabs(a - b) <= room; }

}  // namespace

sk_sp<SkImage> sampled(const SkPixmap &from, const SkMatrix &to_device, const SkIRect &area, SkIPoint corner, SkEncodedOrigin turn, bool blends, bool repeats) {
  int w = from.width(), h = from.height();
  auto inverse = to_device.invert();
  if (!to_device.isScaleTranslate() || !inverse || w > 32767 || h > 32767 || area.isEmpty()) return nullptr;
  constexpr float kFar = 1 << 29;
  if (!SkRect::MakeLTRB(-kFar, -kFar, kFar, kFar).contains(inverse->mapRect(SkRect::MakeWH(32767, 32767)))) return nullptr;
  bool moves = to_device.isTranslate();
  if (!moves && !repeats) moves = is_near(to_device.getScaleX(), 1, 1.f / 32768) && is_near(to_device.getScaleY(), 1, 1.f / 32768);
  // Whole pixels are only copied, which all of Skia does alike.
  float tx = to_device.getTranslateX(), ty = to_device.getTranslateY();
  if (moves && is_near(tx, std::floor(tx + .5f), 1.f / 256) && is_near(ty, std::floor(ty + .5f), 1.f / 256)) return nullptr;
  if ((w | h) & ~0x3fff) blends = false;

  // Chromium turns a photo while it draws, so positions count along the sides that the file has.
  bool flips_x = turn == kTopRight_SkEncodedOrigin || turn == kBottomRight_SkEncodedOrigin || turn == kRightTop_SkEncodedOrigin || turn == kRightBottom_SkEncodedOrigin;
  bool flips_y = turn == kBottomRight_SkEncodedOrigin || turn == kBottomLeft_SkEncodedOrigin || turn == kRightBottom_SkEncodedOrigin || turn == kLeftBottom_SkEncodedOrigin;
  auto placed = [](Pick p, bool flips, int size) {
    if (flips) p.first = uint32_t(size - 1) - p.first, p.second = uint32_t(size - 1) - p.second;
    return p;
  };

  // How an axis maps in the tile that holds `at`, and the first pixel of that tile, both of the device.
  auto axis = [&](bool is_x, int at, int *start) {
    int to_page = is_x ? corner.x() : corner.y();
    *start = tile_of(at + to_page) * kTile - to_page;
    float scale = is_x ? to_device.getScaleX() : to_device.getScaleY(), offset = (is_x ? tx : ty) - float(*start);
    Axis a{1, -offset, is_x ? w : h, repeats, blends};
    if (!moves) a.scale = 1 / scale, a.offset = -offset * a.scale;
    if (is_x ? flips_x : flips_y) a.scale = -a.scale, a.offset = (offset + scale * float(a.size)) * -a.scale;
    if (repeats) {
      float one = 1.f / float(a.size);
      a.scale *= one, a.offset *= one;
    }
    return a;
  };

  SkBitmap out;
  if (!out.tryAllocPixels(pixel_info(area.width(), area.height()).makeAlphaType(from.alphaType()))) return nullptr;
  std::vector<Pick> columns(size_t(area.width()));
  // Legacy code works on this many pixels at a time.
  int most = blends ? 127 : 254;
  for (int x = area.left(); x < area.right();) {
    int start;
    Axis across = axis(true, x, &start);
    int end = std::min(area.right(), start + kTile + 1);
    // The pixels of the border on the left belong to the tile before, but this one starts with them.
    int first = std::max(area.left(), start);
    for (int run = first; run < end; run += most) {
      int count = std::min(end - run, most);
      int64_t f = across.at(run - start), step = fixed32(across.scale);
      if (!blends && !repeats && !SkEncodedOriginSwapsWidthHeight(turn) && fixed16(step) > 256) {
        // Inside the image it drops the lower halves.
        int64_t last = int64_t(fixed16(f)) + int64_t(fixed16(step)) * (count - 1);
        if (f >= 0 && fixed16(f) >> 16 < w - 1 && last >> 16 < w - 1) f &= ~int64_t(0xffff), step &= ~int64_t(0xffff);
      }
      for (int i = run; i < run + count; i++, f += step)
        if (i >= x) columns[size_t(i - area.left())] = placed(pick(across, f), flips_x, w);
    }
    x = end;
  }
  for (int y = area.top(); y < area.bottom(); y++) {
    uint32_t *to = out.getAddr32(0, y - area.top());
    int start;
    Axis down = axis(false, y, &start);
    Pick r = placed(pick(down, down.at(y - start)), flips_y, h);
    const uint32_t *upper = from.addr32(0, int(r.first)), *lower = from.addr32(0, int(r.second));
    if (!blends) {
      for (const Pick &c : columns) *to++ = upper[c.first];
      continue;
    }
    for (const Pick &c : columns) *to++ = blend(upper[c.first], upper[c.second], lower[c.first], lower[c.second], c.weight, r.weight);
  }
  out.setImmutable();
  return out.asImage();
}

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
