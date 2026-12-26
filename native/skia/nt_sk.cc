#include "nt_sk.h"
#include "nt_sk_canvas.h"
#include "nt_sk_image.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "include/core/SkBitmap.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontArguments.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontParameters.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/utils/SkNoDrawCanvas.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTypeface.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/encode/SkPngEncoder.h"
#include "include/pathops/SkPathOps.h"
#include "include/utils/SkNoDrawCanvas.h"
#ifdef __APPLE__
#include "include/ports/SkFontMgr_mac_ct.h"
#include "include/ports/SkTypeface_mac.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

namespace {

// ---- fonts

using Position = std::vector<SkFontArguments::VariationPosition::Coordinate>;
struct Font {
  sk_sp<SkTypeface> face;
  bool bold, slanted;  // drawn by Skia, because the family has no such face
  // A font that was moved along its axes has these in the table instead of a face.
  uint32_t base = 0;
  Position at = {};
};

SkFontMgr *system_fonts() {
  static SkFontMgr *mgr = [] {
#ifdef __APPLE__
    // Skia's manager begins by listing the families of its collection, only to number them. For all
    // installed fonts that takes 18 ms, so it gets a collection of one. Matching by name and falling
    // back ask the system either way.
    CFStringRef key = kCTFontFamilyNameAttribute, family = CFSTR("Helvetica");
    CFDictionaryRef named = CFDictionaryCreate(nullptr, reinterpret_cast<const void **>(&key), reinterpret_cast<const void **>(&family), 1,
                                               &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CTFontDescriptorRef one = CTFontDescriptorCreateWithAttributes(named);
    CFArrayRef all = CFArrayCreate(nullptr, reinterpret_cast<const void **>(&one), 1, &kCFTypeArrayCallBacks);
    CTFontCollectionRef collection = CTFontCollectionCreateWithFontDescriptors(all, nullptr);
    SkFontMgr *mgr = SkFontMgr_New_CoreText(collection).release();
    for (CFTypeRef r : {CFTypeRef(named), CFTypeRef(one), CFTypeRef(all), CFTypeRef(collection)}) CFRelease(r);
    return mgr;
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
  void drop(const std::vector<uint32_t> &ids) {
    std::unique_lock l(lock);
    for (uint32_t id : ids) rows.erase(id);
  }
};
// Never destroyed, because threads may still draw while the process exits.
Table<Font> &fonts() { static auto *t = new Table<Font>; return *t; }

// The numbers of typefaces, by their own id and how they are drawn.
struct Numbers {
  std::mutex lock;
  std::unordered_map<uint64_t, uint32_t> known;
};
Numbers &numbers() { static auto *n = new Numbers; return *n; }
uint32_t number_of(sk_sp<SkTypeface> face, bool bold, bool slanted) {
  if (!face) return 0;
  Numbers &n = numbers();
  std::lock_guard l(n.lock);
  uint32_t &id = n.known[uint64_t(face->uniqueID()) << 2 | uint64_t(bold) << 1 | uint64_t(slanted)];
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
// As FontCache::CreateFontPlatformData: drawn bolder above 500, when the face isn't bold itself.
uint32_t with_style(sk_sp<SkTypeface> face, uint32_t weight, uint32_t slant) {
  if (!face) return 0;
  SkFontStyle has = face->fontStyle();
  bool bold = weight > 500 && has.weight() < 600, slanted = slant != 0 && has.slant() == SkFontStyle::kUpright_Slant;
  return number_of(std::move(face), bold, slanted);
}
#ifdef __APPLE__
// MatchSystemUIFont in font_matcher_mac.mm.
sk_sp<SkTypeface> system_ui(uint32_t weight, float stretch, uint32_t slant) {
  constexpr CGFloat kSize = 16;  // nt_sk_font_tune sets the optical size.
  CTFontRef font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, kSize, nullptr);
  if (!font) return nullptr;
  CTFontSymbolicTraits traits = (slant ? kCTFontItalicTrait : 0) | (weight >= 600 ? kCTFontBoldTrait : 0);
  if (traits) {
    if (CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(font, kSize, nullptr, traits, traits)) {
      CFRelease(font);
      font = styled;
    }
  }
  if (weight != 400 || stretch != 100) {
    struct Wanted { uint32_t tag; double value, usual; } wanted[] = {{SkSetFourByteTag('w', 'g', 'h', 't'), double(weight), 400}, {SkSetFourByteTag('w', 'd', 't', 'h'), double(stretch), 100}};
    CFMutableDictionaryRef values = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef axes = CTFontCopyVariationAxes(font);
    for (Wanted &w : wanted) {
      for (CFIndex i = 0; axes && i < CFArrayGetCount(axes); i++) {
        auto axis = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(axes, i));
        auto number = [&](CFStringRef key) {
          double v = 0;
          auto n = static_cast<CFNumberRef>(CFDictionaryGetValue(axis, key));
          if (n) CFNumberGetValue(n, kCFNumberDoubleType, &v);
          return v;
        };
        if (uint32_t(number(kCTFontVariationAxisIdentifierKey)) != w.tag) continue;
        double low = number(kCTFontVariationAxisMinimumValueKey), high = number(kCTFontVariationAxisMaximumValueKey);
        if (low <= high) w.value = std::clamp(w.value, low, high);
      }
      if (w.value == w.usual) continue;
      int64_t tag = w.tag;
      CFNumberRef key = CFNumberCreate(nullptr, kCFNumberSInt64Type, &tag), value = CFNumberCreate(nullptr, kCFNumberDoubleType, &w.value);
      CFDictionarySetValue(values, key, value);
      CFRelease(key);
      CFRelease(value);
    }
    if (axes) CFRelease(axes);
    const void *names[] = {kCTFontVariationAttribute}, *entries[] = {values};
    CFDictionaryRef attributes = CFDictionaryCreate(nullptr, names, entries, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CTFontDescriptorRef wish = CTFontDescriptorCreateWithAttributes(attributes);
    if (CTFontRef varied = CTFontCreateCopyWithAttributes(font, kSize, nullptr, wish)) {
      CFRelease(font);
      font = varied;
    }
    CFRelease(wish);
    CFRelease(attributes);
    CFRelease(values);
  }
  sk_sp<SkTypeface> face = SkMakeTypefaceFromCTFont(font);
  CFRelease(font);
  return face;
}
#else
sk_sp<SkTypeface> system_ui(uint32_t weight, float stretch, uint32_t slant) {
  return system_fonts()->legacyMakeTypeface(nullptr, font_style(weight, stretch, slant));
}
#endif
// Fonts that were moved along their axes: their numbers, and the typefaces of those used last.
struct MovedFonts {
  struct Made { std::shared_ptr<const Font> font; uint64_t used; };
  std::mutex lock;
  std::unordered_map<std::string, uint32_t> known;  // the key starts with the number of the base
  std::unordered_map<uint32_t, Made> made;
  uint64_t now = 0;
  std::atomic<uint32_t> drops{0};  // changes when fonts go
};
MovedFonts &moved_fonts() { static auto *m = new MovedFonts; return *m; }
// Moving a font along its axes makes a new typeface each time, but equal positions must give equal numbers.
uint32_t moved(uint32_t base, Position at, bool bold, bool slanted) {
  std::string key(reinterpret_cast<const char *>(&base), sizeof base);
  key += char(bold << 1 | int(slanted));
  key.append(reinterpret_cast<const char *>(at.data()), at.size() * sizeof at[0]);
  MovedFonts &m = moved_fonts();
  std::lock_guard l(m.lock);
  uint32_t &id = m.known[key];
  if (!id) id = fonts().add({nullptr, bold, slanted, base, std::move(at)});
  return id;
}
// The font with this number, or null. An animation can move a font along its axes without end, so only
// this many of the typefaces stay, and others are made again.
constexpr size_t kMostMoved = 256;
std::shared_ptr<const Font> font_of(uint32_t id) {
  thread_local uint32_t last = 0;
  thread_local std::shared_ptr<const Font> last_font;
  thread_local uint32_t last_drops = 0;
  MovedFonts &all = moved_fonts();
  uint32_t drops = all.drops.load(std::memory_order_acquire);
  if (id && id == last && drops == last_drops) return last_font;
  auto f = fonts().get(id);
  if (!f || f->face) return f;
  std::shared_ptr<const Font> r;
  {
    std::lock_guard l(all.lock);
    if (auto m = all.made.find(id); m != all.made.end()) {
      m->second.used = ++all.now;
      r = m->second.font;
    }
  }
  if (!r) {
    auto base = fonts().get(f->base);
    if (!base || !base->face) return nullptr;
    sk_sp<SkTypeface> face = base->face->makeClone(SkFontArguments().setVariationDesignPosition({f->at.data(), int(f->at.size())}));
    std::lock_guard l(all.lock);
    MovedFonts::Made &m = all.made[id];
    if (!m.font) m.font = std::make_shared<const Font>(Font{face ? std::move(face) : base->face, f->bold, f->slanted, f->base, f->at});
    m.used = ++all.now;
    r = m.font;
    if (all.made.size() > kMostMoved) {
      auto oldest = all.made.begin();
      for (auto i = all.made.begin(); i != all.made.end(); ++i) if (i->second.used < oldest->second.used) oldest = i;
      all.made.erase(oldest);
    }
  }
  last = id;
  last_font = r;
  last_drops = drops;
  return r;
}
// The same font, drawn bolder or slanted.
uint32_t styled(const Font &f, bool bold, bool slanted) { return f.base ? moved(f.base, f.at, bold, slanted) : number_of(f.face, bold, slanted); }
// The system takes milliseconds to answer, so every answer is kept, also the ones that say no.
uint32_t match(const std::string &family, uint32_t weight, float stretch, uint32_t slant) {
  static std::shared_mutex lock;
  static auto *known = new std::unordered_map<std::string, uint32_t>;
  std::string key = family;
  key += '\0';
  for (uint32_t v : {weight, uint32_t(std::lround(stretch * 10)), slant}) key.append(reinterpret_cast<const char *>(&v), sizeof v);
  {
    std::shared_lock l(lock);
    if (auto k = known->find(key); k != known->end()) return k->second;
  }
  SkFontStyle want = font_style(weight, stretch, slant);
  uint32_t id = 0;
  if (family == "system-ui") {
    id = with_style(system_ui(weight, stretch, slant), weight, slant);
  } else if (sk_sp<SkFontStyleSet> set = system_fonts()->matchFamily(family.c_str()); set && set->count()) {
    // Some systems answer every name with something, but matchFamily tells whether the family exists.
    id = with_style(set->matchStyle(want), weight, slant);
  }
  std::unique_lock l(lock);
  known->emplace(std::move(key), id);
  return id;
}
// Loads of nt_sk_font_prepare that are under way. Never destroyed, like the tables.
struct Early {
  std::mutex lock;
  std::condition_variable done;
  int loading = 0;
};
Early &early() { static auto *e = new Early; return *e; }
// The files of web fonts with the faces made from them, and how many hold each.
struct WebFonts {
  struct Row { sk_sp<SkData> served; uint32_t font; size_t bytes; uint32_t uses; };
  std::mutex lock;
  std::unordered_multimap<size_t, Row> rows;  // by the hash of the file
  size_t all = 0;
  static size_t hash(const uint8_t *file, size_t n) { return std::hash<std::string_view>()({reinterpret_cast<const char *>(file), n}); }
};
// A process that was given this much takes no more.
constexpr size_t kMostWebFonts = size_t(1) << 30;
WebFonts &web_fonts() { static auto *w = new WebFonts; return *w; }
// The one place that decides how glyphs look, for measuring and for drawing.
SkFont sized(const Font &f, float size) {
  SkFont r(f.face, size, 1, f.slanted ? -0.25f : 0);
#ifdef __APPLE__
  // As font_platform_data_mac.mm. Without a pixel geometry this draws gray, but with the weight that
  // LCD text has. Skia calls that weight hinting here.
  r.setEdging(SkFont::Edging::kSubpixelAntiAlias);
  r.setHinting(SkFontHinting::kNormal);
#else
  r.setEdging(SkFont::Edging::kAntiAlias);
  r.setHinting(SkFontHinting::kNone);
#endif
  r.setSubpixel(true);
  r.setEmbeddedBitmaps(false);
  r.setEmbolden(f.bold);
  return r;
}

// ---- pixels

bool fits(const uint8_t *p, size_t len, int64_t w, int64_t h, uint32_t stride) {
  constexpr int64_t kMax = 1 << 20;
  return uintptr_t(p) % 4 == 0 && w > 0 && h > 0 && w <= kMax && h <= kMax && stride >= w * 4 && stride % 4 == 0 &&
         len >= size_t(stride) * size_t(h - 1) + size_t(w) * 4;
}

// ---- display lists

// The numbers of engine/paint/ops.blood.
enum Op : uint32_t {
  kSave = 1, kRestore, kTransform, kClipRect, kClipRRect, kFillRect, kFillRRect, kFillDRRect, kGlyphs, kImage, kLayer, kLine,
  kBoxShadow, kClipPath, kFillPath, kStrokePath, kStrokeRect, kStrokeRRect, kClipInk,
  kShadowPath, kShadowGlyphs, kGradient, kTransform3d, kFilterLayer, kShape, kBackdrop,
  kImageTiles = 40, kOps
};
// Words of each operation. The ones that end in a path or in glyphs have at least this many.
constexpr uint32_t kWords[kOps] = {0, 0, 0, 6, 5, 13, 5, 13, 25, 3, 10, 6, 9, 17, 1, 2, 5, 6, 14, 5, 5, 6, 28, 9, 6, 11, 17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 20};
enum Filter : uint32_t { kMatrix, kBlur, kDropShadow, kShadowOnly, kFilters };
constexpr uint32_t kFilterWords[kFilters] = {20, 1, 4, 4};
enum Verb : uint32_t { kMove, kLineTo, kQuad, kCubic, kClose, kRect, kRRect, kArc, kConic, kUnion, kOval, kVerbs };
constexpr uint32_t kVerbWords[kVerbs] = {2, 2, 4, 6, 0, 4, 12, 4, 5, 1, 4};
constexpr uint32_t kShapeSharp = 1, kShapeEvenOdd = 2, kShapeStroke = 4;
constexpr SkBlendMode kBlends[] = {
    SkBlendMode::kSrcOver, SkBlendMode::kMultiply, SkBlendMode::kScreen, SkBlendMode::kOverlay, SkBlendMode::kDarken, SkBlendMode::kLighten,
    SkBlendMode::kColorDodge, SkBlendMode::kColorBurn, SkBlendMode::kHardLight, SkBlendMode::kSoftLight, SkBlendMode::kDifference,
    SkBlendMode::kExclusion, SkBlendMode::kHue, SkBlendMode::kSaturation, SkBlendMode::kColor, SkBlendMode::kLuminosity,
    SkBlendMode::kPlus, SkBlendMode::kDstIn, SkBlendMode::kXor, SkBlendMode::kSrcOut};

using Mix = SkGradient::Interpolation;
// In the order of nt.css.ColorSpace. Mixing in a linear space does not depend on its primaries.
constexpr Mix::ColorSpace kSpaces[] = {
    Mix::ColorSpace::kSRGB, Mix::ColorSpace::kSRGBLinear, Mix::ColorSpace::kDisplayP3, Mix::ColorSpace::kSRGBLinear, Mix::ColorSpace::kA98RGB,
    Mix::ColorSpace::kProphotoRGB, Mix::ColorSpace::kRec2020, Mix::ColorSpace::kSRGBLinear, Mix::ColorSpace::kSRGBLinear, Mix::ColorSpace::kLab,
    Mix::ColorSpace::kOKLab, Mix::ColorSpace::kLCH, Mix::ColorSpace::kOKLCH, Mix::ColorSpace::kHSL, Mix::ColorSpace::kHWB};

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
bool filters_are_sound(const uint8_t *p, size_t i, size_t n) {
  while (i < n) {
    uint32_t f = word(p, i++);
    if (f >= kFilters || kFilterWords[f] > n - i) return false;
    i += kFilterWords[f];
  }
  return true;
}
// Checks everything that drawing relies on, so that a bad list leaves no trace. Tells whether it has a
// backdrop filter.
bool list_is_sound(const uint8_t *list, size_t words, bool &looks) {
  size_t depth = 0;
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    size_t n = head >> 8;
    if (op == 0 || op >= kOps || (op > kBackdrop && op < kImageTiles) || n > words - at) return false;
    const uint8_t *p = list + at * 4;
    bool open = op == kGlyphs || op == kClipInk || op == kClipPath || op == kFillPath || op == kStrokePath || op == kShadowPath || op == kShadowGlyphs ||
                op == kGradient || op == kFilterLayer || op == kShape || op == kBackdrop;
    if (open ? n < kWords[op] : n != kWords[op]) return false;
    switch (op) {
      case kSave: depth++; break;
      case kRestore: if (!depth--) return false; break;
      case kLayer: if (word(p, 1) >= std::size(kBlends)) return false; depth++; break;
      case kFilterLayer: if (word(p, 1) >= std::size(kBlends) || !filters_are_sound(p, 6, n)) return false; depth++; break;
      case kBackdrop: if (!filters_are_sound(p, 17, n)) return false; looks = true; break;
      case kGradient: if ((n - kWords[op]) % 5 || word(p, 18) > 2 || word(p, 20) >= std::size(kSpaces) || word(p, 21) > 3) return false; break;
      case kShadowPath: if (word(p, 4) > 2 || !path_is_sound(p, 5, n)) return false; break;
      case kGlyphs: case kClipInk: case kShadowGlyphs: if ((n - kWords[op]) % 3) return false; break;
      case kShape:
        if (word(p, 6) > 2 || word(p, 7) > 2 || word(p, 10) % 2 || word(p, 10) > n - kWords[op]) return false;
        if (!path_is_sound(p, kWords[op] + word(p, 10), n)) return false;
        break;
      case kImage: if (word(p, 9) > 2) return false; break;
      case kImageTiles: if (word(p, 1) > 2) return false; break;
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
  std::optional<SkPath> before;
  SkPathBuilder b(rule == 1 ? SkPathFillType::kEvenOdd : rule == 2 ? SkPathFillType::kInverseWinding : SkPathFillType::kWinding);
  while (i < n) {
    uint32_t v = word(p, i++);
    float a[6];
    if (v < kClose || v == kArc || v == kConic) memcpy(a, p + i * 4, kVerbWords[v] * 4);
    switch (v) {
      case kMove: b.moveTo(a[0], a[1]); break;
      case kLineTo: b.lineTo(a[0], a[1]); break;
      case kQuad: b.quadTo(a[0], a[1], a[2], a[3]); break;
      case kCubic: b.cubicTo(a[0], a[1], a[2], a[3], a[4], a[5]); break;
      case kArc: b.conicTo(a[0], a[1], a[2], a[3], SK_ScalarRoot2Over2); break;
      case kClose: b.close(); break;
      case kRect: b.addRect(rect_at(p, i), SkPathDirection::kCW, 0); break;
      case kOval: b.addOval(rect_at(p, i), SkPathDirection::kCW, 1); break;
      case kConic: b.conicTo(a[0], a[1], a[2], a[3], a[4]); break;
      case kUnion:
        if (before) before = ::Op(*before, b.detach(), kUnion_SkPathOp).value_or(SkPath());
        else before = b.detach();
        b.setFillType(number(p, i) == 1 ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
        break;
      default: b.addRRect(rrect_at(p, i), SkPathDirection::kCW, 0); break;
    }
    i += kVerbWords[v];
  }
  if (before) return ::Op(*before, b.detach(), kUnion_SkPathOp).value_or(SkPath());
  return b.detach();
}

// A list holds alpha as a byte, while Blink keeps the 0.3 that a page wrote. A byte stands for at most
// one number of two decimals, and pages write those far more often than others.
struct Alphas {
  float of[256];
  constexpr Alphas() : of() {
    for (int i = 0; i < 256; i++) of[i] = float(i) / 255;
    for (int n = 0; n <= 100; n++) of[(n * 255 + 50) / 100] = float(n) / 100;
  }
};
constexpr Alphas kAlphas;
SkColor4f color_of(uint32_t rgba) {
  SkColor4f c = SkColor4f::FromColor(rgba >> 8 | 0xff000000);
  c.fA = kAlphas.of[rgba & 0xff];
  return c;
}
SkPaint fill(uint32_t rgba) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor4f(color_of(rgba));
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
void draw_shape(SkCanvas &canvas, const uint8_t *p, size_t n) {
  uint32_t flags = word(p, 0), dashes = word(p, 10);
  size_t at = 11 + dashes;
  SkPath path = path_at(p, at, n, flags & kShapeEvenOdd ? 1 : 0);
  SkPaint paint;
  paint.setAntiAlias(!(flags & kShapeSharp));
  paint.setColor4f({number(p, 1), number(p, 2), number(p, 3), number(p, 4)});
  if (flags & kShapeStroke) {
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(number(p, 5));
    paint.setStrokeCap(static_cast<SkPaint::Cap>(word(p, 6)));
    paint.setStrokeJoin(static_cast<SkPaint::Join>(word(p, 7)));
    paint.setStrokeMiter(number(p, 8));
    if (dashes) {
      std::vector<float> dash(dashes);
      memcpy(dash.data(), p + 11 * 4, dashes * 4);
      paint.setPathEffect(SkDashPathEffect::Make({dash.data(), dash.size()}, number(p, 9)));
    }
  }
  // Skia has its own ways to draw these two, which Blink uses.
  bool alone = at < n && at + 1 + kVerbWords[word(p, at)] == n;
  SkMatrix m = canvas.getTotalMatrix();
  // Skia works out anew whether a path it has scaled is convex, and rounding can change the answer with
  // the place on the page. These shapes scale without a path.
  bool rounded = alone && (word(p, at) == kOval || word(p, at) == kRRect);
  if (rounded && !(flags & kShapeStroke) && m.isScaleTranslate()) {
    SkRRect r = word(p, at) == kOval ? SkRRect::MakeOval(rect_at(p, at + 1)) : rrect_at(p, at + 1);
    if (std::optional<SkRRect> there = r.transform(m)) {
      canvas.save();
      canvas.resetMatrix();
      if (there->isOval()) canvas.drawOval(there->rect(), paint);
      else canvas.drawRRect(*there, paint);
      canvas.restore();
      return;
    }
  }
  if (dashes) nt_sk_draw_stroke(canvas, path, paint);
  else if (alone && word(p, at) == kRect) canvas.drawRect(rect_at(p, at + 1), paint);
  else if (alone && word(p, at) == kOval) canvas.drawOval(rect_at(p, at + 1), paint);
  else nt_sk_draw_stroke(canvas, path, paint);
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

// The paint of glyphs. Chromium on Linux reads fonts with Fontations, which fills outlines with Skia's
// own rasterizer, and this Skia has only FreeType, whose edges differ by up to 25%. A path effect makes
// Skia fill the outline itself. Dashes do nothing to a filled shape, so nothing else changes, and every
// pixel is then the same as Chromium's.
SkPaint ink(uint32_t rgba) {
  SkPaint p = fill(rgba);
#ifndef __APPLE__
  static SkPathEffect *own = [] {
    static constexpr float kDash[] = {1, 1};
    return SkDashPathEffect::Make(kDash, 0).release();
  }();
  p.setPathEffect(sk_ref_sp(own));
#endif
  return p;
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
  auto f = font_of(word(p, 0));
  const Glyphs &g = glyphs_at(p, 3, n);
  if (f && !g.ids.empty()) canvas.drawGlyphs({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, {0, 0}, sized(*f, number(p, 1)), ink(word(p, 2)));
}
// As TextPainter::ClipDecorationLine: a line leaves room around the glyphs that it crosses.
void clip_ink(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = font_of(word(p, 0));
  const Glyphs &g = glyphs_at(p, 5, n);
  if (!f || g.ids.empty()) return;
  float top = number(p, 2), bottom = number(p, 3), reach = number(p, 4);
  std::vector<SkScalar> x = sized(*f, number(p, 1)).getIntercepts({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, top, bottom);
  for (size_t i = 0; i + 1 < x.size(); i += 2)
    canvas.clipRect({x[i] - reach, top - 1, x[i + 1] + reach, bottom + 1}, SkClipOp::kDifference, false);
}

SkPaint shadow(uint32_t rgba, float sigma, SkPaint (*base)(uint32_t) = fill) {
  SkPaint p = base(rgba);
  if (sigma > 0) p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));
  return p;
}
void draw_glyph_shadow(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = font_of(word(p, 0));
  const Glyphs &g = glyphs_at(p, 6, n);
  if (f && !g.ids.empty())
    canvas.drawGlyphs({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, {number(p, 3), number(p, 4)}, sized(*f, number(p, 1)), shadow(word(p, 2), number(p, 5), ink));
}
// As gradient.cc. `to` moves the geometry, which is relative to the tile's corner.
sk_sp<SkShader> gradient_at(const uint8_t *p, size_t n, SkMatrix to) {
  std::vector<SkColor4f> colors;
  std::vector<float> at;
  auto stop = [&](float offset, size_t i) {
    at.push_back(offset);
    colors.push_back({number(p, i + 1), number(p, i + 2), number(p, i + 3), number(p, i + 4)});
  };
  Mix mix{Mix::InPremul::kYes, kSpaces[word(p, 20)], static_cast<Mix::HueMethod>(word(p, 21))};
  // Blink repeats the outer stops at 0 and 1 itself, except along the longer ways around the hues.
  bool pad = mix.fHueMethod == Mix::HueMethod::kShorter;
  if (n < 33) return SkShaders::Color(SK_ColorTRANSPARENT);
  if (number(p, 28) > 0 && pad) stop(0, 28);
  for (size_t i = 28; i < n; i += 5) stop(number(p, i), i);
  if (at.back() < 1 && pad) stop(1, n - 5);
  SkGradient g({{colors.data(), colors.size()}, {at.data(), at.size()}, word(p, 19) ? SkTileMode::kRepeat : SkTileMode::kClamp}, mix);
  float v[6];
  memcpy(v, p + 22 * 4, sizeof v);
  switch (word(p, 18)) {
    case 0: {
      SkPoint ends[] = {{v[0], v[1]}, {v[2], v[3]}};
      return SkShaders::LinearGradient(ends, g, &to);
    }
    case 1:
      if (v[4] != 1) to.preScale(1, 1 / v[4], v[0], v[1]);
      return SkShaders::TwoPointConicalGradient({v[0], v[1]}, std::max(v[2], 0.f), {v[0], v[1]}, std::max(v[3], 0.f), g, &to);
    default:
      // Skia counts angles from the x axis, and CSS from the y axis.
      to.preRotate(v[2] - 90, v[0], v[1]);
      return SkShaders::SweepGradient({v[0], v[1]}, v[3], v[4], g, &to);
  }
}
void draw_gradient(SkCanvas &canvas, const uint8_t *p, size_t n) {
  SkRect tile = rect_at(p, 12);
  float step_x = number(p, 16), step_y = number(p, 17);
  SkPaint paint = fill(0xff);
  paint.setDither(true);
  if (step_x == 0 && step_y == 0) {
    paint.setShader(gradient_at(p, n, SkMatrix::Translate(tile.x(), tile.y())));
  } else {
    // As GeneratedImage::DrawPattern: one tile is recorded, with the space up to the next one.
    if (!(step_x > 0) || !(step_y > 0)) return;
    paint.setShader(gradient_at(p, n, SkMatrix::I()));
    SkPictureRecorder recorder;
    recorder.beginRecording(tile.width(), tile.height())->drawRect(SkRect::MakeWH(tile.width(), tile.height()), paint);
    SkMatrix to = SkMatrix::Translate(tile.x(), tile.y());
    SkRect repeats = SkRect::MakeWH(step_x, step_y);
    paint = fill(0xff);
    paint.setShader(recorder.finishRecordingAsPicture()->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat, SkFilterMode::kLinear, &to, &repeats));
  }
  // Without a shader, such as for a gradient of no length, there is nothing to draw.
  if (paint.getShader()) canvas.drawRRect(rrect_at(p, 0), paint);
}
// Skia blurs a round rectangle by making the smallest one that has the same corners and stretching it. With
// large corners that one has any number of pixels, for every tile again: a single shadow of 20,000 px took
// 1 GB and half a minute. From this many on only what the canvas shows is blurred.
constexpr float kMostCornerPx = 4 << 20;
// No sigma is wider in SkBlurMaskFilterImpl.
constexpr float kWidestMask = 128;
// Even a small one takes milliseconds when its blur is wide, so after this many in a tile, others with at least
// this sigma are drawn in the quick way too. That one differs by up to 2 of 255.
constexpr uint32_t kMostWide = 32;
constexpr float kWide = 48;
// Those of the tile, by a hash. Skia keeps the last ones, so the same shadow again costs little.
thread_local std::unordered_set<uint64_t> wide_shadows;
bool is_one_too_many(const SkRRect &shape, const SkMatrix &m, float sigma) {
  float v[12 + 9 + 1];
  shape.writeToMemory(v);
  m.get9(v + 12);
  v[21] = sigma;
  uint64_t hash = std::hash<std::string_view>()({reinterpret_cast<const char *>(v), sizeof v});
  if (wide_shadows.contains(hash)) return false;
  if (wide_shadows.size() >= kMostWide) return true;
  wide_shadows.insert(hash);
  return false;
}
// Draws the shadow of `shape` if it is such a one.
bool draw_large_shadow(SkCanvas &canvas, const SkRRect &shape, const SkPaint &paint, float sigma) {
  SkMatrix m = canvas.getTotalMatrix();
  if (!(sigma > 0) || m.hasPerspective()) return false;
  sigma = std::min(m.mapRadius(sigma), kWidestMask);
  float across = 6 * sigma + 3, down = across;
  auto wide = [&](SkRRect::Corner a, SkRRect::Corner b) { return std::max(shape.radii(a).fX, shape.radii(b).fX); };
  auto high = [&](SkRRect::Corner a, SkRRect::Corner b) { return std::max(shape.radii(a).fY, shape.radii(b).fY); };
  float scale = m.getMaxScale();
  across += scale * (wide(SkRRect::kUpperLeft_Corner, SkRRect::kLowerLeft_Corner) + wide(SkRRect::kUpperRight_Corner, SkRRect::kLowerRight_Corner));
  down += scale * (high(SkRRect::kUpperLeft_Corner, SkRRect::kUpperRight_Corner) + high(SkRRect::kLowerLeft_Corner, SkRRect::kLowerRight_Corner));
  if (across * down <= kMostCornerPx && (sigma < kWide || !is_one_too_many(shape, m, sigma))) return false;
  SkIRect seen = canvas.getDeviceClipBounds();
  SkRect all = m.mapRect(shape.rect()).makeOutset(3 * sigma, 3 * sigma);
  if (!SkRect::Make(seen).intersects(all)) return true;
  // A wide blur has no detail, so fewer pixels do.
  float fewer = std::max(1.f, std::floor(sigma / 12));
  int reach = int(std::ceil(3 * sigma / fewer)) + 2, step = int(fewer);
  // The same grid on the whole page, so that tiles agree.
  SkVector shift = {float(((drawing_corner.x() % step) + step) % step), float(((drawing_corner.y() % step) + step) % step)};
  SkIRect part = SkIRect::MakeXYWH(int(std::floor((float(seen.x()) + shift.x()) / fewer)) - reach, int(std::floor((float(seen.y()) + shift.y()) / fewer)) - reach,
                                   int(std::ceil(float(seen.width()) / fewer)) + 2 * reach + 1, int(std::ceil(float(seen.height()) / fewer)) + 2 * reach + 1);
  sk_sp<SkSurface> mask = SkSurfaces::Raster(SkImageInfo::MakeA8(part.size()));
  if (!mask) return true;
  SkPaint black = paint;
  black.setColor(SK_ColorBLACK);
  black.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma / fewer));
  SkPathBuilder b;
  b.addRRect(shape);
  // So that Skia doesn't see the round rectangle in it.
  b.moveTo(shape.rect().left(), shape.rect().top()).lineTo(shape.rect().left(), shape.rect().top()).close();
  SkMatrix small = SkMatrix::Translate(-float(part.x()), -float(part.y())).preScale(1 / fewer, 1 / fewer).preTranslate(shift.x(), shift.y());
  mask->getCanvas()->drawPath(b.detach().makeTransform(SkMatrix::Concat(small, m)), black);
  SkPaint color = paint;
  color.setMaskFilter(nullptr);
  canvas.save();
  canvas.resetMatrix();
  canvas.drawImageRect(mask->makeImageSnapshot(), SkRect::MakeXYWH(float(part.x()) * fewer - shift.x(), float(part.y()) * fewer - shift.y(), float(part.width()) * fewer, float(part.height()) * fewer),
                       SkSamplingOptions(fewer > 1 ? SkFilterMode::kLinear : SkFilterMode::kNearest), &color);
  canvas.restore();
  return true;
}
// To blur a tile, Skia needs all that lies up to 3 sigma around it, and for blurs inside of blurs the sum
// of them, in memory and on every side. A page can have any number of those, so blurs that work on each
// other look no further than this many device px together, which is one of the widest that Skia makes.
// What would be blurred more is an even smear already.
constexpr float kMostReach = 1600, kWidestSigma = 532;
// How far the filters around what is being drawn may still look, for the save counts where that changed.
struct Reach {
  struct Level { int saves; float left; };
  std::vector<Level> levels;
  float most = kMostReach;
  float left() const { return levels.empty() ? most : levels.back().left; }
};
thread_local Reach reaching;
// Device px of one px at the middle of `r`.
float scale_near(const SkMatrix &m, const SkRect &r) {
  if (!m.hasPerspective()) return m.getMaxScale();
  SkPoint c = r.center(), at = m.mapPoint(c), x = m.mapPoint({c.x() + 1, c.y()}), y = m.mapPoint({c.x(), c.y() + 1});
  return std::max(SkPoint::Distance(at, x), SkPoint::Distance(at, y));
}
// Cuts a sigma of filters to what `left` allows, and takes that from it.
float bounded(float sigma, float scale, float &left) {
  if (!std::isfinite(scale)) return 0;
  if (!(sigma > 0) || !(scale > 0)) return sigma;
  float wants = std::min(sigma * scale, kWidestSigma) * 3;
  if (wants > left) sigma = left / 3 / scale;
  left = std::max(left - wants, 0.f);
  return sigma;
}

// As cc's render_surface_filters.cc.
sk_sp<SkImageFilter> filters_at(const uint8_t *p, size_t i, size_t n, float scale, float &left) {
  sk_sp<SkImageFilter> f;
  while (i < n) {
    uint32_t kind = word(p, i++);
    float v[20];
    memcpy(v, p + i * 4, kFilterWords[kind] * 4);
    switch (kind) {
      case kMatrix: f = SkImageFilters::ColorFilter(SkColorFilters::Matrix(v), std::move(f)); break;
      case kBlur:
        v[0] = bounded(v[0], scale, left);
        f = SkImageFilters::Blur(v[0], v[0], SkTileMode::kDecal, std::move(f));
        break;
      default: {
        v[2] = bounded(v[2], scale, left);
        auto make = [&](auto shadow_of) { f = shadow_of(v[0], v[1], v[2], v[2], color_of(word(p, i + 3)), nullptr, std::move(f)); };
        if (kind == kDropShadow) make([](auto... a) { return SkImageFilters::DropShadow(std::move(a)...); });
        else make([](auto... a) { return SkImageFilters::DropShadowOnly(std::move(a)...); });
      }
    }
    i += kFilterWords[kind];
  }
  return f;
}

// The part of the local space that shows `r` in whole px, unless it is turned.
SkRect whole_px(const SkMatrix &m, const SkRect &r) {
  std::optional<SkMatrix> back = m.invert();
  if (!m.isScaleTranslate() || !back) return r;
  return back->mapRect(SkRect::Make(m.mapRect(r).roundOut()));
}

// How far from a pixel its filters look, in the filters' own px.
float filter_reach(const uint8_t *p, size_t i, size_t n) {
  float sum = 0;
  while (i < n) {
    uint32_t f = word(p, i++);
    if (f == kBlur) sum += 3 * std::abs(number(p, i)) + 1;
    if (f == kDropShadow || f == kShadowOnly) sum += 3 * std::abs(number(p, i + 2)) + 1 + std::max(std::abs(number(p, i)), std::abs(number(p, i + 1)));
    i += kFilterWords[f];
  }
  return sum;
}

// Grows a tile by the rows that its pixels depend on through backdrop filters. Skia blurs no wider than
// a sigma of 532, so more than kMostRows takes a pile of them, and then the rest is left out.
constexpr int64_t kMostRows = 4096;
void add_seen_rows(const uint8_t *list, size_t words, const nt_sk_tile &t, int64_t &top, int64_t &bottom) {
  struct Look { float top, bottom, reach; };
  std::vector<Look> looks;
  SkMatrix m = SkMatrix::Translate(SkIntToScalar(-t.x), 0).preScale(t.scale, t.scale);
  std::vector<SkMatrix> outer;
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    const uint8_t *p = list + at * 4;
    size_t n = head >> 8;
    at += n;
    if (op == kSave || op == kLayer || op == kFilterLayer) outer.push_back(m);
    else if (op == kRestore) { m = outer.back(); outer.pop_back(); }
    else if (op == kTransform) m.preConcat(SkMatrix::MakeAll(number(p, 0), number(p, 2), number(p, 4), number(p, 1), number(p, 3), number(p, 5), 0, 0, 1));
    else if (op == kTransform3d) {
      float v[9];
      memcpy(v, p, sizeof v);
      m.preConcat(SkMatrix::MakeAll(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]));
    } else if (op == kBackdrop) {
      float reach = filter_reach(p, 17, n);
      if (reach == 0) continue;
      SkRect r = m.mapRect(rect_at(p, 0));
      float scale = m.hasPerspective() ? -1 : m.getMaxScale();
      looks.push_back({r.top() - 1, r.bottom() + 1, scale < 0 ? r.height() : reach * scale + 1});
    }
  }
  // Later ones look at what earlier ones made.
  for (size_t i = looks.size(); i-- > 0;) {
    const Look &k = looks[i];
    if (!(k.top < float(bottom) && k.bottom > float(top))) continue;
    auto row = [&t](float y) { return int64_t(std::clamp(y, float(t.y) - kMostRows, float(t.y) + float(t.h) + kMostRows)); };
    top = std::min(top, row(std::floor(std::max(k.top, float(top) - k.reach))));
    bottom = std::max(bottom, row(std::ceil(std::min(k.bottom, float(bottom) + k.reach))));
  }
}

// Skia makes all pixels of what a filter mirrors, however little is drawn. So of a box much larger than the
// canvas, only the part that its visible pixels look at.
bool near_enough(const SkCanvas &canvas, const SkRect &seen, float reach, SkRect *near) {
  SkMatrix m = canvas.getTotalMatrix();
  SkISize size = canvas.getBaseLayerSize();
  if (!m.isScaleTranslate()) return false;
  SkRect there = m.mapRect(seen), clip = SkRect::Make(canvas.getDeviceClipBounds());
  if (there.width() * there.height() <= 4.f * float(size.width()) * float(size.height()) + (1 << 22)) return false;
  float by = std::ceil(std::min(reach * m.getMaxScale(), 3 * kWidestSigma)) + 2;
  if (!there.intersect(clip.makeOutset(by, by))) return false;
  *near = whole_px(m, m.invert().value_or(SkMatrix::I()).mapRect(there));
  return true;
}

void draw(SkCanvas &canvas, uint32_t op, const uint8_t *p, size_t n) {
  switch (op) {
    case kSave: canvas.save(); break;
    case kRestore:
      canvas.restore();
      if (!reaching.levels.empty() && canvas.getSaveCount() <= reaching.levels.back().saves) reaching.levels.pop_back();
      break;
    case kTransform:
      canvas.concat(SkMatrix::MakeAll(number(p, 0), number(p, 2), number(p, 4), number(p, 1), number(p, 3), number(p, 5), 0, 0, 1));
      break;
    case kClipRect: canvas.clipRect(rect_at(p, 0), clip_op(word(p, 4)), word(p, 4) & 1); break;
    case kClipRRect: canvas.clipRRect(rrect_at(p, 0), clip_op(word(p, 12)), word(p, 12) & 1); break;
    case kClipPath: canvas.clipPath(path_at(p, 1, n, word(p, 0) >> 2 & 1), clip_op(word(p, 0)), word(p, 0) & 1); break;
    case kFillRect: canvas.drawRect(rect_at(p, 0), fill(word(p, 4))); break;
    case kFillRRect: canvas.drawRRect(rrect_at(p, 0), fill(word(p, 12))); break;
    case kFillDRRect: canvas.drawDRRect(rrect_at(p, 0), rrect_at(p, 12), fill(word(p, 24))); break;
    case kFillPath: canvas.drawPath(path_at(p, 2, n, word(p, 1)), fill(word(p, 0))); break;
    case kStrokePath: nt_sk_draw_stroke(canvas, path_at(p, 5, n, 0), stroke_at(p, 0)); break;
    case kStrokeRect: canvas.drawRect(rect_at(p, 0), stroke(number(p, 4), word(p, 5))); break;
    case kStrokeRRect: canvas.drawRRect(rrect_at(p, 0), stroke(number(p, 12), word(p, 13))); break;
    case kLine: canvas.drawLine(number(p, 0), number(p, 1), number(p, 2), number(p, 3), stroke_at(p, 4)); break;
    case kGlyphs: draw_glyphs(canvas, p, n); break;
    case kClipInk: clip_ink(canvas, p, n); break;
    case kImage: draw_image(canvas, word(p, 0), rect_at(p, 1), rect_at(p, 5), word(p, 9)); break;
    case kImageTiles:
      draw_image_tiles(canvas, word(p, 0), word(p, 1), rrect_at(p, 2), {number(p, 14), number(p, 15)}, {number(p, 16), number(p, 17)}, {number(p, 18), number(p, 19)});
      break;
    case kTransform3d: {
      float m[9];
      memcpy(m, p, sizeof m);
      canvas.concat(SkMatrix::MakeAll(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]));
      break;
    }
    case kShadowPath: {
      SkAutoCanvasRestore restore(&canvas, true);
      canvas.translate(number(p, 0), number(p, 1));
      SkPath path = path_at(p, 5, n, word(p, 4));
      SkPaint paint = shadow(word(p, 3), number(p, 2));
      SkRRect shape;
      if (path.isInverseFillType() || !path.isRRect(&shape) || !draw_large_shadow(canvas, shape, paint, number(p, 2))) canvas.drawPath(path, paint);
      break;
    }
    case kShadowGlyphs: draw_glyph_shadow(canvas, p, n); break;
    case kShape: draw_shape(canvas, p, n); break;
    case kGradient: draw_gradient(canvas, p, n); break;
    case kBackdrop: {
      // As SoftwareRenderer::GetBackdropFilterShader in Chromium's viz has it. Under a transform or at a
      // scale of 2, that one takes the mirror's place in the wrong px, so that the blur fades out before
      // the right and lower edges. Chromium's GPU renderer doesn't, and neither does this.
      SkAutoCanvasRestore restore(&canvas, true);
      SkRect seen = whole_px(canvas.getTotalMatrix(), rect_at(p, 0));
      canvas.clipRRect(rrect_at(p, 4), true);
      float left = reaching.left();
      if (SkRect near; near_enough(canvas, seen, filter_reach(p, 17, n), &near)) seen = near;
      sk_sp<SkImageFilter> source = SkImageFilters::Crop(seen, SkTileMode::kMirror, nullptr);
      sk_sp<SkImageFilter> f = SkImageFilters::Compose(filters_at(p, 17, n, scale_near(canvas.getTotalMatrix(), rect_at(p, 0)), left), std::move(source));
      SkPaint paint;
      paint.setAlphaf(number(p, 16));
      canvas.saveLayer(SkCanvas::SaveLayerRec(&seen, &paint, f.get(), 0));
      canvas.restore();
      break;
    }
    case kLayer: case kFilterLayer: {
      // The bounds tell how much to keep, not what to cut off: Skia grows them for the filters.
      SkRect bounds = rect_at(p, 2);
      SkPaint paint;
      if (op == kFilterLayer) {
        float left = reaching.left();
        paint.setImageFilter(filters_at(p, 6, n, scale_near(canvas.getTotalMatrix(), bounds), left));
        reaching.levels.push_back({canvas.getSaveCount(), left});
      }
      paint.setAlphaf(number(p, 0));
      paint.setBlendMode(kBlends[word(p, 1)]);
      canvas.saveLayer(&bounds, &paint);
      break;
    }
    case kBoxShadow: {
      SkRRect shape = spread_by(rrect_at(p, 0), number(p, 15)).makeOffset(number(p, 12), number(p, 13));
      SkPaint paint = shadow(word(p, 16), number(p, 14));
      if (!draw_large_shadow(canvas, shape, paint, number(p, 14))) canvas.drawRRect(shape, paint);
      break;
    }
  }
}

// Skips what lies outside of the part of the page that is being drawn, before anything is made for Skia.
// Most of a page does, and each part goes through the whole list.
class Cull {
 public:
  explicit Cull(const SkCanvas &canvas) : canvas_(canvas) {}
  bool skips(uint32_t op, const uint8_t *p, size_t n) {
    SkRect r;
    switch (op) {
      case kFillRect: case kFillRRect: case kFillDRRect: case kGradient: r = rect_at(p, 0); break;
      case kStrokeRect: r = grown(rect_at(p, 0), number(p, 4)); break;
      case kStrokeRRect: r = grown(rect_at(p, 0), number(p, 12)); break;
      case kImage: r = rect_at(p, 5); break;
      case kImageTiles: r = rect_at(p, 2); break;
      case kGlyphs: r = glyphs(p, n); break;
      default:
        moved_ = true;
        return false;
    }
    if (moved_) shown_ = canvas_.getLocalClipBounds();
    moved_ = false;
    return r.fRight <= shown_.fLeft || r.fLeft >= shown_.fRight || r.fBottom <= shown_.fTop || r.fTop >= shown_.fBottom;
  }

