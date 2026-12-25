#include "nt_sk.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

#include "include/codec/SkBmpDecoder.h"
#include "include/codec/SkCodec.h"
#include "include/codec/SkGifDecoder.h"
#include "include/codec/SkIcoDecoder.h"
#include "include/codec/SkJpegDecoder.h"
#include "include/codec/SkPngDecoder.h"
#include "include/codec/SkWebpDecoder.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontArguments.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkImage.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRRect.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTypeface.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/encode/SkPngEncoder.h"
#ifdef __APPLE__
#include "include/ports/SkFontMgr_mac_ct.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

namespace {

// ---- fonts

struct Font {
  sk_sp<SkTypeface> face;
  bool bold, slanted;  // drawn by Skia, because the family has no such face
};

SkFontMgr *system_fonts() {
  static SkFontMgr *mgr = [] {
#ifdef __APPLE__
    return SkFontMgr_New_CoreText(nullptr).release();
#else
    return SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType()).release();
#endif
  }();
  return mgr;
}

template <class T>
struct Table {
  std::shared_mutex lock;
  std::unordered_map<uint32_t, std::shared_ptr<const T>> rows;
  uint32_t next = 1;
  std::shared_ptr<const T> get(uint32_t id) {
    std::shared_lock l(lock);
    auto r = rows.find(id);
    return r == rows.end() ? nullptr : r->second;
  }
  uint32_t add(T row) {
    std::unique_lock l(lock);
    rows.emplace(next, std::make_shared<const T>(std::move(row)));
    return next++;
  }
};
// Never destroyed, because threads may still draw while the process exits.
Table<Font> &fonts() { static auto *t = new Table<Font>; return *t; }

uint32_t number_of(sk_sp<SkTypeface> face, bool bold, bool slanted) {
  if (!face) return 0;
  static std::mutex lock;
  static auto *known = new std::unordered_map<uint64_t, uint32_t>;
  std::lock_guard l(lock);
  uint32_t &id = (*known)[uint64_t(face->uniqueID()) << 2 | uint64_t(bold) << 1 | uint64_t(slanted)];
  if (!id) id = fonts().add({std::move(face), bold, slanted});
  return id;
}
SkFontStyle font_style(uint32_t weight, float stretch, uint32_t slant) {
  // The nine widths of OS/2, by the percentages that CSS gives them.
  static constexpr float kWidths[] = {50, 62.5f, 75, 87.5f, 100, 112.5f, 125, 150, 200};
  int width = 1;
  for (int i = 1; i < 9; i++)
    if (std::fabs(kWidths[i] - stretch) < std::fabs(kWidths[width - 1] - stretch)) width = i + 1;
  return SkFontStyle(int(std::clamp(weight, 1u, 1000u)), width, slant == 1 ? SkFontStyle::kItalic_Slant : slant == 2 ? SkFontStyle::kOblique_Slant : SkFontStyle::kUpright_Slant);
}
// As FontCache::CreateFontPlatformData: bold from 600 on, when the face is lighter than that.
uint32_t with_style(sk_sp<SkTypeface> face, uint32_t weight, uint32_t slant) {
  if (!face) return 0;
  SkFontStyle has = face->fontStyle();
  bool bold = weight >= 600 && has.weight() < 600, slanted = slant != 0 && has.slant() == SkFontStyle::kUpright_Slant;
  return number_of(std::move(face), bold, slanted);
}
// The one place that decides how glyphs look, for measuring and for drawing.
SkFont sized(const Font &f, float size) {
  SkFont r(f.face, size, 1, f.slanted ? -0.25f : 0);
  // Without a pixel geometry this draws gray, but on macOS with the weight that LCD text has there,
  // which is what Chromium shows.
  r.setEdging(SkFont::Edging::kSubpixelAntiAlias);
  r.setHinting(SkFontHinting::kNone);
  r.setSubpixel(true);
  r.setEmbeddedBitmaps(false);
  r.setEmbolden(f.bold);
  return r;
}

// ---- images

