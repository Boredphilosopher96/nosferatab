// The bitmaps of canvas elements, after Blink's BaseRenderingContext2D, CanvasRenderingContext2DState
// and Path. A command list holds the calls of one context in order: nt.canvas writes it.
#include "nt_sk_canvas.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#endif

#include "include/core/SkBitmap.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/encode/SkJpegEncoder.h"
#include "include/encode/SkPngEncoder.h"
#include "nt_sk.h"
#include "nt_sk_gl.h"
#include "nt_sk_image.h"
#include "nt_sk_png.h"
#include "webp/encode.h"

namespace {

// The numbers of engine/canvas/ops.blood.
enum Op : uint32_t {
  kReset = 1, kSave, kRestore, kMatrix, kColor, kGradient, kPattern, kLine, kDash, kAlpha, kBlend, kShadow, kSmoothing,
  kClear, kFillRect, kStrokeRect, kFillPath, kStrokePath, kClip, kGlyphs, kImage, kPixels, kErase, kFilter, kFile, kOps
};
// Words of each operation. Those with an open end have at least this many.
constexpr uint32_t kWords[kOps] = {0, 0, 0, 0, 6, 2, 8, 9, 4, 1, 1, 1, 7, 1, 4, 4, 4, 1, 0, 1, 3, 9, 4, 0, 0, 8};
constexpr bool open_ended(uint32_t op) {
  return op == kColor || op == kGradient || op == kDash || op == kFillPath || op == kStrokePath || op == kClip || op == kGlyphs || op == kPixels || op == kFilter || op == kFile;
}
enum Verb : uint32_t { kMove, kLineTo, kQuad, kCubic, kClose, kRRect, kEllipse, kArcTo, kTransform, kConic, kVerbs };
constexpr uint32_t kVerbWords[kVerbs] = {2, 2, 4, 6, 0, 12, 7, 5, 6, 5};

// The parts of a filter, as nt.paint.canvas_filter writes them.
enum Part : uint32_t { kMatrixPart, kBlurPart, kShadowPart, kSlopePart, kStepsPart, kFadePart, kParts };
constexpr uint32_t kPartWords[kParts] = {20, 1, 4, 2, 2, 2};

// In the order of nt.canvas.BLENDS.
constexpr SkBlendMode kBlends[] = {
    SkBlendMode::kSrcOver, SkBlendMode::kSrcIn, SkBlendMode::kSrcOut, SkBlendMode::kSrcATop, SkBlendMode::kDstOver, SkBlendMode::kDstIn,
    SkBlendMode::kDstOut, SkBlendMode::kDstATop, SkBlendMode::kPlus, SkBlendMode::kSrc, SkBlendMode::kXor, SkBlendMode::kMultiply,
    SkBlendMode::kScreen, SkBlendMode::kOverlay, SkBlendMode::kDarken, SkBlendMode::kLighten, SkBlendMode::kColorDodge,
    SkBlendMode::kColorBurn, SkBlendMode::kHardLight, SkBlendMode::kSoftLight, SkBlendMode::kDifference, SkBlendMode::kExclusion,
    SkBlendMode::kHue, SkBlendMode::kSaturation, SkBlendMode::kColor, SkBlendMode::kLuminosity, SkBlendMode::kClear};

uint32_t word(const uint8_t *p, size_t i) { uint32_t v; memcpy(&v, p + i * 4, 4); return v; }
float number(const uint8_t *p, size_t i) { float v; memcpy(&v, p + i * 4, 4); return v; }
SkRect rect_at(const uint8_t *p, size_t i) { return SkRect::MakeXYWH(number(p, i), number(p, i + 1), number(p, i + 2), number(p, i + 3)); }
// Bits 1 and 2 of a format name one of these, bit 3 says that channels are half floats.
constexpr uint32_t kFloat = 8, kReadPremultiplied = 16;
sk_sp<SkColorSpace> space_of(uint32_t format) {
  switch (format >> 1 & 3) {
    case 0: return SkColorSpace::MakeSRGB();
    case 1: return SkColorSpace::MakeRGB(SkNamedTransferFn::kSRGB, SkNamedGamut::kDisplayP3);
    case 2: return SkColorSpace::MakeSRGBLinear();
    default: return SkColorSpace::MakeRGB(SkNamedTransferFn::kLinear, SkNamedGamut::kDisplayP3);
  }
}
SkImageInfo page_info(uint32_t w, uint32_t h, uint32_t format) {  // pixels as scripts have them
  return SkImageInfo::Make(int(w), int(h), format & kFloat ? kRGBA_F16_SkColorType : kRGBA_8888_SkColorType, kUnpremul_SkAlphaType, space_of(format));
}
SkColor4f color_at(const uint8_t *p, size_t i) { return {number(p, i), number(p, i + 1), number(p, i + 2), number(p, i + 3)}; }
// R G B A, red the highest. Alpha is a byte here, while Blink keeps the 0.3 that a page wrote. A byte
// stands for at most one number of two decimals, and pages write those far more often than others.
SkColor4f plain_color(uint32_t rgba) {
  static const auto *alphas = [] {
    auto *t = new float[256];
    for (int i = 0; i < 256; i++) {
      double two = std::floor(i / 2.55 + 0.5) / 100;
      t[i] = float(std::floor(two * 255 + 0.5) == i ? two : i / 255.0);
    }
    return t;
  }();
  auto part = [&](int shift) { return float(rgba >> shift & 255) / 255.f; };
  return {part(24), part(16), part(8), alphas[rgba & 255]};
}
SkMatrix matrix_at(const uint8_t *p, size_t i) {  // a b c d e f
  return SkMatrix::MakeAll(number(p, i), number(p, i + 2), number(p, i + 4), number(p, i + 1), number(p, i + 3), number(p, i + 5), 0, 0, 1);
}

struct Style {
  SkColor4f color = SkColors::kBlack;
  sk_sp<SkShader> shader;
  bool gradient = false, nothing = false;
};
struct State {
  Style fill, stroke;
  float width = 1, miter = 10, alpha = 1, dash_offset = 0;
  SkPaint::Cap cap = SkPaint::kButt_Cap;
  SkPaint::Join join = SkPaint::kMiter_Join;
  std::shared_ptr<const std::vector<float>> dash;  // shared, since a page can save long ones often. Null for none
  SkBlendMode blend = SkBlendMode::kSrcOver;
  SkColor4f shadow = SkColors::kTransparent;
  SkVector shadow_at = {0, 0};
  float shadow_sigma = 0;
  bool exact = false;  // floats all the way
  bool filters = false;  // `filter` is null for one that does nothing, which is drawn in a layer all the same
  sk_sp<SkImageFilter> filter;
  uint32_t smoothing = 1;  // 0 none, 1 low, 2 medium, 3 high
  bool shadows() const { return shadow.fA > 0 && (shadow_sigma > 0 || shadow_at.fX != 0 || shadow_at.fY != 0); }
};
// The bytes of all canvases of the process. A page chooses their number and sizes, so there is a limit,
// which leaves room for two of the largest. Past it a page gets no bitmap, as when Chromium finds no
// memory for one.
constexpr size_t kMostBytes = size_t(2) << 30;
struct Bytes {
  std::mutex lock;
  size_t all = 0;
  // Copies of a canvas that didn't change share their pixels, which count once. By the image's number.
  std::unordered_map<uint32_t, size_t> shared;
  bool take(size_t n) {
    std::lock_guard l(lock);
    if (n > kMostBytes - all) return false;
    all += n;
    return true;
  }
  void give(size_t n) {
    std::lock_guard l(lock);
    all -= n;
  }
  bool share(const SkImage &i) {
    std::lock_guard l(lock);
    size_t &users = shared[i.uniqueID()], n = users ? 0 : i.imageInfo().computeMinByteSize();
    if (n > kMostBytes - all) {
      shared.erase(i.uniqueID());
      return false;
    }
    users++;
    all += n;
    return true;
  }
  void unshare(const SkImage &i) {
    std::lock_guard l(lock);
    auto s = shared.find(i.uniqueID());
    if (--s->second) return;
    shared.erase(s);
    all -= i.imageInfo().computeMinByteSize();
  }
};
Bytes &bytes() { static auto *b = new Bytes; return *b; }

struct Canvas {
  Canvas() = default;
  Canvas(const Canvas &) = delete;
  ~Canvas() {
    if (still) bytes().unshare(*still); else bytes().give(info.computeMinByteSize());
  }
  std::recursive_mutex lock;  // a canvas can be drawn into itself
  SkImageInfo info;
  // Null for a copy, and until somebody needs the pixels. Before that `list` says how to draw them.
  sk_sp<SkSurface> surface;
  std::vector<uint8_t> list;
  bool encoded = false;  // while it had no pixels
  sk_sp<SkImage> now, pixels;  // dropped before drawing, or Skia would copy the pixels first
  std::optional<SkIRect> ink;  // of `now`: where its pixels are that aren't clear
  uint64_t used = 0;  // when `pixels` were asked for last
  sk_sp<SkImage> still;  // a copy, which has no surface
  bool opaque = false, floats = false;
  bool pale = false;  // `putImageData` wrote to it, which leaves its alpha even on a canvas without
  bool low_first = false, solid = false;  // the lowest row is the first; WebGL without alpha
  std::vector<State> states{State{}};
  // A copy of a canvas that becomes a file on another thread. What changes is guarded by the lock of `Files`.
  bool is_file = false, is_waiting = false;
  uint32_t file_kind = 0;
  float file_quality = 0;
  std::vector<uint8_t> file;
  void forget() {
    now = pixels = nullptr;
    ink.reset();
  }
};
struct Canvases {
  std::mutex lock;
  uint32_t last = 0;
  std::unordered_map<uint32_t, std::shared_ptr<Canvas>> rows;
};
Canvases &canvases() { static auto *t = new Canvases; return *t; }
// Images count up from 1, so the top bit is free.
uint32_t add(std::shared_ptr<Canvas> c) {
  std::lock_guard l(canvases().lock);
  uint32_t id;
  do id = ++canvases().last | 0x80000000u; while (canvases().rows.count(id));
  canvases().rows[id] = std::move(c);
  return id;
}
std::shared_ptr<Canvas> canvas_of(uint32_t id) {
  std::lock_guard l(canvases().lock);
  auto r = canvases().rows.find(id);
  return r == canvases().rows.end() ? nullptr : r->second;
}

// The smallest rectangle with all pixels that aren't clear. Most pictures have some near each edge, and then it ends early.
SkIRect ink_of(const SkPixmap &px) {
  const int w = px.width(), h = px.height();
  const auto row = [&](int y) { return static_cast<const uint32_t *>(px.addr(0, y)); };
  // Eight at a time, which compilers turn into two or one of their wide instructions.
  const auto first = [&](int y, int from, int to) {
    const uint32_t *p = row(y);
    int x = from;
    for (; x + 8 <= to; x += 8) {
      uint32_t any = 0;
      for (int i = 0; i < 8; i++) any |= p[x + i];
      if (any) break;
    }
    while (x < to && !p[x]) x++;
    return x;
  };
  const auto last = [&](int y, int from, int to) {  // one past it, or `from`
    const uint32_t *p = row(y);
    int x = to;
    for (; x - 8 >= from; x -= 8) {
      uint32_t any = 0;
      for (int i = 1; i <= 8; i++) any |= p[x - i];
      if (any) break;
    }
    while (x > from && !p[x - 1]) x--;
    return x;
  };
  int top = 0, bottom = h, left = w, right = 0;
  while (top < h && first(top, 0, w) == w) top++;
  if (top == h) return SkIRect::MakeEmpty();
  while (first(bottom - 1, 0, w) == w) bottom--;
  for (int y = top; y < bottom; y++) {
    left = first(y, 0, left);
    right = last(y, right, w);
  }
  return SkIRect::MakeLTRB(left, top, right, bottom);
}

// ---- checking

bool path_is_sound(const uint8_t *p, size_t i, size_t n) {
  while (i < n) {
    uint32_t v = word(p, i++);
    if (v >= kVerbs || kVerbWords[v] > n - i) return false;
    i += kVerbWords[v];
  }
  return true;
}
bool filter_is_sound(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n;) {
    uint32_t part = word(p, i++);
    if (part >= kParts || kPartWords[part] > n - i) return false;
    i += kPartWords[part];
  }
  return true;
}
bool list_is_sound(const uint8_t *list, size_t words) {
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    size_t n = head >> 8;
    if (op == 0 || op >= kOps || n > words - at) return false;
    const uint8_t *p = list + at * 4;
    if (open_ended(op) ? n < kWords[op] : n != kWords[op]) return false;
    switch (op) {
      case kGradient: if ((n - kWords[op]) % 5 || (word(p, 1) & ~4u) > 2) return false; break;
      case kPattern: if (word(p, 2) > 3) return false; break;
      case kLine: if (word(p, 1) > 2 || word(p, 2) > 2) return false; break;
      case kBlend: if (word(p, 0) >= std::size(kBlends)) return false; break;
      case kSmoothing: if (word(p, 0) > 3) return false; break;
      case kFillPath: case kClip: if (word(p, 0) > (op == kClip ? 3 : 1) || !path_is_sound(p, 1, n)) return false; break;
      case kStrokePath: if (!path_is_sound(p, 0, n)) return false; break;
      case kGlyphs: if ((n - kWords[op]) % 3) return false; break;
      case kFilter: if (!filter_is_sound(p, n)) return false; break;
      case kFile: if (!nt_sk_list_is_sound(p + 8 * 4, n - 8)) return false; break;
      case kPixels: {
        uint64_t w = word(p, 2) & 0xffffff, h = word(p, 3), each = word(p, 2) >> 24 & kFloat ? 2 : 1;
        if (w == 0 || h == 0 || w > 1 << 16 || h > 1 << 16 || w * h * each != n - 4) return false;
        break;
      }
      default: break;
    }
    at += n;
  }
  return true;
}