 private:
  static SkRect grown(SkRect r, float by) { return r.makeOutset(std::abs(by), std::abs(by)); }
  // Glyphs reach out of their font size, but not further than GLYPH_REACH in engine/paint/strips.blood.
  static SkRect glyphs(const uint8_t *p, size_t n) {
    if (n < 6) return SkRect::MakeEmpty();
    float left = number(p, 4), top = number(p, 5), right = left, bottom = top;
    for (size_t i = 6; i < n; i += 3) {
      float x = number(p, i + 1), y = number(p, i + 2);
      left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
    }
    return grown(SkRect::MakeLTRB(left, top, right, bottom), number(p, 1) * 3.0f);
  }
  const SkCanvas &canvas_;
  SkRect shown_;
  bool moved_ = true;
};

// What the tiles of a picture share.
struct Frame {
  // Rows that are drawn only once, and every tile takes its part from there.
  struct Band {
    std::mutex lock;
    bool tried = false, drawn = false;
    SkBitmap pixels;
  };
  const uint8_t *list;
  nt_sk_tile area;
  float reach = kMostReach;  // of Reach
  bool looks = false;        // has a backdrop filter
  std::optional<std::chrono::steady_clock::time_point> end;
  std::atomic<bool> late{false};
  std::vector<std::unique_ptr<Band>> bands;
  // Looking at the clock costs as much as a small operation, so callers ask only now and then.
  bool is_over() {
    if (late.load(std::memory_order_relaxed)) return true;
    if (!end || std::chrono::steady_clock::now() < *end) return false;
    late.store(true, std::memory_order_relaxed);
    return true;
  }
};
constexpr int32_t kBandRows = 1024;
struct Frames {
  std::shared_mutex lock;
  std::unordered_map<uint32_t, std::shared_ptr<Frame>> open;
  uint32_t last = 0;
  std::shared_ptr<Frame> get(uint32_t id) {
    if (!id) return nullptr;
    std::shared_lock l(lock);
    auto f = open.find(id);
    return f == open.end() ? nullptr : f->second;
  }
};
Frames &frames() { static auto *f = new Frames; return *f; }

// Draws a list with the page's px `x`, `y` in the corner of `out`. With `kept`, only the operations that
// start at these words. False when the time of the frame is over.
bool draw_part(const uint8_t *list, size_t words, const SkPixmap &out, int64_t x, int64_t y, float scale, const std::vector<uint32_t> *kept, Frame *frame) {
  // No pixel geometry, so text is never colored at its edges: Chromium on macOS does the same. The
  // contrast and gamma of text are those of Chromium's skia/BUILD.gn, where a gamma of 0 is sRGB.
#ifdef __APPLE__
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry, 0.0f, 0.0f);
#else
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry, 0.2f, 1.2f);
#endif
  std::unique_ptr<SkCanvas> canvas = SkCanvas::MakeRasterDirect(out.info(), out.writable_addr(), out.rowBytes(), &props);
  if (!canvas) return false;
  drawing_corner = {int32_t(x), int32_t(y)};
  reaching.levels.clear();
  wide_shadows.clear();
  reaching.most = frame ? frame->reach : kMostReach;
  uint32_t count = 0;
  bool over = false;
  // Filters show what lies outside of the picture too.
  SkRect picture = frame && !frame->looks ? SkRect::MakeXYWH(float(frame->area.x - x), float(frame->area.y - y), float(frame->area.w), float(frame->area.h)) : SkRect::MakeEmpty();
  canvas->translate(SkScalar(-x), SkScalar(-y));
  canvas->scale(scale, scale);
  Cull cull(*canvas);
  auto play = [&](size_t at) {
    uint32_t head = word(list, at), op = head & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    if (!cull.skips(op, p, head >> 8)) {
      if (frame && (++count % 8 == 0 || op == kRestore || op == kImage || op == kImageTiles || op == kBoxShadow)) over = frame->is_over();
      if (op == kImage) drawing_picture = reaching.levels.empty() ? picture : SkRect::MakeEmpty();
      if (!over) draw(*canvas, op, p, head >> 8);
    }
    return at + 1 + (head >> 8);
  };
  if (kept) {
    for (size_t i = 0; i < kept->size() && !over; i++) play((*kept)[i]);
  } else {
    for (size_t at = 0; at < words && !over;) at = play(at);
  }
  canvas->restoreToCount(1);
  return !over;
}