struct Image { sk_sp<SkImage> image; };
Table<Image> &images() { static auto *t = new Table<Image>; return *t; }

SkImageInfo pixel_info(uint32_t w, uint32_t h) {
  static_assert(kN32_SkColorType == kRGBA_8888_SkColorType, "Skia's fast paths and the documented order must agree");
  static SkColorSpace *srgb = SkColorSpace::MakeSRGB().release();
  return SkImageInfo::Make(int(w), int(h), kN32_SkColorType, kPremul_SkAlphaType, sk_ref_sp(srgb));
}
bool fits(const uint8_t *p, size_t len, int64_t w, int64_t h, uint32_t stride) {
  constexpr int64_t kMax = 1 << 20;
  return uintptr_t(p) % 4 == 0 && w > 0 && h > 0 && w <= kMax && h <= kMax && stride >= w * 4 && stride % 4 == 0 &&
         len >= size_t(stride) * size_t(h - 1) + size_t(w) * 4;
}

// ---- display lists

// The numbers of engine/paint/ops.blood.
enum Op : uint32_t {
  kSave = 1, kRestore, kTransform, kClipRect, kClipRRect, kFillRect, kFillRRect, kFillDRRect, kGlyphs, kImage, kLayer, kLine,
  kBoxShadow, kClipPath, kFillPath, kStrokePath, kStrokeRect, kStrokeRRect, kClipInk, kOps
};
// Words of each operation. The ones that end in a path or in glyphs have at least this many.
constexpr uint32_t kWords[kOps] = {0, 0, 0, 6, 5, 13, 5, 13, 25, 3, 10, 6, 9, 17, 1, 2, 5, 6, 14, 5};
enum Verb : uint32_t { kMove, kLineTo, kQuad, kCubic, kClose, kRect, kRRect, kVerbs };
constexpr uint32_t kVerbWords[kVerbs] = {2, 2, 4, 6, 0, 4, 12};
constexpr SkBlendMode kBlends[] = {
    SkBlendMode::kSrcOver, SkBlendMode::kMultiply, SkBlendMode::kScreen, SkBlendMode::kOverlay, SkBlendMode::kDarken, SkBlendMode::kLighten,
    SkBlendMode::kColorDodge, SkBlendMode::kColorBurn, SkBlendMode::kHardLight, SkBlendMode::kSoftLight, SkBlendMode::kDifference,
    SkBlendMode::kExclusion, SkBlendMode::kHue, SkBlendMode::kSaturation, SkBlendMode::kColor, SkBlendMode::kLuminosity};

uint32_t word(const uint8_t *p, size_t i) { uint32_t v; memcpy(&v, p + i * 4, 4); return v; }
float number(const uint8_t *p, size_t i) { float v; memcpy(&v, p + i * 4, 4); return v; }

bool path_is_sound(const uint8_t *p, size_t i, size_t n) {
  while (i < n) {
    uint32_t v = word(p, i++);
    if (v >= kVerbs || kVerbWords[v] > n - i) return false;
    i += kVerbWords[v];
  }
  return true;
}
// Checks everything that drawing relies on, so that a bad list leaves no trace.
bool list_is_sound(const uint8_t *list, size_t words) {
  size_t depth = 0;
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    size_t n = head >> 8;
    if (op == 0 || op >= kOps || n > words - at) return false;
    const uint8_t *p = list + at * 4;
    bool open = op == kGlyphs || op == kClipInk || op == kClipPath || op == kFillPath || op == kStrokePath;
    if (open ? n < kWords[op] : n != kWords[op]) return false;
    switch (op) {
      case kSave: depth++; break;
      case kRestore: if (!depth--) return false; break;
      case kLayer: if (word(p, 1) >= std::size(kBlends)) return false; depth++; break;
      case kGlyphs: case kClipInk: if ((n - kWords[op]) % 3) return false; break;
      case kImage: if (word(p, 9) > 2) return false; break;
      case kFillPath: if (word(p, 1) > 2) return false; [[fallthrough]];
      case kClipPath: case kStrokePath: if (!path_is_sound(p, kWords[op], n)) return false; break;
      default: break;
    }
    at += n;
  }
  return true;
}

