#include "nt_text.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "hb-aat.h"
#include "hb-ot.h"
#include "hb.h"
#include "unicode/ubidi.h"
#include "unicode/ubrk.h"
#include "unicode/ucasemap.h"
#include "unicode/uidna.h"
#include "unicode/uloc.h"
#include "unicode/uscript.h"
#include "unicode/ustring.h"
#include "unicode/utext.h"
#include "unicode/utf16.h"
#include "unicode/utf8.h"

namespace {

constexpr size_t kMaxText = size_t(1) << 30;  // both libraries count in int32_t

constexpr hb_codepoint_t kMissingVariation = 0xffffffff;

struct Sized { uint32_t font; float size; bool ignore_vs; };

hb_position_t fixed(float v) { return hb_position_t(std::clamp(double(v) * 65536, double(INT32_MIN), double(INT32_MAX))); }
float units(hb_position_t v) { return float(v) / 65536.f; }

hb_blob_t *table(hb_face_t *, hb_tag_t tag, void *user) {
  uint32_t font = uint32_t(uintptr_t(user));
  size_t n = nt_sk_font_table(font, tag, nullptr, 0);
  if (!n) return nullptr;
  auto *bytes = new uint8_t[n];
  nt_sk_font_table(font, tag, bytes, n);
  return hb_blob_create(reinterpret_cast<const char *>(bytes), unsigned(n), HB_MEMORY_MODE_READONLY, bytes, [](void *p) { delete[] static_cast<uint8_t *>(p); });
}

// Advances and bounds come from Skia, and everything else from the font's own tables.
void advances(hb_font_t *, void *data, unsigned n, const hb_codepoint_t *glyph, unsigned glyph_stride, hb_position_t *advance, unsigned advance_stride, void *) {
  auto *s = static_cast<const Sized *>(data);
  uint16_t ids[64];
  float w[64];
  while (n) {
    unsigned k = std::min(n, 64u);
    for (unsigned i = 0; i < k; i++) {
      ids[i] = *glyph > 0xffff ? 0 : uint16_t(*glyph);
      glyph = reinterpret_cast<const hb_codepoint_t *>(reinterpret_cast<const char *>(glyph) + glyph_stride);
    }
    nt_sk_font_advances(s->font, s->size, ids, k, w);
    for (unsigned i = 0; i < k; i++) {
      *advance = fixed(w[i]);
      advance = reinterpret_cast<hb_position_t *>(reinterpret_cast<char *>(advance) + advance_stride);
    }
    n -= k;
  }
}
hb_bool_t extents(hb_font_t *, void *data, hb_codepoint_t glyph, hb_glyph_extents_t *e, void *) {
  auto *s = static_cast<const Sized *>(data);
  if (glyph > 0xffff) return false;
  uint16_t id = uint16_t(glyph);
  nt_sk_rect r;
  nt_sk_font_bounds(s->font, s->size, &id, 1, &r);
  *e = {fixed(r.left), fixed(-r.top), fixed(r.right - r.left), fixed(r.top - r.bottom)};
  return true;
}
// As HarfBuzzGetGlyph of Blink: a pair that the font lacks is reported, so that the next font can
// be asked for it, unless every font was asked already.
hb_bool_t variation(hb_font_t *font, void *data, hb_codepoint_t c, hb_codepoint_t selector, hb_codepoint_t *glyph, void *) {
  if (hb_font_get_variation_glyph(hb_font_get_parent(font), c, selector, glyph)) return true;
  if (static_cast<const Sized *>(data)->ignore_vs) return false;
  *glyph = kMissingVariation;
  return true;
}
hb_font_funcs_t *funcs(bool own_advances) {
  auto make = [](bool own) {
    hb_font_funcs_t *f = hb_font_funcs_create();
    if (!own) hb_font_funcs_set_glyph_h_advances_func(f, advances, nullptr, nullptr);
    hb_font_funcs_set_glyph_extents_func(f, extents, nullptr, nullptr);
    hb_font_funcs_set_variation_glyph_func(f, variation, nullptr, nullptr);
    hb_font_funcs_make_immutable(f);
    return f;
  };
  static hb_font_funcs_t *skia = make(false), *font = make(true);
  return own_advances ? font : skia;
}

// One face per font, which also caches the shaping plans. It holds copies of tables, and a page can animate
// a font along its axes, so all positions share one.
struct Faces {
  std::mutex lock;
  std::unordered_map<uint32_t, hb_face_t *> all;
  std::unordered_map<uint32_t, std::unordered_set<uint64_t>> plans;  // of each font, by a hash
};
Faces &faces() { static auto *f = new Faces; return *f; }
// The caller gives its reference back, since the pages of other threads may forget the font meanwhile.
hb_face_t *face_of(uint32_t font) {
  font = nt_sk_font_base(font);
  std::lock_guard l(faces().lock);
  hb_face_t *&f = faces().all[font];
  if (!f) {
    f = hb_face_create_for_tables(table, reinterpret_cast<void *>(uintptr_t(font)), nullptr);
    nt_sk_metrics m;
    nt_sk_font_metrics(font, 16, &m);
    if (m.units_per_em) hb_face_set_upem(f, m.units_per_em);
    hb_face_make_immutable(f);
  }
  return hb_face_reference(f);
}

// A face keeps every plan it made in a list that it walks each time, and a page can ask for any number of
// font features and languages. So plans beyond this many for a font are made for one run and forgotten.
constexpr size_t kMostPlans = 256;
bool plan_stays(const nt_hb_run *run, const uint8_t *lang, size_t lang_len, const nt_hb_feature *features, size_t nf) {
  if (!nf && !lang_len) return true;
  std::string key(reinterpret_cast<const char *>(lang), lang_len);
  key.append(reinterpret_cast<const char *>(features), nf * sizeof *features);
  uint64_t hash = std::hash<std::string>()(key) * 31 + run->script + uint64_t(run->rtl != 0);
  uint32_t font = nt_sk_font_base(run->font);
  std::lock_guard l(faces().lock);
  auto &known = faces().plans[font];
  if (known.contains(hash)) return true;
  if (known.size() >= kMostPlans) return false;
  known.insert(hash);
  return true;
}

// A font may turn a character into many glyphs, over and over: HarfBuzz stops at 64 for each, and all that
// follows costs hundreds of bytes a glyph. Real text stays far below this many.
bool is_flood(unsigned glyphs, size_t bytes) { return glyphs > 4096 + 8 * bytes; }
// One glyph for each character, without anything that the font wants to do to them.
void shape_plainly(hb_font_t *font, hb_buffer_t *b, const uint8_t *text, const nt_hb_run *run) {
  hb_direction_t direction = hb_buffer_get_direction(b);
  hb_buffer_reset(b);
  for (int32_t i = int32_t(run->start), end = int32_t(run->end); i < end;) {
    uint32_t at = uint32_t(i);
    UChar32 c;
    U8_NEXT_OR_FFFD(text, i, end, c);
    hb_codepoint_t glyph = 0;
    hb_font_get_nominal_glyph(font, hb_codepoint_t(c), &glyph);
    hb_buffer_add(b, glyph, at);
  }
  hb_buffer_set_content_type(b, HB_BUFFER_CONTENT_TYPE_GLYPHS);
  hb_buffer_set_direction(b, direction);
  unsigned n = 0;
  hb_glyph_info_t *info = hb_buffer_get_glyph_infos(b, &n);
  hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(b, &n);
  for (unsigned i = 0; i < n; i++) pos[i].x_advance = hb_font_get_glyph_h_advance(font, info[i].codepoint);
  if (HB_DIRECTION_IS_BACKWARD(direction)) hb_buffer_reverse(b);
}

const char *chars(const uint8_t *p) { return reinterpret_cast<const char *>(p); }

struct Close {
  void operator()(UText *t) const { utext_close(t); }
  void operator()(UBiDi *b) const { ubidi_close(b); }
  void operator()(UCaseMap *m) const { ucasemap_close(m); }
  void operator()(hb_buffer_t *b) const { hb_buffer_destroy(b); }
  void operator()(hb_font_t *f) const { hb_font_destroy(f); }
  void operator()(hb_face_t *f) const { hb_face_destroy(f); }
};
template <class T>
using Owned = std::unique_ptr<T, Close>;

// The fonts a thread shaped with, by font and size.
struct SizedFont {
  Sized sized;
  Owned<hb_font_t> font;
};
thread_local std::unordered_map<uint64_t, std::unique_ptr<SizedFont>> cache;
SizedFont &font_of(uint32_t font, float size) {
  uint32_t bits;
  memcpy(&bits, &size, 4);
  uint64_t key = uint64_t(font) << 32 | bits;
  auto found = cache.find(key);
  if (found != cache.end()) return *found->second;
  if (cache.size() >= 256) cache.clear();
  Owned<hb_font_t> base(hb_font_create(Owned<hb_face_t>(face_of(font)).get()));
  hb_font_set_scale(base.get(), fixed(size), fixed(size));
  hb_font_set_ptem(base.get(), size);
  nt_sk_axis axes[16];
  if (size_t n = nt_sk_font_axes(font, axes, 16)) {
    static_assert(sizeof(nt_sk_axis) == sizeof(hb_variation_t));
    hb_font_set_variations(base.get(), reinterpret_cast<const hb_variation_t *>(axes), unsigned(n));
  }
  auto made = std::make_unique<SizedFont>();
  made->sized = {font, size, false};
  made->font.reset(hb_font_create_sub_font(base.get()));
#ifdef __APPLE__
  // HarfBuzzSkiaFontFuncs::GetFunctions: CoreText's advances have the tracking of the `trak` table in
  // them already, and HarfBuzz adds it itself.
  bool tracked = nt_sk_font_table(font, HB_TAG('t', 'r', 'a', 'k'), nullptr, 0) && !nt_sk_font_table(font, HB_TAG('s', 'b', 'i', 'x'), nullptr, 0);
#else
  bool tracked = false;
#endif
  hb_font_set_funcs(made->font.get(), funcs(tracked), &made->sized, nullptr);
  return *(cache[key] = std::move(made));
}

// Opening a break iterator parses its rules, so each thread keeps the last one of every kind.
struct Breaker {
  UBreakIterator *it = nullptr;
  std::string lang;
  ~Breaker() { if (it) ubrk_close(it); }
};

struct Runs {
  nt_icu_run *out;
  size_t cap;
  int64_t n = 0;
  void add(uint32_t start, uint32_t end, uint32_t value) {
    if (size_t(n) < cap) out[n] = {start, end, value};
    n++;
  }
};

}  // namespace