// ---- paths

bool nearly(float a, float b) { return std::fabs(a - b) <= SK_ScalarNearlyZero; }
// Path::AddEllipse. Not addOval, which starts a contour of its own, and in halves, since a whole turn
// draws nothing.
void add_ellipse(SkPathBuilder &b, float x, float y, float rx, float ry, float start, float end) {
  constexpr float kPi = 3.14159265358979323846f;
  SkRect oval = SkRect::MakeLTRB(x - rx, y - ry, x + rx, y + ry);
  float from = start * 180 / kPi, sweep = (end - start) * 180 / kPi;
  for (float half : {180.f, -180.f}) {
    if (!nearly(sweep, half * 2)) continue;
    b.arcTo(oval, from, half, false);
    b.arcTo(oval, from + half, half, false);
    return;
  }
  b.arcTo(oval, from, sweep, false);
}
SkPath path_at(const uint8_t *p, size_t i, size_t n, SkPathFillType rule) {
  SkPathBuilder b(rule);
  while (i < n) {
    uint32_t v = word(p, i++);
    float a[12];
    memcpy(a, p + i * 4, kVerbWords[v] * 4);
    switch (v) {
      case kMove: b.moveTo(a[0], a[1]); break;
      case kLineTo: b.lineTo(a[0], a[1]); break;
      case kQuad: b.quadTo(a[0], a[1], a[2], a[3]); break;
      case kCubic: b.cubicTo(a[0], a[1], a[2], a[3], a[4], a[5]); break;
      case kClose: b.close(); break;
      case kRRect: {
        SkVector radii[4];
        memcpy(static_cast<void *>(radii), a + 4, sizeof radii);
        SkRRect r;
        r.setRectRadii(SkRect::MakeXYWH(a[0], a[1], a[2], a[3]), radii);
        b.addRRect(r, SkPathDirection::kCW, 0);
        break;
      }
      case kEllipse:  // x y, radii, rotation, start and end
        if (a[4] == 0) {
          add_ellipse(b, a[0], a[1], a[2], a[3], a[5], a[6]);
        } else {
          SkMatrix m = SkMatrix::Translate(a[0], a[1]);
          m.preRotate(a[4] * 180 / 3.14159265358979323846f);
          if (auto back = m.invert()) {
            b.transform(*back);
            add_ellipse(b, 0, 0, a[2], a[3], a[5], a[6]);
            b.transform(m);
          }
        }
        break;
      case kConic: b.conicTo(a[0], a[1], a[2], a[3], a[4]); break;
      case kArcTo: b.arcTo({a[0], a[1]}, {a[2], a[3]}, a[4]); break;
      default: b.transform(matrix_at(p, i)); break;
    }
    i += kVerbWords[v];
  }
  return b.detach();
}

