#include "nt_sk.h"

#include <cmath>
#include <cstring>
#include <mutex>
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
#include "include/core/SkColorFilter.h"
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
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/encode/SkJpegEncoder.h"
#include "include/encode/SkPngEncoder.h"
#ifdef __APPLE__
#include "include/ports/SkFontMgr_mac_ct.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

// Handles start with a mark, so that a wrong number in a display list is refused.
struct nt_sk_face { uint32_t mark; sk_sp<SkTypeface> tf; };
struct nt_sk_image { uint32_t mark; sk_sp<SkImage> image; uint32_t frames; };
struct nt_sk_blob { sk_sp<SkData> data; };

namespace {

constexpr uint32_t kFace = 0x6e744661, kImage = 0x6e74496d;

SkFontMgr *fonts() {
  static SkFontMgr *mgr = [] {
#ifdef __APPLE__
    return SkFontMgr_New_CoreText(nullptr).release();
#else
    return SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType()).release();
#endif
  }();
  return mgr;
}
nt_sk_face *face(sk_sp<SkTypeface> tf) { return tf ? new nt_sk_face{kFace, std::move(tf)} : nullptr; }
nt_sk_blob *blob(sk_sp<SkData> d) { return d ? new nt_sk_blob{std::move(d)} : nullptr; }
SkFontStyle style(int32_t weight, int32_t width, int32_t slant) {
  return SkFontStyle(weight, width, slant == 1 ? SkFontStyle::kItalic_Slant : slant == 2 ? SkFontStyle::kOblique_Slant : SkFontStyle::kUpright_Slant);
}
SkFont font(const nt_sk_face *f, float size, uint32_t flags, float scale_x = 1, float skew = 0) {
  SkFont r(f->tf, size, scale_x, skew);
  r.setEdging(static_cast<SkFont::Edging>(std::min(flags & 3, 2u)));
  r.setHinting(static_cast<SkFontHinting>(flags >> 2 & 3));
  r.setSubpixel(flags & NT_SK_SUBPIXEL);
  r.setEmbolden(flags & NT_SK_EMBOLDEN);
  r.setLinearMetrics(flags & NT_SK_LINEAR_METRICS);
  return r;
}
SkImageInfo pixel_info(uint32_t w, uint32_t h) {
  return SkImageInfo::Make(int(w), int(h), kN32_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
}
bool fits(size_t len, uint32_t w, uint32_t h, size_t stride) {
  constexpr uint32_t kMax = 1 << 20;
  return w && h && w <= kMax && h <= kMax && stride >= size_t(w) * 4 && stride % 4 == 0 && stride <= size_t(kMax) * 16 &&
         len >= stride * (h - 1) + size_t(w) * 4;
}

// Reads the words of one operation. Reading past the end clears `ok` and yields zeros.
class Reader {
 public:
  Reader(const uint8_t *p, size_t words) : p_(p), left_(words) {}
  bool ok = true;
  uint32_t u() {
    uint32_t v = 0;
    if (const uint8_t *q = take(1)) memcpy(&v, q, 4);
    return v;
  }
  float f() {
    float v = 0;
    if (const uint8_t *q = take(1)) memcpy(&v, q, 4);
    return v;
  }
  void floats(float *out, size_t n) {
    if (const uint8_t *q = take(n)) memcpy(out, q, n * 4); else memset(out, 0, n * 4);
  }
  SkRect rect() { float v[4]; floats(v, 4); return {v[0], v[1], v[2], v[3]}; }
  SkColor4f color() { float v[4]; floats(v, 4); return {v[0], v[1], v[2], v[3]}; }
  SkRRect rrect() {
    SkRect r = rect();
    SkVector radii[4];
    floats(reinterpret_cast<float *>(radii), 8);
    SkRRect rr;
    rr.setRectRadii(r, radii);
    return rr;
  }
  // Lends `n` words. The list may be unaligned only when the caller's buffer is.
  const uint8_t *take(size_t n) {
    if (n > left_) { ok = false; left_ = 0; return nullptr; }
    const uint8_t *q = p_;
    p_ += n * 4;
    left_ -= n;
    return q;
  }
  size_t left() const { return left_; }
 private:
  const uint8_t *p_;
  size_t left_;
};

SkTileMode tile(uint32_t t) { return static_cast<SkTileMode>(std::min(t, 3u)); }
SkBlendMode blend(uint32_t b) { return static_cast<SkBlendMode>(std::min(b, uint32_t(SkBlendMode::kLastMode))); }
SkSamplingOptions sampling(uint32_t s) {
  switch (s) {
    case 0: return SkSamplingOptions(SkFilterMode::kNearest);
    case 2: return SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
    case 3: return SkSamplingOptions(SkCubicResampler::Mitchell());
    default: return SkSamplingOptions(SkFilterMode::kLinear);
  }
}
SkMatrix matrix(Reader &r) {
  float v[9];
  r.floats(v, 9);
  return SkMatrix::MakeAll(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
}

class Player {
 public:
  Player(SkCanvas *canvas, const uint64_t *res, size_t nres) : canvas_(canvas), res_(res), nres_(nres) {}

  bool play(uint32_t op, Reader &r) {
    switch (op) {
      case NT_SK_SAVE: canvas_->save(); return true;
      case NT_SK_RESTORE:
        if (canvas_->getSaveCount() <= 2) return false;  // the caller's own state stays
        canvas_->restore();
        return true;
      case NT_SK_LAYER: return layer(r);
      case NT_SK_TRANSLATE: { float x = r.f(), y = r.f(); if (r.ok) canvas_->translate(x, y); return r.ok; }
      case NT_SK_CONCAT: {
        float m[16];
        r.floats(m, 16);
        if (r.ok) canvas_->concat(SkM44::ColMajor(m));
        return r.ok;
      }
      case NT_SK_CLIP_RECT: { uint32_t f = r.u(); SkRect b = r.rect(); if (r.ok) canvas_->clipRect(b, clip(f), f & 1); return r.ok; }
      case NT_SK_CLIP_RRECT: { uint32_t f = r.u(); SkRRect b = r.rrect(); if (r.ok) canvas_->clipRRect(b, clip(f), f & 1); return r.ok; }
      case NT_SK_CLIP_PATH: {
        uint32_t f = r.u();
        SkPath p;
        if (!path(r, p)) return false;
        canvas_->clipPath(p, clip(f), f & 1);
        return true;
      }
      case NT_SK_CLEAR: { SkColor4f c = r.color(); if (r.ok) canvas_->clear(c); return r.ok; }
      case NT_SK_FILL: {
        SkRect b = r.rect();
        SkColor4f c = r.color();
        if (r.ok) canvas_->drawRect(b, SkPaint(c, srgb()));
        return r.ok;
      }
      case NT_SK_RECT: { SkPaint p = paint(r); SkRect b = r.rect(); if (r.ok) canvas_->drawRect(b, p); return r.ok; }
      case NT_SK_RRECT: { SkPaint p = paint(r); SkRRect b = r.rrect(); if (r.ok) canvas_->drawRRect(b, p); return r.ok; }
      case NT_SK_DRRECT: { SkPaint p = paint(r); SkRRect a = r.rrect(), b = r.rrect(); if (r.ok) canvas_->drawDRRect(a, b, p); return r.ok; }
      case NT_SK_PATH: { SkPaint p = paint(r); SkPath q; if (!path(r, q)) return false; canvas_->drawPath(q, p); return true; }
      case NT_SK_LINE: { SkPaint p = paint(r); SkRect b = r.rect(); if (r.ok) canvas_->drawLine(b.fLeft, b.fTop, b.fRight, b.fBottom, p); return r.ok; }
      case NT_SK_GLYPHS: return glyphs(r);
      case NT_SK_IMAGE: {
        SkPaint p = paint(r);
        const nt_sk_image *i = image(r.u());
        SkSamplingOptions s = sampling(r.u());
        SkRect src = r.rect(), dst = r.rect();
        if (!r.ok || !i) return false;
        canvas_->drawImageRect(i->image.get(), src, dst, s, &p, SkCanvas::kStrict_SrcRectConstraint);
        return true;
      }
      case NT_SK_LINEAR: {
        SkPoint p[2];
        r.floats(reinterpret_cast<float *>(p), 4);
        return gradient(r, [&](const SkGradient &g, const SkMatrix &m) { return SkShaders::LinearGradient(p, g, &m); });
      }
      case NT_SK_RADIAL: {
        float v[6];
        r.floats(v, 6);
        return gradient(r, [&](const SkGradient &g, const SkMatrix &m) {
          if (v[0] == v[3] && v[1] == v[4] && v[2] == 0) return SkShaders::RadialGradient({v[3], v[4]}, v[5], g, &m);
          return SkShaders::TwoPointConicalGradient({v[0], v[1]}, v[2], {v[3], v[4]}, v[5], g, &m);
        });
      }
      case NT_SK_SWEEP: {
        float v[4];
        r.floats(v, 4);
        return gradient(r, [&](const SkGradient &g, const SkMatrix &m) { return SkShaders::SweepGradient({v[0], v[1]}, v[2], v[3], g, &m); });
      }
      case NT_SK_PATTERN: {
        const nt_sk_image *i = image(r.u());
        SkTileMode x = tile(r.u()), y = tile(r.u());
        SkSamplingOptions s = sampling(r.u());
        SkMatrix m = matrix(r);
        if (!r.ok || !i) return false;
        shader_ = i->image->makeShader(x, y, s, &m);
        return true;
      }
      case NT_SK_DASH: {
        float phase = r.f();
        uint32_t n = r.u();
        if (!r.ok || n > r.left() || n < 2 || n % 2) return false;
        std::vector<float> v(n);
        r.floats(v.data(), n);
        dash_ = SkDashPathEffect::Make({v.data(), v.size()}, phase);
        return true;
      }
      case NT_SK_FILTER_RESET: filter_ = nullptr; return true;
      case NT_SK_FILTER_BLUR: {
        float x = r.f(), y = r.f();
        uint32_t t = r.u();
        if (r.ok) filter_ = SkImageFilters::Blur(x, y, tile(t), filter_);
        return r.ok;
      }
      case NT_SK_FILTER_SHADOW: {
        float x = r.f(), y = r.f(), s = r.f();
        SkColor4f c = r.color();
        if (r.ok) filter_ = SkImageFilters::DropShadow(x, y, s, s, c, sk_ref_sp(srgb()), filter_);
        return r.ok;
      }
      case NT_SK_FILTER_MATRIX: {
        float m[20];
        r.floats(m, 20);
        if (r.ok) filter_ = SkImageFilters::ColorFilter(SkColorFilters::Matrix(m), filter_);
        return r.ok;
      }
      default: return false;
    }
  }

 private:
  static SkClipOp clip(uint32_t f) { return f & 2 ? SkClipOp::kDifference : SkClipOp::kIntersect; }
  static SkColorSpace *srgb() { static SkColorSpace *s = SkColorSpace::MakeSRGB().release(); return s; }

  template <class T>
  const T *resource(uint32_t i, uint32_t mark) {
    if (i >= nres_ || !res_[i] || res_[i] % alignof(T)) return nullptr;
    auto *p = reinterpret_cast<const T *>(uintptr_t(res_[i]));
    return p->mark == mark ? p : nullptr;
  }
  const nt_sk_image *image(uint32_t i) { return resource<nt_sk_image>(i, kImage); }

  SkPaint paint(Reader &r) {
    uint32_t f = r.u();
    SkColor4f c = r.color();
    float width = r.f(), miter = r.f(), sigma = r.f();
    SkPaint p(c, srgb());
    p.setAntiAlias(f & NT_SK_P_AA);
    p.setDither(f & NT_SK_P_DITHER);
    if (f & NT_SK_P_STROKE) {
      p.setStyle(SkPaint::kStroke_Style);
      p.setStrokeWidth(width);
      p.setStrokeMiter(miter);
      p.setStrokeCap(static_cast<SkPaint::Cap>(std::min(f >> 8 & 3, 2u)));
      p.setStrokeJoin(static_cast<SkPaint::Join>(std::min(f >> 10 & 3, 2u)));
    }
    p.setBlendMode(blend(f >> 16 & 0xff));
    if (f & NT_SK_P_SHADER) p.setShader(shader_);
    if (f & NT_SK_P_DASH) p.setPathEffect(dash_);
    if (f & NT_SK_P_FILTER) p.setImageFilter(filter_);
    if (sigma > 0) p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));
    return p;
  }

  bool layer(Reader &r) {
    uint32_t f = r.u();
    float alpha = r.f();
    uint32_t mode = r.u();
    SkRect b = r.rect();
    if (!r.ok) return false;
    SkPaint p;
    p.setAlphaf(alpha);
    p.setBlendMode(blend(mode));
    if (f & 2) p.setImageFilter(filter_);
    canvas_->saveLayer(SkCanvas::SaveLayerRec(f & 1 ? &b : nullptr, &p, f & 4 ? filter_.get() : nullptr, 0));
    return true;
  }

  bool path(Reader &r, SkPath &out) {
    uint32_t fill = r.u(), nverbs = r.u(), nfloats = r.u();
    if (!r.ok) return false;
    const uint8_t *verbs = r.take((size_t(nverbs) + 3) / 4);
    const uint8_t *points = r.take(nfloats);
    if (!r.ok) return false;
    static constexpr uint8_t kNeeds[] = {2, 2, 4, 5, 6, 0};
    SkPathBuilder b(fill == 1 ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
    size_t used = 0;
    for (uint32_t i = 0; i < nverbs; i++) {
      uint8_t v = verbs[i];
      if (v > 5 || kNeeds[v] > nfloats - used) return false;
      float a[6];
      memcpy(a, points + used * 4, kNeeds[v] * 4u);
      used += kNeeds[v];
      switch (v) {
        case 0: b.moveTo(a[0], a[1]); break;
        case 1: b.lineTo(a[0], a[1]); break;
        case 2: b.quadTo(a[0], a[1], a[2], a[3]); break;
        case 3: b.conicTo(a[0], a[1], a[2], a[3], a[4]); break;
        case 4: b.cubicTo(a[0], a[1], a[2], a[3], a[4], a[5]); break;
        case 5: b.close(); break;
      }
    }
    out = b.detach();
    return true;
  }

  bool glyphs(Reader &r) {
    SkPaint p = paint(r);
    const nt_sk_face *f = resource<nt_sk_face>(r.u(), kFace);
    float size = r.f(), skew = r.f(), scale_x = r.f();
    uint32_t flags = r.u(), n = r.u();
    if (!r.ok || !f || n > r.left()) return false;
    const uint8_t *ids = r.take((size_t(n) + 1) / 2), *at = r.take(size_t(n) * 2);
    if (!r.ok) return false;
    canvas_->drawGlyphs({reinterpret_cast<const SkGlyphID *>(ids), n}, {reinterpret_cast<const SkPoint *>(at), n}, {0, 0},
                        font(f, size, flags, scale_x, skew), p);
    return true;
  }

  template <class Make>
  bool gradient(Reader &r, Make make) {
    uint32_t t = r.u(), space = r.u(), hue = r.u();
    SkMatrix m = matrix(r);
    uint32_t n = r.u();
    if (!r.ok || !n || n > r.left() / 5) return false;
    std::vector<SkColor4f> colors(n);
    std::vector<float> at(n);
    r.floats(reinterpret_cast<float *>(colors.data()), size_t(n) * 4);
    r.floats(at.data(), n);
    using I = SkGradient::Interpolation;
    I how;
    how.fInPremul = space & 0x100 ? I::InPremul::kYes : I::InPremul::kNo;
    how.fColorSpace = static_cast<I::ColorSpace>(std::min(space & 0xff, uint32_t(I::ColorSpace::kLastColorSpace)));
    how.fHueMethod = static_cast<I::HueMethod>(std::min(hue, uint32_t(I::HueMethod::kLastHueMethod)));
    shader_ = make(SkGradient(SkGradient::Colors({colors.data(), n}, {at.data(), n}, tile(t)), how), m);
    return true;
  }

  SkCanvas *canvas_;
  const uint64_t *res_;
  size_t nres_;
  sk_sp<SkShader> shader_;
  sk_sp<SkPathEffect> dash_;
  sk_sp<SkImageFilter> filter_;
};

}  // namespace