SkRect rect_at(const uint8_t *p, size_t i) { return SkRect::MakeXYWH(number(p, i), number(p, i + 1), number(p, i + 2), number(p, i + 3)); }
SkRRect rrect_at(const uint8_t *p, size_t i) {
  SkVector radii[4];
  memcpy(static_cast<void *>(radii), p + (i + 4) * 4, sizeof radii);
  SkRRect r;
  r.setRectRadii(rect_at(p, i), radii);
  return r;
}
SkPath path_at(const uint8_t *p, size_t i, size_t n, uint32_t rule) {
  SkPathBuilder b(rule == 1 ? SkPathFillType::kEvenOdd : rule == 2 ? SkPathFillType::kInverseWinding : SkPathFillType::kWinding);
  while (i < n) {
    uint32_t v = word(p, i++);
    float a[6];
    if (v < kClose) memcpy(a, p + i * 4, kVerbWords[v] * 4);
    switch (v) {
      case kMove: b.moveTo(a[0], a[1]); break;
      case kLineTo: b.lineTo(a[0], a[1]); break;
      case kQuad: b.quadTo(a[0], a[1], a[2], a[3]); break;
      case kCubic: b.cubicTo(a[0], a[1], a[2], a[3], a[4], a[5]); break;
      case kClose: b.close(); break;
      case kRect: b.addRect(rect_at(p, i), SkPathDirection::kCW, 0); break;
      default: b.addRRect(rrect_at(p, i), SkPathDirection::kCW, 0); break;
    }
    i += kVerbWords[v];
  }
  return b.detach();
}

SkPaint fill(uint32_t rgba) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(rgba >> 8 | rgba << 24);
  return p;
}
SkPaint stroke(float width, uint32_t rgba) {
  SkPaint p = fill(rgba);
  p.setStyle(SkPaint::kStroke_Style);
  p.setStrokeWidth(width);
  p.setStrokeMiter(4);
  return p;
}
SkPaint stroke_at(const uint8_t *p, size_t i) {  // width, on, off, cap, color
  SkPaint r = stroke(number(p, i), word(p, i + 4));
  if (word(p, i + 3)) r.setStrokeCap(SkPaint::kRound_Cap);
  if (float dash[] = {number(p, i + 1), number(p, i + 2)}; dash[1] > 0) r.setPathEffect(SkDashPathEffect::Make({dash, 2}, 0));
  return r;
}
SkClipOp clip_op(uint32_t flags) { return flags & 2 ? SkClipOp::kDifference : SkClipOp::kIntersect; }

// As FloatRoundedRect::OutsetForMarginOrShadow: small radii grow less than the spread, so that
// nearly square corners stay nearly square.
SkRRect spread_by(const SkRRect &r, float spread) {
  if (spread == 0) return r;
  SkVector radii[4];
  for (int i = 0; i < 4; i++) {
    radii[i] = r.radii(static_cast<SkRRect::Corner>(i));
    for (float *v : {&radii[i].fX, &radii[i].fY}) {
      float factor = 1;
      if (spread > 0 && *v < spread) factor = 1 + std::pow(*v / spread - 1, 3.f);
      *v = std::max(0.f, *v + spread * factor);
    }
  }
  SkRRect out;
  out.setRectRadii(r.rect().makeOutset(spread, spread), radii);
  return out;
}