// Blink draws a path that is one circular arc as an arc, whose edges come out a little otherwise.
struct Arc { SkRect oval; float start, sweep; };
bool only_arc(const uint8_t *p, size_t i, size_t n, Arc *out) {
  if (n - i != 8 || word(p, i) != kEllipse || number(p, i + 3) != number(p, i + 4) || number(p, i + 5) != 0) return false;
  constexpr float kPi = 3.14159265358979323846f;
  float x = number(p, i + 1), y = number(p, i + 2), r = number(p, i + 3), from = number(p, i + 6), to = number(p, i + 7);
  *out = {SkRect::MakeLTRB(x - r, y - r, x + r, y + r), from * 180 / kPi, (to - from) * 180 / kPi};
  return true;
}

// The same for a path that is one line. Skia has a way of its own to draw such a line with dashes.
bool only_line(const uint8_t *p, size_t n) { return n == 6 && word(p, 0) == kMove && word(p, 3) == kLineTo; }

// ---- drawing

SkSamplingOptions sampling(uint32_t quality) {
  switch (quality) {
    case 0: return SkSamplingOptions(SkFilterMode::kNearest);
    case 1: return SkSamplingOptions(SkFilterMode::kLinear);
    case 2: return SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
    default: return SkSamplingOptions(SkCubicResampler::Mitchell());
  }
}
// An image or canvas for drawing it on a canvas. `picture_of` has 8-bit sRGB, which is less than some hold.
sk_sp<SkImage> full_picture(uint32_t id) {
  sk_sp<SkImage> i = id >> 31 ? nt_sk_canvas_image(id) : nullptr;
  return i && (i->colorType() == kRGBA_F16_SkColorType || (i->colorSpace() && !i->colorSpace()->isSRGB())) ? i : picture_of(id);
}
// How `drawImage` samples a canvas, or an image that it makes larger with the cubic filter. The cubic
// filter is only for making images larger, and smaller copies only for making them smaller.
SkSamplingOptions sampling_for(uint32_t quality, const SkMatrix &all) {
  if (quality < 2) return sampling(quality);
  float area = std::fabs(all.getScaleX() * all.getScaleY() - all.getSkewX() * all.getSkewY());
  return sampling(area < 1 ? 2 : quality == 2 || all.getMinScale() <= 1 ? 1 : quality);
}
// Which pixels of the canvas an image can change, when only the part `ink` of it isn't clear. Fabric.js draws each of
// its small shapes on a canvas of 256 by 256, turned. Skia would look at every one of those pixels.
//
// Nothing where that part doesn't say: the pixels must come out as without this, to the last bit. A clear one changes
// nothing in the usual modes. Skia works out each row by itself, and also each pixel, but only where it goes through
// its raster pipeline. Its older code counts on from the start of a row. The edges of a turned image get their soft
// pixels from its outline, which a clip can move by a hair, so there must be nothing on them.
std::optional<SkIRect> reach(const State &s, const SkIRect &ink, const SkMatrix &m, const SkRect &from, const SkRect &to, bool soft, const SkSamplingOptions &how) {
  switch (s.blend) {
    case SkBlendMode::kSrcOver: case SkBlendMode::kDstOver: case SkBlendMode::kSrcATop: case SkBlendMode::kDstOut: case SkBlendMode::kXor: case SkBlendMode::kPlus: break;
    default: return {};
  }
  if (s.shadows() || s.filters || how.useCubic || how.mipmap != SkMipmapMode::kNone || m.hasPerspective()) return {};
  if (ink.isEmpty()) return SkIRect::MakeEmpty();
  const SkRect part = SkRect::Make(ink).makeOutset(1, 1);  // as far as the filter reaches
  if (soft && !from.makeInset(1, 1).contains(part)) return {};
  const SkRect all = SkMatrix::Concat(m, SkMatrix::RectToRectOrIdentity(from, to)).mapRect(part).makeOutset(1, 1);
  if (!all.isFinite()) return {};
  SkIRect on = all.roundOut();
#if defined(__x86_64__)
  const bool whole_rows = m.isScaleTranslate();
#else
  const bool whole_rows = true;
#endif
  if (whole_rows) {
    on.fLeft = 0;
    on.fRight = 1 << 16;
  }
  return on;
}
// Smaller than this it isn't worth a look.
constexpr float kLeastReach = 64 * 32;
SkIRect canvas_ink(uint32_t id, const SkImage &image);

// which, kind, six numbers, then offset r g b a of every stop. Linear: x0 y0 x1 y1. Radial: x0 y0 r0
// x1 y1 r1. Conic: angle, x, y.
Style gradient_at(const uint8_t *p, size_t n) {
  using Mix = SkGradient::Interpolation;
  Style s;
  s.gradient = true;
  float v[6];
  memcpy(v, p + 8, sizeof v);
  std::vector<SkColor4f> colors;
  std::vector<float> at;
  for (size_t i = 8; i < n; i += 5) {
    if (i == 8 && number(p, i) > 0) { at.push_back(0); colors.push_back(color_at(p, i + 1)); }
    at.push_back(number(p, i));
    colors.push_back(color_at(p, i + 1));
  }
  if (!at.empty() && at.back() < 1) { at.push_back(1); colors.push_back(colors.back()); }
  uint32_t kind = word(p, 1) & 3;
  // As Blink does when a stop was written in one of the newer syntaxes.
  Mix mix{};
  if (word(p, 1) & 4) mix.fColorSpace = Mix::ColorSpace::kOKLab;
  // The standard has these draw nothing.
  s.nothing = at.empty() || (kind == 0 && v[0] == v[2] && v[1] == v[3]) || (kind == 1 && v[0] == v[3] && v[1] == v[4] && v[2] == v[5]);
  if (s.nothing) return s;
  SkGradient g({{colors.data(), colors.size()}, {at.data(), at.size()}, SkTileMode::kClamp}, mix);
  if (kind == 0) {
    SkPoint ends[] = {{v[0], v[1]}, {v[2], v[3]}};
    s.shader = SkShaders::LinearGradient(ends, g, nullptr);
  } else if (kind == 1) {
    s.shader = SkShaders::TwoPointConicalGradient({v[0], v[1]}, v[2], {v[3], v[4]}, v[5], g, nullptr);
  } else {
    // Blink counts from the top, a canvas from the right.
    SkMatrix turn = SkMatrix::RotateDeg(v[0] * 180 / 3.14159265358979323846f, {v[1], v[2]});
    s.shader = SkShaders::SweepGradient({v[1], v[2]}, 0, 360, g, &turn);
  }
  s.nothing = !s.shader;
  return s;
}
Style pattern_at(const uint8_t *p, uint32_t smoothing) {  // which, image, 1 repeats x + 2 repeats y, matrix
  Style s;
  sk_sp<SkImage> i = full_picture(word(p, 1));
  uint32_t repeat = word(p, 2);
  SkMatrix m = matrix_at(p, 3);
  if (i) s.shader = i->makeShader(repeat & 1 ? SkTileMode::kRepeat : SkTileMode::kDecal, repeat & 2 ? SkTileMode::kRepeat : SkTileMode::kDecal, sampling(std::min(smoothing, 1u)), &m);
  s.nothing = !s.shader;
  return s;
}
SkPaint paint_of(const State &s, const Style &style) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setDither(style.gradient);
  SkColor4f c = style.shader ? SkColors::kBlack : style.color;
  // As ScaleAlpha, in 8 bits.
  if (s.exact) c.fA *= s.alpha;
  else if (s.alpha != 1) c.fA = std::floor(std::floor(c.fA * 255 + 0.5f) * s.alpha + 0.5f) / 255;
  p.setColor4f(c);
  p.setShader(style.shader);
  p.setBlendMode(s.blend);
  return p;
}
SkPaint line_of(const State &s) {
  SkPaint p = paint_of(s, s.stroke);
  p.setStyle(SkPaint::kStroke_Style);
  p.setStrokeWidth(s.width);
  p.setStrokeCap(s.cap);
  p.setStrokeJoin(s.join);
  p.setStrokeMiter(s.miter);
  if (s.dash) p.setPathEffect(SkDashPathEffect::Make({s.dash->data(), s.dash->size()}, s.dash_offset));
  return p;
}
// FilterEffectBuilder::BuildFilterEffect with the effects' CreateImageFilter. FEComponentTransfer works with
// tables of 8 bits, and cuts off fractions.
sk_sp<SkImageFilter> filter_at(const uint8_t *p, size_t n) {
  sk_sp<SkImageFilter> f;
  for (size_t i = 0; i < n;) {
    uint32_t part = word(p, i++);
    float v[20];
    memcpy(v, p + i * 4, kPartWords[part] * 4);
    switch (part) {
      case kMatrixPart: f = SkImageFilters::ColorFilter(SkColorFilters::Matrix(v), std::move(f)); break;
      case kBlurPart: f = SkImageFilters::Blur(v[0], v[0], SkTileMode::kDecal, std::move(f)); break;
      case kShadowPart: f = SkImageFilters::DropShadow(v[0], v[1], v[2], v[2], plain_color(word(p, i + 3)), SkColorSpace::MakeSRGB(), std::move(f)); break;
      default: {
        uint8_t table[256];
        for (int k = 0; k < 256; k++) {
          double one = k / 255.0, x = part == kSlopePart ? v[0] * float(k) + 255 * v[1] : 255 * (v[0] + one * (double(v[1]) - v[0]));
          table[k] = uint8_t(std::clamp(x, 0.0, 255.0));
        }
        bool fade = part == kFadePart;
        const uint8_t *color = fade ? nullptr : table;
        f = SkImageFilters::ColorFilter(SkColorFilters::TableARGB(fade ? table : nullptr, color, color, color), std::move(f));
      }
    }
    i += kPartWords[part];
  }
  return f;
}

