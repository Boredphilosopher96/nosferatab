#include "nt_sk.h"
#include "nt_sk_canvas.h"
#include "nt_sk_image.h"
#include "nt_sk_plane.h"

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
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <unordered_set>
#include <vector>

#include <unistd.h>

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
#include "include/effects/SkLumaColorFilter.h"
#include "include/effects/SkPerlinNoiseShader.h"
#include "include/encode/SkPngEncoder.h"
#include "include/pathops/SkPathOps.h"
#include "include/utils/SkNoDrawCanvas.h"
#include "include/utils/SkPaintFilterCanvas.h"
#ifdef __APPLE__
#include "include/ports/SkFontMgr_mac_ct.h"
#include "include/ports/SkTypeface_mac.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

#ifndef __APPLE__
// Of fontconfig, which native/deps/build.sh puts beside this.
extern "C" {
FcConfig *FcConfigCreate(void);
int FcConfigParseAndLoadFromMemory(FcConfig *, const unsigned char *, int complain);
int FcConfigSetCurrent(FcConfig *);
}
#endif

namespace {

// ---- fonts

#ifndef __APPLE__
// Without the files of a fontconfig package, as in small containers, "sans-serif" would mean no font at all. This says
// what those files say about the usual fonts.
const char kFontSettings[] = R"(<fontconfig>
<dir>/usr/share/fonts</dir><dir>/usr/local/share/fonts</dir><dir prefix="xdg">fonts</dir><dir>~/.fonts</dir>
<cachedir>/var/cache/fontconfig</cachedir><cachedir prefix="xdg">fontconfig</cachedir>
<alias binding="same"><family>Arial</family><accept><family>Liberation Sans</family><family>Arimo</family></accept></alias>
<alias binding="same"><family>Helvetica</family><accept><family>Liberation Sans</family><family>Arimo</family></accept></alias>
<alias binding="same"><family>Times New Roman</family><accept><family>Liberation Serif</family><family>Tinos</family></accept></alias>
<alias binding="same"><family>Times</family><accept><family>Liberation Serif</family><family>Tinos</family></accept></alias>
<alias binding="same"><family>Courier New</family><accept><family>Liberation Mono</family><family>Cousine</family></accept></alias>
<alias binding="same"><family>Courier</family><accept><family>Liberation Mono</family><family>Cousine</family></accept></alias>
<alias><family>sans-serif</family><prefer><family>DejaVu Sans</family><family>Liberation Sans</family><family>Noto Sans</family><family>FreeSans</family></prefer></alias>
<alias><family>system-ui</family><prefer><family>DejaVu Sans</family><family>Liberation Sans</family><family>Noto Sans</family><family>FreeSans</family></prefer></alias>
<alias><family>serif</family><prefer><family>DejaVu Serif</family><family>Liberation Serif</family><family>Noto Serif</family><family>FreeSerif</family></prefer></alias>
<alias><family>monospace</family><prefer><family>DejaVu Sans Mono</family><family>Liberation Mono</family><family>Noto Sans Mono</family><family>FreeMono</family></prefer></alias>
<alias><family>emoji</family><prefer><family>Noto Color Emoji</family></prefer></alias>
</fontconfig>)";
FcConfig *own_font_settings() {
  if (getenv("FONTCONFIG_FILE") || getenv("FONTCONFIG_PATH") || access("/etc/fonts/fonts.conf", R_OK) == 0) return nullptr;
  FcConfig *c = FcConfigCreate();
  // This also reads the list of fonts.
  if (c && FcConfigParseAndLoadFromMemory(c, reinterpret_cast<const unsigned char *>(kFontSettings), 0) && FcConfigSetCurrent(c)) return c;
  return nullptr;
}
#endif

struct Font {
  sk_sp<SkTypeface> face;
  bool bold, slanted;  // drawn by Skia, because the family has no such face
  float reach;         // of any glyph from its origin, in font sizes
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
    // Skia also asks fontconfig for things without naming its settings, which would read all of them a second time.
    FcConfig *settings = own_font_settings();
    return SkFontMgr_New_FontConfig(settings ? settings : FcConfigReference(nullptr), SkFontScanner_Make_FreeType()).release();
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
  void drop(uint32_t id) {
    std::unique_lock l(lock);
    rows.erase(id);
  }
};
// Never destroyed, because threads may still draw while the process exits.
Table<Font> &fonts() { static auto *t = new Table<Font>; return *t; }

// As GLYPH_REACH in engine/paint/strips.blood, or further when the font says that it has wider glyphs,
// such as a word drawn as one. Skia's own bold and slant add to that.
float reach_of(const SkTypeface &face) {
  SkRect r = face.getBounds();
  return std::max(3.0f, std::max({-r.fLeft, -r.fTop, r.fRight, r.fBottom}) * 1.25f + 0.1f);
}
struct Numbers { std::mutex lock; std::unordered_map<uint64_t, uint32_t> known; };
Numbers &numbers() { static auto *n = new Numbers; return *n; }
uint32_t number_of(sk_sp<SkTypeface> face, bool bold, bool slanted) {
  if (!face) return 0;
  Numbers &n = numbers();
  std::lock_guard l(n.lock);
  uint32_t &id = n.known[uint64_t(face->uniqueID()) << 2 | uint64_t(bold) << 1 | uint64_t(slanted)];
  if (!id) {
    float reach = reach_of(*face);
    id = fonts().add({std::move(face), bold, slanted, reach});
  }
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
#ifdef __APPLE__
  // FontCache::CreateFontPlatformData in font_cache_mac.mm asks for the traits. Skia's style goes by the
  // angle, which some italic fonts give as 0.
  CTFontRef font = SkTypeface_GetCTFontRef(face.get());
  CTFontSymbolicTraits has = font ? CTFontGetSymbolicTraits(font) : 0;
  bool is_bold = has & kCTFontBoldTrait, is_italic = has & kCTFontItalicTrait;
#else
  SkFontStyle has = face->fontStyle();
  bool is_bold = has.weight() >= 600, is_italic = has.slant() != SkFontStyle::kUpright_Slant;
#endif
  bool bold = weight > 500 && !is_bold, slanted = slant != 0 && !is_italic;
  return number_of(std::move(face), bold, slanted);
}
#ifdef __APPLE__
// MatchSystemUIFont in font_matcher_mac.mm.
sk_sp<SkTypeface> system_ui(uint32_t weight, float stretch, uint32_t slant) {
  constexpr CGFloat kSize = 16;  // nt_sk_font_tune makes it again at the size of the text.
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
    // CTFontCopyVariationAxes also translates the names of the axes, which takes 10 ms the first time.
    CTFontDescriptorRef about = CTFontCopyFontDescriptor(font);
    auto axes = static_cast<CFArrayRef>(CTFontDescriptorCopyAttribute(about, kCTFontVariationAxesAttribute));
    CFRelease(about);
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
// Moving a font along its axes makes a new typeface each time, but equal positions must give equal numbers. An
// animation can go through any number of positions, so after this many it starts over.
constexpr size_t kMoved = 4096;
using Position = std::vector<SkFontArguments::VariationPosition::Coordinate>;
struct Moved { std::mutex lock; std::unordered_map<std::string, sk_sp<SkTypeface>> known; };
Moved &moves() { static auto *m = new Moved; return *m; }
sk_sp<SkTypeface> moved(uint32_t font, const Font &f, const Position &at) {
  std::string key(reinterpret_cast<const char *>(&font), sizeof font);
  key.append(reinterpret_cast<const char *>(at.data()), at.size() * sizeof at[0]);
  std::lock_guard l(moves().lock);
  if (moves().known.size() >= kMoved && !moves().known.contains(key)) moves().known.clear();
  sk_sp<SkTypeface> &face = moves().known[key];
  if (!face) face = f.face->makeClone(SkFontArguments().setVariationDesignPosition({at.data(), int(at.size())}));
  if (!face) face = f.face;
  return face;
}
#ifdef __APPLE__
// An installed font with an optical size, made at the size of its text as in font_matcher_mac.mm. CoreText
// then has the right optical size by itself, so FontPlatformDataFromCTFont pins none, and Skia gets what
// it needs to draw the glyphs at another scale as in Chromium.
sk_sp<SkTypeface> at_size(uint32_t font, const Font &f, float size) {
  uint32_t bits;
  memcpy(&bits, &size, sizeof bits);
  static std::mutex lock;
  static auto *known = new std::unordered_map<uint64_t, sk_sp<SkTypeface>>;
  std::lock_guard l(lock);
  if (known->size() >= kMoved && !known->contains(uint64_t(font) << 32 | bits)) known->clear();
  sk_sp<SkTypeface> &face = (*known)[uint64_t(font) << 32 | bits];
  if (!face) {
    if (CTFontRef made = CTFontCreateCopyWithAttributes(SkTypeface_GetCTFontRef(f.face.get()), size, nullptr, nullptr)) {
      face = SkMakeTypefaceFromCTFont(made);
      CFRelease(made);
    }
    if (!face) face = f.face;
  }
  return face;
}
#endif
// The system takes milliseconds to answer, so answers are kept, also the ones that say no. Pages choose the
// names, so after this many it starts over. Equal faces get their old numbers again.
constexpr size_t kMatches = 4096;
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
#ifndef __APPLE__
  // The last names that are tried. Any font is better than no text.
  if (!id && (family == "sans-serif" || family == "serif")) {
    sk_sp<SkTypeface> any = system_fonts()->matchFamilyStyle(family.c_str(), want);
    id = with_style(any ? any : system_fonts()->matchFamilyStyle(nullptr, want), weight, slant);
  }
#endif
  std::unique_lock l(lock);
  if (known->size() >= kMatches) known->clear();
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
// The fonts that pages brought. A file is here once however many open pages use it.
struct WebFont {
  sk_sp<SkData> file;
  uint64_t key;
  size_t size;  // of the file as it was served and as OpenType
  uint32_t uses;
  uint64_t left;  // when its last user went
  std::unordered_set<uint32_t> numbers;  // its own, and those of what pages made of it
};
// The next page mostly wants the fonts of the last one, and decoding them again takes milliseconds.
constexpr size_t kUnusedFonts = 4 << 20;
struct WebFonts {
  std::mutex lock;
  std::unordered_map<uint32_t, WebFont> all;
  size_t unused = 0;  // bytes of fonts without a use
  uint64_t clock = 0;
  size_t held = 0;  // bytes of fonts that are gone here, but that Skia may still hold
  std::atomic<uint32_t> gone{0};
  uint32_t find(uint64_t key, const uint8_t *p, size_t n) {
    for (auto &[id, f] : all) {
      if (f.key != key || f.file->size() != n || memcmp(f.file->data(), p, n)) continue;
      if (!f.uses++) unused -= f.size;
      return id;
    }
    return 0;
  }
};
WebFonts &web_fonts() { static auto *w = new WebFonts; return *w; }
// The top two bits of a font's number in a list say how to smooth its glyphs: see `smoothed` in
// engine/paint/text.blood. Only macOS has these, as in Chromium.
constexpr uint32_t kSmoothing = 30, kFontNumber = (1u << kSmoothing) - 1;
enum Smoothing : uint32_t { kThin = 1, kSharp = 2, kExact = 3 };
uint32_t made_of(uint32_t font, uint32_t made) {
  std::lock_guard l(web_fonts().lock);
  if (auto f = web_fonts().all.find(font); f != web_fonts().all.end() && made) f->second.numbers.insert(made);
  return made;
}
// The web font that `font` was made of, or itself.
uint32_t origin_of(uint32_t font) {
  std::lock_guard l(web_fonts().lock);
  for (auto &[id, f] : web_fonts().all)
    if (f.numbers.count(font)) return id;
  return font;
}
// The one place that decides how glyphs look, for measuring and for drawing.
SkFont sized(const Font &f, float size, [[maybe_unused]] uint32_t number = 0) {
  SkFont r(f.face, size, 1, f.slanted ? -0.25f : 0);
#ifdef __APPLE__
  // As font_platform_data_mac.mm. Without a pixel geometry this draws gray, but with the weight that
  // LCD text has. Skia calls that weight hinting here.
  uint32_t smoothing = number >> kSmoothing;
  r.setEdging(smoothing == kThin ? SkFont::Edging::kAntiAlias : smoothing == kSharp ? SkFont::Edging::kAlias : SkFont::Edging::kSubpixelAntiAlias);
  r.setHinting(smoothing == kThin || smoothing == kExact ? SkFontHinting::kNone : SkFontHinting::kNormal);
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
  kShadowPath, kShadowGlyphs, kGradient, kTransform3d, kFilterLayer, kShape, kBackdrop, kWave,
  kImageTiles = 40, kSheet, kPlane, kBackdropLayer, kOps
};
// Words of each operation. The ones that end in a path or in glyphs have at least this many.
constexpr uint32_t kWords[kOps] = {0, 0, 0, 6, 5, 13, 5, 13, 25, 5, 10, 6, 9, 17, 1, 2, 5, 6, 14, 5, 5, 6, 28, 9, 6, 11, 17, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24, 9, 14, 17};
bool opens(uint32_t op) { return op == kSave || op == kLayer || op == kFilterLayer || op == kPlane || op == kSheet || op == kBackdropLayer; }
bool looks_below(uint32_t op) { return op == kBackdrop || op == kBackdropLayer; }
enum Filter : uint32_t { kMatrix, kBlur, kDropShadow, kShadowOnly, kLightness, kGraph, kFilters };
constexpr uint32_t kFilterWords[kFilters] = {20, 1, 4, 4, 0, 1};
enum Verb : uint32_t { kMove, kLineTo, kQuad, kCubic, kClose, kRect, kRRect, kArc, kConic, kUnion, kOval, kMinus, kFrame, kGrow, kVerbs };
constexpr uint32_t kVerbWords[kVerbs] = {2, 2, 4, 6, 0, 4, 12, 4, 5, 1, 4, 1, 4, 2};
constexpr uint32_t kShapeSharp = 1, kShapeEvenOdd = 2, kShapeStroke = 4, kShapeGradient = 8, kShapeText = 16, kShapePattern = 32;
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
constexpr uint32_t kFillSharp = 4;  // FILL_SHARP in engine/paint/ops.blood
std::shared_ptr<const Font> font_at(const uint8_t *p, size_t i) { return fonts().get(word(p, i) & kFontNumber); }
float number(const uint8_t *p, size_t i) { float v; memcpy(&v, p + i * 4, 4); return v; }

bool path_is_sound(const uint8_t *p, size_t i, size_t n) {
  while (i < n) {
    uint32_t v = word(p, i++);
    if (v >= kVerbs || kVerbWords[v] > n - i) return false;
    i += kVerbWords[v];
  }
  return true;
}
enum Node : uint32_t {
  kFloodNode, kOffsetNode, kBlurNode, kShadowNode, kMatrixNode, kBlendNode, kCompositeNode, kArithmeticNode, kMergeNode, kTableNode, kMorphNode, kNoiseNode,
  kDisplaceNode, kTileNode, kLinearNode, kSrgbNode, kLightNode, kConvolveNode, kListNode, kNodes
};
constexpr uint32_t kNodeWords[kNodes] = {4, 2, 2, 8, 20, 1, 1, 4, 0, 256, 3, 7, 3, 4, 0, 0, 16, 8, 1};
constexpr float kMostWeights = 1 << 16;
// How many words follow the area of a node. More than there are, if it makes no sense.
size_t node_words(const uint8_t *p, size_t i, size_t end) {
  uint32_t kind = word(p, i);
  if (kNodeWords[kind] > end - i - 7) return end;
  if (kind == kListNode) return 1 + size_t(word(p, i + 7));
  if (kind != kConvolveNode) return kNodeWords[kind];
  float across = number(p, i + 7), down = number(p, i + 8);
  return across >= 1 && down >= 1 && across <= kMostWeights && down <= kMostWeights ? 8 + size_t(across) * size_t(down) : end;
}
bool list_is_sound(const uint8_t *list, size_t words, bool &looks, int level = 0);
bool graph_is_sound(const uint8_t *p, size_t i, size_t end, bool &looks, int level) {
  if (i == end) return false;
  for (uint32_t made = 0; i < end; made++) {
    if (end - i < 7) return false;
    uint32_t kind = word(p, i);
    if (kind >= kNodes || word(p, i + 1) > made || word(p, i + 2) > made) return false;
    size_t n = node_words(p, i, end);
    if (n > end - i - 7) return false;
    if (kind == kListNode && !list_is_sound(p + (i + 8) * 4, n - 1, looks, level + 1)) return false;
    if (kind != kTableNode)
      for (size_t k = i + 3; k < i + 7 + (kind == kListNode ? 0 : n); k++)
        if (!std::isfinite(number(p, k))) return false;
    float v = kNodeWords[kind] ? number(p, i + 7) : 0;
    if (kind == kBlendNode && !(v >= 0 && v < float(std::size(kBlends)))) return false;
    if (kind == kCompositeNode && !(v >= 0 && v < 6)) return false;
    if (kind == kNoiseNode)
      for (size_t k : {10, 12, 13})
        if (!(number(p, i + k) >= 0 && number(p, i + k) <= 65536)) return false;
    if (kind == kDisplaceNode && !(number(p, i + 8) >= 0 && number(p, i + 8) < 4 && number(p, i + 9) >= 0 && number(p, i + 9) < 4)) return false;
    if (kind == kConvolveNode)
      for (size_t k : {11, 12})
        if (!(number(p, i + k) >= 0 && number(p, i + k) < number(p, i + k - 4))) return false;
    i += 7 + n;
  }
  return true;
}
bool filters_are_sound(const uint8_t *p, size_t i, size_t n, bool &looks, int level) {
  while (i < n) {
    uint32_t f = word(p, i++);
    if (f >= kFilters || kFilterWords[f] > n - i) return false;
    if (f == kGraph) {
      uint32_t inside = word(p, i);
      if (inside > n - i - 1 || !graph_is_sound(p, i + 1, i + 1 + inside, looks, level)) return false;
      i += inside;
    }
    i += kFilterWords[f];
  }
  return true;
}
constexpr int kMaxListDepth = 8;
constexpr float kFarthest = 1 << 26;  // of a sheet, in px
// Checks everything that drawing relies on, so that a bad list leaves no trace. Tells whether it has a
// backdrop filter.
bool list_is_sound(const uint8_t *list, size_t words, bool &looks, int level) {
  if (level > kMaxListDepth) return false;
  size_t depth = 0;
  bool has_text_layer = false;  // which is read up to its end
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++), op = head & 0xff;
    size_t n = head >> 8;
    if (op == 0 || op >= kOps || (op > kWave && op < kImageTiles) || n > words - at) return false;
    const uint8_t *p = list + at * 4;
    bool open = op == kGlyphs || op == kClipInk || op == kClipPath || op == kFillPath || op == kStrokePath || op == kShadowPath || op == kShadowGlyphs ||
                op == kGradient || op == kFilterLayer || op == kShape || looks_below(op) || op == kPlane;
    bool has_corner = ((op == kImage || op == kImageTiles) && n == kWords[op] + 2) || (op == kLayer && n == kWords[op] + 4);
    if (open ? n < kWords[op] : n != kWords[op] && !has_corner) return false;
    switch (op) {
      case kSheet:
        // !(a <= b), so that NaN is refused as well.
        for (size_t i = 0; i < 8; i++) if (!(std::abs(number(p, i)) <= kFarthest)) return false;
        [[fallthrough]];
      case kSave: depth++; break;
      case kPlane: if ((n - kWords[op]) % 2 || (n > kWords[op] && n < kWords[op] + 6) || !(number(p, 12) > 0)) return false; depth++; break;
      case kRestore: if (!depth--) return false; break;
      case kLayer: if (word(p, 1) >= std::size(kBlends)) return false; depth++, has_text_layer |= n != kWords[op]; break;
      case kFilterLayer: if (word(p, 1) >= std::size(kBlends) || !filters_are_sound(p, 6, n, looks, level)) return false; depth++; break;
      case kBackdropLayer: depth++; [[fallthrough]];
      case kBackdrop: if (!filters_are_sound(p, 17, n, looks, level)) return false; looks = true; break;
      case kGradient: if ((n - kWords[op]) % 5 || word(p, 18) > 2 || word(p, 19) >> 8 >= std::size(kBlends) || word(p, 20) >= std::size(kSpaces) || word(p, 21) > 3) return false; break;
      case kShadowPath: if (word(p, 4) > 2 || !path_is_sound(p, 5, n)) return false; break;
      case kGlyphs: case kClipInk: case kShadowGlyphs: if ((n - kWords[op]) % 3) return false; break;
      case kShape:
        if (word(p, 6) > 2 || word(p, 7) > 2 || word(p, 10) % 2 || word(p, 10) > n - kWords[op]) return false;
        if (size_t at = kWords[op] + word(p, 10); word(p, 0) & (kShapeGradient | kShapePattern | kShapeText)) {
          if (word(p, 0) & kShapeGradient) {
            if (n - at < 15 || word(p, at) > 1 || (word(p, at + 1) & 3) > 2 || word(p, at + 1) >> 2 >= std::size(kSpaces) || !word(p, at + 14) || word(p, at + 14) > (n - at - 15) / 5) return false;
            at += 15 + 5 * word(p, at + 14);
          } else if (word(p, 0) & kShapePattern) {
            if (n - at < 11 || word(p, at + 10) > n - at - 11 || !list_is_sound(p + (at + 11) * 4, word(p, at + 10), looks, level + 1)) return false;
            at += 11 + word(p, at + 10);
          }
          if (word(p, 0) & kShapeText ? n - at < 2 || (n - at) % 3 != 2 : !path_is_sound(p, at, n)) return false;
        } else if (!path_is_sound(p, at, n)) return false;
        break;
      case kImage: if (word(p, 9) > 3) return false; break;
      case kImageTiles: if (word(p, 1) > 2) return false; break;
      case kFillPath: if ((word(p, 1) & ~kFillSharp) > 2) return false; [[fallthrough]];
      case kClipPath: case kStrokePath: if (!path_is_sound(p, kWords[op], n)) return false; break;
      default: break;
    }
    at += n;
  }
  return !depth || !has_text_layer;
}