// The operations that matter to `area` of the page, by the words where they start.
void keep_near(const uint8_t *list, size_t words, SkIRect area, float scale, std::vector<uint32_t> &kept) {
  SkNoDrawCanvas canvas(area.width(), area.height());
  canvas.translate(SkIntToScalar(-area.x()), SkIntToScalar(-area.y()));
  canvas.scale(scale, scale);
  Cull cull(canvas);
  kept.clear();
  // Filters bring in what is drawn elsewhere, so nothing in such a layer is left out. This is how many
  // layers and saves are open, counted from the filter.
  size_t filtered = 0;
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at), op = head & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    size_t n = head >> 8;
    if (filtered) {
      kept.push_back(uint32_t(at));
      if (op == kSave || op == kLayer || op == kFilterLayer) filtered++;
      if (op == kRestore) filtered--;
    } else if (!cull.skips(op, p, n)) {
      kept.push_back(uint32_t(at));
      switch (op) {
        case kSave: case kRestore: case kTransform: case kTransform3d: case kClipRect: case kClipRRect: draw(canvas, op, p, n); break;
        case kLayer: canvas.save(); break;
        case kFilterLayer: filtered = 1; break;
        default: break;
      }
    }
    at += 1 + n;
  }
}

void copy_rows(const SkPixmap &from, int32_t x, int32_t y, uint8_t *to, uint32_t stride, int32_t w, int32_t h) {
  for (int32_t i = 0; i < h; i++) memcpy(to + size_t(i) * stride, from.addr32(x, y + i), size_t(w) * 4);
}