// Modes in which what is not drawn on changes too.
bool whole(SkBlendMode m) { return m == SkBlendMode::kSrcIn || m == SkBlendMode::kSrcOut || m == SkBlendMode::kDstIn || m == SkBlendMode::kDstATop; }

// A context without alpha stays solid in Chromium, whatever the mode takes away. Skia's surfaces don't see to that.
struct Solid {
  Canvas &c;
  ~Solid() {
    const SkBlendMode m = c.states.back().blend;
    if (!c.opaque || c.pale || !(whole(m) || m == SkBlendMode::kDstOut || m == SkBlendMode::kXor || m == SkBlendMode::kSrc)) return;
    c.surface->notifyContentWillChange(SkSurface::kRetain_ContentChangeMode);
    SkPixmap px;
    if (!c.surface->peekPixels(&px)) return;
    for (int y = 0; y < px.height(); y++) {
      if (c.floats) {
        auto *p = static_cast<uint64_t *>(px.writable_addr(0, y));
        for (int x = 0; x < px.width(); x++) p[x] = (p[x] & ~(uint64_t(0xffff) << 48)) | uint64_t(0x3c00) << 48;  // 1
      } else {
        auto *p = static_cast<uint32_t *>(px.writable_addr(0, y));
        for (int x = 0; x < px.width(); x++) p[x] |= 0xff000000;
      }
    }
  }
};
// Calls `draw(canvas, paint)` for the shadow and then for the shape itself.
template <class F>
void shape(Canvas &c, SkPaint paint, bool is_image, F draw) {
  Solid solid{c};
  SkCanvas &k = *c.surface->getCanvas();
  const State &s = c.states.back();
  SkMatrix m = k.getTotalMatrix();
  auto filtered = [&](sk_sp<SkImageFilter> f, SkBlendMode blend) {  // shadows of images, which can be see-through
    SkPaint layer;
    layer.setImageFilter(std::move(f));
    layer.setBlendMode(blend);
    k.save();
    k.resetMatrix();
    k.saveLayer(nullptr, &layer);
    k.setMatrix(m);
    paint.setBlendMode(SkBlendMode::kSrcOver);
    draw(k, paint);
    k.restore();
    k.restore();
  };
  auto shadow_filter = [&](bool alone) {
    float x = s.shadow_at.fX, y = s.shadow_at.fY, sigma = s.shadow_sigma;
    return alone ? SkImageFilters::DropShadowOnly(x, y, sigma, sigma, s.shadow, SkColorSpace::MakeSRGB(), nullptr)
                 : SkImageFilters::DropShadow(x, y, sigma, sigma, s.shadow, SkColorSpace::MakeSRGB(), nullptr);
  };
  if (s.filters) {  // CompositedDraw
    if (s.shadows()) filtered(SkImageFilters::Compose(shadow_filter(true), s.filter), s.blend);
    return filtered(s.filter, s.blend);
  }
  // An image and its shadow are one drawing only in the usual mode.
  if (whole(s.blend) || (s.shadows() && is_image && s.blend != SkBlendMode::kSrcOver && s.blend != SkBlendMode::kSrc)) {
    if (s.shadows()) filtered(shadow_filter(true), s.blend);
    SkPaint layer;
    layer.setBlendMode(s.blend);
    k.saveLayer(nullptr, &layer);
    paint.setBlendMode(SkBlendMode::kSrcOver);
    draw(k, paint);
    k.restore();
    return;
  }
  if (s.blend == SkBlendMode::kSrc) {
    k.clear(c.opaque ? SkColors::kBlack : SkColors::kTransparent);
    return draw(k, paint);  // without a shadow
  }
  if (s.shadows() && is_image) return filtered(shadow_filter(false), s.blend);
  if (s.shadows()) {  // as cc's DrawLooper
    SkPaint below = paint;
    if (!c.floats) below.setAlpha(paint.getAlpha());  // in 8 bits
    if (s.shadow_sigma > 0) below.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, s.shadow_sigma, false));
    below.setColorFilter(SkColorFilters::Blend(s.shadow, SkColorSpace::MakeSRGB(), SkBlendMode::kSrcIn));
    k.save();
    SkMatrix moved = m;
    moved.postTranslate(s.shadow_at.fX, s.shadow_at.fY);
    k.setMatrix(moved);
    draw(k, below);
    k.restore();
  }
  draw(k, paint);
}
constexpr size_t kMaxStates = 4096;

