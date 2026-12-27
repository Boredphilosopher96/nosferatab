#include "nt_text.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <numeric>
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
#include "unicode/uchar.h"
#include "unicode/uidna.h"
#include "unicode/uloc.h"
#include "unicode/uscript.h"
#include "unicode/ustring.h"
#include "unicode/utext.h"
#include "unicode/utf16.h"
#include "unicode/utf8.h"

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace {

constexpr size_t kMaxText = size_t(1) << 30;  // both libraries count in int32_t

constexpr hb_codepoint_t kMissingVariation = 0xffffffff;

struct Vertical;
struct Sized { uint32_t font; float size; uint32_t vs; bool color, tracked; float ascent = 0, descent = 0; std::shared_ptr<const Vertical> vertical = nullptr; };

hb_position_t fixed(float v) { return hb_position_t(std::clamp(double(v) * 65536, double(INT32_MIN), double(INT32_MAX))); }
float units(hb_position_t v) { return float(v) / 65536.f; }

// HarfBuzzFace::HarfBuzzGetTable. The system's fonts have many megabytes of tables, and each weight is a face of its own.
hb_blob_t *table(hb_face_t *, hb_tag_t tag, void *user) {
  const uint8_t *bytes;
  size_t n;
  void *held = nt_sk_font_table_hold(uint32_t(uintptr_t(user)), tag, &bytes, &n);
  if (!held) return nullptr;
  return hb_blob_create(reinterpret_cast<const char *>(bytes), unsigned(n), HB_MEMORY_MODE_READONLY, held, nt_sk_font_table_drop);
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
      // HarfBuzz rounds what it scales itself, and Blink cuts what comes from Skia.
      *advance = s->tracked ? hb_position_t(std::lround(double(w[i]) * 65536)) : fixed(w[i]);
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
// OpenTypeVerticalData of open_type_vertical_data.cc. A font with a wrong table counts as one without, up to
// that table. Widths are those of the default instance, also of a variable font.
struct Vertical {
  float scale = 0;  // px in a font unit
  std::vector<uint16_t> widths, heights;
  std::vector<int16_t> bearings;
  std::unordered_map<uint32_t, int16_t> origins;
  bool has_origins = false;
  int16_t origin = 0;

  Vertical(uint32_t font, float size) {
    auto head = read(font, HB_TAG('h', 'e', 'a', 'd'));
    unsigned em = head.size() >= 20 ? u16(head, 18) : 0;
    scale = size / float(em ? em : 1);
    auto hhea = read(font, HB_TAG('h', 'h', 'e', 'a'));
    size_t n = hhea.size() >= 36 ? u16(hhea, 34) : 0;
    auto hmtx = read(font, HB_TAG('h', 'm', 't', 'x'));
    if (!n || hmtx.size() < 4 * n) return;
    for (size_t i = 0; i < n; i++) widths.push_back(u16(hmtx, 4 * i));
    auto vhea = read(font, HB_TAG('v', 'h', 'e', 'a'));
    size_t m = vhea.size() >= 36 ? u16(vhea, 34) : 0;
    if (!m) return;
    auto vorg = read(font, HB_TAG('V', 'O', 'R', 'G'));
    if (vorg.size() >= 12) {
      size_t k = u16(vorg, 6);
      if (vorg.size() >= 8 + 4 * std::max<size_t>(k, 1)) {
        has_origins = true;
        origin = int16_t(u16(vorg, 4));
        for (size_t i = 0; i < k; i++) origins[u16(vorg, 8 + 4 * i)] = int16_t(u16(vorg, 10 + 4 * i));
      }
    }
    auto vmtx = read(font, HB_TAG('v', 'm', 't', 'x'));
    if (vmtx.size() < 4 * m) return;
    for (size_t i = 0; i < m; i++) heights.push_back(u16(vmtx, 4 * i));
    if (has_origins || (vmtx.size() - 4 * m) % 2) return;
    for (size_t i = 0; i < m; i++) bearings.push_back(int16_t(u16(vmtx, 4 * i + 2)));
    for (size_t at = 4 * m; at < vmtx.size(); at += 2) bearings.push_back(int16_t(u16(vmtx, at)));
  }
  static std::vector<uint8_t> read(uint32_t font, uint32_t tag) {
    std::vector<uint8_t> bytes(nt_sk_font_table(font, tag, nullptr, 0));
    if (!bytes.empty()) nt_sk_font_table(font, tag, bytes.data(), bytes.size());
    return bytes;
  }
  static uint16_t u16(const std::vector<uint8_t> &b, size_t at) { return uint16_t(b[at] << 8 | b[at + 1]); }
  // Glyphs past the end have the last one's.
  template <class T> static T last_of(const std::vector<T> &all, size_t at) { return all[std::min(at, all.size() - 1)]; }
};
const Vertical &vertical_of(Sized &s) {
  if (!s.vertical) s.vertical = std::make_shared<Vertical>(s.font, s.size);
  return *s.vertical;
}
hb_position_t advance_down(hb_font_t *, void *data, hb_codepoint_t glyph, void *) {
  auto *s = static_cast<Sized *>(data);
  const Vertical &v = vertical_of(*s);
  return fixed(-(v.heights.empty() ? s->ascent + s->descent : float(Vertical::last_of(v.heights, glyph)) * v.scale));
}
hb_bool_t top_middle(hb_font_t *, void *data, hb_codepoint_t glyph, hb_position_t *x, hb_position_t *y, void *) {
  auto *s = static_cast<Sized *>(data);
  const Vertical &v = vertical_of(*s);
  *x = v.widths.empty() ? 0 : fixed(float(Vertical::last_of(v.widths, glyph)) * v.scale / 2);
  if (v.has_origins) {
    auto own = v.origins.find(glyph);
    *y = fixed(float(glyph && own != v.origins.end() ? own->second : v.origin) * v.scale);
  } else if (!v.bearings.empty()) {
    uint16_t id = glyph > 0xffff ? 0 : uint16_t(glyph);
    nt_sk_rect r;
    nt_sk_font_bounds(s->font, s->size, &id, 1, &r);
    *y = fixed(float(Vertical::last_of(v.bearings, glyph)) * v.scale - r.top);
  } else {
    *y = fixed(s->ascent);
  }
  return true;
}
// IsVariationSequence of character_variation_sequences.cc. Of the first selectors, only some go with a given
// letter, but fonts have no glyph for the other pairs, so all count here.
bool is_sequence(hb_codepoint_t c, hb_codepoint_t selector) {
  if (selector == 0xfe0e || selector == 0xfe0f) return u_hasBinaryProperty(UChar32(c), UCHAR_EMOJI);
  return (selector >= 0xfe00 && selector <= 0xfe0d) || (selector >= 0xe0100 && selector <= 0xe01ef);
}
// GetGlyph of harfbuzz_face.cc. A presentation that the font lacks is reported, so that the next font can be
// asked for it, unless every font was asked already.
hb_bool_t glyph_of(hb_font_t *font, void *data, hb_codepoint_t c, hb_codepoint_t selector, hb_codepoint_t *glyph, void *) {
  // Fonts mostly lack the line and paragraph separators, which look like a space.
  if (c == 0x2028 || c == 0x2029) c = ' ';
  auto *s = static_cast<const Sized *>(data);
  hb_font_t *parent = hb_font_get_parent(font);
  bool listed = selector && s->vs != NT_HB_VS_IGNORE && is_sequence(c, selector);
  if (!listed && !(s->vs >= NT_HB_VS_TEXT && u_hasBinaryProperty(UChar32(c), UCHAR_EMOJI)))
    return selector ? hb_font_get_variation_glyph(parent, c, selector, glyph) : hb_font_get_nominal_glyph(parent, c, glyph);
  if (!listed) {
    bool emoji = s->vs == NT_HB_VS_EMOJI || (s->vs == NT_HB_VS_UNICODE && u_hasBinaryProperty(UChar32(c), UCHAR_EMOJI_PRESENTATION));
    selector = emoji ? 0xfe0f : 0xfe0e;
  }
  if (hb_font_get_variation_glyph(parent, c, selector, glyph)) return true;
  if (!hb_font_get_nominal_glyph(parent, c, glyph)) return false;
  // Whether the letter alone looks as asked, one can only guess from the tables.
  if (selector == 0xfe0e ? s->color : selector == 0xfe0f ? !s->color : true) *glyph = kMissingVariation;
  return true;
}
hb_bool_t nominal(hb_font_t *font, void *data, hb_codepoint_t c, hb_codepoint_t *glyph, void *) { return glyph_of(font, data, c, 0, glyph, nullptr); }
// HarfBuzz asks here first and then for what is left, one by one.
unsigned nominals(hb_font_t *font, void *data, unsigned n, const hb_codepoint_t *c, unsigned c_stride, hb_codepoint_t *glyph, unsigned glyph_stride, void *) {
  if (static_cast<const Sized *>(data)->vs >= NT_HB_VS_TEXT) return 0;
  // Those before a separator are found, and the separator is asked for alone.
  auto at = reinterpret_cast<const char *>(c);
  for (unsigned i = 0; i < n; i++, at += c_stride)
    if (hb_codepoint_t x = *reinterpret_cast<const hb_codepoint_t *>(at); x == 0x2028 || x == 0x2029) n = i;
  return hb_font_get_nominal_glyphs(hb_font_get_parent(font), n, c, c_stride, glyph, glyph_stride);
}
hb_font_funcs_t *funcs() {
  static hb_font_funcs_t *all = [] {
    hb_font_funcs_t *f = hb_font_funcs_create();
    hb_font_funcs_set_glyph_h_advances_func(f, advances, nullptr, nullptr);
    hb_font_funcs_set_glyph_v_advance_func(f, advance_down, nullptr, nullptr);
    hb_font_funcs_set_glyph_v_origin_func(f, top_middle, nullptr, nullptr);
    hb_font_funcs_set_glyph_extents_func(f, extents, nullptr, nullptr);
    hb_font_funcs_set_nominal_glyph_func(f, nominal, nullptr, nullptr);
    hb_font_funcs_set_nominal_glyphs_func(f, nominals, nullptr, nullptr);
    hb_font_funcs_set_variation_glyph_func(f, glyph_of, nullptr, nullptr);
    hb_font_funcs_make_immutable(f);
    return f;
  }();
  return all;
}

struct Close {
  void operator()(UText *t) const { utext_close(t); }
  void operator()(UBiDi *b) const { ubidi_close(b); }
  void operator()(UCaseMap *m) const { ucasemap_close(m); }
  void operator()(hb_buffer_t *b) const { hb_buffer_destroy(b); }
  void operator()(hb_face_t *f) const { hb_face_destroy(f); }
  void operator()(hb_font_t *f) const { hb_font_destroy(f); }
};
template <class T>
using Owned = std::unique_ptr<T, Close>;

// The shaping plans that a face keeps, by a hash of what they are for.
struct Plans {
  std::mutex lock;
  std::unordered_set<uint64_t> known;
};
hb_user_data_key_t plans_key;

// One face per font, which also caches the shaping plans. The caller gets a share of it.
Owned<hb_face_t> face_of(uint32_t font) {
  static std::mutex lock;
  static auto *all = new std::unordered_map<uint32_t, hb_face_t *>;
  static uint32_t gone = 0;
  std::lock_guard l(lock);
  if (uint32_t now = nt_sk_fonts_gone(); now != gone) {
    gone = now;
    std::erase_if(*all, [](const auto &k) {
      if (nt_sk_font_exists(k.first)) return false;
      hb_face_destroy(k.second);
      return true;
    });
  }
  hb_face_t *&f = (*all)[font];
  if (!f) {
    f = hb_face_create_for_tables(table, reinterpret_cast<void *>(uintptr_t(font)), nullptr);
    nt_sk_metrics m;
    nt_sk_font_metrics(font, 16, &m);
    if (m.units_per_em) hb_face_set_upem(f, m.units_per_em);
    hb_face_set_user_data(f, &plans_key, new Plans, [](void *p) { delete static_cast<Plans *>(p); }, true);
    hb_face_make_immutable(f);
  }
  return Owned<hb_face_t>(hb_face_reference(f));
}

// A face keeps every plan it made in a list that it walks each time, and a page can ask for any number of
// font features and languages. So plans beyond this many for a font are made for one run and forgotten.
constexpr size_t kMostPlans = 256;
bool plan_stays(hb_face_t *face, const nt_hb_run *run, const uint8_t *lang, size_t lang_len, const nt_hb_feature *features, size_t nf) {
  if (!nf && !lang_len) return true;
  std::string key(reinterpret_cast<const char *>(lang), lang_len);
  key.append(reinterpret_cast<const char *>(features), nf * sizeof *features);
  uint64_t hash = std::hash<std::string>()(key) * 31 + run->script + uint64_t(run->rtl != 0);
  auto *plans = static_cast<Plans *>(hb_face_get_user_data(face, &plans_key));
  if (!plans) return false;
  std::lock_guard l(plans->lock);
  auto &known = plans->known;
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


// The fonts a thread shaped with, by font and size.
struct SizedFont {
  Sized sized;
  Owned<hb_font_t> font;
};
SizedFont &font_of(uint32_t font, float size) {
  thread_local std::unordered_map<uint64_t, std::unique_ptr<SizedFont>> cache;
  thread_local uint32_t gone = 0;
  if (uint32_t now = nt_sk_fonts_gone(); now != gone) {
    gone = now;
    std::erase_if(cache, [](const auto &k) { return !nt_sk_font_exists(uint32_t(k.first >> 32)); });
  }
  uint32_t bits;
  memcpy(&bits, &size, 4);
  uint64_t key = uint64_t(font) << 32 | bits;
  auto found = cache.find(key);
  if (found != cache.end()) return *found->second;
  if (cache.size() >= 256) cache.clear();
  Owned<hb_font_t> base(hb_font_create(face_of(font).get()));
  hb_font_set_scale(base.get(), fixed(size), fixed(size));
  hb_font_set_ptem(base.get(), size);
  nt_sk_axis axes[16];
  if (size_t n = nt_sk_font_axes(font, axes, 16)) {
    static_assert(sizeof(nt_sk_axis) == sizeof(hb_variation_t));
    hb_font_set_variations(base.get(), reinterpret_cast<const hb_variation_t *>(axes), unsigned(n));
  }
  auto made = std::make_unique<SizedFont>();
  bool tracked = false;
#ifdef __APPLE__
  // HarfBuzzSkiaFontFuncs::GetFunctions lets HarfBuzz read the advances of fonts with a `trak` table. Those
  // are fractions of a font unit in Chromium's version, while ours rounds them to whole units. CoreText has
  // the same fractions, and Skia asks it for advances without the tracking, which HarfBuzz adds.
  tracked = nt_sk_font_table(font, HB_TAG('t', 'r', 'a', 'k'), nullptr, 0) && !nt_sk_font_table(font, HB_TAG('s', 'b', 'i', 'x'), nullptr, 0);
#endif
  made->sized = {font, size, NT_HB_VS_STRICT, nt_sk_font_has_color(font) != 0, tracked};
  made->font.reset(hb_font_create_sub_font(base.get()));
  hb_font_set_funcs(made->font.get(), funcs(), &made->sized, nullptr);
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

namespace {

/* A font table. The font can come from a page, so everything outside the table reads as 0. */
class Table {
 public:
  Table(hb_face_t *face, hb_tag_t tag) : blob_(hb_face_reference_table(face, tag)) {
    unsigned n = 0;
    data_ = reinterpret_cast<const uint8_t *>(hb_blob_get_data(blob_, &n));
    size_ = n;
  }
  ~Table() { hb_blob_destroy(blob_); }
  Table(const Table &) = delete;
  Table &operator=(const Table &) = delete;
  size_t size() const { return size_; }
  /* More reads than any real font takes to look through. */
  bool gave_up() const { return reads_ > 4000000; }
  unsigned u16(size_t at) const { reads_++; return at + 2 <= size_ ? unsigned(data_[at] << 8 | data_[at + 1]) : 0; }
  size_t u32(size_t at) const { return size_t(u16(at)) << 16 | u16(at + 2); }
  /* The value of the glyph in one of Apple's lookup tables, or -1. */
  int value_of(size_t at, unsigned glyph) const {
    unsigned format = u16(at);
    if (format == 0) return int(u16(at + 2 + 2 * size_t(glyph)));
    if (format == 8) {
      unsigned first = u16(at + 2);
      return glyph >= first && glyph - first < u16(at + 4) ? int(u16(at + 6 + 2 * size_t(glyph - first))) : -1;
    }
    if (format != 2 && format != 4 && format != 6) return -1;
    size_t width = u16(at + 2), rows = at + 12;
    int lo = 0, hi = int(u16(at + 4)) - 1;
    /* The last row can be a mark for the end. */
    size_t end = rows + size_t(std::max(hi, 0)) * width;
    if (u16(end) == 0xffff && (format == 6 || u16(end + 2) == 0xffff)) hi--;
    while (lo <= hi) {
      int mid = (lo + hi) / 2;
      size_t row = rows + size_t(mid) * width;
      unsigned last = u16(row), first = format == 6 ? last : u16(row + 2);
      if (glyph < first) hi = mid - 1;
      else if (glyph > last) lo = mid + 1;
      else return int(format == 6 ? u16(row + 2) : format == 2 ? u16(row + 4) : u16(at + u16(row + 4) + 2 * size_t(glyph - first)));
    }
    return -1;
  }
  /* Where the glyph is in a coverage table, or -1. */
  int coverage(size_t at, unsigned glyph) const {
    unsigned format = u16(at), n = u16(at + 2);
    unsigned lo = 0, hi = n;
    while (lo < hi) {
      unsigned mid = (lo + hi) / 2;
      size_t row = at + 4 + size_t(mid) * (format == 1 ? 2 : 6);
      unsigned first = u16(row), last = format == 1 ? first : u16(row + 2);
      if (glyph < first) hi = mid;
      else if (glyph > last) lo = mid + 1;
      else return format == 1 ? int(mid) : format == 2 ? int(u16(row + 4) + glyph - first) : -1;
    }
    return -1;
  }
  /* Calls found(place in `glyphs`, row) for each of the glyphs that a coverage table has, until that answers true.
     `glyphs` is sorted. Fonts have hundreds of small tables, so this walks both lists side by side. */
  template <class F>
  bool covered(size_t at, const std::vector<unsigned> &glyphs, F found) const {
    unsigned format = u16(at), n = u16(at + 2);
    if (format != 1 && format != 2) return false;
    size_t width = format == 1 ? 2 : 6, k = 0;
    bool is_sorted = n <= 4 * glyphs.size();
    for (unsigned i = 0, before = 0; is_sorted && i < n; i++) {
      size_t row = at + 4 + size_t(i) * width;
      unsigned first = u16(row), last = format == 1 ? first : u16(row + 2);
      is_sorted = first <= last && (i == 0 || first > before);
      before = last;
    }
    if (!is_sorted) {
      for (; k < glyphs.size(); k++) if (int row = coverage(at, glyphs[k]); row >= 0 && found(k, row)) return true;
      return false;
    }
    for (unsigned i = 0; i < n; i++) {
      size_t row = at + 4 + size_t(i) * width;
      unsigned first = u16(row), last = format == 1 ? first : u16(row + 2);
      while (k < glyphs.size() && glyphs[k] < first) k++;
      if (k == glyphs.size()) return false;
      for (; k < glyphs.size() && glyphs[k] <= last; k++) if (found(k, format == 1 ? int(i) : int(u16(row + 4) + glyphs[k] - first))) return true;
    }
    return false;
  }
  unsigned class_of(size_t at, unsigned glyph) const {
    if (u16(at) == 1) {
      unsigned first = u16(at + 2);
      return glyph >= first && glyph - first < u16(at + 4) ? u16(at + 6 + 2 * size_t(glyph - first)) : 0;
    }
    unsigned lo = 0, hi = u16(at + 2);
    while (lo < hi) {
      unsigned mid = (lo + hi) / 2;
      size_t row = at + 4 + size_t(mid) * 6;
      if (glyph < u16(row)) hi = mid;
      else if (glyph > u16(row + 2)) lo = mid + 1;
      else return u16(row + 4);
    }
    return 0;
  }

 private:
  mutable size_t reads_ = 0;
  hb_blob_t *blob_;
  const uint8_t *data_;
  size_t size_;
};

/* Whether the `kern` table has only lists of pairs, whether or not it is used. */
bool kerns_in_pairs(hb_face_t *face) {
  Table t(face, HB_TAG('k', 'e', 'r', 'n'));
  if (!t.size()) return true;
  if (t.u16(0) == 1) {
    /* Apple's, which can have state machines. */
    size_t at = 8;
    for (size_t i = 0, n = t.u32(4); i < n && at < t.size(); i++) {
      unsigned coverage = t.u16(at + 4), format = coverage & 0xff;
      if (format == 1 || (coverage & 0x4000)) return false;
      size_t length = t.u32(at);
      if (length < 8) return i + 1 == n;
      at += length;
    }
    return true;
  }
  if (t.u16(0) != 0) return false;
  size_t at = 4;
  for (unsigned i = 0, n = t.u16(2); i < n && at < t.size(); i++) {
    unsigned coverage = t.u16(at + 4), format = coverage >> 8;
    if ((format != 0 && format != 2) || (coverage & 4)) return false;
    size_t length = t.u16(at + 2);
    if (length < 6) return i + 1 == n;
    at += length;
  }
  return true;
}

/* What the letters of `nt_hb_pairwise` can do, by letter and by pair. */
struct Letters {
  const std::vector<unsigned> &glyphs;
  uint8_t *alone, *pairs;
  void mark(size_t i, size_t j) {
    size_t bit = i * glyphs.size() + j;
    pairs[bit / 8] |= uint8_t(1 << (bit % 8));
  }
};

/* Looks for all that one of Apple's state machines can do to text of these letters. HarfBuzz runs it from one
   end of a text to the other. Marks each letter and each pair at which something happens, and each pair after
   which the machine isn't in the state that it would be in after the second letter alone. In a text without
   any of them, what happens at a letter follows from it and the one before. `acts` tells whether an entry
   does something. */
template <class F>
bool run_machine(const Table &t, size_t at, size_t entry_size, bool backwards, Letters &letters, F acts) {
  const size_t classes = t.u32(at), names = at + t.u32(at + 4), states = at + t.u32(at + 8), entries = at + t.u32(at + 12);
  if (classes < 4) return false;
  constexpr unsigned kDontAdvance = 0x4000;
  struct Step { size_t state; bool acts; };
  auto entry = [&](size_t state, size_t kind) { return entries + entry_size * t.u16(states + 2 * (state * classes + kind)); };
  auto step = [&](size_t state, size_t kind) {
    bool any = false;
    for (int i = 0; i < 8; i++) {
      size_t e = entry(state, kind);
      any = any || acts(e);
      state = t.u16(e);
      if (!(t.u16(e + 2) & kDontAdvance)) return Step{state, any};
    }
    return Step{0, true};
  };
  /* HarfBuzz leaves out a machine that no letter of a text wakes, which must make no difference. It doesn't
     count letters without a class of their own. */
  size_t other = entry(0, 1);
  if (acts(entry(0, 0)) || acts(other) || t.u16(other) || (t.u16(other + 2) & kDontAdvance)) return false;

  const size_t n = letters.glyphs.size();
  std::vector<size_t> kinds, kind_of(n);
  for (size_t i = 0; i < n; i++) {
    int k = t.value_of(names, letters.glyphs[i]);
    size_t kind = k < 0 || size_t(k) >= classes ? 1 : size_t(k);
    size_t row = size_t(std::find(kinds.begin(), kinds.end(), kind) - kinds.begin());
    if (row == kinds.size()) kinds.push_back(kind);
    kind_of[i] = row;
  }
  const size_t m = kinds.size();
  std::vector<Step> first(m);
  std::vector<uint8_t> single(m), pair(m * m);
  for (size_t i = 0; i < m; i++) {
    first[i] = step(0, kinds[i]);
    /* Nothing here looks at the letters from the other end. */
    if (backwards && (first[i].acts || first[i].state)) return false;
    single[i] = first[i].acts || acts(entry(first[i].state, 0));
  }
  for (size_t i = 0; i < m; i++) {
    for (size_t j = 0; j < m; j++) {
      Step s = step(first[i].state, kinds[j]);
      pair[i * m + j] = s.acts || s.state != first[j].state;
    }
  }
  for (size_t i = 0; i < n; i++) {
    if (single[kind_of[i]]) letters.alone[i] = 1;
    for (size_t j = 0; j < n; j++) if (pair[kind_of[i] * m + kind_of[j]]) letters.mark(i, j);
  }
  return !t.gave_up();
}

/* Marks what Apple's `morx` table does to the letters. */
bool look_at_morx(hb_face_t *face, Letters &letters) {
  Table t(face, HB_TAG('m', 'o', 'r', 'x'));
  if (t.size() < 8) return false;
  size_t chain = 8;
  for (size_t c = 0, chains = t.u32(4); c < chains && !t.gave_up(); c++) {
    const size_t length = t.u32(chain + 4), features = t.u32(chain + 8), subtables = t.u32(chain + 12);
    if (length < 16 || length > t.size() - chain || features > length / 12) return false;
    size_t wanted = t.u32(chain);
    /* Some are only for a language. All of them count here. */
    constexpr unsigned kLanguage = 39;
    for (size_t i = 0; i < features; i++) if (t.u16(chain + 16 + 12 * i) == kLanguage) wanted |= t.u32(chain + 16 + 12 * i + 4);
    size_t at = chain + 16 + 12 * features;
    for (size_t i = 0; i < subtables && !t.gave_up(); i++) {
      const size_t size = t.u32(at), coverage = t.u32(at + 4), body = at + 12;
      if (size < 12 || size > t.size() - at) return false;
      constexpr size_t kVertical = 0x80000000, kBackwards = 0x40000000, kBoth = 0x20000000;
      if ((t.u32(at + 8) & wanted) && ((coverage & kBoth) || !(coverage & kVertical))) {
        const bool backwards = coverage & kBackwards;
        bool known = false;
        switch (coverage & 0xff) {
          case 0: known = run_machine(t, body, 4, backwards, letters, [&](size_t e) { return (t.u16(e + 2) & 0xf) != 0; }); break;
          case 1: known = run_machine(t, body, 8, backwards, letters, [&](size_t e) { return t.u16(e + 4) != 0xffff || t.u16(e + 6) != 0xffff; }); break;
          case 2: known = run_machine(t, body, 6, backwards, letters, [&](size_t e) { return (t.u16(e + 2) & 0x2000) != 0; }); break;
          case 4:
            for (size_t k = 0; k < letters.glyphs.size(); k++) {
              int to = t.value_of(body, letters.glyphs[k]);
              if (to >= 0 && unsigned(to) != letters.glyphs[k]) letters.alone[k] = 1;
            }
            known = true;
            break;
          case 5: known = run_machine(t, body, 8, backwards, letters, [&](size_t e) { return (t.u16(e + 2) & 0x3ff) != 0; }); break;
        }
        if (!known) return false;
      }
      at += size;
    }
    chain += length;
  }
  return !t.gave_up();
}

/* Marks what Apple's `kerx` table does to the letters, other than to move two of them closer. */
bool look_at_kerx(hb_face_t *face, Letters &letters) {
  Table t(face, HB_TAG('k', 'e', 'r', 'x'));
  if (t.size() < 8) return false;
  size_t at = 8;
  for (size_t i = 0, n = t.u32(4); i < n && !t.gave_up(); i++) {
    const size_t size = t.u32(at), coverage = t.u32(at + 4), body = at + 12, kind = coverage & 0xff;
    constexpr size_t kVertical = 0x80000000, kAcross = 0x40000000, kBackwards = 0x10000000;
    if (size < 12 || size > t.size() - at) return false;
    at += size;
    if (coverage & kVertical) continue;
    if (kind == 1 || kind == 4) {
      if (!run_machine(t, body, 6, coverage & kBackwards, letters, [&](size_t e) { return t.u16(e + 4) != 0xffff; })) return false;
    } else if (coverage & kAcross) {
      return false;
    }
  }
  return !t.gave_up();
}

/* What a contextual lookup can do to text of the given glyphs. */
class Context {
 public:
  /* The first of the glyphs is that of the space. */
  Context(const Table &t, size_t at, bool chained, const std::vector<unsigned> &glyphs, const std::vector<unsigned> &sorted)
      : t_(t), at_(at), chained_(chained), glyphs_(glyphs), sorted_(sorted) {}

  /* Whether a rule that starts() found can look across a space. */
  bool crosses_space() const { return crosses_; }

  /* Calls found(glyph) for each glyph at which a rule can start to match when only these glyphs are around. */
  template <class F>
  void starts(F found) {
    unsigned format = t_.u16(at_);
    if (format == 3) {
      size_t p = at_ + 2;
      bool fits = true;
      size_t first = 0;
      if (chained_) {
        coverages(p, fits);
        first = at_ + t_.u16(p + 2);
        coverages(p, fits);
        coverages(p, fits);
      } else {
        first = at_ + t_.u16(p + 4);
        unsigned n = t_.u16(p);
        for (unsigned i = 0; i < n && fits; i++) fits = any(at_ + t_.u16(p + 4 + 2 * size_t(i)));
      }
      if (!fits) return;
      crosses_ = crosses_ || space_;
      t_.covered(first, sorted_, [&](size_t k, int) { return found(sorted_[k]), false; });
      return;
    }
    if (format != 1 && format != 2) return;
    /* Rules by glyph, or by class. Classes before, in and after the match have a table each. */
    size_t classes[3] = {0, 0, 0};
    size_t sets = at_ + 4;
    if (format == 2) {
      if (chained_) for (size_t &c : classes) { c = at_ + t_.u16(sets); sets += 2; }
      else { classes[1] = at_ + t_.u16(sets); sets += 2; }
    }
    std::vector<bool> here[3];
    unsigned space[3];
    for (int k = 0; k < 3; k++) {
      here[k].resize(65536);
      space[k] = format == 1 ? glyphs_[0] : t_.class_of(classes[k], glyphs_[0]);
      for (unsigned g : glyphs_) here[k][(format == 1 ? g : t_.class_of(classes[k], g)) & 0xffff] = true;
    }
    std::unordered_map<unsigned, bool> known;
    t_.covered(at_ + t_.u16(at_ + 2), sorted_, [&](size_t k, int row) {
      unsigned set = format == 1 ? unsigned(row) : t_.class_of(classes[1], sorted_[k]);
      if (set >= t_.u16(sets)) return false;
      auto [it, is_new] = known.emplace(set, false);
      if (is_new) {
        size_t offset = t_.u16(sets + 2 + 2 * size_t(set));
        if (offset) it->second = any_rule(at_ + offset, here, space);
      }
      if (it->second) found(sorted_[k]);
      return false;
    });
  }

 private:
  bool any(size_t coverage) {
    if (t_.coverage(coverage, glyphs_[0]) >= 0) return space_ = true;
    return t_.covered(coverage, sorted_, [](size_t, int) { return true; });
  }
  /* Clears `fits` unless each of the coverage tables that are counted and listed at p has one of the glyphs. Moves p behind them. */
  void coverages(size_t &p, bool &fits) {
    unsigned n = t_.u16(p);
    for (unsigned i = 0; i < n && fits; i++) fits = any(at_ + t_.u16(p + 2 + 2 * size_t(i)));
    p += 2 + 2 * size_t(n);
  }
  bool any_rule(size_t set, const std::vector<bool> (&here)[3], const unsigned (&space)[3]) {
    bool found = false;
    for (unsigned j = 0, m = t_.u16(set); j < m && !t_.gave_up(); j++) {
      size_t p = set + t_.u16(set + 2 + 2 * size_t(j));
      bool fits = true, crosses = false;
      auto all = [&](size_t from, unsigned n, int k) {
        for (unsigned i = 0; i < n && fits; i++) {
          unsigned x = t_.u16(from + 2 * size_t(i));
          fits = here[k][x];
          crosses = crosses || x == space[k];
        }
      };
      if (!chained_) {
        all(p + 4, t_.u16(p) ? t_.u16(p) - 1 : 0, 1);
      } else {
        for (int k = 0; k < 3; k++) {
          unsigned n = t_.u16(p);
          if (k == 1 && n) n--;
          all(p + 2, n, k);
          p += 2 + 2 * size_t(n);
        }
      }
      found = found || fits;
      crosses_ = crosses_ || (fits && crosses);
    }
    return found;
  }

  const Table &t_;
  size_t at_;
  bool chained_, crosses_ = false, space_ = false;
  const std::vector<unsigned> &glyphs_, &sorted_;
};

struct Set {
  hb_set_t *set = hb_set_create();
  ~Set() { hb_set_destroy(set); }
};

}  // namespace

extern "C" {

int64_t nt_hb_shape(const nt_hb_run *run, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len, const nt_hb_feature *features, size_t nf,
                    nt_hb_glyph *o, size_t cap) {
  if (len > kMaxText || run->start > run->end || run->end > len || !run->font) return -1;
  SizedFont &f = font_of(run->font, run->size);
  f.sized.vs = run->vs;
  thread_local Owned<hb_buffer_t> buffer(hb_buffer_create());
  hb_buffer_t *b = buffer.get();
  hb_buffer_reset(b);
  hb_buffer_add_utf8(b, chars(text), int(len), run->start, int(run->end - run->start));
  f.sized.ascent = run->ascent;
  f.sized.descent = run->descent;
  hb_direction_t way = run->upright ? HB_DIRECTION_TTB : HB_DIRECTION_LTR;
  hb_buffer_set_direction(b, run->rtl ? HB_DIRECTION_REVERSE(way) : way);
  if (run->script) hb_buffer_set_script(b, hb_script_from_iso15924_tag(run->script));
  if (lang_len) hb_buffer_set_language(b, hb_language_from_string(chars(lang), int(lang_len)));
  hb_buffer_guess_segment_properties(b);
  static_assert(sizeof(nt_hb_feature) == sizeof(hb_feature_t));
  auto *wanted = reinterpret_cast<const hb_feature_t *>(features);
  if (plan_stays(hb_font_get_face(f.font.get()), run, lang, lang_len, features, nf)) {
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
    o[i] = {info[i].codepoint, info[i].cluster, unsafe, run->upright ? -units(pos[i].y_advance) : units(pos[i].x_advance), units(pos[i].x_offset), -units(pos[i].y_offset)};
  }
  return n;
}

int32_t nt_hb_pairwise(const nt_hb_run *run, const uint8_t *lang, size_t lang_len, const nt_hb_feature *features, size_t nf, const uint32_t *cs, size_t n,
                       uint8_t *alone, uint8_t *pairs, size_t pairs_len) {
  if (!run->font || run->rtl || !run->script || !n || cs[0] != ' ' || n > 1024 || pairs_len < (n * n + 7) / 8) return 0;
  SizedFont &f = font_of(run->font, run->size);
  f.sized.vs = run->vs;
  hb_font_t *font = f.font.get();
  hb_face_t *face = hb_font_get_face(font);
  if (!kerns_in_pairs(face)) return 0;
  const bool has_morx = hb_aat_layout_has_substitution(face);
  /* These two choose nothing in `morx`. */
  for (size_t i = 0; i < nf && has_morx; i++) if (features[i].tag != HB_TAG('c', 'h', 'w', 's') && features[i].tag != HB_TAG('k', 'e', 'r', 'n')) return 0;

  bool known = true, by_word = true;
  std::vector<unsigned> glyphs(n);
  std::unordered_multimap<unsigned, size_t> at;
  for (size_t i = 0; i < n; i++) {
    hb_codepoint_t g = 0;
    bool is_mark = hb_font_get_nominal_glyph(font, cs[i], &g) && hb_ot_layout_get_glyph_class(face, g) == HB_OT_LAYOUT_GLYPH_CLASS_MARK;
    if (is_mark) by_word = false;
    alone[i] = is_mark || !g;
    glyphs[i] = g;
    at.emplace(g, i);
  }
  std::vector<size_t> order(n);
  std::iota(order.begin(), order.end(), size_t(0));
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return glyphs[a] < glyphs[b]; });
  std::vector<unsigned> sorted;
  for (size_t i : order) sorted.push_back(glyphs[i]);
  auto mark_all = [&](unsigned glyph) {
    auto [from, to] = at.equal_range(glyph);
    for (; from != to; ++from) alone[from->second] = 1;
  };

  Letters letters{glyphs, alone, pairs};
  if (has_morx && !look_at_morx(face, letters)) return 0;
  if (hb_aat_layout_has_positioning(face) && !look_at_kerx(face, letters)) return 0;
  if (has_morx || hb_aat_layout_has_positioning(face)) by_word = false;

  hb_segment_properties_t props = HB_SEGMENT_PROPERTIES_DEFAULT;
  props.direction = HB_DIRECTION_LTR;
  props.script = hb_script_from_iso15924_tag(run->script);
  /* As hb_buffer_guess_segment_properties. */
  props.language = lang_len ? hb_language_from_string(chars(lang), int(lang_len)) : hb_language_get_default();
  unsigned ncoords = 0;
  const int *coords = hb_font_get_var_coords_normalized(font, &ncoords);
  /* HarfBuzz always has these ready for a fraction slash, which is none of the characters. */
  std::vector<hb_feature_t> wanted;
  for (hb_tag_t tag : {HB_TAG('f', 'r', 'a', 'c'), HB_TAG('n', 'u', 'm', 'r'), HB_TAG('d', 'n', 'o', 'm')}) wanted.push_back({tag, 0, 0, UINT32_MAX});
  for (size_t i = 0; i < nf; i++) wanted.push_back({features[i].tag, features[i].value, features[i].start, features[i].end});
  auto *make = plan_stays(face, run, lang, lang_len, features, nf) ? hb_shape_plan_create_cached2 : hb_shape_plan_create2;
  hb_shape_plan_t *plan = make(face, &props, wanted.data(), unsigned(wanted.size()), coords, ncoords, nullptr);
  for (hb_tag_t tag : {HB_OT_TAG_GSUB, HB_OT_TAG_GPOS}) {
    bool sub = tag == HB_OT_TAG_GSUB;
    if (sub && has_morx) continue; /* HarfBuzz takes only the one. */
    Table t(face, tag);
    size_t list = t.u16(8);
    Set used;
    hb_ot_shape_plan_collect_lookups(plan, tag, used.set);
    for (hb_codepoint_t k = HB_SET_VALUE_INVALID; hb_set_next(used.set, &k) && !t.gave_up();) {
      if (k >= t.u16(list)) continue;
      size_t lookup = list + t.u16(list + 2 + 2 * size_t(k));
      unsigned type = t.u16(lookup), flags = t.u16(lookup + 2), count = t.u16(lookup + 4);
      unsigned extension = sub ? 7 : 9;
      std::vector<size_t> tables;
      for (unsigned i = 0; i < count; i++) {
        size_t s = lookup + t.u16(lookup + 6 + 2 * size_t(i));
        if (type == extension) {
          if (i + 1 == count) type = t.u16(s + 2);
          s += t.u32(s + 4);
        }
        tables.push_back(s);
      }
      /* Attaching marks takes a mark, and nothing here is one. */
      if (!sub && type >= 4 && type <= 6) continue;
      /* Skipping letters joins ones that aren't neighbors. */
      unsigned context = sub ? 5 : 7;
      if (!(flags & 6) && (type == context || type == context + 1)) {
        for (size_t s : tables) {
          Context c(t, s, type != context, glyphs, sorted);
          c.starts(mark_all);
          by_word = by_word && !c.crosses_space();
        }
        continue;
      }
      bool simple = !(flags & 6) && (sub ? type == 4 : type == 1 || type == 2);
      if (!simple) {
        Set input;
        hb_ot_layout_lookup_collect_glyphs(face, tag, k, nullptr, input.set, nullptr, nullptr);
        for (size_t i = 0; i < n; i++) if (hb_set_has(input.set, glyphs[i])) alone[i] = 1;
        by_word = by_word && !(flags & 6) && sub && type <= 3;
        continue;
      }
      if (!sub && type == 1) continue;
      for (size_t s : tables) {
        if (!sub) {
          /* With a value for the second glyph, that one doesn't start a pair of its own. */
          if (!t.u16(s + 6)) continue;
          by_word = false;
          t.covered(s + t.u16(s + 2), sorted, [&](size_t k, int) { return mark_all(sorted[k]), false; });
          continue;
        }
        t.covered(s + t.u16(s + 2), sorted, [&](size_t k, int row) {
          size_t i = order[k];
          if (alone[i]) return false;
          size_t set = s + t.u16(s + 6 + 2 * size_t(row));
          for (unsigned j = 0, m = t.u16(set); j < m; j++) {
            size_t ligature = set + t.u16(set + 2 + 2 * size_t(j));
            if (t.u16(ligature + 2) < 2) { mark_all(glyphs[i]); break; }
            auto [from, to] = at.equal_range(t.u16(ligature + 4));
            if (t.gave_up()) break;
            for (; from != to; ++from) letters.mark(i, from->second);
          }
          return false;
        });
      }
    }
    known = known && !t.gave_up();
  }
  hb_shape_plan_destroy(plan);
  return !known ? 0 : by_word && !alone[0] ? 2 : 1;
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

// SimpleFontData::GlyphForCharacter, by way of HarfBuzzFace::HbGlyphForCharacter.
uint32_t nt_hb_char_glyph(uint32_t font, uint32_t codepoint) {
  hb_codepoint_t glyph = 0;
  return font && hb_font_get_nominal_glyph(font_of(font, 16).font.get(), codepoint, &glyph) ? glyph : 0;
}

// OpenTypeCpalLookup.
uint32_t nt_hb_palette(uint32_t font, uint32_t palette, uint32_t *o, size_t cap) {
  if (!font) return 0;
  Owned<hb_face_t> face = face_of(font);
  unsigned total = hb_ot_color_palette_get_colors(face.get(), palette, 0, nullptr, nullptr);
  unsigned n = unsigned(std::min(size_t(total), cap));
  std::vector<hb_color_t> colors(n);
  hb_ot_color_palette_get_colors(face.get(), palette, 0, &n, colors.data());
  for (unsigned i = 0; i < n; i++)
    o[i] = uint32_t(hb_color_get_red(colors[i])) << 24 | hb_color_get_green(colors[i]) << 16 | hb_color_get_blue(colors[i]) << 8 | hb_color_get_alpha(colors[i]);
  return total;
}
int32_t nt_hb_themed_palette(uint32_t font, uint32_t dark) {
  if (!font) return -1;
  Owned<hb_face_t> face = face_of(font);
  hb_ot_color_palette_flags_t want = dark ? HB_OT_COLOR_PALETTE_FLAG_USABLE_WITH_DARK_BACKGROUND : HB_OT_COLOR_PALETTE_FLAG_USABLE_WITH_LIGHT_BACKGROUND;
  for (unsigned i = 0, n = hb_ot_color_palette_get_count(face.get()); i < n; i++)
    if (hb_ot_color_palette_get_flags(face.get(), i) == want) return int32_t(i);
  return -1;
}

int32_t nt_hb_has_feature(uint32_t font, uint32_t script, uint32_t feature) {
  if (!font) return 0;
  Owned<hb_face_t> held = face_of(font);
  hb_face_t *face = held.get();
  if (hb_aat_layout_has_substitution(face) && !hb_ot_layout_has_substitution(face)) return has_aat_feature(face, feature);
  hb_tag_t tags[2];
  unsigned n = 2, index = 0;
  hb_ot_tags_from_script_and_language(hb_script_from_iso15924_tag(script), HB_LANGUAGE_INVALID, &n, tags, nullptr, nullptr);
  hb_ot_layout_table_select_script(face, HB_OT_TAG_GSUB, n, tags, &index, nullptr);
  return hb_ot_layout_language_find_feature(face, HB_OT_TAG_GSUB, index, HB_OT_LAYOUT_DEFAULT_LANGUAGE_INDEX, feature, nullptr);
}

// The side of its box that a glyph from `from` to `to` leaves empty, as HanKerningCharType: 1 opens, so its first half is, 2 closes, 3 stands
// in the middle, 0 is none of these. `CharTypeFromBounds`.
static uint32_t han_type(float half, float from, float to) {
  if (to <= half) return 2;
  if (from >= half) return 1;
  return to - from <= half && from >= half / 2 ? 3 : 0;
}

void nt_hb_baselines(uint32_t font, float size, float out[2]) {
  static constexpr hb_ot_layout_baseline_tag_t kLines[] = {HB_OT_LAYOUT_BASELINE_TAG_HANGING, HB_OT_LAYOUT_BASELINE_TAG_IDEO_EMBOX_BOTTOM_OR_LEFT};
  out[0] = out[1] = NAN;
  if (!font) return;
  hb_font_t *f = font_of(font, size).font.get();
  for (int i = 0; i < 2; i++) {
    hb_position_t at;
    if (hb_ot_layout_get_baseline(f, kLines[i], HB_DIRECTION_LTR, HB_OT_TAG_DEFAULT_SCRIPT, HB_OT_TAG_DEFAULT_LANGUAGE, &at)) out[i] = float(at) / 65536;
  }
}
uint32_t nt_hb_han_kerning(const nt_hb_run *run, const uint8_t *lang, size_t lang_len) {
  if (!run->font) return 0;
  const bool down = run->upright;
  Owned<hb_face_t> held = face_of(run->font);
  bool halt = false, chws = false;
  hb_tag_t tags[32];
  for (unsigned start = 0, n = 32; n == 32; start += n) {
    hb_ot_layout_table_get_feature_tags(held.get(), HB_OT_TAG_GPOS, start, &n, tags);
    for (unsigned i = 0; i < n; i++) {
      halt |= tags[i] == (down ? HB_TAG('v', 'h', 'a', 'l') : HB_TAG('h', 'a', 'l', 't'));
      chws |= tags[i] == (down ? HB_TAG('v', 'c', 'h', 'w') : HB_TAG('c', 'h', 'w', 's'));
    }
  }
  if (!halt) return 0;
  // Dots, then the colon and the semicolon, then opening and closing quotes. Languages draw them differently.
  static const uint16_t kChars[] = {0x3001, 0x3002, 0xFF0C, 0xFF0E, 0xFF1A, 0xFF1B, 0x201C, 0x2018, 0x201D, 0x2019};
  constexpr unsigned kCount = std::size(kChars);
  Owned<hb_buffer_t> b(hb_buffer_create());
  hb_buffer_add_utf16(b.get(), kChars, int(kCount), 0, int(kCount));
  hb_buffer_set_direction(b.get(), down ? HB_DIRECTION_TTB : HB_DIRECTION_LTR);
  hb_buffer_set_script(b.get(), HB_SCRIPT_HAN);
  if (lang_len) hb_buffer_set_language(b.get(), hb_language_from_string(chars(lang), int(lang_len)));
  SizedFont &f = font_of(run->font, run->size);
  f.sized.ascent = run->ascent;
  f.sized.descent = run->descent;
  hb_shape(f.font.get(), b.get(), nullptr, 0);
  unsigned n = 0;
  hb_glyph_info_t *info = hb_buffer_get_glyph_infos(b.get(), &n);
  hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(b.get(), &n);
  if (n != kCount) return 0;
  uint32_t type[kCount];
  float advance[kCount];
  for (unsigned i = 0; i < n; i++) {
    if (info[i].cluster != i) return 0;
    uint16_t id = uint16_t(info[i].codepoint);
    nt_sk_rect r{};
    nt_sk_font_bounds(run->font, run->size, &id, 1, &r);
    float shift = down ? -units(pos[i].y_offset) : units(pos[i].x_offset);
    advance[i] = down ? -units(pos[i].y_advance) : units(pos[i].x_advance);
    type[i] = han_type(advance[i] / 2, (down ? r.top : r.left) + shift, (down ? r.bottom : r.right) + shift);
  }
  // Characters that the font lacks don't count, and the others must agree.
  auto of_all = [&](unsigned from, unsigned to) -> uint32_t {
    int first = -1;
    for (unsigned i = from; i < to; i++) {
      if (!info[i].codepoint) continue;
      if (first < 0) first = int(i);
      else if (advance[i] != advance[first] || type[i] != type[first]) return 0;
    }
    return first < 0 ? 0 : type[first];
  };
  auto of_one = [&](unsigned i) { return info[i].codepoint ? type[i] : 0; };
  bool quotes = of_all(6, 8) == 1 && of_all(8, 10) == 2;
  return 1u | uint32_t(chws) << 1 | uint32_t(quotes) << 2 | of_all(0, 4) << 4 | of_one(4) << 6 | of_one(5) << 8;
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

// As HyphenationCF of Blink.
int64_t nt_icu_hyphens(const uint8_t *word, size_t len, const uint8_t *lang, size_t lang_len, uint32_t *o, size_t cap) {
#ifdef __APPLE__
  if (!lang_len || lang_len > 256) return -1;
  // Pages ask for one language many times.
  thread_local std::string last;
  thread_local CFLocaleRef locale = nullptr;
  std::string name(chars(lang), lang_len);
  if (name != last) {
    if (locale) CFRelease(locale);
    locale = nullptr;
    last = name;
    if (CFStringRef id = CFStringCreateWithBytes(nullptr, lang, CFIndex(lang_len), kCFStringEncodingUTF8, false)) {
      locale = CFLocaleCreate(nullptr, id);
      CFRelease(id);
    }
    if (locale && !CFStringIsHyphenationAvailableForLocale(locale)) {
      CFRelease(locale);
      locale = nullptr;
    }
  }
  if (!locale) return -1;
  if (!len || len > 4096) return 0;
  CFStringRef text = CFStringCreateWithBytes(nullptr, word, CFIndex(len), kCFStringEncodingUTF8, false);
  if (!text) return 0;
  // `offset` maps every UTF-16 unit back to its byte.
  std::vector<uint32_t> offset;
  for (int32_t i = 0, n = int32_t(len); i < n;) {
    uint32_t at = uint32_t(i);
    UChar32 c;
    U8_NEXT_OR_FFFD(word, i, n, c);
    if (c > 0xffff) offset.push_back(at);
    offset.push_back(at);
  }
  std::vector<uint32_t> found;
  CFIndex size = CFStringGetLength(text);
  if (size == CFIndex(offset.size())) {
    for (CFIndex at = size;;) {
      CFIndex next = CFStringGetHyphenationLocationBeforeIndex(text, at, CFRangeMake(0, size), 0, locale, nullptr);
      if (next == kCFNotFound || next <= 0 || next >= at) break;
      found.push_back(offset[size_t(next)]);
      at = next;
    }
  }
  CFRelease(text);
  std::reverse(found.begin(), found.end());
  for (size_t i = 0; i < found.size() && i < cap; i++) o[i] = found[i];
  return int64_t(found.size());
#else
  (void)word, (void)len, (void)lang, (void)lang_len, (void)o, (void)cap;
  return -1;
#endif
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