// Draws one row of tiles like Chromium's compositor (cc/tiles/picture_layer_tiling.cc): each tile by
// itself, and each overlaps its neighbors by 2 px, of which it shows one. Skia draws a curve a little
// differently when the edge of the canvas cuts it, so this gives the same pixels where tiles meet.
bool draw_tiles(const uint8_t *list, size_t words, const nt_sk_tile &t, int32_t across, uint8_t *pixels, uint32_t stride, Frame *frame) {
  std::vector<uint32_t> kept, edge(static_cast<size_t>(t.h));
  keep_near(list, words, SkIRect::MakeXYWH(t.x, t.y, t.w, t.h), t.scale, kept);
  for (int32_t x = 0; x == 0 || x + 1 < t.w; x += across - 2) {
    SkPixmap part(pixel_info(uint32_t(std::min(across, t.w - x)), uint32_t(t.h)), pixels + size_t(x) * 4, stride);
    // The first column is the last one that the tile before shows.
    for (int32_t y = 0; x && y < t.h; y++) edge[size_t(y)] = *part.addr32(0, y);
    part.erase(SK_ColorTRANSPARENT);
    if (!draw_part(list, words, part, int64_t(t.x) + x, t.y, t.scale, &kept, frame)) return false;
    for (int32_t y = 0; x && y < t.h; y++) *part.writable_addr32(0, y) = edge[size_t(y)];
  }
  return true;
}