// Pixels of a new bitmap are clear, and leaving them alone saves the memory until something is drawn.
void reset(Canvas &c, bool is_new = false) {
  SkCanvas &k = *c.surface->getCanvas();
  k.restoreToCount(1);
  k.resetMatrix();
  k.save();  // so that a clip can be undone
  if (c.opaque || !is_new) k.clear(c.opaque ? SkColors::kBlack : SkColors::kTransparent);
  c.states.assign(1, State{});
}
std::shared_ptr<Canvas> blank(uint32_t w, uint32_t h, uint32_t format) {
  bool opaque = format & 1;
  // Blink's limits, though half as many pixels when they take twice the memory.
  if (w == 0 || h == 0 || w > 65535 || h > 65535 || uint64_t(w) * h * (format & kFloat ? 2 : 1) > 16384ull * 16384) return nullptr;
  auto c = std::make_shared<Canvas>();
  c->opaque = opaque;
  c->floats = format & kFloat;
  // In Skia's native order, which the older drawing code asks for. It rounds otherwise than the raster
  // pipeline, as in Chromium's canvases.
  SkImageInfo info = SkImageInfo::Make(int(w), int(h), c->floats ? kRGBA_F16_SkColorType : kN32_SkColorType, opaque ? kOpaque_SkAlphaType : kPremul_SkAlphaType, space_of(format));
  if (!bytes().take(info.computeMinByteSize())) return nullptr;
  c->info = info;
  return c;
}
void run(Canvas &c, uint32_t op, const uint8_t *p, size_t n) {
  SkCanvas &k = *c.surface->getCanvas();
  State &s = c.states.back();
  switch (op) {
    case kReset: reset(c); break;
    case kErase: {
      SkPixmap px;
      c.surface->notifyContentWillChange(SkSurface::kDiscard_ContentChangeMode);
      if (c.surface->peekPixels(&px)) px.erase(c.opaque ? SkColors::kBlack : SkColors::kTransparent);
      break;
    }
    case kSave: if (c.states.size() < kMaxStates) { c.states.push_back(State(s)); k.save(); } break;
    case kRestore: if (c.states.size() > 1) { c.states.pop_back(); k.restore(); } break;
    case kMatrix: k.setMatrix(matrix_at(p, 0)); break;
    case kColor: { Style &t = word(p, 0) ? s.stroke : s.fill; t = Style{}; t.color = n == 5 ? color_at(p, 1) : plain_color(word(p, 1)); break; }
    case kGradient: (word(p, 0) ? s.stroke : s.fill) = gradient_at(p, n); break;
    case kPattern: (word(p, 0) ? s.stroke : s.fill) = pattern_at(p, s.smoothing); break;
    case kLine:
      s.width = number(p, 0);
      s.cap = SkPaint::Cap(word(p, 1));
      s.join = word(p, 2) == 0 ? SkPaint::kMiter_Join : word(p, 2) == 1 ? SkPaint::kRound_Join : SkPaint::kBevel_Join;
      s.miter = number(p, 3);
      break;
    case kDash:
      s.dash_offset = number(p, 0);
      s.dash = nullptr;
      if (n > 1) {
        std::vector<float> dash(n - 1);
        memcpy(dash.data(), p + 4, (n - 1) * 4);
        s.dash = std::make_shared<const std::vector<float>>(std::move(dash));
      }
      break;
    case kAlpha: s.alpha = number(p, 0); s.exact = c.floats; break;
    case kBlend: s.blend = kBlends[word(p, 0)]; break;
    case kShadow: s.shadow = c.floats ? color_at(p, 0) : SkColor4f::FromColor(color_at(p, 0).toSkColor()); s.shadow_at = {number(p, 4), number(p, 5)}; s.shadow_sigma = number(p, 6); break;
    case kFilter: s.filters = n > 0; s.filter = filter_at(p, n); break;
    case kSmoothing: s.smoothing = word(p, 0); break;
    case kClear: {
      SkPaint e;
      if (c.opaque) e.setColor(SK_ColorBLACK); else e.setBlendMode(SkBlendMode::kClear);
      k.drawRect(rect_at(p, 0), e);
      break;
    }
    case kFillRect: if (!s.fill.nothing) shape(c, paint_of(s, s.fill), false, [&](SkCanvas &k, const SkPaint &q) { k.drawRect(rect_at(p, 0), q); }); break;
    case kStrokeRect:
      if (!s.stroke.nothing) shape(c, line_of(s), false, [&](SkCanvas &k, const SkPaint &q) {
        if (q.getPathEffect()) nt_sk_draw_stroke(k, SkPath::Rect(rect_at(p, 0)), q); else k.drawRect(rect_at(p, 0), q);
      });
      break;
    case kFillPath: {
      if (s.fill.nothing) break;
      if (Arc a; only_arc(p, 1, n, &a)) {
        shape(c, paint_of(s, s.fill), false, [&](SkCanvas &k, const SkPaint &q) { k.drawArc(a.oval, a.start, a.sweep, false, q); });
        break;
      }
      SkPath path = path_at(p, 1, n, word(p, 0) ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
      shape(c, paint_of(s, s.fill), false, [&](SkCanvas &k, const SkPaint &q) { k.drawPath(path, q); });
      break;
    }
    case kStrokePath: {
      if (s.stroke.nothing) break;
      if (Arc a; !s.dash && only_arc(p, 0, n, &a)) {
        shape(c, line_of(s), false, [&](SkCanvas &k, const SkPaint &q) { k.drawArc(a.oval, a.start, a.sweep, false, q); });
        break;
      }
      SkPath path = path_at(p, 0, n, SkPathFillType::kWinding);
      // A lone point has no line, not even round ends.
      if (path.getBounds().width() == 0 && path.getBounds().height() == 0) break;
      shape(c, line_of(s), false, [&](SkCanvas &k, const SkPaint &q) {
        if (only_line(p, n) && nt_sk_is_fine(k, path, q)) k.drawLine(number(p, 1), number(p, 2), number(p, 4), number(p, 5), q);
        else nt_sk_draw_stroke(k, path, q);
      });
      break;
    }
    case kClip:  // 1 for even-odd, 2 for hard edges
      k.clipPath(path_at(p, 1, n, word(p, 0) & 1 ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding), SkClipOp::kIntersect, !(word(p, 0) & 2));
      break;
    case kGlyphs: {  // 1 for an outline, font, size, then id x y of every glyph
      SkFont f;
      bool line = word(p, 0) != 0;
      if ((line ? s.stroke : s.fill).nothing || !nt_sk_glyph_font(word(p, 1), number(p, 2), &f)) break;
      std::vector<SkGlyphID> ids;
      std::vector<SkPoint> at;
      for (size_t i = 3; i < n; i += 3) {
        if (word(p, i) > 0xffff) continue;
        ids.push_back(SkGlyphID(word(p, i)));
        at.push_back({number(p, i + 1), number(p, i + 2)});
      }
      if (ids.empty()) break;
      SkPaint q = line ? line_of(s) : paint_of(s, s.fill);
      shape(c, q, false, [&](SkCanvas &k, const SkPaint &q) { k.drawGlyphs({ids.data(), ids.size()}, {at.data(), at.size()}, {0, 0}, f, q); });
      break;
    }
    case kImage: {
      c.forget();
      uint32_t id = word(p, 0);
      SkRect from = rect_at(p, 1), to = rect_at(p, 5);
      SkPaint q = paint_of(s, Style{});
      SkMatrix m = k.getTotalMatrix();
      // Whole pixels, unless the image is turned or thinner than one.
      if (m.isScaleTranslate() && std::fabs(to.width() * m.getScaleX()) >= 1 && std::fabs(to.height() * m.getScaleY()) >= 1) q.setAntiAlias(false);
      SkSamplingOptions how = sampling_for(s.smoothing, SkMatrix::Concat(m, SkMatrix::RectToRectOrIdentity(from, to)));
      if (is_canvas(id) || how.useCubic) {
        sk_sp<SkImage> i = full_picture(id);
        if (!i) break;
        const SkRect wide = m.mapRect(to);
        std::optional<SkIRect> on;
        // `putImageData` can leave clear pixels on a canvas that Skia takes for solid.
        if (is_canvas(id) && !c.floats && !i->isOpaque() && i->imageInfo().bytesPerPixel() == 4 && wide.width() * wide.height() > kLeastReach) on = reach(s, canvas_ink(id, *i), m, from, to, q.isAntiAlias(), how);
        if (on) {
          k.save();
          k.resetMatrix();
          k.clipIRect(*on);
          k.setMatrix(m);
        }
        shape(c, q, true, [&](SkCanvas &k, const SkPaint &q) { k.drawImageRect(i, from, to, how, &q, SkCanvas::kFast_SrcRectConstraint); });
        if (on) k.restore();
      } else {
        // Files are made smaller beforehand, as on a page.
        shape(c, q, true, [&](SkCanvas &k, const SkPaint &q) { draw_image(k, id, from, to, s.smoothing, &q); });
      }
      break;
    }
    case kFile: {  // SVGImage::DrawInternal
      c.forget();
      SkRect from = rect_at(p, 0), to = rect_at(p, 4);
      shape(c, paint_of(s, Style{}), true, [&](SkCanvas &k, const SkPaint &q) {
        SkAutoCanvasRestore back(&k, true);
        if (q.getAlphaf() != 1 || !q.isSrcOver()) k.saveLayer(&to, &q);
        k.clipRect(SkRect::Make(to.roundOut()));
        k.concat(SkMatrix::RectToRectOrIdentity(from, to));
        nt_sk_play(k, p + 8 * 4, n - 8);
      });
      break;
    }
    case kPixels: {  // x y w h, then R G B A that is not premultiplied
      SkImageInfo info = page_info(word(p, 2) & 0xffffff, word(p, 3), word(p, 2) >> 24);
      c.pale = true;
      c.surface->writePixels(SkPixmap(info, p + 16, info.minRowBytes()), int32_t(word(p, 0)), int32_t(word(p, 1)));
      break;
    }
  }
}

void run_list(Canvas &c, const uint8_t *list, size_t words) {
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++);
    run(c, head & 0xff, list + at * 4, head >> 8);
    at += head >> 8;
  }
}
// Pages make patterns on large canvases of their own, only to turn them into files. tldraw has 680 MB of
// them for a moment. So the pixels of a large canvas wait until somebody looks, while what was drawn is
// short. A list that names images, fonts or other canvases can't wait, as those may change.
constexpr size_t kMostWaiting = 4096, kLeastPixels = 256 * 256;
bool can_wait(const Canvas &c, const uint8_t *list, size_t len) {
  if (c.surface || c.still || len > kMostWaiting - c.list.size() || size_t(c.info.width()) * size_t(c.info.height()) < kLeastPixels) return false;
  for (size_t at = 0; at < len / 4;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    if (op == kPattern || op == kGlyphs || op == kImage || op == kPixels || op == kFile || op == kFilter) return false;
    at += head >> 8;
  }
  return true;
}
// Makes the pixels of a canvas that has none yet. False if there is no memory for them.
bool wake(Canvas &c) {
  if (c.surface) return true;
#ifdef __APPLE__
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry, 0.0f, 0.0f);
#else
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry, 0.2f, 1.2f);
#endif
  c.surface = SkSurfaces::Raster(c.info, &props);
  if (!c.surface) return false;
  reset(c, true);
  std::vector<uint8_t> list = std::move(c.list);
  c.list = {};
  run_list(c, list.data(), list.size() / 4);
  return true;
}