extern "C" {

void nt_sk_init(void) {
  static std::once_flag once;
  std::call_once(once, [] { SkGraphics::Init(); fonts(); });
}
int32_t nt_sk_bgra(void) { return kN32_SkColorType == kBGRA_8888_SkColorType; }

nt_sk_face *nt_sk_face_match(const char *family, size_t len, int32_t weight, int32_t width, int32_t slant) {
  SkString name(family, len);
  if (!len) return face(fonts()->legacyMakeTypeface(nullptr, style(weight, width, slant)));
#ifndef __APPLE__
  // fontconfig answers every name with something, so ask first whether the family exists.
  sk_sp<SkFontStyleSet> set = fonts()->matchFamily(name.c_str());
  if (!set || !set->count()) return nullptr;
#endif
  return face(fonts()->matchFamilyStyle(name.c_str(), style(weight, width, slant)));
}
nt_sk_face *nt_sk_face_fallback(const char *family, size_t len, int32_t weight, int32_t width, int32_t slant, const char *lang, size_t lang_len, uint32_t cp) {
  SkString name(family, len), tag(lang, lang_len);
  const char *tags[] = {tag.c_str()};
  return face(fonts()->matchFamilyStyleCharacter(len ? name.c_str() : nullptr, style(weight, width, slant), tags, lang_len ? 1 : 0, SkUnichar(cp)));
}
nt_sk_face *nt_sk_face_bytes(const uint8_t *p, size_t n, int32_t index) { return face(fonts()->makeFromData(SkData::MakeWithCopy(p, n), index)); }
nt_sk_face *nt_sk_face_vary(const nt_sk_face *f, const nt_sk_axis *axes, size_t n) {
  static_assert(sizeof(nt_sk_axis) == sizeof(SkFontArguments::VariationPosition::Coordinate));
  SkFontArguments args;
  args.setVariationDesignPosition({reinterpret_cast<const SkFontArguments::VariationPosition::Coordinate *>(axes), int(n)});
  return face(f->tf->makeClone(args));
}
nt_sk_face *nt_sk_face_ref(const nt_sk_face *f) { return face(f->tf); }
void nt_sk_face_free(nt_sk_face *f) { if (f) { f->mark = 0; delete f; } }
uint32_t nt_sk_face_id(const nt_sk_face *f) { return f->tf->uniqueID(); }
uint32_t nt_sk_face_style(const nt_sk_face *f) {
  SkFontStyle s = f->tf->fontStyle();
  return uint32_t(s.weight()) | uint32_t(s.width()) << 16 | uint32_t(s.slant()) << 24;
}
nt_sk_blob *nt_sk_face_family(const nt_sk_face *f) {
  SkString name;
  f->tf->getFamilyName(&name);
  return blob(SkData::MakeWithCopy(name.c_str(), name.size()));
}
nt_sk_blob *nt_sk_face_table(const nt_sk_face *f, uint32_t tag) { return blob(f->tf->copyTableData(tag)); }
uint32_t nt_sk_face_glyph(const nt_sk_face *f, uint32_t cp) { return f->tf->unicharToGlyph(SkUnichar(cp)); }
void nt_sk_font_metrics(const nt_sk_face *f, float size, uint32_t flags, nt_sk_metrics *o) {
  SkFontMetrics m;
  font(f, size, flags).getMetrics(&m);
  *o = {m.fAscent, m.fDescent, m.fLeading, m.fXHeight, m.fCapHeight, m.fAvgCharWidth, m.fMaxCharWidth,
        m.fUnderlinePosition, m.fUnderlineThickness, m.fStrikeoutPosition, m.fStrikeoutThickness, uint32_t(f->tf->getUnitsPerEm())};
}
void nt_sk_advances(const nt_sk_face *f, float size, uint32_t flags, const uint16_t *g, size_t n, float *o) {
  if (n) font(f, size, flags).getWidths({g, n}, {o, n});
}
void nt_sk_glyph_bounds(const nt_sk_face *f, float size, uint32_t flags, const uint16_t *g, size_t n, nt_sk_rect *o) {
  static_assert(sizeof(nt_sk_rect) == sizeof(SkRect));
  if (n) font(f, size, flags).getWidthsBounds({g, n}, {}, {reinterpret_cast<SkRect *>(o), n}, nullptr);
}

nt_sk_image *nt_sk_image_decode(const uint8_t *p, size_t n) {
  static constexpr SkCodecs::Decoder kDecoders[] = {
      SkPngDecoder::Decoder(), SkJpegDecoder::Decoder(), SkWebpDecoder::Decoder(),
      SkGifDecoder::Decoder(), SkBmpDecoder::Decoder(), SkIcoDecoder::Decoder()};
  std::unique_ptr<SkCodec> codec = SkCodec::MakeFromData(SkData::MakeWithCopy(p, n), kDecoders);
  if (!codec) return nullptr;
  uint32_t frames = uint32_t(std::max(1, codec->getFrameCount()));
  sk_sp<SkImage> image = SkCodecs::DeferredImage(std::move(codec));
  return image ? new nt_sk_image{kImage, std::move(image), frames} : nullptr;
}
nt_sk_image *nt_sk_image_pixels(const uint8_t *p, size_t len, uint32_t w, uint32_t h, size_t stride) {
  if (!fits(len, w, h, stride)) return nullptr;
  sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(SkPixmap(pixel_info(w, h), p, stride));
  return image ? new nt_sk_image{kImage, std::move(image), 1} : nullptr;
}
nt_sk_image *nt_sk_image_ref(const nt_sk_image *i) { return new nt_sk_image{kImage, i->image, i->frames}; }
void nt_sk_image_free(nt_sk_image *i) { if (i) { i->mark = 0; delete i; } }
void nt_sk_image_describe(const nt_sk_image *i, nt_sk_image_info *o) {
  *o = {uint32_t(i->image->width()), uint32_t(i->image->height()), i->frames, i->image->isOpaque()};
}

nt_sk_blob *nt_sk_encode(const uint8_t *p, size_t len, uint32_t w, uint32_t h, size_t stride, uint32_t format, int32_t quality) {
  if (!fits(len, w, h, stride)) return nullptr;
  SkPixmap pm(pixel_info(w, h), p, stride);
  if (format == 0) {
    SkPngEncoder::Options o;
    o.fZLibLevel = std::clamp(quality, 0, 9);
    // One cheap filter instead of trying all five on every row: screenshots are mostly flat.
    o.fFilterFlags = SkPngEncoder::FilterFlag::kSub;
    return blob(SkPngEncoder::Encode(pm, o));
  }
  if (format == 1) {
    SkJpegEncoder::Options o;
    o.fQuality = std::clamp(quality, 0, 100);
    return blob(SkJpegEncoder::Encode(pm, o));
  }
  return nullptr;
}
const uint8_t *nt_sk_blob_data(const nt_sk_blob *b) { return b->data->bytes(); }
size_t nt_sk_blob_len(const nt_sk_blob *b) { return b->data->size(); }
void nt_sk_blob_free(nt_sk_blob *b) { delete b; }

int64_t nt_sk_replay(const uint8_t *list, size_t len, const uint64_t *res, size_t nres, uint8_t *pixels, size_t pixels_len,
                     uint32_t w, uint32_t h, size_t stride, float x, float y, float scale) {
  if (len % 4 || uintptr_t(list) % 4 || uintptr_t(pixels) % 4 || !fits(pixels_len, w, h, stride) || !(scale > 0)) return -1;
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry);
  std::unique_ptr<SkCanvas> canvas = SkCanvas::MakeRasterDirect(pixel_info(w, h), pixels, stride, &props);
  if (!canvas) return -1;
  canvas->save();
  canvas->scale(scale, scale);
  canvas->translate(-x, -y);
  Player player(canvas.get(), res, nres);
  size_t words = len / 4, at = 0;
  while (at < words) {
    uint32_t head;
    memcpy(&head, list + at * 4, 4);
    size_t size = head >> 8;
    if (!size || size > words - at) break;
    Reader r(list + at * 4 + 4, size - 1);
    if (!player.play(head & 0xff, r)) break;
    at += size;
  }
  canvas->restoreToCount(1);
  return at == words ? 0 : int64_t(at) + 1;
}

}  // extern "C"