// The layers of a list whose filters look around, and how far the ones around each look, in device px.
struct Work {
  struct Layer { SkRect box; float reach, cost; };
  std::vector<Layer> layers;
  bool looks = false;
  Work(const uint8_t *list, size_t words, const nt_sk_tile &t, float most) {
    struct State { SkMatrix m; float left, reach; };
    State s{SkMatrix::Translate(SkIntToScalar(-t.x), SkIntToScalar(-t.y)).preScale(t.scale, t.scale), most, 0};
    std::vector<State> outer;
    for (size_t at = 0; at < words;) {
      uint32_t head = word(list, at++), op = head & 0xff;
      const uint8_t *p = list + at * 4;
      size_t n = head >> 8;
      at += n;
      if (op == kSave || op == kLayer || op == kFilterLayer) outer.push_back(s);
      if (op == kRestore) { s = outer.back(); outer.pop_back(); }
      else if (op == kTransform) s.m.preConcat(SkMatrix::MakeAll(number(p, 0), number(p, 2), number(p, 4), number(p, 1), number(p, 3), number(p, 5), 0, 0, 1));
      else if (op == kTransform3d) {
        float v[9];
        memcpy(v, p, sizeof v);
        s.m.preConcat(SkMatrix::MakeAll(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]));
      } else if (op == kFilterLayer || op == kBackdrop) {
        size_t first = op == kBackdrop ? 17 : 6;
        SkRect box = rect_at(p, op == kBackdrop ? 0 : 2);
        float scale = scale_near(s.m, box), left = s.left, cost = 1, reach = s.reach;
        for (size_t i = first; i < n;) {
          uint32_t f = word(p, i++);
          if (f != kMatrix) {
            float sigma = number(p, i + (f == kBlur ? 0 : 2)), far = f == kBlur ? 0 : std::max(std::abs(number(p, i)), std::abs(number(p, i + 1)));
            reach += 3 * std::min(bounded(sigma, scale, left) * scale, kWidestSigma) + far * scale;
            cost += f == kBlur ? 2 : 3;
          }
          i += kFilterWords[f];
        }
        if (!(reach >= 0)) reach = most;
        layers.push_back({s.m.mapRect(box).makeOutset(reach - s.reach, reach - s.reach), reach, cost});
        looks |= op == kBackdrop;
        if (op == kFilterLayer) s.left = left, s.reach = reach;
      }
    }
  }
  // Pixels that a tile of the picture makes in these layers, those of dear filters counted several times.
  float of(const SkRect &tile, float enough) const {
    float sum = 0;
    for (const Layer &l : layers) {
      if (sum > enough) break;
      if (SkRect r = l.box; r.intersect(tile.makeOutset(l.reach, l.reach))) sum += r.width() * r.height() * l.cost;
    }
    return sum;
  }
};
// How much of this all tiles together may do, about 3 s of one thread. A picture that needs more is drawn in
// bands of many rows instead. If one of these needs more than kMostBand, blurs reach less far in the whole picture.
constexpr float kMostTiles = 400e6, kMostBand = 250e6;
void plan(Frame &f, size_t words, uint32_t rows) {
  if (f.area.w <= 0 || f.area.h <= 0) return;
  Work work(f.list, words, f.area, kMostReach);
  if (work.layers.empty()) return;
  float all = 0, w = float(f.area.w), h = float(f.area.h);
  // The tiles of nt.paint, or its rows of them where a backdrop filter needs all of a row.
  float side = rows ? float(rows) : 254, across = work.looks || rows ? w : side;
  for (float y = 0; y < h && all <= kMostTiles; y += side)
    for (float x = 0; x < w && all <= kMostTiles; x += across) all += work.of(SkRect::MakeXYWH(x, y, std::min(across, w - x), std::min(side, h - y)), kMostTiles - all);
  if (all <= kMostTiles) return;
  auto dearest = [&](const Work &work) {
    float most = 0;
    for (float y = 0; y < h && most <= kMostBand; y += float(kBandRows)) most = std::max(most, work.of(SkRect::MakeXYWH(0, y, w, std::min(float(kBandRows), h - y)), kMostBand));
    return most;
  };
  for (float d = dearest(work); d > kMostBand && f.reach > 1; d = dearest(Work(f.list, words, f.area, f.reach))) f.reach *= 0.8f;
  for (int32_t y = 0; y < f.area.h; y += kBandRows) f.bands.push_back(std::make_unique<Frame::Band>());
}