class Capped final : public SkWStream {
 public:
  Capped(uint8_t *out, size_t cap) : out_(out), cap_(cap) {}
  bool write(const void *p, size_t n) override {
    if (size_ < cap_) memcpy(out_ + size_, p, std::min(n, cap_ - size_));
    size_ += n;
    return true;
  }
  size_t bytesWritten() const override { return size_; }

 private:
  uint8_t *out_;
  size_t cap_, size_ = 0;
};

class Growing final : public SkWStream {
 public:
  explicit Growing(std::vector<uint8_t> &out) : out_(out) {}
  bool write(const void *p, size_t n) override {
    out_.insert(out_.end(), static_cast<const uint8_t *>(p), static_cast<const uint8_t *>(p) + n);
    return true;
  }
  size_t bytesWritten() const override { return out_.size(); }

 private:
  std::vector<uint8_t> &out_;
};

}  // namespace

// `image` is what `full_picture` gave for the canvas. A picture that somebody converted has the same clear pixels.
namespace {
SkIRect canvas_ink(uint32_t id, const SkImage &image) {
  const auto c = canvas_of(id);
  const SkIRect whole = SkIRect::MakeWH(image.width(), image.height());
  if (!c) return whole;
  std::lock_guard l(c->lock);
  if (!c->ink) {
    SkPixmap px;
    c->ink = image.peekPixels(&px) ? ink_of(px) : whole;
  }
  return *c->ink;
}
}  // namespace
sk_sp<SkImage> nt_sk_canvas_image(uint32_t id) {
  auto c = canvas_of(id);
  if (!c) return nullptr;
  std::lock_guard l(c->lock);
  if (c->still) return c->still;
  if (!wake(*c)) return nullptr;
  if (!c->now) c->now = c->surface->makeImageSnapshot();
  return c->now;
}

bool nt_sk_canvas_low_first(uint32_t id) {
  auto c = canvas_of(id);
  return c && c->low_first;
}
bool nt_sk_canvas_is_solid(uint32_t id) {
  auto c = canvas_of(id);
  return c && c->solid;
}
sk_sp<SkImage> nt_sk_canvas_pixels(uint32_t id) {
  auto c = canvas_of(id);
  sk_sp<SkImage> now = nt_sk_canvas_image(id);
  if (!now) return nullptr;
  std::lock_guard l(c->lock);
  if (!c->pixels) {
    const SkImageInfo info = pixel_info(now->width(), now->height()).makeAlphaType(now->alphaType());
    SkBitmap b;
    if (now->imageInfo() == info) return now;  // Most are like this. Skia copies them if someone still has them when they change
    if (!b.tryAllocPixels(info) || !now->readPixels(nullptr, b.pixmap(), 0, 0)) return nullptr;
    b.setImmutable();
    c->pixels = b.asImage();
  }
  c->used = nt_sk_now();
  return c->pixels;
}

static std::vector<std::shared_ptr<Canvas>> all_canvases() {
  std::vector<std::shared_ptr<Canvas>> all;
  std::lock_guard l(canvases().lock);
  for (auto &c : canvases().rows) all.push_back(c.second);
  return all;
}
size_t nt_sk_canvas_kept() {
  size_t sum = 0;
  for (auto &c : all_canvases()) {
    std::lock_guard l(c->lock);
    if (c->pixels) sum += c->pixels->imageInfo().computeMinByteSize();
  }
  return sum;
}
void nt_sk_canvas_rest(uint64_t now, uint64_t quiet_ns) {
  for (auto &c : all_canvases()) {
    // One that is in use isn't at rest.
    std::unique_lock l(c->lock, std::try_to_lock);
    if (l && now >= c->used && now - c->used >= quiet_ns) c->pixels = nullptr;
  }
}