struct Glyphs {
  std::vector<SkGlyphID> ids;
  std::vector<SkPoint> at;
};
const Glyphs &glyphs_at(const uint8_t *p, size_t i, size_t n) {
  thread_local Glyphs g;
  g.ids.clear();
  g.at.clear();
  for (; i < n; i += 3) {
    uint32_t id = word(p, i);
    if (id > 0xffff) continue;  // the marker of a missing variation
    g.ids.push_back(SkGlyphID(id));
    g.at.push_back({number(p, i + 1), number(p, i + 2)});
  }
  return g;
}
void draw_glyphs(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = fonts().get(word(p, 0));
  const Glyphs &g = glyphs_at(p, 3, n);
  if (f && !g.ids.empty()) canvas.drawGlyphs({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, {0, 0}, sized(*f, number(p, 1)), fill(word(p, 2)));
}
// As TextPainter::ClipDecorationLine: a line leaves room around the glyphs that it crosses.
void clip_ink(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = fonts().get(word(p, 0));
  const Glyphs &g = glyphs_at(p, 5, n);
  if (!f || g.ids.empty()) return;
  float top = number(p, 2), bottom = number(p, 3), reach = number(p, 4);
  std::vector<SkScalar> x = sized(*f, number(p, 1)).getIntercepts({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, top, bottom);
  for (size_t i = 0; i + 1 < x.size(); i += 2)
    canvas.clipRect({x[i] - reach, top - 1, x[i + 1] + reach, bottom + 1}, SkClipOp::kDifference, false);
}
void draw_image(SkCanvas &canvas, const uint8_t *p) {
  auto i = images().get(word(p, 0));
  if (!i) return;
  SkRect from = rect_at(p, 1), to = rect_at(p, 5);
  SkSamplingOptions how[] = {SkSamplingOptions(SkFilterMode::kNearest), SkSamplingOptions(SkFilterMode::kLinear),
                             SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNearest)};
  // Only a part of an image must not blend with the pixels around that part.
  bool whole = from.contains(SkRect::Make(i->image->bounds()));
  SkPaint paint = fill(0xff);
  canvas.drawImageRect(i->image.get(), from, to, how[word(p, 9)], &paint, whole ? SkCanvas::kFast_SrcRectConstraint : SkCanvas::kStrict_SrcRectConstraint);
}

void draw(SkCanvas &canvas, uint32_t op, const uint8_t *p, size_t n) {
  switch (op) {
    case kSave: canvas.save(); break;
    case kRestore: canvas.restore(); break;
    case kTransform:
      canvas.concat(SkMatrix::MakeAll(number(p, 0), number(p, 2), number(p, 4), number(p, 1), number(p, 3), number(p, 5), 0, 0, 1));
      break;
    case kClipRect: canvas.clipRect(rect_at(p, 0), clip_op(word(p, 4)), word(p, 4) & 1); break;
    case kClipRRect: canvas.clipRRect(rrect_at(p, 0), clip_op(word(p, 12)), word(p, 12) & 1); break;
    case kClipPath: canvas.clipPath(path_at(p, 1, n, 0), clip_op(word(p, 0)), word(p, 0) & 1); break;
    case kFillRect: canvas.drawRect(rect_at(p, 0), fill(word(p, 4))); break;
    case kFillRRect: canvas.drawRRect(rrect_at(p, 0), fill(word(p, 12))); break;
    case kFillDRRect: canvas.drawDRRect(rrect_at(p, 0), rrect_at(p, 12), fill(word(p, 24))); break;
    case kFillPath: canvas.drawPath(path_at(p, 2, n, word(p, 1)), fill(word(p, 0))); break;
    case kStrokePath: canvas.drawPath(path_at(p, 5, n, 0), stroke_at(p, 0)); break;
    case kStrokeRect: canvas.drawRect(rect_at(p, 0), stroke(number(p, 4), word(p, 5))); break;
    case kStrokeRRect: canvas.drawRRect(rrect_at(p, 0), stroke(number(p, 12), word(p, 13))); break;
    case kLine: canvas.drawLine(number(p, 0), number(p, 1), number(p, 2), number(p, 3), stroke_at(p, 4)); break;
    case kGlyphs: draw_glyphs(canvas, p, n); break;
    case kClipInk: clip_ink(canvas, p, n); break;
    case kImage: draw_image(canvas, p); break;
    case kLayer: {
      SkRect bounds = rect_at(p, 2);
      SkPaint paint;
      paint.setAlphaf(number(p, 0));
      paint.setBlendMode(kBlends[word(p, 1)]);
      canvas.saveLayer(&bounds, &paint);
      break;
    }
    case kBoxShadow: {
      SkPaint paint = fill(word(p, 16));
      if (float sigma = number(p, 14); sigma > 0) paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));
      canvas.drawRRect(spread_by(rrect_at(p, 0), number(p, 15)).makeOffset(number(p, 12), number(p, 13)), paint);
      break;
    }
  }
}