// Draws a tile in one piece.
bool draw_rows(const uint8_t *list, size_t words, bool looks, const nt_sk_tile &t, const SkPixmap &out, Frame *frame) {
  int64_t top = t.y, bottom = top + t.h;
  if (looks) add_seen_rows(list, words, t, top, bottom);
  if (bottom - top == t.h) return draw_part(list, words, out, t.x, top, t.scale, nullptr, frame);
  SkBitmap taller;
  if (!taller.tryAllocPixels(pixel_info(uint32_t(t.w), uint32_t(bottom - top)))) return false;
  taller.eraseColor(SK_ColorTRANSPARENT);
  if (!draw_part(list, words, taller.pixmap(), t.x, top, t.scale, nullptr, frame)) return false;
  copy_rows(taller.pixmap(), 0, int32_t(t.y - top), static_cast<uint8_t *>(out.writable_addr()), uint32_t(out.rowBytes()), t.w, t.h);
  return true;
}
// Takes the rows of a tile from bands, which the first thread that needs one draws.
bool copy_bands(Frame &f, size_t words, bool looks, const nt_sk_tile &t, uint8_t *pixels, uint32_t stride) {
  int32_t from = t.y - f.area.y;
  if (from < 0 || from + t.h > f.area.h) return false;
  for (int32_t y = 0; y < t.h;) {
    int32_t k = (from + y) / kBandRows, first = (from + y) % kBandRows;
    nt_sk_tile part{f.area.x, f.area.y + k * kBandRows, f.area.w, std::min(kBandRows, f.area.h - k * kBandRows), f.area.scale, 0};
    Frame::Band &band = *f.bands[size_t(k)];
    std::lock_guard l(band.lock);
    if (!std::exchange(band.tried, true) && band.pixels.tryAllocPixels(pixel_info(uint32_t(part.w), uint32_t(part.h)))) {
      band.pixels.eraseColor(SK_ColorTRANSPARENT);
      band.drawn = draw_rows(f.list, words, looks, part, band.pixels.pixmap(), &f);
    }
    if (!band.drawn) return false;
    int32_t h = std::min(t.h - y, part.h - first);
    copy_rows(band.pixels.pixmap(), 0, first, pixels + size_t(y) * stride, stride, t.w, h);
    y += h;
  }
  return true;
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

// Decodes the images that no other thread has begun.
void prepare(const uint8_t *list, size_t words, const nt_sk_tile &t, bool looks) {
  bool has_image = false;
  for (size_t at = 0; at < words && !has_image; at += 1 + (word(list, at) >> 8)) has_image = (word(list, at) & 0xff) == kImage || (word(list, at) & 0xff) == kImageTiles;
  if (!has_image) return;
  SkNoDrawCanvas canvas(t.w, t.h);
  canvas.translate(SkIntToScalar(-t.x), SkIntToScalar(-t.y));
  canvas.scale(t.scale, t.scale);
  std::vector<bool> filtered;
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    const uint8_t *p = list + at * 4;
    if (op == kSave || op == kLayer || op == kFilterLayer) filtered.push_back(op == kFilterLayer || (!filtered.empty() && filtered.back()));
    if (op == kRestore) filtered.pop_back();
    if (op == kImage) drawing_picture = looks || (!filtered.empty() && filtered.back()) ? SkRect::MakeEmpty() : SkRect::MakeIWH(t.w, t.h);
    switch (op) {
      case kImage: prepare_image(canvas, word(p, 0), rect_at(p, 1), rect_at(p, 5), word(p, 9)); break;
      case kImageTiles:
        prepare_image_tiles(canvas, word(p, 0), word(p, 1), rrect_at(p, 2), {number(p, 14), number(p, 15)}, {number(p, 16), number(p, 17)}, {number(p, 18), number(p, 19)});
        break;
      case kSave: case kRestore: case kTransform: case kClipRect: case kClipRRect: case kTransform3d: draw(canvas, op, p, head >> 8); break;
      // Their effects reach further than they draw, but where doesn't matter for the size.
      case kLayer: case kFilterLayer: canvas.save(); break;
      default: break;
    }
    at += head >> 8;
  }
}

}  // namespace