extern "C" {

void nt_hb_forget_fonts(void) {
  std::erase_if(cache, [](const auto &c) { return !nt_sk_font_lives(c.second->sized.font); });
  std::lock_guard l(faces().lock);
  std::erase_if(faces().plans, [](const auto &f) { return !nt_sk_font_lives(f.first); });
  std::erase_if(faces().all, [](const auto &f) {
    if (nt_sk_font_lives(f.first)) return false;
    hb_face_destroy(f.second);
    return true;
  });
}

int64_t nt_hb_shape(const nt_hb_run *run, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len, const nt_hb_feature *features, size_t nf,
                    nt_hb_glyph *o, size_t cap) {
  if (len > kMaxText || run->start > run->end || run->end > len || !run->font) return -1;
  SizedFont &f = font_of(run->font, run->size);
  f.sized.ignore_vs = run->ignore_vs;
  thread_local Owned<hb_buffer_t> buffer(hb_buffer_create());
  hb_buffer_t *b = buffer.get();
  hb_buffer_reset(b);
  hb_buffer_add_utf8(b, chars(text), int(len), run->start, int(run->end - run->start));
  hb_buffer_set_direction(b, run->rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  if (run->script) hb_buffer_set_script(b, hb_script_from_iso15924_tag(run->script));
  if (lang_len) hb_buffer_set_language(b, hb_language_from_string(chars(lang), int(lang_len)));
  hb_buffer_guess_segment_properties(b);
  static_assert(sizeof(nt_hb_feature) == sizeof(hb_feature_t));
  auto *wanted = reinterpret_cast<const hb_feature_t *>(features);
  if (plan_stays(run, lang, lang_len, features, nf)) {
    hb_shape(f.font.get(), b, wanted, unsigned(nf));
  } else {
    hb_segment_properties_t props;
    hb_buffer_get_segment_properties(b, &props);
    unsigned count = 0;
    const int *coords = hb_font_get_var_coords_normalized(f.font.get(), &count);
    hb_shape_plan_t *plan = hb_shape_plan_create2(hb_font_get_face(f.font.get()), &props, wanted, unsigned(nf), coords, count, nullptr);
    hb_shape_plan_execute(plan, f.font.get(), b, wanted, unsigned(nf));
    hb_shape_plan_destroy(plan);
  }
  if (is_flood(hb_buffer_get_length(b), run->end - run->start)) {
    // The large buffer goes too.
    hb_direction_t direction = hb_buffer_get_direction(b);
    buffer.reset(hb_buffer_create());
    b = buffer.get();
    hb_buffer_set_direction(b, direction);
    shape_plainly(f.font.get(), b, text, run);
  }

  unsigned n = 0;
  hb_glyph_info_t *info = hb_buffer_get_glyph_infos(b, &n);
  hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(b, &n);
  for (size_t i = 0; i < std::min(size_t(n), cap); i++) {
    bool unsafe = hb_glyph_info_get_glyph_flags(&info[i]) & HB_GLYPH_FLAG_UNSAFE_TO_BREAK;
    o[i] = {info[i].codepoint, info[i].cluster, unsafe, units(pos[i].x_advance), units(pos[i].x_offset), -units(pos[i].y_offset)};
  }
  return n;
}

static bool has_aat_selector(hb_face_t *face, hb_aat_layout_feature_type_t type, hb_aat_layout_feature_selector_t wanted) {
  hb_aat_layout_feature_selector_info_t infos[32];
  unsigned total = 1;
  for (unsigned start = 0; start < total; start += 32) {
    unsigned n = 32;
    total = hb_aat_layout_feature_type_get_selector_infos(face, type, start, &n, infos, nullptr);
    for (unsigned i = 0; i < n; i++) {
      if (infos[i].enable == wanted) return true;
    }
  }
  return false;
}

/* `SupportsAatFeature`, which only knows small capitals. */
static bool has_aat_feature(hb_face_t *face, uint32_t feature) {
  if (feature == HB_TAG('s', 'm', 'c', 'p')) {
    return has_aat_selector(face, HB_AAT_LAYOUT_FEATURE_TYPE_LOWER_CASE, HB_AAT_LAYOUT_FEATURE_SELECTOR_LOWER_CASE_SMALL_CAPS) ||
           has_aat_selector(face, HB_AAT_LAYOUT_FEATURE_TYPE_LETTER_CASE, HB_AAT_LAYOUT_FEATURE_SELECTOR_SMALL_CAPS);
  }
  return feature == HB_TAG('c', '2', 's', 'c') &&
         has_aat_selector(face, HB_AAT_LAYOUT_FEATURE_TYPE_UPPER_CASE, HB_AAT_LAYOUT_FEATURE_SELECTOR_UPPER_CASE_SMALL_CAPS);
}

int32_t nt_hb_has_feature(uint32_t font, uint32_t script, uint32_t feature) {
  if (!font) return 0;
  Owned<hb_face_t> held(face_of(font));
  hb_face_t *face = held.get();
  if (hb_aat_layout_has_substitution(face) && !hb_ot_layout_has_substitution(face)) return has_aat_feature(face, feature);
  hb_tag_t tags[2];
  unsigned n = 2, index = 0;
  hb_ot_tags_from_script_and_language(hb_script_from_iso15924_tag(script), HB_LANGUAGE_INVALID, &n, tags, nullptr, nullptr);
  hb_ot_layout_table_select_script(face, HB_OT_TAG_GSUB, n, tags, &index, nullptr);
  return hb_ot_layout_language_find_feature(face, HB_OT_TAG_GSUB, index, HB_OT_LAYOUT_DEFAULT_LANGUAGE_INDEX, feature, nullptr);
}

int64_t nt_icu_breaks(int32_t kind, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len, uint32_t *o, size_t cap) {
  if (kind < NT_ICU_GRAPHEME || kind > NT_ICU_LINE || len > kMaxText) return -1;
  if (!len) return 0;
  static constexpr UBreakIteratorType kTypes[] = {UBRK_CHARACTER, UBRK_WORD, UBRK_LINE};
  thread_local Breaker breakers[3];
  Breaker &k = breakers[kind];
  UErrorCode e = U_ZERO_ERROR;
  if (!k.it || k.lang.compare(0, std::string::npos, chars(lang), lang_len) != 0) {
    if (k.it) ubrk_close(k.it);
    k.lang.assign(chars(lang), lang_len);
    k.it = ubrk_open(kTypes[kind], k.lang.c_str(), nullptr, 0, &e);
    if (U_FAILURE(e)) { k.it = nullptr; return -1; }
  }
  Owned<UText> t(utext_openUTF8(nullptr, chars(text), int64_t(len), &e));
  ubrk_setUText(k.it, t.get(), &e);
  if (U_FAILURE(e)) return -1;
  int64_t n = 0;
  ubrk_first(k.it);
  for (int32_t at = ubrk_next(k.it); at != UBRK_DONE; at = ubrk_next(k.it)) {
    int32_t s = kind == NT_ICU_GRAPHEME ? 0 : ubrk_getRuleStatus(k.it);
    bool mark = kind == NT_ICU_WORD ? s >= UBRK_WORD_NONE_LIMIT : kind == NT_ICU_LINE && s >= UBRK_LINE_HARD && s < UBRK_LINE_HARD_LIMIT;
    if (size_t(n) < cap) o[n] = uint32_t(at) | (mark ? NT_ICU_MARK : 0);
    n++;
  }
  // The iterator must not keep a pointer to the caller's text.
  UText empty = UTEXT_INITIALIZER;
  utext_openUTF8(&empty, "", 0, &e);
  ubrk_setUText(k.it, &empty, &e);
  utext_close(&empty);
  return n;
}

int64_t nt_icu_bidi(const uint8_t *text, size_t len, int32_t base, nt_icu_run *o, size_t cap) {
  if (len > kMaxText) return -1;
  Runs runs{o, cap};
  if (!len) return 0;
  // UBiDi reads UTF-16. `offset` maps every unit back to its byte.
  std::vector<UChar> wide;
  std::vector<uint32_t> offset;
  wide.reserve(len);
  offset.reserve(len + 1);
  for (int32_t i = 0, n = int32_t(len); i < n;) {
    uint32_t at = uint32_t(i);
    UChar32 c;
    U8_NEXT_OR_FFFD(text, i, n, c);
    if (c > 0xffff) { wide.push_back(U16_LEAD(c)); offset.push_back(at); wide.push_back(U16_TRAIL(c)); }
    else wide.push_back(UChar(c));
    offset.push_back(at);
  }
  offset.push_back(uint32_t(len));
  UErrorCode e = U_ZERO_ERROR;
  Owned<UBiDi> bidi(ubidi_open());
  ubidi_setPara(bidi.get(), wide.data(), int32_t(wide.size()), base < 0 ? UBIDI_DEFAULT_LTR : UBiDiLevel(base & 1), nullptr, &e);
  if (U_FAILURE(e)) return -1;
  for (int32_t at = 0; at < int32_t(wide.size());) {
    int32_t limit;
    UBiDiLevel level;
    ubidi_getLogicalRun(bidi.get(), at, &limit, &level);
    runs.add(offset[size_t(at)], offset[size_t(limit)], level);
    at = limit;
  }
  return runs.n;
}

int64_t nt_icu_scripts(const uint8_t *text, size_t len, nt_icu_run *o, size_t cap) {
  if (len > kMaxText) return -1;
  Runs runs{o, cap};
  uint32_t start = 0;
  UScriptCode now = USCRIPT_COMMON;
  auto flush = [&](uint32_t end) {
    const char *name = uscript_getShortName(now);
    runs.add(start, end, HB_TAG(name[0], name[1], name[2], name[3]));
  };
  for (int32_t i = 0, n = int32_t(len); i < n;) {
    uint32_t at = uint32_t(i);
    UChar32 c;
    U8_NEXT_OR_FFFD(text, i, n, c);
    UErrorCode e = U_ZERO_ERROR;
    UScriptCode s = uscript_getScript(c, &e);
    if (s == USCRIPT_COMMON || s == USCRIPT_INHERITED || s == now || uscript_hasScript(c, now)) continue;
    if (now != USCRIPT_COMMON) { flush(at); start = at; }
    now = s;
  }
  if (len) flush(uint32_t(len));
  return runs.n;
}

int64_t nt_icu_case(int32_t how, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len, uint8_t *o, size_t cap) {
  if (len > kMaxText || how < 0 || how > 2) return -1;
  UErrorCode e = U_ZERO_ERROR;
  Owned<UCaseMap> m(ucasemap_open(std::string(chars(lang), lang_len).c_str(), how == 2 ? U_TITLECASE_NO_LOWERCASE : 0, &e));
  if (U_FAILURE(e)) return -1;
  auto *dst = reinterpret_cast<char *>(o);
  int32_t room = int32_t(std::min(cap, kMaxText)), n = int32_t(len);
  int32_t r = how == 0   ? ucasemap_utf8ToLower(m.get(), dst, room, chars(text), n, &e)
              : how == 1 ? ucasemap_utf8ToUpper(m.get(), dst, room, chars(text), n, &e)
                         : ucasemap_utf8ToTitle(m.get(), dst, room, chars(text), n, &e);
  return U_FAILURE(e) && e != U_BUFFER_OVERFLOW_ERROR ? -1 : r;
}

int64_t nt_icu_host(const uint8_t *text, size_t len, uint8_t *o, size_t cap) {
  if (len > kMaxText) return -1;
  static UIDNA *idna = [] {
    UErrorCode e = U_ZERO_ERROR;
    return uidna_openUTS46(UIDNA_CHECK_BIDI | UIDNA_CHECK_CONTEXTJ | UIDNA_NONTRANSITIONAL_TO_ASCII | UIDNA_NONTRANSITIONAL_TO_UNICODE, &e);
  }();
  if (!idna) return -1;
  UErrorCode e = U_ZERO_ERROR;
  UIDNAInfo info = UIDNA_INFO_INITIALIZER;
  int32_t n = uidna_nameToASCII_UTF8(idna, chars(text), int32_t(len), reinterpret_cast<char *>(o), int32_t(std::min(cap, kMaxText)), &info, &e);
  // URLs accept what these report: hyphens in odd places, and labels of unusual length.
  constexpr uint32_t kAllowed = UIDNA_ERROR_EMPTY_LABEL | UIDNA_ERROR_LABEL_TOO_LONG | UIDNA_ERROR_DOMAIN_NAME_TOO_LONG |
                                UIDNA_ERROR_LEADING_HYPHEN | UIDNA_ERROR_TRAILING_HYPHEN | UIDNA_ERROR_HYPHEN_3_4;
  if ((U_FAILURE(e) && e != U_BUFFER_OVERFLOW_ERROR) || (info.errors & ~kAllowed)) return -1;
  return n;
}

}  // extern "C"