SkString string(const uint8_t *p, size_t n) { return SkString(reinterpret_cast<const char *>(p), n); }

// Counts everything, and keeps what fits.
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

}  // namespace

extern "C" {

uint32_t nt_sk_font_match(const uint8_t *family, size_t len, uint32_t weight, float stretch, uint32_t slant) {
  SkString name = string(family, len);
  SkFontStyle want = font_style(weight, stretch, slant);
  if (name.equals("system-ui")) return with_style(system_fonts()->legacyMakeTypeface(nullptr, want), weight, slant);
  // Some systems answer every name with something, so ask first whether the family exists.
  sk_sp<SkFontStyleSet> set = system_fonts()->matchFamily(name.c_str());
  if (!set || !set->count()) return 0;
  return with_style(set->matchStyle(want), weight, slant);
}
uint32_t nt_sk_font_fallback(uint32_t cp, uint32_t base, uint32_t weight, float stretch, uint32_t slant, float, int32_t emoji, const uint8_t *locale, size_t locale_len) {
  SkFontStyle want = font_style(weight, stretch, slant);
#ifdef __APPLE__
  constexpr const char *kEmoji = "Apple Color Emoji";
#else
  constexpr const char *kEmoji = "Noto Color Emoji";
#endif
  if (emoji) {
    sk_sp<SkTypeface> f = system_fonts()->matchFamilyStyle(kEmoji, SkFontStyle());
    if (f && f->unicharToGlyph(SkUnichar(cp))) return number_of(std::move(f), false, false);
  }
  SkString name, tag = string(locale, locale_len);
  if (auto b = fonts().get(base)) b->face->getFamilyName(&name);
  const char *tags[] = {tag.c_str()};
  return with_style(system_fonts()->matchFamilyStyleCharacter(name.isEmpty() ? nullptr : name.c_str(), want, tags, locale_len ? 1 : 0, SkUnichar(cp)), weight, slant);
}
uint32_t nt_sk_font_add(const uint8_t *p, size_t n) { return number_of(system_fonts()->makeFromData(SkData::MakeWithCopy(p, n)), false, false); }
uint32_t nt_sk_font_glyph(uint32_t font, uint32_t cp) {
  auto f = fonts().get(font);
  return f && cp <= 0x10ffff ? f->face->unicharToGlyph(SkUnichar(cp)) : 0;
}
void nt_sk_font_metrics(uint32_t font, float size, nt_sk_metrics *o) {
  *o = {};
  auto f = fonts().get(font);
  if (!f) return;
  SkFontMetrics m;
  SkFont s = sized(*f, size);
  s.getMetrics(&m);
  SkString family;
  f->face->getFamilyName(&family);
  // As SimpleFontData, which measures the glyph instead of trusting the font's table.
  float x = 0;
  if (SkGlyphID g = f->face->unicharToGlyph('x')) x = -s.getBounds(g, nullptr).fTop;
  *o = {-m.fAscent, m.fDescent, m.fLeading, x, m.fCapHeight, m.fUnderlinePosition, m.fUnderlineThickness, uint32_t(f->face->getUnitsPerEm()),
        family.equals("Times") || family.equals("Helvetica") || family.equals("Courier")};
}
void nt_sk_font_advances(uint32_t font, float size, const uint16_t *g, size_t n, float *o) {
  auto f = fonts().get(font);
  if (f && n) sized(*f, size).getWidths({g, n}, {o, n}); else std::fill_n(o, n, 0.f);
}
void nt_sk_font_bounds(uint32_t font, float size, const uint16_t *g, size_t n, nt_sk_rect *o) {
  static_assert(sizeof(nt_sk_rect) == sizeof(SkRect));
  auto f = fonts().get(font);
  if (f && n) sized(*f, size).getWidthsBounds({g, n}, {}, {reinterpret_cast<SkRect *>(o), n}, nullptr); else std::fill_n(o, n, nt_sk_rect{});
}
size_t nt_sk_font_axes(uint32_t font, nt_sk_axis *o, size_t cap) {
  using Axis = SkFontArguments::VariationPosition::Coordinate;
  static_assert(sizeof(nt_sk_axis) == sizeof(Axis));
  auto f = fonts().get(font);
  int n = f ? f->face->getVariationDesignPosition({reinterpret_cast<Axis *>(o), cap}) : 0;
  return n > 0 && size_t(n) <= cap ? size_t(n) : 0;
}
size_t nt_sk_font_table(uint32_t font, uint32_t tag, uint8_t *o, size_t cap) {
  auto f = fonts().get(font);
  if (!f) return 0;
  size_t n = f->face->getTableSize(tag);
  if (cap) f->face->getTableData(tag, 0, std::min(n, cap), o);
  return n;
}

int32_t nt_sk_image_add(const uint8_t *p, size_t n, nt_sk_image_info *o) {
  static constexpr SkCodecs::Decoder kDecoders[] = {
      SkPngDecoder::Decoder(), SkJpegDecoder::Decoder(), SkWebpDecoder::Decoder(),
      SkGifDecoder::Decoder(), SkBmpDecoder::Decoder(), SkIcoDecoder::Decoder()};
  *o = {};
  std::unique_ptr<SkCodec> codec = SkCodec::MakeFromData(SkData::MakeWithCopy(p, n), kDecoders);
  if (!codec) return 0;
  uint32_t frames = uint32_t(std::max(1, codec->getFrameCount()));
  sk_sp<SkImage> image = SkCodecs::DeferredImage(std::move(codec));
  if (!image) return 0;
  uint32_t w = uint32_t(image->width()), h = uint32_t(image->height());
  *o = {images().add({std::move(image)}), w, h, frames};
  return 1;
}
void nt_sk_image_drop(uint32_t id) {
  std::unique_lock l(images().lock);
  images().rows.erase(id);
}

int32_t nt_sk_replay(const uint8_t *list, size_t len, const nt_sk_tile *t, uint8_t *pixels, size_t pixels_len, uint32_t stride) {
  size_t words = len / 4;
  if (len % 4 || !(t->scale > 0) || !fits(pixels, pixels_len, t->w, t->h, stride) || !list_is_sound(list, words)) return 0;
  static std::once_flag once;
  std::call_once(once, SkGraphics::Init);
  // No pixel geometry, so text is never colored at its edges: Chromium on macOS does the same.
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry);
  // Pixels outside the tile's own size exist only as padding of the rows.
  std::unique_ptr<SkCanvas> canvas = SkCanvas::MakeRasterDirect(pixel_info(uint32_t(t->w), uint32_t(t->h)), pixels, stride, &props);
  if (!canvas) return 0;
  canvas->translate(SkIntToScalar(-t->x), SkIntToScalar(-t->y));
  canvas->scale(t->scale, t->scale);
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++);
    draw(*canvas, head & 0xff, list + at * 4, head >> 8);
    at += head >> 8;
  }
  canvas->restoreToCount(1);
  return 1;
}

size_t nt_sk_png(const uint8_t *p, size_t len, uint32_t w, uint32_t h, uint32_t stride, int32_t level, uint8_t *out, size_t cap) {
  if (!fits(p, len, w, h, stride)) return 0;
  SkPngEncoder::Options o;
  o.fZLibLevel = std::clamp(level, 0, 9);
  // One cheap filter instead of trying all five on every row: screenshots are mostly flat.
  o.fFilterFlags = SkPngEncoder::FilterFlag::kSub;
  Capped to(out, cap);
  return SkPngEncoder::Encode(&to, SkPixmap(pixel_info(w, h), p, stride), o) ? to.bytesWritten() : 0;
}

}  // extern "C"