bool nt_sk_glyph_font(uint32_t font, float size, SkFont *out) {
  auto f = font_of(font);
  if (f) *out = sized(*f, size);
  return f != nullptr;
}
// Skia follows the edge of a line more finely the larger the scale, without a limit. Thousands of dashes on
// a curve can become millions of points, and so can one curve of a billion px.
float nt_sk_finest(const SkPath &path, const SkPaint &p) {
  constexpr float kFinestDash = 1000, kLargest = 4e6f;
  SkRect r = path.getBounds();
  float size = std::max({r.width(), r.height(), p.getStrokeWidth()});
  return std::min(p.getPathEffect() ? kFinestDash : INFINITY, kLargest / size);
}
void nt_sk_draw_stroke(SkCanvas &canvas, const SkPath &path, SkPaint p) {
  float finest = nt_sk_finest(path, p);
  SkMatrix m = canvas.getTotalMatrix();
  // Under perspective Skia takes 1.
  if ((m.hasPerspective() ? 1 : m.getMaxScale()) <= finest && !(p.getPathEffect() && m.hasPerspective())) return canvas.drawPath(path, p);
  // Its two sides are the same floats, so Skia never finds them exact enough.
  if (SkRect r = path.getBounds(); p.getStrokeWidth() < std::max(r.width(), r.height()) * 0x1p-23f && !p.getPathEffect()) {
    p.setStrokeWidth(0);
    return canvas.drawPath(path, p);
  }
  SkPathBuilder outline;
  if (!(finest > 0) || !skpathutils::FillPathWithPaint(path, p, &outline, nullptr, SkMatrix::Scale(finest, finest))) return;
  p.setPathEffect(nullptr);
  p.setStyle(SkPaint::kFill_Style);
  canvas.drawPath(outline.detach(), p);
}
void nt_sk_glyph_ink(SkPaint *p) { p->setPathEffect(ink(0xff).refPathEffect()); }