SkRect rect_at(const uint8_t *p, size_t i) { return SkRect::MakeXYWH(number(p, i), number(p, i + 1), number(p, i + 2), number(p, i + 3)); }
SkRRect rrect_at(const uint8_t *p, size_t i) {
  SkVector radii[4];
  memcpy(static_cast<void *>(radii), p + (i + 4) * 4, sizeof radii);
  SkRRect r;
  r.setRectRadii(rect_at(p, i), radii);
  return r;
}
// A shape with a line along its edge, or without it. BorderShapePainter::OuterPath and InnerPath.
SkPath grown(const SkPath &path, float by, float join) {
  SkPaint line;
  line.setStyle(SkPaint::kStroke_Style);
  line.setStrokeWidth(std::abs(by) * 2);
  if (join == 1 && !(path.getSegmentMasks() & ~SkPath::kLine_SegmentMask)) line.setStrokeMiter(1e10f);
  if (join == 2) line.setStrokeJoin(SkPaint::kRound_Join);
  SkPathBuilder edge;
  if (!skpathutils::FillPathWithPaint(path, line, &edge)) return path;
  return ::Op(path, edge.detach(), by < 0 ? kDifference_SkPathOp : kUnion_SkPathOp).value_or(path);
}
SkPath path_at(const uint8_t *p, size_t i, size_t n, uint32_t rule) {
  std::optional<SkPath> before;
  SkPathOp op = kUnion_SkPathOp;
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
      case kGrow: b = SkPathBuilder(grown(b.detach(), number(p, i), number(p, i + 1))); break;
      case kFrame:
        before = ::Op(SkPath::Rect(rect_at(p, i)), before ? ::Op(*before, b.detach(), op).value_or(SkPath()) : b.detach(), kDifference_SkPathOp);
        return before.value_or(SkPath());
      case kUnion: case kMinus:
        if (before) before = ::Op(*before, b.detach(), op).value_or(SkPath());
        else before = b.detach();
        op = v == kMinus ? kDifference_SkPathOp : kUnion_SkPathOp;
        b.setFillType(number(p, i) == 1 ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
        break;
      default: b.addRRect(rrect_at(p, i), SkPathDirection::kCW, 0); break;
    }
    i += kVerbWords[v];
  }
  if (before) return ::Op(*before, b.detach(), op).value_or(SkPath());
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
SkMatrix matrix_at(const uint8_t *p, size_t i) {
  return SkMatrix::MakeAll(number(p, i), number(p, i + 2), number(p, i + 4), number(p, i + 1), number(p, i + 3), number(p, i + 5), 0, 0, 1);
}
SkMatrix matrix3_at(const uint8_t *p) {
  float m[9];
  memcpy(m, p, sizeof m);
  return SkMatrix::MakeAll(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
}
// As gradient.cc for SVG, which mixes colors before it multiplies them by alpha.
sk_sp<SkShader> shape_gradient(const uint8_t *p) {
  constexpr SkTileMode modes[] = {SkTileMode::kClamp, SkTileMode::kMirror, SkTileMode::kRepeat};
  std::vector<SkColor4f> colors;
  std::vector<float> at;
  auto stop = [&](float offset, size_t i) {
    at.push_back(offset);
    colors.push_back({number(p, i + 1), number(p, i + 2), number(p, i + 3), number(p, i + 4)});
  };
  size_t end = 15 + 5 * word(p, 14);
  if (number(p, 15) > 0) stop(0, 15);
  for (size_t i = 15; i < end; i += 5) stop(number(p, i), i);
  if (at.back() < 1) stop(1, end - 5);
  Mix mix{Mix::InPremul::kNo, kSpaces[word(p, 1) >> 2]};
  SkGradient g({{colors.data(), colors.size()}, {at.data(), at.size()}, modes[word(p, 1) & 3]}, mix);
  float v[6];
  memcpy(v, p + 2 * 4, sizeof v);
  SkMatrix to = matrix_at(p, 8);
  if (word(p, 0)) return SkShaders::TwoPointConicalGradient({v[0], v[1]}, std::max(v[2], 0.f), {v[3], v[4]}, std::max(v[5], 0.f), g, &to);
  SkPoint ends[] = {{v[0], v[1]}, {v[2], v[3]}};
  return SkShaders::LinearGradient(ends, g, &to);
}
void play(SkCanvas &canvas, const uint8_t *list, size_t words);
// As cc's PaintShader for a paint record.
sk_sp<SkShader> shape_pattern(const uint8_t *p) {
  SkRect tile = rect_at(p, 0);
  SkMatrix to = matrix_at(p, 4);
  SkPictureRecorder recorder;
  play(*recorder.beginRecording(tile), p + 11 * 4, word(p, 10));
  return recorder.finishRecordingAsPicture()->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat, SkFilterMode::kLinear, &to, &tile);
}
// Where the path or the letters of a shape start.
size_t shape_start(const uint8_t *p) {
  size_t at = 11 + word(p, 10);
  if (word(p, 0) & kShapeGradient) return at + 15 + 5 * word(p, at + 14);
  return word(p, 0) & kShapePattern ? at + 11 + word(p, at + 10) : at;
}
void set_pen(SkPaint &paint, const uint8_t *p) {
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(number(p, 5));
  paint.setStrokeCap(static_cast<SkPaint::Cap>(word(p, 6)));
  paint.setStrokeJoin(static_cast<SkPaint::Join>(word(p, 7)));
  paint.setStrokeMiter(number(p, 8));
}
// The path may be known already, from `LongPath`, or even what there is to fill.
struct KnownPath { const SkPath *path = nullptr; bool is_line = false; };
void draw_shape(SkCanvas &canvas, const uint8_t *p, size_t n, KnownPath known = {}) {
  uint32_t flags = word(p, 0), dashes = word(p, 10);
  size_t at = shape_start(p), shades = 11 + dashes;
  SkPaint paint;
  paint.setAntiAlias(!(flags & kShapeSharp));
  paint.setColor4f({number(p, 1), number(p, 2), number(p, 3), number(p, 4)});
  if (flags & kShapeGradient) {
    paint.setColor4f({0, 0, 0, number(p, 4)});
    paint.setDither(true);
    paint.setShader(shape_gradient(p + shades * 4));
    if (!paint.getShader()) return;
  } else if (flags & kShapePattern) {
    paint.setColor4f({0, 0, 0, number(p, 4)});
    paint.setShader(shape_pattern(p + shades * 4));
    if (!paint.getShader()) return;
  }
  if (known.path && !known.is_line) return canvas.drawPath(*known.path, paint);
  if (flags & kShapeStroke) {
    set_pen(paint, p);
    if (dashes) {
      std::vector<float> dash(dashes);
      memcpy(dash.data(), p + 11 * 4, dashes * 4);
      paint.setPathEffect(SkDashPathEffect::Make({dash.data(), dash.size()}, number(p, 9)));
    }
  }
  if (flags & kShapeText) {
    auto f = font_at(p, at);
    const Glyphs &g = glyphs_at(p, at + 2, n);
    if (!f || g.ids.empty()) return;
    SkFont font = sized(*f, number(p, at + 1), word(p, at));
    canvas.drawGlyphs({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, {0, 0}, font, paint);
    return;
  }
  if (known.path) return nt_sk_draw_stroke(canvas, *known.path, paint);
  SkPath path = path_at(p, at, n, flags & kShapeEvenOdd ? 1 : 0);
  // Skia has its own ways to draw these two, which Blink uses.
  bool alone = at < n && at + 1 + kVerbWords[word(p, at)] == n;
  SkMatrix m = canvas.getTotalMatrix();
  // Skia works out anew whether a path it has scaled is convex, and rounding can change the answer with
  // the place on the page. These shapes scale without a path.
  bool rounded = alone && (word(p, at) == kOval || word(p, at) == kRRect);
  if (rounded && !(flags & (kShapeStroke | kShapeGradient | kShapePattern)) && m.isScaleTranslate()) {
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
// ToEnclosingClipRect in cc.
void clip_outward(SkCanvas &canvas, const SkRect &r) {
  SkRect to = canvas.getTotalMatrix().mapRect(r);
  auto near = [](float v, float whole) { return std::abs(v - std::round(v)) < 1e-3f ? std::round(v) : whole; };
  SkMatrix m = canvas.getTotalMatrix();
  canvas.resetMatrix();
  canvas.clipRect(SkRect::MakeLTRB(near(to.fLeft, std::floor(to.fLeft)), near(to.fTop, std::floor(to.fTop)), near(to.fRight, std::ceil(to.fRight)), near(to.fBottom, std::ceil(to.fBottom))));
  canvas.setMatrix(m);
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

void draw_glyphs(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = font_at(p, 0);
  const Glyphs &g = glyphs_at(p, 5, n);
  if (f && !g.ids.empty()) canvas.drawGlyphs({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, {number(p, 3), number(p, 4)}, sized(*f, number(p, 1), word(p, 0)), fill(word(p, 2)));
}
// As TextPainter::ClipDecorationLine: a line leaves room around the glyphs that it crosses.
void clip_ink(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = font_at(p, 0);
  const Glyphs &g = glyphs_at(p, 5, n);
  if (!f || g.ids.empty()) return;
  float top = number(p, 2), bottom = number(p, 3), reach = number(p, 4);
  std::vector<SkScalar> x = sized(*f, number(p, 1)).getIntercepts({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, top, bottom);
  for (size_t i = 0; i + 1 < x.size(); i += 2)
    canvas.clipRect({x[i] - reach, top - 1, x[i + 1] + reach, bottom + 1}, SkClipOp::kDifference, false);
}

SkPaint shadow(uint32_t rgba, float sigma) {
  SkPaint p = fill(rgba);
  if (sigma > 0) p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));
  return p;
}
void draw_glyph_shadow(SkCanvas &canvas, const uint8_t *p, size_t n) {
  auto f = font_at(p, 0);
  const Glyphs &g = glyphs_at(p, 6, n);
  if (f && !g.ids.empty())
    canvas.drawGlyphs({g.ids.data(), g.ids.size()}, {g.at.data(), g.at.size()}, {number(p, 3), number(p, 4)}, sized(*f, number(p, 1), word(p, 0)), shadow(word(p, 2), number(p, 5)));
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
  SkGradient g({{colors.data(), colors.size()}, {at.data(), at.size()}, word(p, 19) & 1 ? SkTileMode::kRepeat : SkTileMode::kClamp}, mix);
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
  paint.setBlendMode(kBlends[word(p, 19) >> 8]);
  // Without a shader, such as for a gradient of no length, there is nothing to draw.
  if (paint.getShader()) canvas.drawRRect(rrect_at(p, 0), paint);
}
// As DecorationLinePainter::PaintWavyTextDecoration in Blink: one wave is a tile, black to take the color
// later, and repeats without smoothing. The curve lies half a px below the line that `top` counts from.
void draw_wave(SkCanvas &canvas, const SkRect &r, float shift, float length, float height, float width, float top, uint32_t color) {
  if (!(length > 0) || !(r.height() > 0)) return;
  SkPathBuilder path;
  path.moveTo(-length, 0.5f);
  for (float x = -length; x < 2 * length; x += length) path.cubicTo(x + length * 0.5f, 0.5f + height, x + length * 0.5f, 0.5f - height, x + length, 0.5f);
  SkPictureRecorder recorder;
  SkRect tile = SkRect::MakeWH(length, r.height());
  SkCanvas *to = recorder.beginRecording(tile);
  to->translate(0, -top);
  to->drawPath(path.detach(), stroke(width, 0xff));
  SkPaint paint = fill(0xff);
  paint.setShader(recorder.finishRecordingAsPicture()->makeShader(SkTileMode::kRepeat, SkTileMode::kDecal, SkFilterMode::kNearest, nullptr, &tile));
  paint.setColorFilter(SkColorFilters::Blend(fill(color).getColor4f(), nullptr, SkBlendMode::kSrcIn));
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.translate(r.x() - shift, r.y());
  canvas.drawRect(SkRect::MakeXYWH(shift, 0, r.width(), r.height()), paint);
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
  // Deep inside of it nothing is blurred.
  if (SkRect inner = m.mapRect(shape.rect().makeInset(wide(SkRRect::kUpperLeft_Corner, SkRRect::kLowerRight_Corner) + wide(SkRRect::kUpperRight_Corner, SkRRect::kLowerLeft_Corner),
                                                      high(SkRRect::kUpperLeft_Corner, SkRRect::kLowerRight_Corner) + high(SkRRect::kUpperRight_Corner, SkRRect::kLowerLeft_Corner)))
                         .makeInset(3 * sigma + 1, 3 * sigma + 1);
      m.isScaleTranslate() && inner.isSorted() && inner.contains(SkRect::Make(seen))) {
    SkPaint even = paint;
    even.setMaskFilter(nullptr);
    canvas.drawRRect(shape, even);
    return true;
  }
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
struct LeftToLook {
  struct Level { int saves; float left; };
  std::vector<Level> levels;
  float most = kMostReach;
  float left() const { return levels.empty() ? most : levels.back().left; }
};
thread_local LeftToLook reaching;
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

// The same for one that differs across and down.
void narrow(float &across, float &down, float scale, float &left) {
  float wide = std::max(across, down), now = bounded(wide, scale, left);
  if (now < wide) across *= now / wide, down *= now / wide;
}
// How far a node of a graph looks, in the filters' own px.
float node_reach(const uint8_t *p, size_t i) {
  auto v = [&](size_t k) { return std::abs(number(p, i + 7 + k)); };
  switch (word(p, i)) {
    case kOffsetNode: return std::max(v(0), v(1));
    case kBlurNode: return 3 * std::max(v(0), v(1));
    case kShadowNode: return std::max(v(0), v(1)) + 3 * std::max(v(2), v(3));
    case kMorphNode: return std::max(v(1), v(2));
    case kDisplaceNode: return v(0) / 2;
    case kConvolveNode: return std::max(v(0), v(1));
    default: return 0;
  }
}

// As cc's LightingDistantPaintFilter and its like, for the values of a node.
sk_sp<SkImageFilter> light(const float *v, const sk_sp<SkImageFilter> &in, const SkRect &crop) {
  SkPoint3 at = {v[8], v[9], v[10]}, target = {v[11], v[12], v[13]};
  SkColor color = SkColor4f{v[5], v[6], v[7], 1}.toSkColor();
  if (v[0] > 0) {
    if (v[1] < 1) return SkImageFilters::DistantLitSpecular(at, color, v[2], v[3], v[4], in, crop);
    if (v[1] < 2) return SkImageFilters::PointLitSpecular(at, color, v[2], v[3], v[4], in, crop);
    return SkImageFilters::SpotLitSpecular(at, target, v[14], v[15], color, v[2], v[3], v[4], in, crop);
  }
  if (v[1] < 1) return SkImageFilters::DistantLitDiffuse(at, color, v[2], v[3], in, crop);
  if (v[1] < 2) return SkImageFilters::PointLitDiffuse(at, color, v[2], v[3], in, crop);
  return SkImageFilters::SpotLitDiffuse(at, target, v[14], v[15], color, v[2], v[3], in, crop);
}
// As cc's render_surface_filters.cc.
// As Blink's fe_*.cc build cc's paint filters, which are these.
sk_sp<SkImageFilter> graph_at(const uint8_t *p, size_t i, size_t end, const sk_sp<SkImageFilter> &source, float scale, float &left) {
  std::vector<sk_sp<SkImageFilter>> made;
  auto input = [&](uint32_t k) { return k ? made[k - 1] : source; };
  auto colored = [](sk_sp<SkColorFilter> c, sk_sp<SkImageFilter> in, const SkRect &crop) { return SkImageFilters::ColorFilter(std::move(c), std::move(in), crop); };
  while (i < end) {
    uint32_t kind = word(p, i);
    sk_sp<SkImageFilter> a = input(word(p, i + 1)), b = input(word(p, i + 2)), f;
    SkRect crop = rect_at(p, i + 3);
    float v[20] = {};
    if (kind != kTableNode && kind != kListNode) memcpy(v, p + (i + 7) * 4, kNodeWords[kind] * 4);
    switch (kind) {
      case kFloodNode: f = SkImageFilters::Shader(SkShaders::Color(SkColor4f{v[0], v[1], v[2], v[3]}, nullptr), crop); break;
      case kOffsetNode: f = SkImageFilters::Offset(v[0], v[1], a, crop); break;
      case kBlurNode:
        narrow(v[0], v[1], scale, left);
        f = SkImageFilters::Blur(v[0], v[1], SkTileMode::kDecal, a, crop);
        break;
      case kShadowNode:
        narrow(v[2], v[3], scale, left);
        f = SkImageFilters::DropShadow(v[0], v[1], v[2], v[3], SkColor4f{v[4], v[5], v[6], v[7]}, nullptr, a, crop);
        break;
      case kMatrixNode: f = colored(SkColorFilters::Matrix(v), a, crop); break;
      case kBlendNode: f = SkImageFilters::Blend(kBlends[int(v[0])], a, b, crop); break;
      case kCompositeNode: {
        constexpr SkBlendMode how[] = {SkBlendMode::kSrcOver, SkBlendMode::kSrcIn, SkBlendMode::kSrcOut, SkBlendMode::kSrcATop, SkBlendMode::kXor, SkBlendMode::kPlus};
        f = SkImageFilters::Blend(how[int(v[0])], a, b, crop);
        break;
      }
      case kArithmeticNode: f = SkImageFilters::Arithmetic(v[0], v[1], v[2], v[3], true, a, b, crop); break;
      case kMergeNode: f = SkImageFilters::Merge(a, b, crop); break;
      case kTableNode: {
        const uint8_t *t = p + (i + 7) * 4;
        f = colored(SkColorFilters::TableARGB(t + 768, t, t + 256, t + 512), a, crop);
        break;
      }
      case kMorphNode: f = v[0] > 0 ? SkImageFilters::Dilate(v[1], v[2], a, crop) : SkImageFilters::Erode(v[1], v[2], a, crop); break;
      case kNoiseNode: {
        SkISize size = SkISize::Make(int(v[5]), int(v[6]));
        auto make = v[0] > 0 ? SkShaders::MakeFractalNoise : SkShaders::MakeTurbulence;
        f = SkImageFilters::Shader(make(v[1], v[2], int(v[3]), v[4], size.isEmpty() ? nullptr : &size), crop);
        break;
      }
      case kDisplaceNode: f = SkImageFilters::DisplacementMap(SkColorChannel(int(v[1])), SkColorChannel(int(v[2])), v[0], a, b, crop); break;
      case kLightNode: f = light(v, a, crop); break;
      case kConvolveNode: {
        std::vector<float> weights(size_t(v[0]) * size_t(v[1]));
        memcpy(weights.data(), p + (i + 15) * 4, weights.size() * 4);
        f = SkImageFilters::MatrixConvolution({int(v[0]), int(v[1])}, weights.data(), v[2], v[3], {int(v[4]), int(v[5])}, SkTileMode(std::clamp(int(v[6]), 0, 3)), v[7] > 0, a, crop);
        break;
      }
      case kListNode: {
        SkPictureRecorder recorder;
        play(*recorder.beginRecording(crop), p + (i + 8) * 4, word(p, i + 7));
        f = SkImageFilters::Picture(recorder.finishRecordingAsPicture(), crop);
        break;
      }
      case kTileNode: f = SkImageFilters::Tile(SkRect::MakeXYWH(v[0], v[1], v[2], v[3]), crop, a); break;
      default: f = colored(kind == kLinearNode ? SkColorFilters::SRGBToLinearGamma() : SkColorFilters::LinearToSRGBGamma(), a, crop); break;
    }
    // Skia answers nothing for values that it refuses, and nothing would mean what is drawn.
    made.push_back(f ? f : SkImageFilters::Empty());
    i += 7 + node_words(p, i, end);
  }
  return made.back();
}
sk_sp<SkImageFilter> filters_at(const uint8_t *p, size_t i, size_t n, float scale, float &left) {
  sk_sp<SkImageFilter> f;
  while (i < n) {
    uint32_t kind = word(p, i++);
    if (kind == kGraph) {
      size_t end = i + 1 + word(p, i);
      f = graph_at(p, i + 1, end, f, scale, left);
      i = end;
      continue;
    }
    float v[20];
    memcpy(v, p + i * 4, kFilterWords[kind] * 4);
    switch (kind) {
      case kMatrix: f = SkImageFilters::ColorFilter(SkColorFilters::Matrix(v), std::move(f)); break;
      case kBlur:
        v[0] = bounded(v[0], scale, left);
        f = SkImageFilters::Blur(v[0], v[0], SkTileMode::kDecal, std::move(f));
        break;
      case kLightness: f = SkImageFilters::ColorFilter(SkLumaColorFilter::Make(), std::move(f)); break;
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
    if (f == kGraph) i += word(p, i);
    i += kFilterWords[f];
  }
  return sum;
}

bool has_graph(const uint8_t *p, size_t i, size_t n) {
  for (; i < n; i += 1 + kFilterWords[word(p, i)]) if (word(p, i) == kGraph) return true;
  return false;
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
    if (opens(op)) outer.push_back(m);
    if (op == kPlane) m.preConcat(matrix3_at(p));
    else if (op == kRestore) { m = outer.back(); outer.pop_back(); }
    else if (op == kTransform) m.preConcat(SkMatrix::MakeAll(number(p, 0), number(p, 2), number(p, 4), number(p, 1), number(p, 3), number(p, 5), 0, 0, 1));
    else if (op == kTransform3d) m.preConcat(matrix3_at(p));
    else if (looks_below(op)) {
      float reach = filter_reach(p, 17, n);
      // Where the steps of an SVG filter look isn't known, but they see no further than the box.
      bool far = has_graph(p, 17, n);
      if (reach == 0 && !far) continue;
      SkRect r = m.mapRect(rect_at(p, 0));
      float scale = far || m.hasPerspective() ? -1 : m.getMaxScale();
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

// An image can end in the corner that its places count from in Chromium. As floats, places far down a page have
// fewer bits left for the parts of a px, which decide between two pixels of an image. Moves the canvas there and
// answers by how much.
SkVector count_from_corner(SkCanvas &canvas, uint32_t op, const uint8_t *p, size_t n) {
  if (n == kWords[op]) return {0, 0};
  SkVector by = {number(p, n - 2), number(p, n - 1)};
  canvas.translate(by.x(), by.y());
  return by;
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

// Where a group with text starts in Blink. The letters count with what they show outside of the box of their text.
SkRect with_letters(const uint8_t *list, size_t words, SkRect bounds);
SkRect bounds_with_letters(const uint8_t *p) {
  const uint8_t *list = p + 10 * 4;
  size_t end = 0;
  for (size_t depth = 1; depth; end += 1 + (word(list, end) >> 8)) {
    uint32_t op = word(list, end) & 0xff;
    if (opens(op)) depth++;
    else if (op == kRestore) depth--;
  }
  return with_letters(list, end, rect_at(p, 6));
}

void draw(SkCanvas &canvas, uint32_t op, const uint8_t *p, size_t n) {
  switch (op) {
    // Only the compositor puts a sheet on tiles. See `draw_sheet`.
    case kSave: case kSheet: canvas.save(); break;
    case kRestore:
      canvas.restore();
      if (!reaching.levels.empty() && canvas.getSaveCount() <= reaching.levels.back().saves) reaching.levels.pop_back();
      break;
    case kTransform:
      canvas.concat(SkMatrix::MakeAll(number(p, 0), number(p, 2), number(p, 4), number(p, 1), number(p, 3), number(p, 5), 0, 0, 1));
      break;
    case kClipRect:
      if (word(p, 4) & 8 && canvas.getTotalMatrix().isScaleTranslate()) clip_outward(canvas, rect_at(p, 0));
      // The plane inside knows this rectangle, and cuts itself, unless the clip is one of `clip-path`.
      else if ((word(p, 4) & 24) == 8 && !canvas.getTotalMatrix().rectStaysRect()) break;
      else canvas.clipRect(rect_at(p, 0), clip_op(word(p, 4)), word(p, 4) & 1);
      break;
    case kClipRRect:
      if (word(p, 12) & 8 && canvas.getTotalMatrix().isScaleTranslate()) clip_outward(canvas, rect_at(p, 0));
      canvas.clipRRect(rrect_at(p, 0), clip_op(word(p, 12)), word(p, 12) & 1);
      break;
    case kClipPath: canvas.clipPath(path_at(p, 1, n, word(p, 0) >> 2 & 1), clip_op(word(p, 0)), word(p, 0) & 1); break;
    case kFillRect: canvas.drawRect(rect_at(p, 0), fill(word(p, 4))); break;
    case kFillRRect: canvas.drawRRect(rrect_at(p, 0), fill(word(p, 12))); break;
    case kFillDRRect: canvas.drawDRRect(rrect_at(p, 0), rrect_at(p, 12), fill(word(p, 24))); break;
    case kFillPath: {
      SkPaint paint = fill(word(p, 0));
      if (word(p, 1) & kFillSharp) paint.setAntiAlias(false);
      canvas.drawPath(path_at(p, 2, n, word(p, 1) & ~kFillSharp), paint);
      break;
    }
    case kStrokePath: nt_sk_draw_stroke(canvas, path_at(p, 5, n, 0), stroke_at(p, 0)); break;
    case kStrokeRect: canvas.drawRect(rect_at(p, 0), stroke(number(p, 4), word(p, 5))); break;
    case kStrokeRRect: {
      SkPaint line = stroke(std::abs(number(p, 12)), word(p, 13));
      line.setAntiAlias(number(p, 12) >= 0);
      canvas.drawRRect(rrect_at(p, 0), line);
      break;
    }
    case kLine: canvas.drawLine(number(p, 0), number(p, 1), number(p, 2), number(p, 3), stroke_at(p, 4)); break;
    case kGlyphs: draw_glyphs(canvas, p, n); break;
    case kClipInk: clip_ink(canvas, p, n); break;
    case kImage: {
      SkAutoCanvasRestore restore(&canvas, true);
      SkVector by = count_from_corner(canvas, op, p, n);
      draw_image(canvas, word(p, 0), rect_at(p, 1), rect_at(p, 5).makeOffset(-by), word(p, 9));
      break;
    }
    case kImageTiles: {
      SkAutoCanvasRestore restore(&canvas, true);
      SkVector by = count_from_corner(canvas, op, p, n);
      draw_image_tiles(canvas, word(p, 0), word(p, 1), rrect_at(p, 2).makeOffset(-by.x(), -by.y()), {number(p, 14), number(p, 15)}, {number(p, 16), number(p, 17)}, {number(p, 18), number(p, 19)}, rect_at(p, 20));
      break;
    }
    case kTransform3d: canvas.concat(matrix3_at(p)); break;
    // How a plane is drawn that lies in too many others.
    case kPlane:
      if (number(p, 11) < 1) canvas.saveLayerAlphaf(nullptr, std::max(0.f, number(p, 11)));
      else canvas.save();
      if (n > kWords[kPlane]) {
        std::vector<SkPoint> cut;
        for (size_t i = kWords[kPlane]; i < n; i += 2) cut.push_back({number(p, i), number(p, i + 1)});
        canvas.clipPath(SkPath::Polygon({cut.data(), cut.size()}, true));
      }
      canvas.concat(matrix3_at(p));
      break;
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
    case kWave: draw_wave(canvas, rect_at(p, 0), number(p, 4), number(p, 5), number(p, 6), number(p, 7), number(p, 8), word(p, 9)); break;
    case kBackdrop: case kBackdropLayer: {
      // As SoftwareRenderer::GetBackdropFilterShader in Chromium's viz has it. Under a transform or at a
      // scale of 2, that one takes the mirror's place in the wrong px, so that the blur fades out before
      // the right and lower edges. Chromium's GPU renderer doesn't, and neither does this.
      int count = canvas.getSaveCount();
      if (op == kBackdrop) canvas.save();
      SkRect seen = whole_px(canvas.getTotalMatrix(), rect_at(p, 0));
      canvas.clipRRect(rrect_at(p, 4), true);
      float left = reaching.left();
      if (SkRect near; !has_graph(p, 17, n) && near_enough(canvas, seen, filter_reach(p, 17, n), &near)) seen = near;
      sk_sp<SkImageFilter> source = SkImageFilters::Crop(seen, SkTileMode::kMirror, nullptr);
      sk_sp<SkImageFilter> f = SkImageFilters::Compose(filters_at(p, 17, n, scale_near(canvas.getTotalMatrix(), rect_at(p, 0)), left), std::move(source));
      SkPaint paint;
      paint.setAlphaf(number(p, 16));
      canvas.saveLayer(SkCanvas::SaveLayerRec(&seen, &paint, f.get(), 0));
      if (op == kBackdrop) canvas.restoreToCount(count);
      break;
    }
    case kLayer: case kFilterLayer: {
      // The bounds tell how much to keep, not what to cut off: Skia grows them for the filters.
      SkRect bounds = op == kLayer && n == 10 ? bounds_with_letters(p) : rect_at(p, 2);
      SkPaint paint;
      // Skia starts the layer of a color filter elsewhere than that of an image filter, which shows in dither.
      if (op == kFilterLayer && n == 7 && word(p, 6) == kLightness) paint.setColorFilter(SkLumaColorFilter::Make());
      else if (op == kFilterLayer) {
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

void play(SkCanvas &canvas, const uint8_t *list, size_t words) {
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++);
    draw(canvas, head & 0xff, list + at * 4, head >> 8);
    at += head >> 8;
  }
}

// Around all that an operation draws, before transforms and clips. False when that isn't known.
class Reach {
 public:
  static constexpr SkRect kNowhere = {SK_ScalarInfinity, SK_ScalarInfinity, SK_ScalarNegativeInfinity, SK_ScalarNegativeInfinity};
  static bool of(uint32_t op, const uint8_t *p, size_t n, SkRect &out) {
    Reach r;
    switch (op) {
      case kFillRect: case kFillRRect: case kFillDRRect: case kGradient: r.add(rect_at(p, 0)); break;
      case kStrokeRect: r.add(rect_at(p, 0)), r.grow(number(p, 4)); break;
      case kStrokeRRect: r.add(rect_at(p, 0)), r.grow(std::abs(number(p, 12))); break;
      case kImage: r.add(rect_at(p, 5)); break;
      case kImageTiles: r.add(rect_at(p, 2)); break;
      case kWave: r.add(rect_at(p, 0)); break;
      case kLine: r.add(number(p, 0), number(p, 1)), r.add(number(p, 2), number(p, 3)), r.grow(number(p, 4)); break;
      case kGlyphs: r.glyphs(p, 5, n, word(p, 0), number(p, 1)), r.r_.offset(number(p, 3), number(p, 4)); break;
      case kFillPath: if ((word(p, 1) & 3) == 2) return false; r.path(p, 2, n); break;
      // A miter reaches four half widths.
      case kStrokePath: r.path(p, 5, n), r.grow(number(p, 0) * 2); break;
      case kShape:
        if (size_t at = shape_start(p); word(p, 0) & kShapeText) r.glyphs(p, at + 2, n, word(p, at), number(p, at + 1));
        else r.path(p, at, n);
        // Square ends reach further than half the width, and a miter as far as its limit.
        if (word(p, 0) & kShapeStroke) r.grow(number(p, 5) * std::max(1.f, number(p, 8)));
        break;
      default: return false;
    }
    out = r.r_;
    return out.isFinite();
  }

  // The box of a line of text with its ink, which is what cc knows of it.
  static SkRect of_text(const uint8_t *p, size_t n) {
    auto f = font_at(p, 0);
    if (!f) return kNowhere;
    SkFont font = sized(*f, number(p, 1), word(p, 0));
    SkFontMetrics m;
    font.getMetrics(&m);
    Reach r;
    for (size_t i = 5; i < n; i += 3) {
      float x = number(p, 3) + number(p, i + 1), y = number(p, 4) + number(p, i + 2);
      r.add(x, y - std::round(-m.fAscent)), r.add(x, y + std::round(m.fDescent));
      if (SkRect ink = font.getBounds(SkGlyphID(word(p, i)), nullptr); !ink.isEmpty()) r.add(ink.makeOffset(x, y));
    }
    return r.r_;
  }

 private:
  void add(float x, float y) { r_.setLTRB(std::min(r_.fLeft, x), std::min(r_.fTop, y), std::max(r_.fRight, x), std::max(r_.fBottom, y)); }
  void add(const SkRect &a) { add(a.fLeft, a.fTop), add(a.fRight, a.fBottom); }
  void grow(float by) { r_.outset(std::abs(by), std::abs(by)); }
  // Glyphs reach out of their font size.
  void glyphs(const uint8_t *p, size_t i, size_t n, uint32_t font, float size) {
    for (; i < n; i += 3) add(number(p, i + 1), number(p, i + 2));
    grow(size * nt_sk_font_reach(font));
  }
  // A curve stays between its end and control points.
  void path(const uint8_t *p, size_t i, size_t n) {
    for (size_t k = i; k < n; k += 1 + kVerbWords[word(p, k)])
      if (word(p, k) == kGrow) return add(path_at(p, i, n, 0).getBounds());
    while (i < n) {
      uint32_t v = word(p, i++);
      if (v == kRect || v == kRRect || v == kOval || v == kFrame) add(rect_at(p, i));
      else if (v == kUnion) add(-SK_ScalarInfinity, 0);
      else if (v == kMinus);
      else for (size_t k = 0; k + 1 < kVerbWords[v]; k += 2) add(number(p, i + k), number(p, i + k + 1));
      i += kVerbWords[v];
    }
  }
  SkRect r_ = kNowhere;
};

std::vector<NtSkPlace> places_of(const uint8_t *list, size_t words) {
  std::vector<NtSkPlace> all;
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t head = word(list, at);
    SkRect r;
    if (!Reach::of(head & 0xff, list + (at + 1) * 4, head >> 8, r)) r = Reach::kNowhere;
    all.push_back({r, uint32_t(at), head});
  }
  return all;
}

// What a shape with many points fills. Making the outline of a line takes longer than filling it, so it is
// made once for all tiles, by the first thread that needs it.
class LongPath {
 public:
  LongPath(const uint8_t *p, size_t n, const SkMatrix &m, std::optional<SkRect> reach) : p_(p), n_(n), m_(m), reach_(reach) {
    // Skia draws a line of up to 1 px by other means, and dashes depend on what is seen. Of those only the path is shared.
    is_line_ = word(p, 0) & kShapeStroke && (word(p, 10) || m.hasPerspective() || !(m.getMinScale() * number(p, 5) > 1.01f));
  }
  static bool fits(const uint8_t *p, size_t n) {
    constexpr size_t kLong = 100;
    return !(word(p, 0) & kShapeText) && n - shape_start(p) >= kLong;
  }
  bool is_line() const { return is_line_; }
  // What Reach::of says.
  const std::optional<SkRect> &reach() const { return reach_; }
  // Makes it, unless another thread has begun to. So threads that need the same ones share the work.
  void begin() const { if (!begun_.exchange(true)) get(); }
  const SkPath &get() const {
    std::call_once(once_, [this] {
      path_ = path_at(p_, shape_start(p_), n_, word(p_, 0) & kShapeEvenOdd ? 1 : 0);
      path_.getBounds();  // so that no two threads work them out
      if (is_line_ || !(word(p_, 0) & kShapeStroke)) return;
      SkPaint pen;
      set_pen(pen, p_);
      SkPathBuilder outline;
      // As in nt_sk_draw_stroke, which has the reasons.
      SkRect r = path_.getBounds();
      float finest = nt_sk_finest(path_, pen);
      if (finest > 0 && pen.getStrokeWidth() >= std::max(r.width(), r.height()) * 0x1p-23f)
        skpathutils::FillPathWithPaint(path_, pen, &outline, nullptr, m_.getMaxScale() <= finest ? m_ : SkMatrix::Scale(finest, finest));
      path_ = outline.detach();
    });
    return path_;
  }

 private:
  const uint8_t *p_;
  size_t n_;
  SkMatrix m_;
  std::optional<SkRect> reach_;
  bool is_line_;
  mutable std::atomic<bool> begun_ = false;
  mutable std::once_flag once_;
  mutable SkPath path_;
};

// What a picture may take. A page can ask for any amount of work.
struct Budget {
  // Rows that are drawn only once, and every tile takes its part from there.
  struct Band {
    std::mutex lock;
    bool tried = false, drawn = false;
    SkBitmap pixels;
  };
  float reach = kMostReach;  // of LeftToLook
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
// Of the picture that this thread draws a part of, or null.
thread_local Budget *budget_now = nullptr;
constexpr int32_t kBandRows = 1024;

// A list with the outlines that its parts share. The list has to be sound, and must outlive this.
struct Drawing {
  const uint8_t *list;
  size_t words;
  nt_sk_tile area;
  std::unique_ptr<Budget> budget = std::make_unique<Budget>();
  bool filters = false;
  std::unordered_map<const uint8_t *, std::unique_ptr<LongPath>> paths;  // by where their operations' words start
  // Each row of tiles goes through all of them. Not for lists with backdrop filters, which are drawn in another way.
  std::vector<NtSkPlace> places;

  Drawing(const uint8_t *from, size_t count, const nt_sk_tile &t) : list(from), words(count), area(t) {
    SkNoDrawCanvas canvas(t.w, t.h);
    canvas.translate(SkIntToScalar(-t.x), SkIntToScalar(-t.y));
    canvas.scale(t.scale, t.scale);
    size_t plane = 0;  // how many groups are open, from the plane on. Planes have a scale of their own.
    for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
      uint32_t op = word(list, at) & 0xff;
      const uint8_t *p = list + (at + 1) * 4;
      size_t n = word(list, at) >> 8;
      filters |= op == kFilterLayer || looks_below(op);
      if (plane) {
        if (opens(op)) plane++;
        if (op == kRestore) plane--;
      } else if (op == kPlane) {
        plane = 1;
      } else if (op == kSave || op == kRestore || op == kTransform || op == kTransform3d) {
        draw(canvas, op, p, n);
      } else if (opens(op)) {
        canvas.save();
      } else if (SkMatrix m = canvas.getTotalMatrix(); op == kShape && LongPath::fits(p, n)) {
        SkRect r;
        bool is_known = Reach::of(op, p, n, r);
        if (!is_known || !canvas.quickReject(r)) paths.emplace(p, std::make_unique<LongPath>(p, n, m, is_known ? std::optional(r) : std::nullopt));
      }
    }
  }
  bool is_of(const uint8_t *from, size_t count) const { return from == list && count == words; }
  bool has(const nt_sk_tile &t) const {
    return t.scale == area.scale && t.x >= area.x && t.y >= area.y && int64_t(t.x) + t.w <= int64_t(area.x) + area.w && int64_t(t.y) + t.h <= int64_t(area.y) + area.h;
  }
};
thread_local const Drawing *drawing_now = nullptr;
const LongPath *long_path(const uint8_t *p) {
  if (!drawing_now || drawing_now->paths.empty()) return nullptr;
  auto it = drawing_now->paths.find(p);
  return it == drawing_now->paths.end() ? nullptr : it->second.get();
}
// Reach::of, once for all tiles where that looks at many points.
bool reach_of(uint32_t op, const uint8_t *p, size_t n, SkRect &out) {
  const LongPath *known = op == kShape && LongPath::fits(p, n) ? long_path(p) : nullptr;
  if (!known) return Reach::of(op, p, n, out);
  if (known->reach()) out = *known->reach();
  return known->reach().has_value();
}
Table<Drawing> &drawings() { static auto *t = new Table<Drawing>; return *t; }

// A rectangle that shows nothing only says how large the layer around it is.
bool is_clear(uint32_t op, const uint8_t *p) { return op == kFillRect && !(word(p, 4) & 0xff); }

// Skips what lies outside of the part of the page that is being drawn, before anything is made for Skia.
// Most of a page does, and each part goes through the whole list.
class Cull {
 public:
  explicit Cull(const SkCanvas &canvas) : canvas_(canvas) {}
  // Of what is drawn next, only the pixels in here are looked at. Not for the contents of a layer.
  void look_at(std::optional<SkIRect> part) { part_ = part, moved_ = true; }
  // With `exact`, text ends where its box and ink do. `known` is what `Reach::of` said, not finite when it knew nothing.
  bool skips(uint32_t op, const uint8_t *p, size_t n, bool exact = false, const SkRect *known = nullptr) {
    if (is_clear(op, p)) return true;
    SkRect &r = last_;
    // The gaps of a line cut nothing where the line isn't. `fold` counts them as Chromium does.
    if (op == kClipInk && !exact) {
      look();
      if (number(p, 3) + 1 < shown_.fTop || number(p, 2) - 1 > shown_.fBottom) return true;
    }
    if (known ? r = *known, !known->isFinite() : !reach_of(op, p, n, r)) {
      moved_ = true, r = SkRect::MakeLTRB(-1e9f, -1e9f, 1e9f, 1e9f);
      return false;
    }
    if (exact && op == kGlyphs) r = Reach::of_text(p, n);
    look();
    return r.fRight < shown_.fLeft || r.fLeft > shown_.fRight || r.fBottom < shown_.fTop || r.fTop > shown_.fBottom;
  }
  // The px that the operation asked for last can draw on, unless it brings in others.
  SkRect last_px() const {
    SkRect r = SkRect::Make(canvas_.getDeviceClipBounds()), own = canvas_.getTotalMatrix().mapRect(last_).makeOutset(1, 1);
    return r.intersect(own) || !own.isFinite() ? r : SkRect::MakeEmpty();
  }

 private:
  void look() {
    if (moved_) shown_ = part_ ? local(*part_) : canvas_.getLocalClipBounds();
    moved_ = false;
  }
  // As SkCanvas::getLocalClipBounds, for less than the clip.
  SkRect local(SkIRect part) const {
    std::optional<SkMatrix> back = canvas_.getTotalMatrix().invert();
    if (!back || !part.intersect(canvas_.getDeviceClipBounds())) return SkRect::MakeEmpty();
    return back->mapRect(SkRect::Make(part.makeOutset(1, 1)));
  }

  const SkCanvas &canvas_;
  std::optional<SkIRect> part_;
  SkRect shown_, last_ = SkRect::MakeEmpty();
  bool moved_ = true;
};

// Draws with `alpha` on top of what each paint has.
class Fainter final : public SkPaintFilterCanvas {
 public:
  // The compositor cuts opacity down to a byte for canvases.
  Fainter(SkCanvas *to, float alpha, bool cuts) : SkPaintFilterCanvas(to), alpha_(cuts ? std::floor(alpha * 255) / 255 : alpha) {}

 protected:
  bool onFilter(SkPaint &paint) const override {
    paint.setAlphaf(paint.getAlphaf() * alpha_);
    if (paint.asBlendMode() == SkBlendMode::kSrc) paint.setBlendMode(SkBlendMode::kSrcOver);
    return true;
  }

 private:
  float alpha_;
};
// As PaintFlags::SupportsFoldingAlpha in cc/paint. Shadows, text and whatever has a color filter always get a layer.
bool takes_alpha(uint32_t op, const uint8_t *p) {
  if (op == kGradient && word(p, 19) >> 8) return false;
  switch (op) {
    case kFillRect: case kFillRRect: case kFillDRRect: case kFillPath: case kStrokePath: case kStrokeRect: case kStrokeRRect: case kLine:
    case kGradient: case kImage: case kImageTiles:
      return true;
    default: return false;
  }
}

bool shows_canvas(const uint8_t *operation) { return (word(operation, 0) & 0xff) == kImage && is_canvas(word(operation, 1)); }

// What an operation can draw on, before its transform and clip. The px that Blink counts as an item's own.
SkRect ink_of(uint32_t op, const uint8_t *p, size_t n) {
  auto grown = [](SkRect r, float by) { return r.makeOutset(std::abs(by), std::abs(by)); };
  auto letters = [&](size_t font, size_t from) {
    auto f = font_at(p, font);
    const Glyphs &g = glyphs_at(p, from, n);
    SkRect all = SkRect::MakeEmpty();
    if (!f || g.ids.empty()) return all;
    std::vector<SkRect> each(g.ids.size());
    std::vector<SkScalar> widths(g.ids.size());
    SkFont sized_font = sized(*f, number(p, font + 1), word(p, font));
    sized_font.getWidthsBounds({g.ids.data(), g.ids.size()}, {widths.data(), widths.size()}, {each.data(), each.size()}, nullptr);
    // The box of the text counts as well.
    SkFontMetrics m;
    sized_font.getMetrics(&m);
    float up = std::round(-m.fAscent), down = std::round(m.fDescent);
    for (size_t i = 0; i < each.size(); i++) {
      all.join(each[i].makeOffset(g.at[i]));
      all.join(SkRect::MakeLTRB(g.at[i].x(), g.at[i].y() - up, g.at[i].x() + widths[i], g.at[i].y() + down));
    }
    return all;
  };
  auto path = [&](size_t from) { return path_at(p, from, n, 0).getBounds(); };
  switch (op) {
    case kFillRect: case kFillRRect: case kFillDRRect: case kGradient: case kBackdrop: case kBackdropLayer: case kWave: return rect_at(p, 0);
    case kStrokeRect: return grown(rect_at(p, 0), number(p, 4) / 2);
    case kStrokeRRect: return grown(rect_at(p, 0), std::abs(number(p, 12)) / 2);
    case kImage: return rect_at(p, 5);
    case kImageTiles: return rect_at(p, 2);
    case kGlyphs: return letters(0, 5).makeOffset(number(p, 3), number(p, 4));
    case kShadowGlyphs: return grown(letters(0, 6), 3 * number(p, 5)).makeOffset(number(p, 3), number(p, 4));
    case kLine: {
      SkRect r = SkRect::MakeLTRB(number(p, 0), number(p, 1), number(p, 2), number(p, 3));
      r.sort();
      return grown(r, number(p, 4) / 2);
    }
    case kBoxShadow: return grown(rect_at(p, 0), 3 * number(p, 14) + std::abs(number(p, 15))).makeOffset(number(p, 12), number(p, 13));
    case kFillPath: return (word(p, 1) & 3) == 2 ? SkRect::MakeEmpty() : path(2);
    case kStrokePath: return grown(path(5), 2 * number(p, 0));
    case kShadowPath: return word(p, 4) == 2 ? SkRect::MakeEmpty() : grown(path(5), 3 * number(p, 2)).makeOffset(number(p, 0), number(p, 1));
    case kShape: {
      uint32_t flags = word(p, 0);
      size_t at = shape_start(p);
      SkRect r = flags & kShapeText ? letters(at, at + 2) : path(at);
      return flags & kShapeStroke ? grown(r, number(p, 5) * std::max(1.f, number(p, 8)) / 2) : r;
    }
    default: return SkRect::MakeEmpty();
  }
}
// All that a list draws on. Clear rectangles are boxes that show nothing: they count where the list draws
// something on the same layer itself, and not only planes of their own.
SkRect ink_of_list(const uint8_t *list, size_t words, SkRect *drawn = nullptr) {
  struct State { SkMatrix m; SkRect clip; float reach; };
  constexpr float kFar = 1e7f;
  State s{SkMatrix::I(), SkRect::MakeLTRB(-kFar, -kFar, kFar, kFar), 0};
  std::vector<State> outer;
  SkRect all = SkRect::MakeEmpty(), clear = all;
  size_t plane = SIZE_MAX;  // how deep the plane begins that is drawn on now
  bool draws = false;
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    size_t n = word(list, at) >> 8;
    if (op == kPlane) plane = std::min(plane, outer.size());
    if (opens(op)) outer.push_back(s);
    auto clip = [&](const SkRect &r) { if (!s.clip.intersect(s.m.mapRect(r))) s.clip.setEmpty(); };
    if (op == kRestore && !outer.empty()) {
      s = outer.back(), outer.pop_back();
      if (outer.size() == plane) plane = SIZE_MAX;
    }
    else if (op == kTransform) s.m.preConcat(matrix_at(p, 0));
    else if (op == kTransform3d || op == kPlane) s.m.preConcat(matrix3_at(p));
    else if (op == kFilterLayer) s.reach += filter_reach(p, 6, n) * s.m.mapRadius(1);
    else if (op == kClipRect && !(word(p, 4) & 2)) clip(rect_at(p, 0));
    else if (op == kClipRRect && !(word(p, 12) & 2)) clip(rect_at(p, 0));
    else if (op == kClipPath && !(word(p, 0) & 2)) clip(path_at(p, 1, n, 0).getBounds());
    else if (SkRect r = ink_of(op, p, n); !r.isEmpty()) {
      r = s.m.mapRect(r).makeOutset(s.reach, s.reach);
      if (!r.intersect(s.clip)) continue;
      if (is_clear(op, p)) { if (plane == SIZE_MAX) clear.join(r); continue; }
      all.join(r);
      draws = draws || plane == SIZE_MAX;
    }
  }
  if (drawn) *drawn = all;
  if (draws) all.join(clear);
  return all;
}
// The one color in a part of what a list draws, clear if there is nothing. SolidColorAnalyzer in cc.
std::optional<SkColor4f> color_of_list(const uint8_t *list, size_t words, const SkIRect &area, int most) {
  SkNoDrawCanvas canvas(area.width(), area.height());
  canvas.translate(SkIntToScalar(-area.x()), SkIntToScalar(-area.y()));
  SkColor4f color = SkColors::kTransparent;
  int count = 0;
  bool solid = true, clear = true;
  auto fills = [&](const auto &shape) {
    SkMatrix m = canvas.getTotalMatrix();
    std::optional<SkMatrix> back = m.invert();
    return canvas.getDeviceClipBounds() == SkIRect::MakeSize(area.size()) && m.rectStaysRect() && back && shape.contains(back->mapRect(SkRect::Make(area.size())));
  };
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    size_t n = word(list, at) >> 8;
    switch (op) {
      case kSave: case kRestore: case kTransform: case kTransform3d: draw(canvas, op, p, n); continue;
      case kClipRect:
        if (word(p, 4) & 2) return std::nullopt;
        draw(canvas, op, p, n);
        continue;
      case kClipRRect:
        if (word(p, 12) & 2 || !fills(rrect_at(p, 0))) return std::nullopt;
        continue;
      case kFillRect: case kFillRRect: {
        if (canvas.quickReject(rect_at(p, 0))) continue;
        SkColor4f c = color_of(word(p, n - 1));
        if (c.fA == 0) continue;
        if (++count > most) return std::nullopt;
        clear = false;
        if (!(op == kFillRect ? fills(rect_at(p, 0)) : fills(rrect_at(p, 0)))) solid = false;
        else if (c.fA == 1 || solid) {
          float a = c.fA + color.fA * (1 - c.fA), up = c.fA / a, below = color.fA * (1 - c.fA) / a;
          color = {c.fR * up + color.fR * below, c.fG * up + color.fG * below, c.fB * up + color.fB * below, a};
          solid = true;
        }
        continue;
      }
      case kLayer: case kFilterLayer: case kClipPath: case kPlane: case kBackdropLayer: return std::nullopt;
      default: if (!canvas.quickReject(ink_of(op, p, n))) return std::nullopt;
    }
  }
  if (clear) return SkColors::kTransparent;
  if (solid) return color;
  return std::nullopt;
}
// The operations of a list that matter somewhere, by the words where they start.
struct Kept {
  // For a save: the operation that ends it, and the px of the page that it can draw on. `end` is 0 where that isn't known.
  struct Group { SkRect box; uint32_t end; };
  std::vector<uint32_t> at;
  std::vector<Group> groups;
  void add(size_t from) { at.push_back(uint32_t(from)), groups.push_back({SkRect::MakeEmpty(), 0}); }
  void cut(size_t size) { at.resize(size), groups.resize(size); }
};
bool draw_part(const uint8_t *list, size_t words, const SkPixmap &out, int64_t x, int64_t y, const SkMatrix &to, const Kept *kept, size_t from = SIZE_MAX, const SkIRect *seen = nullptr);
// PendingLayer::ComputeBackgroundColor, if what a list draws leaves no gap in `bounds`.
std::optional<SkColor4f> ground_of_list(const uint8_t *list, size_t words, const SkIRect &bounds) {
  SkNoDrawCanvas canvas(bounds.right(), bounds.bottom());
  canvas.clipIRect(bounds);
  SkRect opaque = SkRect::MakeEmpty();
  SkColor4f color = SkColors::kTransparent;
  auto size = [](const SkRect &r) { return r.width() * r.height(); };
  float most = 0, enough = 0.5f * size(SkRect::Make(bounds));
  int inside = 0;  // of layers that blend
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    size_t n = word(list, at) >> 8;
    if (inside) {
      if (opens(op)) inside++;
      else if (op == kRestore) inside--;
      continue;
    }
    if (op == kLayer || op == kFilterLayer || op == kPlane || op == kBackdropLayer) { inside = 1; continue; }
    if (op == kSave || op == kRestore || op == kTransform || op == kTransform3d || op == kClipRect || op == kClipRRect || op == kClipPath) { draw(canvas, op, p, n); continue; }
    if ((op != kFillRect && op != kFillRRect) || !canvas.getTotalMatrix().rectStaysRect()) continue;
    SkRect r = rect_at(p, 0);
    SkColor4f c = color_of(word(p, n - 1));
    if (c.fA == 0) continue;
    float area = size(canvas.getTotalMatrix().mapRect(r));
    if (area >= most || area >= enough) {
      if (most >= enough && c.fA < 1) color = {c.fR * c.fA + color.fR * (1 - c.fA), c.fG * c.fA + color.fG * (1 - c.fA), c.fB * c.fA + color.fB * (1 - c.fA), c.fA + color.fA * (1 - c.fA)};
      else color = c;
      most = area;
    }
    if (c.fA < 1 || !canvas.isClipRect()) continue;
    if (op == kFillRRect) {
      SkRRect round = rrect_at(p, 0);
      auto reach = [&](int a, int b, bool x) { SkVector s = round.radii(SkRRect::Corner(a)), t = round.radii(SkRRect::Corner(b)); return 0.3f * (x ? std::max(s.x(), t.x()) : std::max(s.y(), t.y())); };
      r = SkRect::MakeLTRB(r.left() + reach(0, 3, true), r.top() + reach(0, 1, false), r.right() - reach(1, 2, true), r.bottom() - reach(2, 3, false));
    }
    SkIRect whole = canvas.getTotalMatrix().mapRect(r).roundIn();
    if (!whole.intersect(canvas.getDeviceClipBounds())) continue;
    // gfx::MaximumCoveredRect.
    SkRect a = opaque, b = SkRect::Make(whole), both = a;
    if (size(b) > size(opaque)) opaque = b;
    if (a.isEmpty() || !both.intersect(b)) continue;
    for (SkRect far : {SkRect::MakeLTRB(both.left(), std::min(a.top(), b.top()), both.right(), std::max(a.bottom(), b.bottom())),
                       SkRect::MakeLTRB(std::min(a.left(), b.left()), both.top(), std::max(a.right(), b.right()), both.bottom())})
      if (size(far) > size(opaque)) opaque = far;
  }
  if (color.fA > 0 && opaque.contains(SkRect::Make(bounds))) return color;
  return std::nullopt;
}

bool has_text(const uint8_t *list, size_t words) {
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    if (op == kGlyphs || op == kShadowGlyphs || (op == kShape && word(list, at + 1) & kShapeText)) return true;
  }
  return false;
}

// Planes in planes are drawn once for every tile around them, so there must be an end to it.
constexpr int kMostPlanes = 3;
thread_local int planes_around = 0;

// Whether an operation only changes the matrix or the clip.
bool is_state(uint32_t op) { return op == kSave || op == kRestore || op == kTransform || op == kTransform3d || op == kClipRect || op == kClipRRect || op == kClipPath; }

// One layer among those that a plane falls into: what is drawn on it with all changes of the matrix and the clip.
struct Pane { std::vector<uint8_t> list; SkRect bounds; bool scrolls; };

// Contents that scroll are layers beside the one around them. What comes after them goes below them again if it
// can't lie over them, as in PaintArtifactCompositor::Layerizer. Nothing if there are none, or an effect holds them.
std::vector<Pane> panes_of(const uint8_t *list, size_t words) {
  std::vector<Pane> panes;
  bool any = false;
  for (size_t at = 0; at < words && !any; at += 1 + (word(list, at) >> 8)) any = (word(list, at) & 0xff) == kPlane && word(list, at + 14) & 8;
  if (!any) return panes;
  std::vector<uint8_t> state;
  for (size_t at = 0; at < words;) {
    uint32_t op = word(list, at) & 0xff;
    size_t end = at + 1 + (word(list, at) >> 8);
    bool scrolls = op == kPlane && word(list, at + 14) & 8;
    if (is_state(op)) {
      for (Pane &p : panes) p.list.insert(p.list.end(), list + at * 4, list + end * 4);
      state.insert(state.end(), list + at * 4, list + end * 4);
      at = end;
      continue;
    }
    if (opens(op)) for (int depth = 1; end < words && depth; end += 1 + (word(list, end) >> 8)) {
      uint32_t inner = word(list, end) & 0xff;
      if (!scrolls && inner == kPlane && word(list, end + 14) & 8) return {};
      depth += inner == kRestore ? -1 : opens(inner);
    }
    std::vector<uint8_t> all = state;
    all.insert(all.end(), list + at * 4, list + end * 4);
    SkRect bounds = ink_of_list(all.data(), all.size() / 4);
    size_t into = panes.size();
    if (!scrolls) for (size_t k = panes.size(); k-- > 0;) {
      if (!panes[k].scrolls) { into = k; break; }
      if (SkRect::Intersects(bounds, panes[k].bounds)) break;
    }
    if (into == panes.size()) panes.push_back({std::move(all), bounds, scrolls});
    else panes[into].list.insert(panes[into].list.end(), list + at * 4, list + end * 4), panes[into].bounds.join(bounds);
    at = end;
  }
  return panes;
}

// What is captured of the page for a view transition is drawn once, as sharp as the page. The nearest pixels of that go
// where the matrix says, as SoftwareRenderer::DrawRenderPassQuad does it. Only what the canvas shows is drawn at all.
void draw_captured(SkCanvas &canvas, const uint8_t *p, const uint8_t *list, size_t words) {
  float scale = number(p, 12);
  SkMatrix to = SkMatrix::Concat(canvas.getTotalMatrix(), matrix3_at(p));
  to.preScale(1 / scale, 1 / scale);
  std::optional<SkMatrix> back = to.invert();
  SkRect all = ink_of_list(list, words);
  SkMatrix sharp = SkMatrix::Scale(scale, scale);
  if (!back || !all.isFinite()) return;
  SkRect seen = back->mapRect(SkRect::Make(canvas.getDeviceClipBounds())), ink = sharp.mapRect(all);
  if (!seen.isFinite() || !seen.intersect(ink)) return;
  SkIRect area = seen.roundOut();
  SkBitmap px;
  if (area.width() > 1 << 14 || area.height() > 1 << 14 || !px.tryAllocPixels(canvas.imageInfo().makeWH(area.width(), area.height()).makeAlphaType(kPremul_SkAlphaType))) return;
  px.eraseColor(SK_ColorTRANSPARENT);
  sharp.postTranslate(-area.x(), -area.y());
  if (!draw_part(list, words, px.pixmap(), 0, 0, sharp, nullptr)) return;
  px.setImmutable();
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.setMatrix(to);
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setAlphaf(std::min(number(p, 11), 1.f));
  canvas.drawImage(px.asImage(), area.x(), area.y(), SkSamplingOptions(SkFilterMode::kNearest), &paint);
}

void draw_plane_at(SkCanvas &canvas, const uint8_t *p, size_t n, const uint8_t *list, size_t words) {
  if (word(p, 13) & 16) {
    planes_around++;
    draw_captured(canvas, p, list, words);
    planes_around--;
    return;
  }
  SkMatrix page = canvas.getTotalMatrix();
  page.postTranslate(SkIntToScalar(drawing_corner.x()), SkIntToScalar(drawing_corner.y()));
  SkRect drawn, all = ink_of_list(list, words, &drawn);
  Plane plane{SkMatrix::Concat(page, matrix3_at(p)), {number(p, 9), number(p, 10)}, std::min(number(p, 11), 1.f), number(p, 12), (word(p, 13) & 2) != 0, (word(p, 13) & 1) != 0, {}, all.roundOut(), drawn.roundOut(), {}, {}, has_text(list, words), (word(p, 13) & 4) != 0, (word(p, 13) & 8) != 0, {}};
  if (!plane.to.isFinite() || plane.bounds.isEmpty()) return;
  if (plane.snaps && n > kWords[kPlane] && !page.rectStaysRect()) plane.window = SkRect::MakeLTRB(number(p, 14), number(p, 15), number(p, 18), number(p, 19));
  if (std::vector<Pane> panes = panes_of(list, words); !panes.empty()) {
    SkAutoCanvasRestore restore(&canvas, true);
    if (plane.window) canvas.clipRect(*plane.window, true);
    std::vector<uint8_t> own(p, p + n * 4);
    if (plane.opacity < 1) canvas.saveLayerAlphaf(nullptr, plane.opacity);
    float solid = 1;
    memcpy(&own[11 * 4], &solid, 4);
    for (const Pane &pane : panes) {
      if (!pane.scrolls) { draw_plane_at(canvas, own.data(), n, pane.list.data(), pane.list.size() / 4); continue; }
      SkAutoCanvasRestore back(&canvas, true);
      canvas.concat(matrix3_at(p));
      for (size_t at = 0, all = pane.list.size() / 4; at < all;) {
        uint32_t op = word(pane.list.data(), at) & 0xff;
        const uint8_t *q = pane.list.data() + (at + 1) * 4;
        size_t end = at + 1 + (word(pane.list.data(), at) >> 8), inside = end;
        if (op != kPlane) { draw(canvas, op, q, end - at - 1); at = end; continue; }
        for (int depth = 1; end < all && depth; end += 1 + (word(pane.list.data(), end) >> 8)) {
          uint32_t inner = word(pane.list.data(), end) & 0xff;
          depth += inner == kRestore ? -1 : opens(inner);
        }
        draw_plane_at(canvas, q, inside - at - 1, pane.list.data() + inside * 4, end - inside - 1);
        break;
      }
    }
    return;
  }
  if (std::optional<SkMatrix> back = matrix3_at(p).invert(); plane.window && back) plane.window = back->mapRect(*plane.window);
  if (!plane.snaps) for (size_t i = kWords[kPlane]; i < n; i += 2) plane.cut.push_back({number(p, i), number(p, i + 1)});
  page.mapPoints(plane.cut);
  // PictureLayer::Update and TileManager look at no more operations than this.
  plane.color = color_of_list(list, words, plane.bounds, 10);
  plane.ground = ground_of_list(list, words, plane.bounds);
  planes_around++;
  draw_plane(canvas, plane, {
    [&](const SkPixmap &out, const SkMatrix &to) { return draw_part(list, words, out, 0, 0, to, nullptr); },
    [&](const SkIRect &area) { return color_of_list(list, words, area, 5); },
  });
  planes_around--;
}


bool draw_sheet(SkCanvas &canvas, const uint8_t *sheet, const uint8_t *list, size_t words, int64_t x, int64_t y, float scale, SkIRect area);

// A canvas as large as the frame, of which only the part in `out` has memory: for clips, which Skia rounds
// differently when the edge of the canvas cuts them. Whatever draws here has to clip to that part last.
class Framed {
 public:
  Framed(const SkPixmap &out, SkIRect part, const SkSurfaceProps &props) {
    if (!drawing_frame.contains(part) || drawing_frame == part) return;
    SkIPoint from = part.topLeft() - drawing_frame.topLeft();
    size_t stride = std::max(out.rowBytes(), size_t(drawing_frame.width()) * 4);
    if (stride != out.rowBytes() && part.height() > 1) return;
    uintptr_t corner = reinterpret_cast<uintptr_t>(out.writable_addr()) - size_t(from.y()) * stride - size_t(from.x()) * 4;
    canvas_ = SkCanvas::MakeRasterDirect(out.info().makeDimensions(drawing_frame.size()), reinterpret_cast<void *>(corner), stride, &props);
  }
  // Follows what the other canvas does to its matrix and clip.
  void follow(uint32_t op, const uint8_t *p, size_t n) {
    if (!canvas_) return;
    if (opens(op) && op != kSave) layers_.push_back(canvas_->getSaveCount());
    if (is_state(op)) draw(*canvas_, op, p, n);
    else if (opens(op)) canvas_->save();
    if (op == kRestore && !layers_.empty() && layers_.back() == canvas_->getSaveCount()) layers_.pop_back();
  }
  SkCanvas *get() { return layers_.empty() ? canvas_.get() : nullptr; }

 private:
  std::unique_ptr<SkCanvas> canvas_;
  std::vector<int> layers_;
};

// Draws a list with the page's px `x`, `y` in the corner of `out`. With `kept`, only the operations that
// start at these words. What stands before `from` is drawn there already, and then the rest is the
// compositor's work, which puts sheets on tiles of their own. Only the pixels of `out` in `seen` have to be right.
bool draw_part(const uint8_t *list, size_t words, const SkPixmap &out, int64_t x, int64_t y, const SkMatrix &to, const Kept *kept, size_t from, const SkIRect *seen) {
  bool composes = from != SIZE_MAX;
  // No pixel geometry, so text is never colored at its edges: Chromium on macOS does the same. The
  // contrast and gamma of text are those of Chromium's skia/BUILD.gn, where a gamma of 0 is sRGB.
#ifdef __APPLE__
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry, 0.0f, 0.0f);
#else
  SkSurfaceProps props(0, kUnknown_SkPixelGeometry, 0.2f, 1.2f);
#endif
  std::unique_ptr<SkCanvas> canvas = SkCanvas::MakeRasterDirect(out.info(), out.writable_addr(), out.rowBytes(), &props);
  if (!canvas) return false;
  // Sheets and planes draw parts of their own in between.
  SkIPoint around = std::exchange(drawing_corner, {int32_t(x), int32_t(y)});
  auto levels = std::exchange(reaching.levels, {});
  wide_shadows.clear();
  // Filters show what lies outside of the picture too, and planes put it elsewhere.
  SkRect shown = planes_around || (budget_now && budget_now->looks) ? SkRect::MakeEmpty() : SkRect::Make(drawing_frame.makeOffset(-drawing_corner));
  uint32_t count = 0;
  auto leave = [&](bool ok) { drawing_corner = around; reaching.levels = std::move(levels); drawing_picture = SkRect::MakeEmpty(); return ok; };
  canvas->translate(SkScalar(-x), SkScalar(-y));
  canvas->concat(to);
  SkIRect area = SkIRect::MakeXYWH(int32_t(x), int32_t(y), out.width(), out.height());
  SkIRect wanted = seen ? seen->makeOffset(area.topLeft()) : area;
  std::optional<Framed> framed;
  if (composes) {
    framed.emplace(out, area, props);
    if (SkCanvas *whole = framed->get()) whole->translate(SkScalar(-drawing_frame.x()), SkScalar(-drawing_frame.y())), whole->concat(to);
  }
  Cull cull(*canvas);
  // What a layer holds decides how it blends (see `fold`), so none of it is left out for `seen`. `around_layer` is
  // how much was saved before the outermost one.
  int around_layer = 0;
  // Groups of which nothing shows here are passed over as a whole, with all their clips.
  const SkRect near = SkRect::Make(wanted.makeOutset(1, 1));
  if (seen) cull.look_at(*seen);
  constexpr size_t kNone = SIZE_MAX;
  // Operations are counted in `kept`, or without it by the words where they start.
  auto start = [&](size_t i) { return kept ? (i < kept->at.size() ? size_t(kept->at[i]) : words) : i; };
  auto after = [&](size_t i) { return kept ? i + 1 : i + 1 + (word(list, i) >> 8); };
  // As PlaybackFoldingIterator in cc/paint: a layer that only makes things fainter and shows a single
  // drawing here is no layer. The drawing gets its alpha, which rounds differently. Returns where the layer
  // ends, and in `only` the drawing, or `kNone` for an empty layer.
  auto fold = [&](size_t i, size_t &only) {
    only = kNone;
    size_t depth = 0;  // of groups in the layer, which count for nothing while nothing shows in them
    for (i = after(i); start(i) < words; i = after(i)) {
      size_t at = start(i);
      uint32_t head = word(list, at), op = head & 0xff;
      if (op == kRestore) {
        if (!depth) return i;
        depth--;
      } else if (size_t next = after(i), end = after(next); op == kSheet && !depth && only == kNone && start(end) < words && shows_canvas(list + start(next) * 4) &&
                 (word(list, start(end)) & 0xff) == kRestore) {
        // The compositor has canvases as they are, and gives them the alpha itself.
        only = start(next);
        i = end;
      } else if (op == kSave || op == kSheet || (op == kLayer && kBlends[word(list, at + 2)] != SkBlendMode::kDstIn && kBlends[word(list, at + 2)] != SkBlendMode::kSrcOut)) {
        depth++;
      } else if (depth && (op == kClipRect || op == kClipRRect || op == kClipPath)) {
      } else if (!cull.skips(op, list + (at + 1) * 4, head >> 8, true)) {
        if (depth || only != kNone || !takes_alpha(op, list + (at + 1) * 4)) break;
        only = at;
      }
    }
    return kNone;
  };
  // The layer after a backdrop filter is one of the compositor's. It blends as a picture, which rounds
  // differently on ARM than the blend of a plain color.
  uint32_t last = 0;
  for (size_t i = 0; start(i) < words; i = after(i)) {
    size_t at = start(i);
    uint32_t head = word(list, at), op = head & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    if (around_layer && canvas->getSaveCount() <= around_layer) around_layer = 0, cull.look_at(*seen);
    if (cull.skips(op, p, head >> 8)) continue;
    if (op == kSave && kept && seen && !around_layer && kept->groups[i].end && !kept->groups[i].box.intersects(near)) {
      i = kept->groups[i].end;
      continue;
    }
    if (seen && !around_layer && opens(op) && op != kSave) around_layer = canvas->getSaveCount(), cull.look_at(std::nullopt);
    uint32_t before = std::exchange(last, op);
    if (budget_now && (++count % 8 == 0 || op == kRestore || looks_below(op) || op == kImage || op == kImageTiles || op == kBoxShadow || op == kPlane) && budget_now->is_over()) return leave(false);
    drawing_picture = reaching.levels.empty() ? shown : SkRect::MakeEmpty();
    if (composes && at < from) {
      uint32_t only = opens(op) ? uint32_t(kSave) : op;
      if (is_state(only)) draw(*canvas, only, p, head >> 8), framed->follow(only, p, head >> 8);
      continue;
    }
    if (composes && op == kSheet) {
      size_t end = after(i);
      for (size_t depth = 1; end < words; end = after(end)) {
        uint32_t inner = word(list, end) & 0xff;
        if (opens(inner)) depth++;
        if (inner == kRestore && !--depth) break;
      }
      end = std::min(end, words);
      SkCanvas *whole = framed->get();
      SkIPoint corner = whole ? drawing_frame.topLeft() : area.topLeft();
      if (!draw_sheet(whole ? *whole : *canvas, p, list + after(i) * 4, end - after(i), corner.x(), corner.y(), to.getScaleX(), wanted)) return leave(false);
      i = end;
      if (i == words) break;
      continue;
    }
    if (size_t only, end; op == kLayer && before != kBackdrop && word(p, 1) == 0 && (end = fold(i, only)) != kNone) {
      if (only != kNone) {
        Fainter fainter(canvas.get(), number(p, 0), shows_canvas(list + only * 4));
        draw(fainter, word(list, only) & 0xff, list + (only + 1) * 4, word(list, only) >> 8);
      }
      i = end;
    } else if (op == kPlane && planes_around < kMostPlanes) {
      size_t depth = 0;
      for (i = after(i); start(i) < words; i = after(i)) {
        uint32_t next = word(list, start(i)) & 0xff;
        if (next == kRestore && !depth--) break;
        if (opens(next)) depth++;
      }
      size_t from = at + 1 + (head >> 8);
      draw_plane_at(*canvas, p, head >> 8, list + from * 4, std::min(start(i), words) - from);
    } else if (const LongPath *known = op == kShape && !planes_around ? long_path(p) : nullptr) {
      draw_shape(*canvas, p, head >> 8, {&known->get(), known->is_line()});
    } else {
      draw(*canvas, op, p, head >> 8);
      if (framed) framed->follow(op, p, head >> 8);
    }
  }
  canvas->restoreToCount(1);
  return leave(true);
}

// The operations that matter to `area` of the page.
void keep_near(const uint8_t *list, size_t words, SkIRect area, float scale, Kept &kept) {
  // The tiles of the page end before the first sheet, so `words` can be less than the whole list.
  const NtSkPlace *place = drawing_now && drawing_now->list == list && !drawing_now->places.empty() ? drawing_now->places.data() : nullptr;
  SkNoDrawCanvas canvas(area.width(), area.height());
  canvas.translate(SkIntToScalar(-area.x()), SkIntToScalar(-area.y()));
  canvas.scale(scale, scale);
  Cull cull(canvas);
  kept.cut(0);
  // Filters bring in what is drawn elsewhere, so nothing in such a layer is left out. This is how many
  // layers and saves are open, counted from the filter.
  size_t filtered = 0;
  // Where the open groups begin in `kept`, and how much of it is there with the last operation that draws. A group
  // that draws nothing is taken out again, but not from a layer, since what that holds decides how it blends (see
  // `fold`).
  constexpr size_t kIsLayer = SIZE_MAX, kLayered = SIZE_MAX - 1;
  std::vector<size_t> open;
  // What each of them draws on, or nothing known after a layer.
  struct Ink { SkRect box = SkRect::MakeEmpty(); bool known = true; };
  std::vector<Ink> inks(1);
  auto close = [&] {
    Ink own = inks.back();
    if (inks.size() > 1) inks.pop_back(), inks.back().box.join(own.box), inks.back().known &= own.known;
    return own;
  };
  size_t drawn = 0, layers = 0;
  for (size_t at = 0; at < words;) {
    uint32_t head = place ? place->head : word(list, at), op = head & 0xff;
    const SkRect *reach = place ? &place++->reach : nullptr;
    const uint8_t *p = list + (at + 1) * 4;
    size_t n = head >> 8;
    if (!filtered && op == kSave) open.push_back(layers ? kLayered : kept.at.size()), inks.emplace_back();
    if (!filtered && op == kRestore && !open.empty()) {
      size_t from = open.back();
      open.pop_back();
      Ink ink = close();
      if (from == kIsLayer) layers--, inks.back().known = false;
      // What follows a backdrop filter is drawn in another way.
      if (from < kLayered && drawn <= from && !(from && looks_below(word(list, kept.at[from - 1]) & 0xff))) {
        canvas.restore();
        kept.cut(from);
        cull.look_at(std::nullopt);
        at += 1 + n;
        continue;
      }
      if (from < kLayered && ink.known) kept.groups[from] = {ink.box.makeOffset(area.x(), area.y()), uint32_t(kept.at.size())};
    }
    if (filtered) {
      kept.add(at);
      if (opens(op)) filtered++;
      if (op == kRestore) filtered--;
      drawn = kept.at.size();
    } else if (!cull.skips(op, p, n, false, reach)) {
      kept.add(at);
      // The gaps of an underline draw nothing either. Finding them asks Skia for each letter under a lock, so groups of
      // links that are elsewhere have to go.
      bool draws = !is_state(op) && op != kClipInk;
      if (draws) drawn = kept.at.size();
      if (draws && !opens(op)) inks.back().box.join(cull.last_px());
      switch (op) {
        case kSave: case kRestore: case kTransform: case kTransform3d: case kClipRect: case kClipRRect: draw(canvas, op, p, n); break;
        case kLayer: case kSheet: case kBackdropLayer: canvas.save(); open.push_back(kIsLayer), layers++, inks.emplace_back(); break;
        case kFilterLayer: case kPlane: filtered = 1, inks.back().known = false; break;
        default: break;
      }
    }
    at += 1 + n;
  }
}

void copy_rows(const SkPixmap &from, int32_t x, int32_t y, uint8_t *to, uint32_t stride, int32_t w, int32_t h) {
  for (int32_t i = 0; i < h; i++) memcpy(to + size_t(i) * stride, from.addr32(x, y + i), size_t(w) * 4);
}

// The tiles of a page along one side, as in cc/base/tiling_data.cc: each overlaps the next by 2 px, of
// which it shows one.
struct Tiling {
  int64_t size, all;
  int64_t step() const { return size - 2; }
  bool is_last(int64_t k) const { return k * step() + size >= all; }
  int64_t at(int64_t px) const {
    int64_t k = px < 1 ? 0 : (px - 1) / step();
    return k && is_last(k - 1) ? k - 1 : k;
  }
  int64_t from(int64_t k) const { return k * step(); }
  int64_t to(int64_t k) const { return std::min(from(k) + size, all); }
  int64_t shown_from(int64_t k) const { return k ? from(k) + 1 : 0; }
  int64_t shown_to(int64_t k) const { return is_last(k) ? all : from(k + 1) + 1; }
};

// Where the compositor's work begins: at the first backdrop filter or sheet, or at the outermost layer around it.
// Chromium applies those after it has joined its tiles.
size_t end_of_tiles(const uint8_t *list, size_t words) {
  size_t depth = 0, layer = 0, first = 0;  // the depth and place of the outermost open layer
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    if (looks_below(op) || op == kSheet) return layer ? first : at;
    if (opens(op)) {
      depth++;
      if (!layer && op != kSave) layer = depth, first = at;
    } else if (op == kRestore && depth-- == layer) {
      layer = 0;
    }
  }
  return words;
}

// Whether something draws with the pixels that are there already around its own.
bool looks_around(const uint8_t *list, const Kept &kept) {
  return std::any_of(kept.at.begin(), kept.at.end(), [&](uint32_t at) { return looks_below(word(list, at) & 0xff); });
}

// Draws the tiles that show something of `area`, both in px of what the tiles cover. `use` gets each with
// its corner there, and which part of `area` it shows.
template <typename Use>
bool each_tile(const uint8_t *list, size_t words, Tiling across, Tiling down, SkIRect area, int64_t x, int64_t y, float scale, Use use) {
  Kept kept;
  auto near = SkIRect::MakeLTRB(int32_t(across.from(across.at(area.fLeft))), int32_t(down.from(down.at(area.fTop))), int32_t(across.to(across.at(area.fRight - 1))), int32_t(down.to(down.at(area.fBottom - 1))));
  keep_near(list, words, near.makeOffset(int32_t(x), int32_t(y)), scale, kept);
  bool whole = looks_around(list, kept);
  // An SkBitmap would clear them all, which happens below. `new` is V8's here, which gives so large a block back to the
  // system each time.
  size_t stride = size_t(std::min(across.size, across.all)) * 4;
  std::unique_ptr<void, decltype(&free)> pixels(malloc(stride * size_t(std::min(down.size, down.all))), free);
  if (!pixels) return false;
  for (int64_t top = area.fTop; top < area.fBottom;) {
    int64_t row = down.at(top), bottom = std::min<int64_t>(down.shown_to(row), area.fBottom);
    for (int64_t left = area.fLeft; left < area.fRight;) {
      int64_t column = across.at(left), right = std::min<int64_t>(across.shown_to(column), area.fRight);
      int64_t tx = across.from(column), ty = down.from(row);
      SkPixmap part(pixel_info(uint32_t(across.to(column) - tx), uint32_t(down.to(row) - ty)), pixels.get(), stride);
      auto shown = SkIRect::MakeLTRB(int32_t(left), int32_t(top), int32_t(right), int32_t(bottom)), seen = shown.makeOffset(int32_t(-tx), int32_t(-ty));
      // Every operation but these reads no other pixels than it draws, so what is not shown can stay as it is.
      part.erase(SK_ColorTRANSPARENT, whole ? part.bounds() : SkIRect::MakeLTRB(0, seen.fTop, part.width(), seen.fBottom));
      if (!draw_part(list, words, part, x + tx, y + ty, SkMatrix::Scale(scale, scale), &kept, SIZE_MAX, whole ? nullptr : &seen)) return false;
      use(part, tx, ty, shown);
      left = right;
    }
    top = bottom;
  }
  return true;
}

// Draws a part of the page like Chromium's compositor, from tiles that start at the page's corner. Skia
// draws a curve a little differently when the edge of the canvas cuts it, and dither counts from there.
bool draw_tiles(const uint8_t *list, size_t words, const nt_sk_tile &t, const nt_sk_grid &g, uint8_t *pixels, uint32_t stride) {
  int64_t right = int64_t(t.x) + t.w, bottom = int64_t(t.y) + t.h;
  Tiling across{std::min(g.across, 1u << 16), std::max(int64_t(g.w), right)}, down{std::min(g.down, 1u << 16), std::max(int64_t(g.h), bottom)};
  return each_tile(list, words, across, down, SkIRect::MakeLTRB(t.x, t.y, int32_t(right), int32_t(bottom)), 0, 0, t.scale, [&](const SkPixmap &part, int64_t tx, int64_t ty, SkIRect r) {
    copy_rows(part, int32_t(r.fLeft - tx), int32_t(r.fTop - ty), pixels + size_t(r.fTop - t.y) * stride + size_t(r.fLeft - t.x) * 4, stride, r.width(), r.height());
  });
}

// What glyphs show outside of the box of their text belongs to a sheet too, as in InkOverflow in Blink. Only those
// near its edges are measured.
SkRect with_letters(const uint8_t *list, size_t words, SkRect bounds) {
  std::vector<SkMatrix> outer;
  SkMatrix m;
  SkRect all = bounds;
  std::vector<SkRect> clips{SkRect::MakeLTRB(-1e9f, -1e9f, 1e9f, 1e9f)};
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    const uint8_t *p = list + (at + 1) * 4;
    size_t n = word(list, at) >> 8;
    if (opens(op)) outer.push_back(m), clips.push_back(clips.back());
    if (op == kRestore) { if (!outer.empty()) m = outer.back(), outer.pop_back(), clips.pop_back(); }
    else if (op == kTransform) m.preConcat(matrix_at(p, 0));
    else if (op == kTransform3d || op == kPlane) m.preConcat(matrix3_at(p));
    else if ((op == kClipRect && !(word(p, 4) & 2)) || (op == kClipRRect && !(word(p, 12) & 2))) { if (!clips.back().intersect(m.mapRect(rect_at(p, 0)))) clips.back().setEmpty(); }
    else if ((op == kGlyphs && n > 7) || (op == kShadowGlyphs && n > 8)) {
      size_t from = op == kGlyphs ? 5 : 6;
      float room = 2 * number(p, 1);
      SkRect near = SkRect::MakeLTRB(number(p, from + 1), number(p, from + 2), number(p, n - 2), number(p, n - 1));
      near.sort();
      if (op == kGlyphs) near.offset(number(p, 3), number(p, 4));
      if (m.isTranslate() && bounds.contains(near.makeOutset(room, room).makeOffset(m.getTranslateX(), m.getTranslateY()))) continue;
      SkRect r = m.mapRect(ink_of(op, p, n));
      if (r.intersect(clips.back())) all.join(r);
    }
  }
  return all == bounds ? bounds : SkRect::Make(all.roundOut());
}

// Whether all that a sheet shows is one canvas. The compositor draws those without tiles.
bool is_only_canvas(const uint8_t *list, size_t words) {
  size_t shown = 0;
  for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    if (is_state(op)) continue;
    if (op != kImage || !is_canvas(word(list, at + 1))) return false;
    shown++;
  }
  return shown == 1;
}

// What the last word of a sheet says once `nt_sk_settle` has seen its contents.
constexpr uint32_t kSettled = 1, kOnlyCanvas = 2;
struct Sheet {
  SkRect bounds, drawn;
  bool only_canvas;
  Sheet(const uint8_t *p, const uint8_t *list, size_t words) : bounds(rect_at(p, 0)), drawn(rect_at(p, 4)), only_canvas(word(p, 8) & kOnlyCanvas) {
    if (word(p, 8) & kSettled) return;
    only_canvas = is_only_canvas(list, words);
    if (only_canvas) return;
    SkRect all = with_letters(list, words, bounds);
    if (all != bounds) bounds = all, drawn.join(all);
  }
};

// Puts a sheet on a canvas that has the page's px `x`, `y` in its corner, within `area` of the page. Its tiles start
// at its own corner and are clear at first. Their size is that of `raster_tile` in engine/paint/page.blood.
bool draw_sheet(SkCanvas &canvas, const uint8_t *sheet, const uint8_t *list, size_t words, int64_t x, int64_t y, float scale, SkIRect area) {
  auto [bounds, drawn, only_canvas] = Sheet(sheet, list, words);
  if (only_canvas) {
    SkAutoCanvasRestore restore(&canvas, true);
    SkMatrix m = canvas.getTotalMatrix();
    canvas.resetMatrix();
    canvas.clipIRect(area.makeOffset(int32_t(-x), int32_t(-y)));
    canvas.setMatrix(m);
    for (size_t at = 0; at < words; at += 1 + (word(list, at) >> 8)) draw(canvas, word(list, at) & 0xff, list + (at + 1) * 4, word(list, at) >> 8);
    return true;
  }
  auto px = [](double v) { return int64_t(std::clamp(v, -double(1 << 30), double(1 << 30))); };
  int64_t left = px(std::floor(double(bounds.fLeft) * scale)), top = px(std::floor(double(bounds.fTop) * scale));
  int64_t w = px(std::ceil(double(bounds.fRight) * scale)) - left, h = px(std::ceil(double(bounds.fBottom) * scale)) - top;
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.resetMatrix();
  canvas.clipIRect(area.makeOffset(int32_t(-x), int32_t(-y)));
  SkIRect shown = canvas.getDeviceClipBounds();
  // PictureLayerTiling::ComputeTilingRect: tiles cover what is drawn, from a multiple of 128 px.
  if (drawn.isEmpty() || !drawn.intersect(bounds)) return true;
  int64_t from_x = std::max<int64_t>(px(std::floor(double(drawn.fLeft) * scale)) - left, 0) / 128 * 128, from_y = std::max<int64_t>(px(std::floor(double(drawn.fTop) * scale)) - top, 0) / 128 * 128;
  int64_t to_x = px(std::ceil(double(drawn.fRight) * scale)) - left, to_y = px(std::ceil(double(drawn.fBottom) * scale)) - top;
  w = (to_x + 128 > w ? w : to_x) - from_x, h = (to_y + 128 > h ? h : to_y) - from_y;
  left += from_x, top += from_y;
  int64_t l = std::max<int64_t>(shown.fLeft + x - left, 0), r = std::min<int64_t>(shown.fRight + x - left, w);
  int64_t t = std::max<int64_t>(shown.fTop + y - top, 0), b = std::min<int64_t>(shown.fBottom + y - top, h);
  if (l >= r || t >= b) return true;
  bool small = w < 512 && h < 512;
  Tiling across{small || h < 256 ? 512 : 256, w}, down{small || w < 256 ? 512 : 256, h};
  return each_tile(list, words, across, down, SkIRect::MakeLTRB(int32_t(l), int32_t(t), int32_t(r), int32_t(b)), left, top, scale, [&](const SkPixmap &part, int64_t tx, int64_t ty, SkIRect r) {
    // Skia copies a whole picture row by row, but a part of one through a shader.
    SkPixmap cut;
    if (part.extractSubset(&cut, r.makeOffset(int32_t(-tx), int32_t(-ty)))) canvas.drawImage(SkImages::RasterFromPixmap(cut, nullptr, nullptr), float(r.fLeft + left - x), float(r.fTop + top - y));
  });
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
      if (opens(op)) outer.push_back(s);
      if (op == kRestore) { s = outer.back(); outer.pop_back(); }
      else if (op == kTransform) s.m.preConcat(matrix_at(p, 0));
      else if (op == kTransform3d || op == kPlane) s.m.preConcat(matrix3_at(p));
      else if (op == kFilterLayer || looks_below(op)) {
        size_t first = op == kFilterLayer ? 6 : 17;
        SkRect box = rect_at(p, op == kFilterLayer ? 2 : 0);
        float scale = scale_near(s.m, box), left = s.left, cost = 1, reach = s.reach;
        for (size_t i = first; i < n;) {
          uint32_t f = word(p, i++);
          if (f == kGraph) {
            size_t end = i + 1 + word(p, i);
            for (i++; i < end; i += 7 + node_words(p, i, end)) {
              float looks_by = std::min(node_reach(p, i) * scale, 3 * kWidestSigma);
              reach += std::min(looks_by, left);
              left = std::max(left - looks_by, 0.f);
              cost += 1;
            }
            continue;
          }
          if (f == kBlur || f == kDropShadow || f == kShadowOnly) {
            float sigma = number(p, i + (f == kBlur ? 0 : 2)), far = f == kBlur ? 0 : std::max(std::abs(number(p, i)), std::abs(number(p, i + 1)));
            reach += 3 * std::min(bounded(sigma, scale, left) * scale, kWidestSigma) + far * scale;
            cost += f == kBlur ? 2 : 3;
          }
          i += kFilterWords[f];
        }
        if (!(reach >= 0)) reach = most;
        layers.push_back({s.m.mapRect(box).makeOutset(reach - s.reach, reach - s.reach), reach, cost});
        looks |= looks_below(op);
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
void plan(Budget &b, const Drawing &d, int32_t across, int32_t down) {
  Work work(d.list, d.words, d.area, kMostReach);
  if (work.layers.empty()) return;
  float all = 0, w = float(d.area.w), h = float(d.area.h), wide = float(std::max(across - 2, 64)), high = float(std::max(down - 2, 64));
  for (float y = 0; y < h && all <= kMostTiles; y += high)
    for (float x = 0; x < w && all <= kMostTiles; x += wide) all += work.of(SkRect::MakeXYWH(x, y, std::min(wide, w - x), std::min(high, h - y)), kMostTiles - all);
  if (all <= kMostTiles) return;
  auto dearest = [&](const Work &work) {
    float most = 0;
    for (float y = 0; y < h && most <= kMostBand; y += float(kBandRows)) most = std::max(most, work.of(SkRect::MakeXYWH(0, y, w, std::min(float(kBandRows), h - y)), kMostBand));
    return most;
  };
  for (float cost = dearest(work); cost > kMostBand && b.reach > 1; cost = dearest(Work(d.list, d.words, d.area, b.reach))) b.reach *= 0.8f;
  for (int32_t y = 0; y < d.area.h; y += kBandRows) b.bands.push_back(std::make_unique<Budget::Band>());
}

// Takes a part from bands, which the first thread that needs one draws. Bands have no tiles, since each tile would
// draw all that its filters look at.
bool draw_rows(const uint8_t *list, size_t words, bool looks, const nt_sk_tile &t, const nt_sk_grid &g, uint8_t *pixels, uint32_t stride);
bool copy_bands(const Drawing &d, const nt_sk_tile &t, uint8_t *pixels, uint32_t stride) {
  const nt_sk_tile &a = d.area;
  int32_t from = t.y - a.y;
  for (int32_t y = 0; y < t.h;) {
    int32_t k = (from + y) / kBandRows, first = (from + y) % kBandRows;
    nt_sk_tile part{a.x, a.y + k * kBandRows, a.w, std::min(kBandRows, a.h - k * kBandRows), a.scale};
    Budget::Band &band = *d.budget->bands[size_t(k)];
    std::lock_guard l(band.lock);
    if (!std::exchange(band.tried, true) && band.pixels.tryAllocPixels(pixel_info(uint32_t(part.w), uint32_t(part.h)))) {
      band.pixels.eraseColor(SK_ColorTRANSPARENT);
      band.drawn = draw_rows(d.list, d.words, d.budget->looks, part, {0, 0, 0, 0, a, 0, 0}, static_cast<uint8_t *>(band.pixels.getPixels()), uint32_t(band.pixels.rowBytes()));
    }
    if (!band.drawn) return false;
    int32_t h = std::min(t.h - y, part.h - first);
    copy_rows(band.pixels.pixmap(), t.x - a.x, first, pixels + size_t(y) * stride, stride, t.w, h);
    y += h;
  }
  return true;
}
// Draws a part of a list that was found sound.
bool draw_rows(const uint8_t *list, size_t words, bool looks, const nt_sk_tile &t, const nt_sk_grid &g, uint8_t *pixels, uint32_t stride) {
  SkMatrix to = SkMatrix::Scale(t.scale, t.scale);
  bool tiled = g.across > 2 && g.down > 2 && t.x >= 0 && t.y >= 0;
  if (g.across && !tiled) SkPixmap(pixel_info(uint32_t(t.w), uint32_t(t.h)), pixels, stride).erase(SK_ColorTRANSPARENT);
  int64_t top = t.y, bottom = top + t.h;
  if (looks) add_seen_rows(list, words, t, top, bottom);
  // There is nothing above the page.
  if (tiled) top = std::max<int64_t>(top, 0);
  auto draw_on = [&](const SkPixmap &out) {
    size_t from = 0;
    SkIRect seen = out.bounds();
    if (tiled) {
      // Filters look at rows that are not wanted.
      if (!looks && g.rows && g.from < uint32_t(t.h)) seen = SkIRect::MakeLTRB(0, int32_t(g.from), t.w, int32_t(std::min(int64_t(t.h), int64_t(g.from) + g.rows)));
      from = end_of_tiles(list, words);
      nt_sk_tile rows = {t.x, int32_t(top + seen.fTop), t.w, seen.height(), t.scale};
      if (!draw_tiles(list, from, rows, g, static_cast<uint8_t *>(out.writable_addr(0, seen.fTop)), uint32_t(out.rowBytes()))) return false;
    }
    return from == words || draw_part(list, words, out, t.x, top, to, nullptr, from, seen == out.bounds() ? nullptr : &seen);
  };
  // Pixels outside the tile's own size exist only as padding of the rows.
  if (bottom - top == t.h) return draw_on(SkPixmap(pixel_info(uint32_t(t.w), uint32_t(t.h)), pixels, stride));
  SkBitmap taller;
  if (!taller.tryAllocPixels(pixel_info(uint32_t(t.w), uint32_t(bottom - top)))) return false;
  taller.eraseColor(SK_ColorTRANSPARENT);
  if (!draw_on(taller.pixmap())) return false;
  copy_rows(taller.pixmap(), 0, int32_t(t.y - top), pixels, stride, t.w, t.h);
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
void prepare(const uint8_t *list, size_t words, const nt_sk_tile &t) {
  bool has_image = false;
  for (size_t at = 0; at < words && !has_image; at += 1 + (word(list, at) >> 8)) has_image = (word(list, at) & 0xff) == kImage || (word(list, at) & 0xff) == kImageTiles;
  if (!has_image) return;
  SkNoDrawCanvas canvas(t.w, t.h);
  canvas.translate(SkIntToScalar(-t.x), SkIntToScalar(-t.y));
  canvas.scale(t.scale, t.scale);
  SkVector by;
  for (size_t at = 0; at < words;) {
    uint32_t head = word(list, at++);
    const uint8_t *p = list + at * 4;
    switch (head & 0xff) {
      case kImage: prepare_image(canvas, word(p, 0), rect_at(p, 1), rect_at(p, 5), word(p, 9)); break;
      case kImageTiles:
        by = (head >> 8) > kWords[kImageTiles] ? SkVector{number(p, 24), number(p, 25)} : SkVector{0, 0};
        prepare_image_tiles(canvas, word(p, 0), word(p, 1), rrect_at(p, 2), {number(p, 14) + by.x(), number(p, 15) + by.y()}, {number(p, 16), number(p, 17)}, {number(p, 18), number(p, 19)}, rect_at(p, 20));
        break;
      case kSave: case kRestore: case kTransform: case kClipRect: case kClipRRect: case kTransform3d: draw(canvas, head & 0xff, p, head >> 8); break;
      case kPlane: {
        Plane plane{SkMatrix::Concat(canvas.getTotalMatrix(), matrix3_at(p)), {number(p, 9), number(p, 10)}, 1, number(p, 12), false, false, {}, SkIRect::MakeWH(1, 1), SkIRect::MakeWH(1, 1), {}, {}, false, (word(p, 13) & 4) != 0, false, {}};
        SkVector by = plane_scale(plane);
        canvas.save();
        canvas.setMatrix(SkMatrix::Scale(by.x(), by.y()));
        break;
      }
      // Their effects reach further than they draw, but where doesn't matter for the size.
      case kLayer: case kFilterLayer: case kSheet: case kBackdropLayer: canvas.save(); break;
      default: break;
    }
    at += head >> 8;
  }
}

}  // namespace

// Skia chooses the code for this processor here. Whatever it makes before that, such as the numbers by which it
// tells color spaces apart, doesn't fit what it makes later, and gradients then came out differently in a process
// that had measured text or decoded an image before its first picture. So this runs before everything else.
__attribute__((constructor)) static void start_skia() { SkGraphics::Init(); }

bool nt_sk_list_is_sound(const uint8_t *list, size_t words) {
  bool looks = false;
  return list_is_sound(list, words, looks);
}
void nt_sk_play(SkCanvas &canvas, const uint8_t *list, size_t words) { play(canvas, list, words); }
std::vector<NtSkPlace> nt_sk_places(const uint8_t *list, size_t words) { return places_of(list, words); }
bool nt_sk_play_seen(SkCanvas &canvas, const uint8_t *list, const std::vector<NtSkPlace> &places, const std::function<bool(const SkPoint *)> &before) {
  Cull cull(canvas);
  bool ok = true;
  for (const NtSkPlace &place : places) {
    uint32_t op = place.head & 0xff, n = place.head >> 8;
    const uint8_t *p = list + (size_t(place.at) + 1) * 4;
    if (cull.skips(op, p, n, false, &place.reach)) continue;
    if (op == kGlyphs) {
      SkPoint start = {number(p, 3) + (n > 5 ? number(p, 6) : 0), number(p, 4) + (n > 5 ? number(p, 7) : 0)};
      start = canvas.getTotalMatrix().mapPoint(start);
      ok = before(&start);
    } else {
      ok = before(nullptr);
    }
    if (!ok) break;
    draw(canvas, op, p, n);
  }
  nt_sk_drew();
  return ok;
}
bool nt_sk_glyph_font(uint32_t font, float size, SkFont *out) {
  auto f = fonts().get(font);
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
bool nt_sk_is_fine(const SkCanvas &canvas, const SkPath &path, const SkPaint &p) {
  SkMatrix m = canvas.getTotalMatrix();
  // Under perspective Skia takes 1.
  return (m.hasPerspective() ? 1 : m.getMaxScale()) <= nt_sk_finest(path, p) && !(p.getPathEffect() && m.hasPerspective());
}
void nt_sk_draw_stroke(SkCanvas &canvas, const SkPath &path, SkPaint p) {
  if (nt_sk_is_fine(canvas, path, p)) return canvas.drawPath(path, p);
  float finest = nt_sk_finest(path, p);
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

namespace {
#ifdef __APPLE__
template <typename T> struct Release { void operator()(T p) const { CFRelease(p); } };
template <typename T> using Own = std::unique_ptr<std::remove_pointer_t<T>, Release<T>>;

float weight_of(CTFontRef font) {
  float weight = 0;
  Own<CFDictionaryRef> traits(CTFontCopyTraits(font));
  auto n = traits ? static_cast<CFNumberRef>(CFDictionaryGetValue(traits.get(), kCTFontWeightTrait)) : nullptr;
  if (n) CFNumberGetValue(n, kCFNumberFloatType, &weight);
  return weight;
}
bool is_named(CFStringRef name, CFStringRef other, CFStringCompareFlags how) { return name && CFStringCompare(name, other, how) == kCFCompareEqualTo; }

// GetSubstituteFont in font_cache_mac.mm: what the system draws a character with that `from` hasn't.
Own<CTFontRef> substitute(CTFontRef from, uint32_t cp, float size) {
  Own<CFStringRef> text(CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(&cp), sizeof cp, kCFStringEncodingUTF32LE, false));
  if (!text) return nullptr;
  CFRange all = CFRangeMake(0, CFStringGetLength(text.get()));
  Own<CTFontRef> found(CTFontCreateForString(from, text.get(), all));
  if (!found) return nullptr;
  Own<CFStringRef> name(CTFontCopyPostScriptName(found.get())), family(CTFontCopyFamilyName(found.get()));
  if (is_named(name.get(), CFSTR("LastResort"), 0)) return nullptr;
  if (!is_named(family.get(), CFSTR("Apple Color Emoji"), kCFCompareCaseInsensitive) && !is_named(family.get(), CFSTR(".Apple Color Emoji UI"), kCFCompareCaseInsensitive)) return found;
  // An emoji that is asked for as text.
  const void *english = CFSTR("en");
  Own<CFArrayRef> languages(CFArrayCreate(nullptr, &english, 1, &kCFTypeArrayCallBacks));
  Own<CFArrayRef> next(CTFontCopyDefaultCascadeListForLanguages(found.get(), languages.get()));
  if (!next) return found;
  const void *keys[] = {kCTFontNameAttribute, kCTFontCascadeListAttribute}, *values[] = {CFSTR("Apple Symbols"), next.get()};
  Own<CFDictionaryRef> about(CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
  Own<CTFontDescriptorRef> symbols(CTFontDescriptorCreateWithAttributes(about.get()));
  Own<CTFontRef> plain(CTFontCreateWithFontDescriptor(symbols.get(), size, nullptr));
  if (!plain) return found;
  return Own<CTFontRef>(CTFontCreateForString(plain.get(), text.get(), all));
}

// GetAlternateFontPlatformData in font_cache_mac.mm. The system looks for something like the font that lacks
// the character: a web font of one width gets Menlo.
uint32_t fallback_like(const Font &base, uint32_t cp, uint32_t weight, float size) {
  CTFontRef own = SkTypeface_GetCTFontRef(base.face.get());
  if (!own) return 0;
  Own<CTFontRef> from(CTFontCreateCopyWithAttributes(own, size, nullptr, nullptr));
  Own<CTFontRef> found = from ? substitute(from.get(), cp, size) : nullptr;
  if (!found) return 0;
  // ToCTFontWeight.
  static constexpr float kWeights[] = {-0.8f, -0.6f, -0.4f, 0, 0.23f, 0.3f, 0.4f, 0.56f, 0.62f};
  float heavy = weight <= 50 || weight >= 950 ? 0 : kWeights[(weight - 50) / 100];
  constexpr CTFontSymbolicTraits kStyle = kCTFontItalicTrait | kCTFontBoldTrait | kCTFontCondensedTrait | kCTFontExpandedTrait;
  CTFontSymbolicTraits traits = CTFontGetSymbolicTraits(from.get()) | (base.bold ? kCTFontBoldTrait : 0) | (base.slanted ? kCTFontItalicTrait : 0);
  CTFontSymbolicTraits has = CTFontGetSymbolicTraits(found.get());
  float is_heavy = weight_of(found.get());
  Own<CFStringRef> family(CTFontCopyFamilyName(found.get()));
  if (((traits ^ has) & kStyle || heavy != is_heavy) && family) {
    Own<CFNumberRef> bits(CFNumberCreate(nullptr, kCFNumberSInt32Type, &traits)), number(CFNumberCreate(nullptr, kCFNumberFloatType, &heavy));
    const void *looks[] = {kCTFontSymbolicTrait, kCTFontWeightTrait}, *wanted[] = {bits.get(), number.get()};
    Own<CFDictionaryRef> style(CFDictionaryCreate(nullptr, looks, wanted, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    const void *keys[] = {kCTFontFamilyNameAttribute, kCTFontTraitsAttribute}, *values[] = {family.get(), style.get()};
    Own<CFDictionaryRef> about(CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    Own<CTFontDescriptorRef> sibling(CTFontDescriptorCreateWithAttributes(about.get()));
    Own<CTFontRef> best(CTFontCreateWithFontDescriptor(sibling.get(), size, nullptr));
    CTFontSymbolicTraits best_has = best ? CTFontGetSymbolicTraits(best.get()) : has;
    if (best && (best_has != has || weight_of(best.get()) != is_heavy)) {
      Own<CFCharacterSetRef> covers(CTFontCopyCharacterSet(best.get()));
      if (covers && CFCharacterSetIsLongCharacterMember(covers.get(), cp)) found = std::move(best), has = best_has;
    }
  }
  return number_of(SkMakeTypefaceFromCTFont(found.get()), traits & kCTFontBoldTrait && !(has & kCTFontBoldTrait), traits & kCTFontItalicTrait && !(has & kCTFontItalicTrait));
}
#endif

}  // namespace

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
void nt_sk_font_list(void) {
  {
    std::lock_guard l(early().lock);
    early().loading++;
  }
  std::thread([] {
    // This reads all of fontconfig.s files.
    system_fonts();
    std::lock_guard l(early().lock);
    early().loading--;
    early().done.notify_all();
  }).detach();
}
void nt_sk_font_list_wait(void) {
  std::unique_lock l(early().lock);
  early().done.wait(l, [] { return early().loading == 0; });
}
uint32_t nt_sk_font_fallback(uint32_t cp, uint32_t base, uint32_t weight, float stretch, uint32_t slant, [[maybe_unused]] float size, int32_t emoji, const uint8_t *locale, size_t locale_len) {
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
#ifdef __APPLE__
  if (auto b = fonts().get(base)) return fallback_like(*b, cp, weight, size);
#endif
  SkString name, tag = string(locale, locale_len);
  if (auto b = fonts().get(base)) b->face->getFamilyName(&name);
  const char *tags[] = {tag.c_str()};
#ifndef __APPLE__
  // font_cache_linux.cc: the regular face of the same family first, then whatever fontconfig has, which isn't
  // told about the style, then the style that its family has.
  auto has = [cp](const sk_sp<SkTypeface> &f) { return f && f->unicharToGlyph(SkUnichar(cp)); };
  bool styled = weight >= 600 || slant != 0;
  if (sk_sp<SkFontStyleSet> set = system_fonts()->matchFamily(name.c_str()); styled && set->count())
    if (sk_sp<SkTypeface> f = set->matchStyle(SkFontStyle()); has(f)) return with_style(std::move(f), weight, slant);
  if (sk_sp<SkTypeface> f = system_fonts()->matchFamilyStyleCharacter(nullptr, SkFontStyle(), tags, locale_len ? 1 : 0, SkUnichar(cp))) {
    f->getFamilyName(&name);
    if (sk_sp<SkFontStyleSet> set = system_fonts()->matchFamily(name.c_str()); styled && set->count())
      if (sk_sp<SkTypeface> own = set->matchStyle(want); has(own)) f = std::move(own);
    return with_style(std::move(f), weight, slant);
  }
#endif
  return with_style(system_fonts()->matchFamilyStyleCharacter(name.isEmpty() ? nullptr : name.c_str(), want, tags, locale_len ? 1 : 0, SkUnichar(cp)), weight, slant);
}
static uint64_t key_of(const uint8_t *p, size_t n) { return std::hash<std::string_view>()({reinterpret_cast<const char *>(p), n}); }
uint32_t nt_sk_font_known(const uint8_t *file, size_t n) {
  WebFonts &w = web_fonts();
  uint64_t key = key_of(file, n);
  std::lock_guard l(w.lock);
  return w.find(key, file, n);
}
uint32_t nt_sk_font_add(const uint8_t *file, size_t n, const uint8_t *plain, size_t plain_len) {
  WebFonts &w = web_fonts();
  uint64_t key = key_of(file, n);
  std::lock_guard l(w.lock);
  if (uint32_t id = w.find(key, file, n)) return id;
  sk_sp<SkData> served = SkData::MakeWithCopy(file, n);
  bool same = file == plain && n == plain_len;
  uint32_t id = number_of(system_fonts()->makeFromData(same ? served : SkData::MakeWithCopy(plain, plain_len)), false, false);
  if (id) w.all.emplace(id, WebFont{std::move(served), key, same ? n : n + plain_len, 1, 0, {id}});
  return id;
}
static void free_font(WebFonts &w, std::unordered_map<uint32_t, WebFont>::iterator f) {
  {
    std::lock_guard m(moves().lock);
    std::erase_if(moves().known, [&](const auto &k) {
      uint32_t from;
      memcpy(&from, k.first.data(), sizeof from);
      return f->second.numbers.count(from) != 0;
    });
  }
  {
    std::lock_guard m(numbers().lock);
    std::erase_if(numbers().known, [&](const auto &k) { return f->second.numbers.count(k.second); });
  }
  for (uint32_t id : f->second.numbers) fonts().drop(id);
  w.held += f->second.size;
  w.all.erase(f);
  // Skia's drawn letters keep their font in memory, and its limit counts the letters alone.
  if (w.held > SkGraphics::GetFontCacheLimit()) {
    w.held = 0;
    SkGraphics::PurgeFontCache();
  }
  w.gone++;
}
void nt_sk_font_drop(uint32_t font) {
  WebFonts &w = web_fonts();
  std::lock_guard l(w.lock);
  auto f = w.all.find(font);
  if (f == w.all.end() || !f->second.uses || --f->second.uses) return;
  f->second.left = ++w.clock;
  w.unused += f->second.size;
  while (w.unused > kUnusedFonts) {
    auto oldest = w.all.end();
    for (auto i = w.all.begin(); i != w.all.end(); ++i)
      if (!i->second.uses && (oldest == w.all.end() || i->second.left < oldest->second.left)) oldest = i;
    w.unused -= oldest->second.size;
    free_font(w, oldest);
  }
}
int32_t nt_sk_font_exists(uint32_t font) { return fonts().get(font) != nullptr; }
uint32_t nt_sk_fonts_gone(void) { return web_fonts().gone; }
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
  auto f = fonts().get(font);
  if (!f) return 0;
  using Axis = SkFontParameters::Variation::Axis;
  // A font that is bold already gets no bolder.
  bool bold = flags & NT_SK_EMBOLDEN && !f->face->isBold(), slanted = flags & NT_SK_SKEW && !f->face->isItalic();
  int count = f->face->getVariationDesignParameters({});
  std::vector<Axis> axes(size_t(std::max(count, 0)));
  if (!axes.empty()) axes.resize(size_t(std::clamp(f->face->getVariationDesignParameters(axes), 0, count)));
  if (axes.empty()) return made_of(font, number_of(f->face, bold, slanted));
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
  return made_of(font, number_of(moved(font, *f, at), bold, slanted));
}
uint32_t nt_sk_font_tune(uint32_t font, float size, uint32_t flags, const nt_sk_setting *settings, size_t n) {
  auto f = fonts().get(font);
  if (!f) return 0;
  // FontPlatformDataFromCTFont in font_platform_data_mac.mm.
  bool bold = f->bold && !(flags & NT_SK_NO_EMBOLDEN), slanted = f->slanted && !(flags & NT_SK_NO_SKEW);
  int count = f->face->getVariationDesignPosition({});
  Position at(size_t(std::max(count, 0)));
  if (at.empty() || f->face->getVariationDesignPosition(at) != count) return number_of(f->face, bold, slanted);
#ifdef __APPLE__
  if (size > 0 && std::any_of(at.begin(), at.end(), [](const auto &c) { return c.axis == SkSetFourByteTag('o', 'p', 's', 'z'); })) {
    font = number_of(at_size(font, *f, size), f->bold, f->slanted);
    f = fonts().get(font);
    if (f->face->getVariationDesignPosition(at) != count) return number_of(f->face, bold, slanted);
  }
#endif
  std::vector<SkFontParameters::Variation::Axis> axes(size_t(std::max(f->face->getVariationDesignParameters({}), 0)));
  if (!axes.empty()) f->face->getVariationDesignParameters(axes);
  bool changed = false;
  auto set = [&](auto &c, float v) {
    for (const auto &a : axes) if (a.tag == c.axis) v = std::max(std::min(v, a.max), a.min);
    changed |= c.value != v;
    c.value = v;
  };
  for (auto &c : at) {
    if (c.axis == SkSetFourByteTag('o', 'p', 's', 'z') && flags & NT_SK_OPTICAL) set(c, size);
    for (size_t i = 0; i < n; i++) if (settings[i].tag == c.axis) set(c, settings[i].value);
  }
  return number_of(changed ? moved(font, *f, at) : f->face, bold, slanted);
}
float nt_sk_font_reach(uint32_t font) {
  // Each line of text asks, from every thread that draws. A font never changes, and no other one gets its number.
  static thread_local struct { uint32_t font = 0; float reach = 0; } last;
  if (font && last.font == font) return last.reach;
  auto f = fonts().get(font & kFontNumber);
  if (!f) return 3;
  last = {font, f->reach};
  return f->reach;
}
// FontCustomPlatformData::GetFontPlatformData.
uint32_t nt_sk_font_palette(uint32_t font, uint32_t palette, const uint32_t *slots, const uint32_t *colors, size_t n) {
  auto f = fonts().get(font);
  if (!f || !f->face->getTableSize(SkSetFourByteTag('C', 'P', 'A', 'L'))) return font;
  std::vector<SkFontArguments::Palette::Override> others(n);
  for (size_t i = 0; i < n; i++) others[i] = {uint16_t(slots[i]), colors[i]};
  // The mark keeps these apart from positions on axes, whose keys have a multiple of eight bytes after the font.
  std::string key(reinterpret_cast<const char *>(&font), sizeof font);
  key += "colr";
  key.append(reinterpret_cast<const char *>(&palette), sizeof palette);
  key.append(reinterpret_cast<const char *>(slots), n * sizeof *slots);
  key.append(reinterpret_cast<const char *>(colors), n * sizeof *colors);
  sk_sp<SkTypeface> face;
  {
    std::lock_guard l(moves().lock);
    sk_sp<SkTypeface> &known = moves().known[key];
    if (!known) known = f->face->makeClone(SkFontArguments().setPalette({int(palette), others.data(), int(n)}));
    face = known ? known : f->face;
  }
  return made_of(origin_of(font), number_of(std::move(face), f->bold, f->slanted));
}
int32_t nt_sk_font_has_color(uint32_t font) {
  // ColorTableLookup::TypefaceHasAnySupportedColorTable.
  auto has = [&](const char *tag) { return nt_sk_font_table(font, SkSetFourByteTag(tag[0], tag[1], tag[2], tag[3]), nullptr, 0) != 0; };
  return has("sbix") || (has("COLR") && has("CPAL")) || (has("CBDT") && has("CBLC"));
}
uint32_t nt_sk_font_glyph(uint32_t font, uint32_t cp) {
  auto f = fonts().get(font);
  return f && cp <= 0x10ffff ? f->face->unicharToGlyph(SkUnichar(cp)) : 0;
}
// SkFontGetBoundsForGlyph in skia_text_metrics.cc. Skia's own bounds are in whole pixels.
static SkRect glyph_bounds(const SkFont &font, SkGlyphID g) {
#ifdef __APPLE__
  if (auto path = font.getPath(g)) return path->getBounds();
#endif
  return font.getBounds(g, nullptr);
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
  float x = m.fXHeight, x_width = 0;
  SkGlyphID x_glyph = f->face->unicharToGlyph('x');
  if (x_glyph) x_width = s.getWidth(x_glyph);
  // SimpleFontData::PlatformGlyphInit has the average and the widest glyph for the width of text fields.
#ifdef __APPLE__
  // It measures the glyph here instead of trusting CoreText.
  if (x && x_glyph) x = -glyph_bounds(s, x_glyph).fTop;
  float avg = x_width, max = -1;
#else
  float avg = m.fAvgCharWidth ? m.fAvgCharWidth : x_width, max = SkScalarRoundToScalar(m.fXMax - m.fXMin);
#endif
  // SimpleFontData::NormalizedTypoAscentAndDescent.
  uint8_t t[4];
  float up = 0, all = 0;
  if (f->face->getTableData(SkSetFourByteTag('O', 'S', '/', '2'), 68, 4, t) == 4) {
    up = int16_t(t[0] << 8 | t[1]);
    all = up - int16_t(t[2] << 8 | t[3]);
  }
  if (up <= 0 || up > all) up = -m.fAscent, all = up + m.fDescent;
  *o = {-m.fAscent, m.fDescent, m.fLeading, x, m.fCapHeight, m.fUnderlinePosition, m.fUnderlineThickness, uint32_t(f->face->getUnitsPerEm()),
        family.equals("Times") || family.equals("Helvetica") || family.equals("Courier"), avg, max,
        all > 0 ? up / all : 0};
}
void nt_sk_font_advances(uint32_t font, float size, const uint16_t *g, size_t n, float *o) {
  auto f = fonts().get(font);
  if (f && n) sized(*f, size).getWidths({g, n}, {o, n}); else std::fill_n(o, n, 0.f);
}
void nt_sk_font_bounds(uint32_t font, float size, const uint16_t *g, size_t n, nt_sk_rect *o) {
  static_assert(sizeof(nt_sk_rect) == sizeof(SkRect));
  auto f = fonts().get(font);
  if (!f) return void(std::fill_n(o, n, nt_sk_rect{}));
  SkFont s = sized(*f, size);
  for (size_t i = 0; i < n; i++) reinterpret_cast<SkRect *>(o)[i] = glyph_bounds(s, g[i]);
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
void *nt_sk_font_table_hold(uint32_t font, uint32_t tag, const uint8_t **bytes, size_t *n) {
  auto f = fonts().get(font);
  sk_sp<SkData> data = f ? f->face->copyTableData(tag) : nullptr;
  if (!data || data->empty()) return nullptr;
  *bytes = data->bytes();
  *n = data->size();
  return const_cast<SkData *>(data.release());
}
void nt_sk_font_table_drop(void *held) { static_cast<SkData *>(held)->unref(); }

void nt_sk_decode(const uint8_t *list, size_t len, const nt_sk_tile *t) {
  bool looks = false;
  if (len % 4 || !(t->scale > 0) || t->w <= 0 || t->h <= 0 || !list_is_sound(list, len / 4, looks)) return;
  prepare(list, len / 4, *t);
}
uint32_t nt_sk_drawing_open(const uint8_t *list, size_t len, const nt_sk_tile *area, int32_t across, int32_t down, uint32_t limit_ms) {
  bool looks = false;
  std::optional<std::chrono::steady_clock::time_point> end;
  if (limit_ms) end = std::chrono::steady_clock::now() + std::chrono::milliseconds(limit_ms);
  if (len % 4 || !(area->scale > 0) || area->w <= 0 || area->h <= 0 || !list_is_sound(list, len / 4, looks)) return 0;
  Drawing d(list, len / 4, *area);
  d.budget->looks = looks;
  d.budget->end = end;
  if (d.filters) plan(*d.budget, d, across, down);
  if (!looks) d.places = places_of(list, len / 4);
  return drawings().add(std::move(d));
}
int32_t nt_sk_drawing_close(uint32_t drawing) {
  auto d = drawings().get(drawing);
  drawings().drop(drawing);
  return d && d->budget->late;
}
size_t nt_sk_settle(const uint8_t *list, size_t len, nt_sk_sheet *out, size_t most) {
  size_t words = len / 4, count = 0;
  bool looks = false;
  if (len % 4 || !list_is_sound(list, words, looks)) return 0;
  std::vector<size_t> open;
  for (size_t at = 0; at < words && count < most; at += 1 + (word(list, at) >> 8)) {
    uint32_t op = word(list, at) & 0xff;
    if (opens(op)) open.push_back(at);
    if (op != kRestore) continue;
    size_t from = open.back(), first = from + 1 + kWords[kSheet];
    open.pop_back();
    if ((word(list, from) & 0xff) != kSheet) continue;
    Sheet s(list + (from + 1) * 4, list + first * 4, at - first);
    out[count++] = {uint32_t(from), {s.bounds.x(), s.bounds.y(), s.bounds.width(), s.bounds.height(), s.drawn.x(), s.drawn.y(), s.drawn.width(), s.drawn.height()},
                    kSettled | (s.only_canvas ? kOnlyCanvas : 0)};
  }
  return count;
}

int32_t nt_sk_replay(const uint8_t *list, size_t len, const nt_sk_tile *t, uint32_t drawing, const nt_sk_grid *g, uint8_t *pixels, size_t pixels_len, uint32_t stride) {
  size_t words = len / 4;
  if (len % 4 || !(t->scale > 0) || !fits(pixels, pixels_len, t->w, t->h, stride)) return 0;
  auto open = drawing ? drawings().get(drawing) : nullptr;
  if (open && !open->has(*t)) open = nullptr;
  Budget *budget = open ? open->budget.get() : nullptr;
  if (budget && budget->is_over()) return 0;
  bool is_same = open && open->is_of(list, words), looks = is_same && budget->looks;
  if (!is_same && !list_is_sound(list, words, looks)) return 0;
  struct Note { ~Note() { drawing_now = nullptr, budget_now = nullptr, reaching.most = kMostReach, nt_sk_drew(); } } at_the_end;
  budget_now = budget;
  if (budget) reaching.most = budget->reach;
  if (is_same && !looks) drawing_now = open.get();
  // Threads that need the same outlines share the work.
  if (drawing_now) for (auto &path : open->paths) path.second->begin();
  drawing_frame = g->shown.w > 0 ? SkIRect::MakeXYWH(g->shown.x, g->shown.y, g->shown.w, g->shown.h) : SkIRect::MakeXYWH(t->x, t->y, t->w, t->h);
  bool drawn = budget && !budget->bands.empty() ? copy_bands(*open, *t, pixels, stride) : draw_rows(list, words, looks, *t, *g, pixels, stride);
  return drawn && !(budget && budget->late);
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