extern "C" {

uint32_t nt_sk_canvas_open(uint32_t w, uint32_t h, uint32_t format) {
  auto c = blank(w, h, format);
  return c ? add(std::move(c)) : 0;
}
uint32_t nt_sk_canvas_copy(uint32_t id) {
  const bool low_first = nt_sk_canvas_low_first(id), solid = nt_sk_canvas_is_solid(id);
  sk_sp<SkImage> now = low_first ? nt_sk_canvas_image(id) : full_picture(id);
  if (!now || !bytes().share(*now)) return 0;
  auto c = std::make_shared<Canvas>();
  c->low_first = low_first;
  c->solid = solid;
  c->still = std::move(now);
  return add(std::move(c));
}
uint32_t nt_sk_canvas_keep(uint32_t w, uint32_t h, const uint8_t *rgba, size_t len) {
  if (w < 1 || h < 1 || w > 1 << 16 || h > 1 << 16 || len != uint64_t(w) * h * 4) return 0;
  const SkImageInfo info = SkImageInfo::Make(int(w), int(h), kRGBA_8888_SkColorType, kUnpremul_SkAlphaType, SkColorSpace::MakeSRGB());
  sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(SkPixmap(info, rgba, size_t(w) * 4));
  if (!image || !bytes().share(*image)) return 0;
  auto c = std::make_shared<Canvas>();
  c->still = std::move(image);
  return add(std::move(c));
}
uint32_t nt_sk_canvas_picture(const uint8_t *list, size_t len, const nt_sk_tile *tile) {
  if (tile->w <= 0 || tile->h <= 0 || tile->w > 1 << 14 || tile->h > 1 << 14) return 0;
  SkBitmap px;
  if (!px.tryAllocPixels(SkImageInfo::Make(tile->w, tile->h, kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB()))) return 0;
  px.eraseColor(SK_ColorTRANSPARENT);
  nt_sk_grid whole{};
  if (!nt_sk_replay(list, len, tile, 0, &whole, static_cast<uint8_t *>(px.getPixels()), px.computeByteSize(), uint32_t(px.rowBytes()))) return 0;
  px.setImmutable();
  auto c = std::make_shared<Canvas>();
  auto now = px.asImage();
  if (!now || !bytes().share(*now)) return 0;
  c->still = std::move(now);
  return add(std::move(c));
}
void nt_sk_canvas_close(uint32_t id) {
  std::shared_ptr<Canvas> last;  // freed after the lock
  std::lock_guard l(canvases().lock);
  if (auto r = canvases().rows.find(id); r != canvases().rows.end()) {
    last = std::move(r->second);
    canvases().rows.erase(r);
  }
}
uint32_t nt_sk_canvas_draw(uint32_t id, const uint8_t *list, size_t len) {
  size_t words = len / 4;
  auto c = canvas_of(id);
  if (!c || c->still || len % 4 || !list_is_sound(list, words)) return 0;
  {
    std::lock_guard l(c->lock);
    if (can_wait(*c, list, len)) {
      c->list.insert(c->list.end(), list, list + len);
    } else {
      if (!wake(*c)) return 0;
      c->forget();
      run_list(*c, list, words);
      c->forget();
    }
  }
  nt_sk_drew();
  uint32_t next = add(std::move(c));
  nt_sk_canvas_close(id);
  return next;
}
}  // extern "C"
uint32_t nt_sk_canvas_put(uint32_t id, const uint8_t *rgba, uint32_t w, uint32_t h, bool premultiplied, bool low_first, bool solid) {
  auto c = canvas_of(id);
  if (!c || c->still) return 0;
  {
    std::lock_guard l(c->lock);
    if (!wake(*c) || uint32_t(c->surface->width()) != w || uint32_t(c->surface->height()) != h) return 0;
    c->forget();
    c->low_first = low_first;
    c->solid = solid;
    SkPixmap to;
    if (!c->surface->peekPixels(&to)) return 0;
    const SkImageInfo row = SkImageInfo::Make(int(w), 1, kRGBA_8888_SkColorType, premultiplied ? kPremul_SkAlphaType : kUnpremul_SkAlphaType, c->surface->imageInfo().refColorSpace());
    for (uint32_t y = 0; y < h; y++) {
      SkPixmap line;
      if (!to.extractSubset(&line, SkIRect::MakeXYWH(0, int(low_first ? y : h - 1 - y), int(w), 1))) return 0;
      SkPixmap(row, rgba + size_t(y) * w * 4, size_t(w) * 4).readPixels(line);
    }
    c->surface->notifyContentWillChange(SkSurface::kRetain_ContentChangeMode);
  }
  nt_sk_drew();
  uint32_t next = add(std::move(c));
  nt_sk_canvas_close(id);
  return next;
}
extern "C" {
int32_t nt_sk_canvas_read(uint32_t id, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t format, uint8_t *out, size_t len) {
  auto c = canvas_of(id);
  uint64_t each = format & kFloat ? 8 : 4;
  if (!c || w == 0 || h == 0 || w > 1 << 16 || h > 1 << 16 || len != uint64_t(w) * h * each) return 0;
  std::lock_guard l(c->lock);
  if (!c->still && !wake(*c)) return 0;
  SkImageInfo info = page_info(w, h, format);
  if (format & kReadPremultiplied) info = info.makeAlphaType(kPremul_SkAlphaType);
  // The caller's memory can be new, and clearing what gets written anyway would cost as much as the pixels.
  const SkImageInfo &own = c->still ? c->still->imageInfo() : c->info;
  if (x < 0 || y < 0 || int64_t(x) + w > own.width() || int64_t(y) + h > own.height()) memset(out, 0, len);
  if (!(c->still ? c->still->readPixels(nullptr, info, out, w * each, x, y) : c->surface->readPixels(info, out, w * each, x, y))) memset(out, 0, len);
  return 1;
}
int32_t nt_sk_canvas_read_to(uint32_t id, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t format, uint64_t at, size_t len) {
  return at && nt_sk_canvas_read(id, x, y, w, h, format, reinterpret_cast<uint8_t *>(uintptr_t(at)), len);
}
uint32_t nt_sk_canvas_write(uint32_t id, uint64_t at, size_t len, uint32_t width, const int32_t *part, size_t numbers, uint32_t format) {
  auto c = canvas_of(id);
  if (!c || c->still || !at || numbers != 6 || part[0] < 0 || part[1] < 0 || part[2] < 1 || part[3] < 1) return 0;
  const size_t each = format & kFloat ? 8 : 4, stride = width * each;
  if (uint64_t(part[0]) + uint64_t(part[2]) > width || (uint64_t(part[1]) + uint64_t(part[3])) * stride > len) return 0;
  {
    std::lock_guard l(c->lock);
    if (!wake(*c)) return 0;
    c->forget();
    const auto *from = reinterpret_cast<const uint8_t *>(uintptr_t(at)) + size_t(part[1]) * stride + size_t(part[0]) * each;
    const int64_t x = int64_t(part[4]) + part[0], y = int64_t(part[5]) + part[1];
    c->pale = true;
    c->surface->writePixels(SkPixmap(page_info(uint32_t(part[2]), uint32_t(part[3]), format), from, stride), int(x), int(y));
  }
  nt_sk_drew();
  uint32_t next = add(std::move(c));
  nt_sk_canvas_close(id);
  return next;
}
// A WebP file, with the settings of SkWebpEncoder in Chromium. A quality of 100 keeps every pixel.
static bool encode_webp(SkWStream *to, const SkPixmap &px, float quality) {
  WebPConfig config;
  WebPPicture picture;
  if (px.width() > WEBP_MAX_DIMENSION || px.height() > WEBP_MAX_DIMENSION || !WebPConfigPreset(&config, WEBP_PRESET_DEFAULT, quality) || !WebPPictureInit(&picture)) return false;
  config.lossless = picture.use_argb = quality == 100;
  config.method = config.lossless ? 0 : 3;
  SkBitmap plain;
  if (!plain.tryAllocPixels(SkImageInfo::Make(px.dimensions(), kRGBA_8888_SkColorType, kUnpremul_SkAlphaType, SkColorSpace::MakeSRGB())) || !px.readPixels(plain.pixmap())) return false;
  picture.width = px.width();
  picture.height = px.height();
  picture.custom_ptr = to;
  picture.writer = [](const uint8_t *data, size_t size, const WebPPicture *p) { return int(static_cast<SkWStream *>(p->custom_ptr)->write(data, size)); };
  bool done = WebPPictureImportRGBA(&picture, static_cast<const uint8_t *>(plain.getPixels()), int(plain.rowBytes())) && WebPEncode(&config, &picture);
  WebPPictureFree(&picture);
  return done;
}
size_t nt_sk_webp(const uint8_t *pixels, size_t len, uint32_t w, uint32_t h, uint32_t quality, uint8_t *out, size_t cap) {
  if (!w || !h || w > WEBP_MAX_DIMENSION || h > WEBP_MAX_DIMENSION || len != size_t(w) * h * 4 || quality > 100) return 0;
  Capped to(out, cap);
  return encode_webp(&to, SkPixmap(SkImageInfo::Make(int(w), int(h), kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB()), pixels, size_t(w) * 4), float(quality)) ? to.bytesWritten() : 0;
}
}  // extern "C"
// Files that other threads make, each from a copy of its canvas, so that the page goes on meanwhile.
namespace {
bool file_of(SkPixmap px, bool floats, uint32_t kind, float quality, std::vector<uint8_t> &file) {
  Growing to(file);
  // 92 is what ImageEncoder takes when the page names no quality.
  if (kind == 1) {
    SkJpegEncoder::Options o;
    o.fQuality = quality >= 0 && quality <= 1 ? int(quality * 100 + 0.5f) : 92;
    o.fAlphaOption = SkJpegEncoder::AlphaOption::kBlendOnBlack;
    SkBitmap b;
    // 8 bits are too few for a space without a curve.
    sk_sp<SkColorSpace> curved = px.colorSpace() ? px.colorSpace()->makeSRGBGamma() : SkColorSpace::MakeSRGB();
    if ((floats || !SkColorSpace::Equals(curved.get(), px.colorSpace())) && b.tryAllocPixels(px.info().makeColorType(kN32_SkColorType).makeColorSpace(curved)) && px.readPixels(b.pixmap())) px = b.pixmap();
    return SkJpegEncoder::Encode(&to, px, o);
  }
  if (kind == 2) return encode_webp(&to, px, quality >= 0 && quality <= 1 ? quality * 100 : 80);
  if (nt_sk_png_of(px, file)) return true;
  file.clear();
  SkPngEncoder::Options o;
  o.fFilterFlags = SkPngEncoder::FilterFlag::kSub;
  o.fZLibLevel = 3;
  return SkPngEncoder::Encode(&to, px, o);
}
bool pixels_of(Canvas &c, SkPixmap &px) {
  if (!c.still && !wake(c)) return false;
  return c.surface ? c.surface->peekPixels(&px) : c.still->peekPixels(&px);
}
struct Files {
  std::mutex lock;
  std::condition_variable done;
  std::deque<std::shared_ptr<Canvas>> jobs;
  int threads = 0;
};
Files &files() { static auto *f = new Files; return *f; }
// None on a single processor. Counted before the sandbox closes.
const int kMostFileThreads = [] {
  int n = int(sysconf(_SC_NPROCESSORS_ONLN));
#ifdef __linux__
  cpu_set_t mine;
  if (!sched_getaffinity(0, sizeof mine, &mine)) n = CPU_COUNT(&mine);
#endif
  return std::clamp(n - 1, 0, 3);
}();
// The threads end when nothing is left to do.
void make_files() {
  Files &q = files();
  std::unique_lock hold(q.lock);
  while (!q.jobs.empty()) {
    std::shared_ptr<Canvas> c = std::move(q.jobs.front());
    q.jobs.pop_front();
    hold.unlock();
    std::vector<uint8_t> made;
    SkPixmap px;
    // Nobody waits for it when its page is gone.
    if (c.use_count() > 1 && pixels_of(*c, px) && !file_of(px, c->floats, c->file_kind, c->file_quality, made)) made.clear();
    c->surface = nullptr;
    hold.lock();
    c->file = std::move(made);
    c->is_waiting = false;
    q.done.notify_all();
  }
  q.threads--;
}
}  // namespace
extern "C" {
uint32_t nt_sk_canvas_encode_ahead(uint32_t id, uint32_t kind, float quality) {
  auto c = canvas_of(id);
  if (kMostFileThreads < 1 || !c || c->is_file || size_t(c->info.width()) * size_t(c->info.height()) < kLeastPixels) return 0;
  std::shared_ptr<Canvas> copy;
  {
    std::lock_guard l(c->lock);
    if (c->still) return 0;
    // One without pixels is drawn by the other thread, and stays without, the first time.
    if (!c->surface && !std::exchange(c->encoded, true)) {
      if (!bytes().take(c->info.computeMinByteSize())) return 0;
      copy = std::make_shared<Canvas>();
      copy->info = c->info;
      copy->list = c->list;
    } else {
      if (!wake(*c)) return 0;
      if (!c->now) c->now = c->surface->makeImageSnapshot();
      if (!c->now || !bytes().share(*c->now)) return 0;
      copy = std::make_shared<Canvas>();
      copy->info = c->info;
      copy->still = c->now;
    }
    copy->opaque = c->opaque;
    copy->floats = c->floats;
  }
  copy->is_file = copy->is_waiting = true;
  copy->file_kind = kind;
  copy->file_quality = quality;
  Files &q = files();
  {
    std::lock_guard l(q.lock);
    q.jobs.push_back(copy);
    if (q.threads < kMostFileThreads) {
      std::thread(make_files).detach();
      q.threads++;
    }
  }
  return add(std::move(copy));
}
size_t nt_sk_canvas_encode(uint32_t id, uint32_t kind, float quality, uint8_t *out, size_t cap) {
  // A file that didn't fit, for the next call, which brings enough room.
  static thread_local struct { uint32_t id, kind; float quality; std::vector<uint8_t> file; } large;
  std::vector<uint8_t> file = std::exchange(large.file, {});
  if (!file.empty() && large.id == id && large.kind == kind && large.quality == quality && file.size() <= cap) {
    memcpy(out, file.data(), file.size());
    return file.size();
  }
  file.clear();
  auto c = canvas_of(id);
  if (!c) return 0;
  if (c->is_file) {
    std::unique_lock hold(files().lock);
    files().done.wait(hold, [&] { return !c->is_waiting; });
    if (c->file.size() <= cap) memcpy(out, c->file.data(), c->file.size());
    return c->file.size();
  }
  std::lock_guard l(c->lock);
  struct Asleep {  // a file of a canvas without pixels takes them for that long, the first time
    Canvas *c = nullptr;
    std::vector<uint8_t> list;
    ~Asleep() {
      if (!c) return;
      c->surface = nullptr;
      c->states.assign(1, State{});
      c->list = std::move(list);
    }
  } asleep;
  if (!c->still && !c->surface && !std::exchange(c->encoded, true)) {
    asleep.c = c.get();
    asleep.list = c->list;
  }
  SkPixmap px;
  if (!pixels_of(*c, px) || !file_of(px, c->floats, kind, quality, file)) return 0;
  size_t size = file.size();
  if (size <= cap) memcpy(out, file.data(), size); else large = {id, kind, quality, std::move(file)};
  return size;
}
}  // extern "C"
// Pages ask about one shape for many points, such as each place of the mouse, or many shapes for one. So the last one
// stays built, unless it is long: then the question itself takes most of the time.
struct Asked {
  static constexpr size_t kLongest = 64 << 10;
  std::vector<uint8_t> words;  // the path, and what it was made with
  SkPath path;
  SkRect bounds;
  template <class F>
  bool contains(const uint8_t *with, size_t with_len, const uint8_t *from, size_t len, float x, float y, F make) {
    if (words.size() != with_len + len || memcmp(words.data(), with, with_len) || memcmp(words.data() + with_len, from, len)) {
      words.clear();
      path = make();
      bounds = path.getBounds();
      if (len <= kLongest) {
        words.insert(words.end(), with, with + with_len);
        words.insert(words.end(), from, from + len);
      }
    }
    // As the first thing that SkPath::contains does.
    const bool is = path.isInverseFillType() || (x >= bounds.fLeft && x <= bounds.fRight && y >= bounds.fTop && y <= bounds.fBottom) ? path.contains(x, y) : false;
    if (words.empty()) path = SkPath();
    return is;
  }
};
extern "C" {
int32_t nt_sk_canvas_hit(const uint8_t *path, size_t len, uint32_t rule, float x, float y) {
  if (len % 4) return 0;
  static thread_local Asked asked;
  const uint32_t with[] = {rule ? 1u : 0u, uint32_t(len)};
  return asked.contains(reinterpret_cast<const uint8_t *>(with), sizeof with, path, len, x, y, [&] {
    return path_is_sound(path, 0, len / 4) ? path_at(path, 0, len / 4, rule ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding) : SkPath();
  });
}
int32_t nt_sk_canvas_hit_line(const uint8_t *path, size_t len, const float *line, size_t numbers, const float *dash, size_t dashes, float x, float y) {
  if (numbers != 5 || len % 4 || !(line[1] >= 0 && line[1] <= 2) || !(line[2] >= 0 && line[2] <= 2)) return 0;
  std::vector<uint32_t> with(2 + numbers + dashes);
  with[0] = uint32_t(len);
  with[1] = uint32_t(dashes);
  memcpy(with.data() + 2, line, numbers * 4);
  if (dashes) memcpy(with.data() + 2 + numbers, dash, dashes * 4);
  static thread_local Asked asked;
  return asked.contains(reinterpret_cast<const uint8_t *>(with.data()), with.size() * 4, path, len, x, y, [&] {
    if (!path_is_sound(path, 0, len / 4)) return SkPath();
    State s;
    s.width = line[0];
    s.cap = SkPaint::Cap(int(line[1]));
    s.join = line[2] == 0 ? SkPaint::kMiter_Join : line[2] == 1 ? SkPaint::kRound_Join : SkPaint::kBevel_Join;
    s.miter = line[3];
    s.dash_offset = line[4];
    if (dashes) s.dash = std::make_shared<const std::vector<float>>(dash, dash + dashes);
    SkPathBuilder outline;
    SkPath shape = path_at(path, 0, len / 4, SkPathFillType::kWinding);
    SkPaint paint = line_of(s);
    float finest = std::min(nt_sk_finest(shape, paint), 1.f);
    if (!(finest > 0)) return SkPath();
    skpathutils::FillPathWithPaint(shape, paint, &outline, nullptr, SkMatrix::Scale(finest, finest));
    return outline.detach();
  });
}

namespace {
// The ink of the last font's glyphs, by the low bits of their ids. Finding the font again costs Skia far more
// than a glyph, and `measureText` asks with each text. Ids of fonts are never given out twice.
struct Inked {
  static constexpr size_t kGlyphs = 256;
  uint32_t font = 0;
  float size = 0;
  SkFont face;
  uint32_t ids[kGlyphs];
  SkRect bounds[kGlyphs];
  bool turn_to(uint32_t f, float s) {
    if (font == f && size == s && f) return true;
    font = 0;
    if (!nt_sk_glyph_font(f, s, &face)) return false;
    font = f;
    size = s;
    std::fill(std::begin(ids), std::end(ids), UINT32_MAX);
    return true;
  }
  const SkRect &at(uint32_t id) {
    size_t k = id % kGlyphs;
    if (ids[k] != id) {
      SkGlyphID g = SkGlyphID(id);
      face.getBounds({&g, 1}, {&bounds[k], 1}, nullptr);
      ids[k] = id;
    }
    return bounds[k];
  }
};
}  // namespace

void nt_sk_canvas_ink(const uint8_t *list, size_t len, float *out, size_t numbers) {
  SkRect all = SkRect::MakeEmpty();
  if (numbers == 4 && len % 4 == 0 && list_is_sound(list, len / 4)) {
    for (size_t at = 0; at < len / 4;) {
      uint32_t head = word(list, at++);
      size_t n = head >> 8;
      const uint8_t *p = list + at * 4;
      at += n;
      static thread_local auto inked = std::make_unique<Inked>();
      if ((head & 0xff) != kGlyphs || !inked->turn_to(word(p, 1), number(p, 2))) continue;
      for (size_t i = 3; i < n; i += 3) {
        uint32_t id = word(p, i);
        if (id > 0xffff) continue;
        if (const SkRect &r = inked->at(id); !r.isEmpty()) all.join(r.makeOffset(number(p, i + 1), number(p, i + 2)));
      }
    }
  }
  if (numbers == 4) memcpy(out, &all, sizeof all);
}

}  // extern "C"