extern "C" {

uint32_t nt_sk_font_match(const uint8_t *family, size_t len, uint32_t weight, float stretch, uint32_t slant) {
  std::string name(reinterpret_cast<const char *>(family), len);
  {
    std::unique_lock l(early().lock);
    early().done.wait(l, [] { return early().loading == 0; });
  }
  return match(name, weight, stretch, slant);
}
void nt_sk_font_prepare(const uint8_t *families, size_t len, uint32_t weight, float stretch, uint32_t slant) {
  std::string names(reinterpret_cast<const char *>(families), len);
  {
    std::lock_guard l(early().lock);
    early().loading++;
  }
  std::thread([names = std::move(names), weight, stretch, slant] {
    uint32_t id = 0;
    for (size_t at = 0; at < names.size() && !id;) {
      size_t end = std::min(names.find('\0', at), names.size());
      id = match(names.substr(at, end - at), weight, stretch, slant);
      at = end + 1;
    }
    // The first look at a font reads its tables.
    nt_sk_metrics m;
    if (id) nt_sk_font_metrics(id, 16, &m);
    std::lock_guard l(early().lock);
    early().loading--;
    early().done.notify_all();
  }).detach();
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
  if (auto b = font_of(base)) b->face->getFamilyName(&name);
  const char *tags[] = {tag.c_str()};
  return with_style(system_fonts()->matchFamilyStyleCharacter(name.isEmpty() ? nullptr : name.c_str(), want, tags, locale_len ? 1 : 0, SkUnichar(cp)), weight, slant);
}
uint32_t nt_sk_font_known(const uint8_t *file, size_t n) {
  WebFonts &w = web_fonts();
  size_t hash = WebFonts::hash(file, n);
  std::lock_guard l(w.lock);
  auto [from, to] = w.rows.equal_range(hash);
  for (auto r = from; r != to; ++r)
    if (r->second.served->size() == n && !memcmp(r->second.served->data(), file, n)) return r->second.uses++, r->second.font;
  return 0;
}
uint32_t nt_sk_font_add(const uint8_t *file, size_t n, const uint8_t *plain, size_t plain_len) {
  if (uint32_t font = nt_sk_font_known(file, n)) return font;
  WebFonts &w = web_fonts();
  bool same = file == plain && n == plain_len;
  size_t bytes = same ? n : n + plain_len, hash = WebFonts::hash(file, n);
  {
    std::lock_guard l(w.lock);
    if (w.all > kMostWebFonts || bytes > kMostWebFonts - w.all) return 0;
  }
  sk_sp<SkData> served = SkData::MakeWithCopy(file, n);
  uint32_t font = number_of(system_fonts()->makeFromData(same ? served : SkData::MakeWithCopy(plain, plain_len)), false, false);
  if (font) {
    std::lock_guard l(w.lock);
    w.rows.emplace(hash, WebFonts::Row{std::move(served), font, bytes, 1});
    w.all += bytes;
  }
  return font;
}
void nt_sk_font_drop(uint32_t font) {
  // Skia's glyphs keep their font alive, and leave only one by one. Drawing them again costs less than files.
  static size_t kept = 0;
  bool purge;
  WebFonts &w = web_fonts();
  {
    std::lock_guard l(w.lock);
    auto r = std::find_if(w.rows.begin(), w.rows.end(), [&](const auto &row) { return row.second.font == font; });
    if (r == w.rows.end() || --r->second.uses) return;
    w.all -= r->second.bytes;
    purge = (kept += r->second.bytes) > (4u << 20);
    if (purge) kept = 0;
    w.rows.erase(r);
  }
  auto f = fonts().get(font);
  if (!f) return;
  // Its bold and slanted forms have the same typeface, and the moved ones name it as their base.
  std::vector<uint32_t> gone;
  {
    Numbers &n = numbers();
    std::lock_guard l(n.lock);
    for (uint64_t style = 0; style < 4; style++)
      if (auto k = n.known.find(uint64_t(f->face->uniqueID()) << 2 | style); k != n.known.end()) {
        gone.push_back(k->second);
        n.known.erase(k);
      }
  }
  {
    MovedFonts &m = moved_fonts();
    std::lock_guard l(m.lock);
    std::erase_if(m.known, [&](const auto &k) {
      if (memcmp(k.first.data(), &font, sizeof font)) return false;
      gone.push_back(k.second);
      m.made.erase(k.second);
      return true;
    });
  }
  fonts().drop(gone);
  moved_fonts().drops.fetch_add(1, std::memory_order_release);
  if (purge) SkGraphics::PurgeFontCache();
}
int32_t nt_sk_font_lives(uint32_t font) { return fonts().get(font) != nullptr; }
uint32_t nt_sk_font_base(uint32_t font) {
  auto f = fonts().get(font);
  return f && f->base ? f->base : font;
}
uint32_t nt_sk_font_local(const uint8_t *p, size_t n) {
#ifdef __APPLE__
  // As MatchUniqueFont in font_matcher_mac.mm. CoreText always answers with something.
  CFStringRef want = CFStringCreateWithBytes(nullptr, p, CFIndex(n), kCFStringEncodingUTF8, false);
  if (!want) return 0;
  CTFontRef font = CTFontCreateWithName(want, 0, nullptr);
  bool same = false;
  for (CFStringRef name : {CTFontCopyPostScriptName(font), CTFontCopyFullName(font)}) {
    if (!name) continue;
    same |= CFStringCompare(name, want, kCFCompareCaseInsensitive) == kCFCompareEqualTo;
    CFRelease(name);
  }
  uint32_t id = same ? number_of(SkMakeTypefaceFromCTFont(font), false, false) : 0;
  CFRelease(font);
  CFRelease(want);
  return id;
#else
  (void)p, (void)n;
  return 0;
#endif
}
uint32_t nt_sk_font_vary(uint32_t font, float weight, float stretch, float slope, float optical, uint32_t flags, const nt_sk_setting *settings, size_t n) {
  auto f = font_of(font);
  if (!f) return 0;
  using Axis = SkFontParameters::Variation::Axis;
  bool bold = flags & NT_SK_EMBOLDEN, slanted = flags & NT_SK_SKEW;
  int count = f->face->getVariationDesignParameters({});
  std::vector<Axis> axes(size_t(std::max(count, 0)));
  if (!axes.empty()) axes.resize(size_t(std::clamp(f->face->getVariationDesignParameters(axes), 0, count)));
  if (axes.empty()) return styled(*f, bold, slanted);
  // The first of each, as in GetTypefaceAxes.
  auto find = [&](SkFourByteTag tag) -> const Axis * {
    for (const Axis &a : axes) if (a.tag == tag) return &a;
    return nullptr;
  };
  std::vector<SkFontArguments::VariationPosition::Coordinate> at;
  if (const Axis *a = find(SkSetFourByteTag('w', 'g', 'h', 't')); a && a->min <= a->max) {
    if (flags & NT_SK_WEIGHT_AUTO) {
      bold = bold && !(a->max > 400);
      weight = std::clamp(weight, a->min, a->max);
    }
    at.push_back({a->tag, weight});
  }
  if (const Axis *a = find(SkSetFourByteTag('w', 'd', 't', 'h')); a && a->min <= a->max)
    at.push_back({a->tag, flags & NT_SK_STRETCH_AUTO ? std::clamp(stretch, a->min, a->max) : stretch});
  const Axis *ital = find(SkSetFourByteTag('i', 't', 'a', 'l')), *slnt = find(SkSetFourByteTag('s', 'l', 'n', 't'));
  bool italic = flags & NT_SK_ITALIC && ital && ital->min <= 1 && ital->max >= 1;
  if (ital) at.push_back({ital->tag, italic ? 1.f : 0.f});
  if (italic) slanted = false;
  if (slnt && slnt->min <= slnt->max) {
    // OpenType turns the other way than CSS.
    float angle = slope == 0 ? 0 : -slope;
    if (italic) {
      angle = slnt->def;
    } else if (flags & NT_SK_SLOPE_AUTO) {
      angle = std::clamp(angle, slnt->min, slnt->max);
      slanted = slanted && !(slnt->min < 0);
    }
    at.push_back({slnt->tag, angle});
  }
  if (const Axis *a = find(SkSetFourByteTag('o', 'p', 's', 'z'))) at.push_back({a->tag, flags & NT_SK_OPTICAL ? optical : a->def});
  // `font-variation-settings` wins. Skia ignores axes that the font doesn't have, but the key should too.
  for (size_t i = 0; i < n; i++) {
    if (!find(settings[i].tag)) continue;
    auto same = std::find_if(at.begin(), at.end(), [&](const auto &c) { return c.axis == settings[i].tag; });
    if (same == at.end()) at.push_back({settings[i].tag, settings[i].value}); else same->value = settings[i].value;
  }
  return moved(f->base ? f->base : font, std::move(at), bold, slanted);
}
uint32_t nt_sk_font_tune(uint32_t font, float optical, uint32_t flags, const nt_sk_setting *settings, size_t n) {
  auto f = font_of(font);
  if (!f) return 0;
  // FontPlatformDataFromCTFont in font_platform_data_mac.mm.
  bool bold = f->bold && !(flags & NT_SK_NO_EMBOLDEN), slanted = f->slanted && !(flags & NT_SK_NO_SKEW);
  int count = f->face->getVariationDesignPosition({});
  Position at(size_t(std::max(count, 0)));
  if (at.empty() || f->face->getVariationDesignPosition(at) != count) return styled(*f, bold, slanted);
  std::vector<SkFontParameters::Variation::Axis> axes(size_t(std::max(f->face->getVariationDesignParameters({}), 0)));
  if (!axes.empty()) f->face->getVariationDesignParameters(axes);
  bool changed = false;
  auto set = [&](auto &c, float v) {
    for (const auto &a : axes) if (a.tag == c.axis) v = std::max(std::min(v, a.max), a.min);
    changed |= c.value != v;
    c.value = v;
  };
  for (auto &c : at) {
    if (c.axis == SkSetFourByteTag('o', 'p', 's', 'z') && flags & NT_SK_OPTICAL) set(c, optical);
    for (size_t i = 0; i < n; i++) if (settings[i].tag == c.axis) set(c, settings[i].value);
  }
  return changed ? moved(f->base ? f->base : font, std::move(at), bold, slanted) : styled(*f, bold, slanted);
}
uint32_t nt_sk_font_glyph(uint32_t font, uint32_t cp) {
  auto f = font_of(font);
  return f && cp <= 0x10ffff ? f->face->unicharToGlyph(SkUnichar(cp)) : 0;
}
void nt_sk_font_metrics(uint32_t font, float size, nt_sk_metrics *o) {
  *o = {};
  auto f = font_of(font);
  if (!f) return;
  SkFontMetrics m;
  SkFont s = sized(*f, size);
  s.getMetrics(&m);
  SkString family;
  f->face->getFamilyName(&family);
  // As SimpleFontData, which measures the glyph instead of trusting the font's table.
  float x = 0;
  if (SkGlyphID g = f->face->unicharToGlyph('x')) x = -s.getBounds(g, nullptr).fTop;
  // SimpleFontData::NormalizedTypoAscentAndDescent.
  uint8_t t[4];
  float up = 0, all = 0;
  if (f->face->getTableData(SkSetFourByteTag('O', 'S', '/', '2'), 68, 4, t) == 4) {
    up = int16_t(t[0] << 8 | t[1]);
    all = up - int16_t(t[2] << 8 | t[3]);
  }
  if (up <= 0 || up > all) up = -m.fAscent, all = up + m.fDescent;
  *o = {-m.fAscent, m.fDescent, m.fLeading, x, m.fCapHeight, m.fUnderlinePosition, m.fUnderlineThickness, uint32_t(f->face->getUnitsPerEm()),
        family.equals("Times") || family.equals("Helvetica") || family.equals("Courier"),
        all > 0 ? up / all : 0};
}
void nt_sk_font_advances(uint32_t font, float size, const uint16_t *g, size_t n, float *o) {
  auto f = font_of(font);
  if (f && n) sized(*f, size).getWidths({g, n}, {o, n}); else std::fill_n(o, n, 0.f);
}
void nt_sk_font_bounds(uint32_t font, float size, const uint16_t *g, size_t n, nt_sk_rect *o) {
  static_assert(sizeof(nt_sk_rect) == sizeof(SkRect));
  auto f = font_of(font);
  if (f && n) sized(*f, size).getWidthsBounds({g, n}, {}, {reinterpret_cast<SkRect *>(o), n}, nullptr); else std::fill_n(o, n, nt_sk_rect{});
}
size_t nt_sk_font_axes(uint32_t font, nt_sk_axis *o, size_t cap) {
  using Axis = SkFontArguments::VariationPosition::Coordinate;
  static_assert(sizeof(nt_sk_axis) == sizeof(Axis));
  auto f = font_of(font);
  int n = f ? f->face->getVariationDesignPosition({reinterpret_cast<Axis *>(o), cap}) : 0;
  return n > 0 && size_t(n) <= cap ? size_t(n) : 0;
}
size_t nt_sk_font_table(uint32_t font, uint32_t tag, uint8_t *o, size_t cap) {
  auto f = font_of(font);
  if (!f) return 0;
  size_t n = f->face->getTableSize(tag);
  if (cap) f->face->getTableData(tag, 0, std::min(n, cap), o);
  return n;
}

void nt_sk_decode(const uint8_t *list, size_t len, const nt_sk_tile *t) {
  bool looks = false;
  if (len % 4 || !(t->scale > 0) || t->w <= 0 || t->h <= 0 || !list_is_sound(list, len / 4, looks)) return;
  prepare(list, len / 4, *t, looks);
}
uint32_t nt_sk_frame_open(const uint8_t *list, size_t len, const nt_sk_tile *area, uint32_t rows, uint32_t limit_ms) {
  auto f = std::make_shared<Frame>();
  f->list = list;
  f->area = *area;
  if (limit_ms) f->end = std::chrono::steady_clock::now() + std::chrono::milliseconds(limit_ms);
  if (len % 4 || !(area->scale > 0) || !list_is_sound(list, len / 4, f->looks)) return 0;
  plan(*f, len / 4, rows);
  Frames &all = frames();
  std::unique_lock l(all.lock);
  while (!++all.last || all.open.contains(all.last)) {}
  all.open.emplace(all.last, std::move(f));
  return all.last;
}
int32_t nt_sk_frame_close(uint32_t frame) {
  Frames &all = frames();
  std::unique_lock l(all.lock);
  auto f = all.open.find(frame);
  if (f == all.open.end()) return 0;
  bool late = f->second->late;
  all.open.erase(f);
  return late;
}
int32_t nt_sk_replay(const uint8_t *list, size_t len, const nt_sk_tile *t, uint32_t across, uint8_t *pixels, size_t pixels_len, uint32_t stride) {
  size_t words = len / 4;
  bool looks = false;
  if (len % 4 || !(t->scale > 0) || !fits(pixels, pixels_len, t->w, t->h, stride) || !list_is_sound(list, words, looks)) return 0;
  static std::once_flag once;
  std::call_once(once, SkGraphics::Init);
  std::shared_ptr<Frame> frame = frames().get(t->frame);
  if (frame && frame->is_over()) return 0;
  if (frame && !frame->bands.empty() && across && t->x == frame->area.x && t->w == frame->area.w) return copy_bands(*frame, words, looks, *t, pixels, stride);
  // Backdrop filters look further than a tile, and Chromium applies them after it has joined its tiles.
  if (!looks && across > 2) return draw_tiles(list, words, *t, int32_t(std::min(across, 1u << 20)), pixels, stride, frame.get());
  SkPixmap out(pixel_info(uint32_t(t->w), uint32_t(t->h)), pixels, stride);
  if (across) out.erase(SK_ColorTRANSPARENT);
  return draw_rows(list, words, looks, *t, out, frame.get());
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
