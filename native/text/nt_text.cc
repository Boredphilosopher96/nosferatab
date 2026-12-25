#include "nt_text.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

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

struct nt_hb_face {
  nt_sk_face *sk;
  hb_face_t *face;
};

namespace {

constexpr size_t kMaxText = size_t(1) << 30;  // both libraries count in int32_t

struct Sized { const nt_sk_face *sk; float size; uint32_t flags; };

hb_position_t fixed(float v) { return hb_position_t(v * 65536.f); }
float units(hb_position_t v) { return float(v) / 65536.f; }

hb_blob_t *table(hb_face_t *, hb_tag_t tag, void *user) {
  nt_sk_blob *b = nt_sk_face_table(static_cast<const nt_sk_face *>(user), tag);
  if (!b) return nullptr;
  return hb_blob_create(reinterpret_cast<const char *>(nt_sk_blob_data(b)), unsigned(nt_sk_blob_len(b)), HB_MEMORY_MODE_READONLY, b,
                        [](void *p) { nt_sk_blob_free(static_cast<nt_sk_blob *>(p)); });
}

// Advances and bounds come from Skia, and everything else from the font's own tables.
void advances(hb_font_t *, void *data, unsigned n, const hb_codepoint_t *glyph, unsigned glyph_stride, hb_position_t *advance, unsigned advance_stride, void *) {
  auto *s = static_cast<const Sized *>(data);
  uint16_t ids[64];
  float w[64];
  while (n) {
    unsigned k = std::min(n, 64u);
    for (unsigned i = 0; i < k; i++) {
      ids[i] = uint16_t(*glyph);
      glyph = reinterpret_cast<const hb_codepoint_t *>(reinterpret_cast<const char *>(glyph) + glyph_stride);
    }
    nt_sk_advances(s->sk, s->size, s->flags, ids, k, w);
    for (unsigned i = 0; i < k; i++) {
      *advance = fixed(w[i]);
      advance = reinterpret_cast<hb_position_t *>(reinterpret_cast<char *>(advance) + advance_stride);
    }
    n -= k;
  }
}
hb_bool_t extents(hb_font_t *, void *data, hb_codepoint_t glyph, hb_glyph_extents_t *e, void *) {
  auto *s = static_cast<const Sized *>(data);
  uint16_t id = uint16_t(glyph);
  nt_sk_rect r;
  nt_sk_glyph_bounds(s->sk, s->size, s->flags, &id, 1, &r);
  *e = {fixed(r.left), fixed(-r.top), fixed(r.right - r.left), fixed(r.top - r.bottom)};
  return true;
}
hb_font_funcs_t *funcs() {
  static hb_font_funcs_t *f = [] {
    hb_font_funcs_t *f = hb_font_funcs_create();
    hb_font_funcs_set_glyph_h_advances_func(f, advances, nullptr, nullptr);
    hb_font_funcs_set_glyph_extents_func(f, extents, nullptr, nullptr);
    hb_font_funcs_make_immutable(f);
    return f;
  }();
  return f;
}

struct Close {
  void operator()(UText *t) const { utext_close(t); }
  void operator()(UBiDi *b) const { ubidi_close(b); }
  void operator()(UCaseMap *m) const { ucasemap_close(m); }
  void operator()(hb_buffer_t *b) const { hb_buffer_destroy(b); }
  void operator()(hb_font_t *f) const { hb_font_destroy(f); }
};
template <class T>
using Owned = std::unique_ptr<T, Close>;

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

nt_hb_face *nt_hb_face_new(const nt_sk_face *sk) {
  nt_sk_face *own = nt_sk_face_ref(sk);
  hb_face_t *f = hb_face_create_for_tables(table, own, nullptr);
  nt_sk_metrics m;
  nt_sk_font_metrics(own, 16, 0, &m);
  hb_face_set_upem(f, m.units_per_em);
  hb_face_make_immutable(f);
  return new nt_hb_face{own, f};
}
void nt_hb_face_free(nt_hb_face *f) {
  if (!f) return;
  hb_face_destroy(f->face);
  nt_sk_face_free(f->sk);
  delete f;
}

int64_t nt_hb_shape(nt_hb_face *f, float size, uint32_t flags, const char *text, size_t len, uint32_t start, uint32_t end, int32_t rtl, uint32_t script,
                    const char *lang, size_t lang_len, const nt_hb_feature *features, size_t nf, nt_hb_glyph *o, size_t cap) {
  if (len > kMaxText || start > end || end > len) return -1;
  Sized sized{f->sk, size, flags};
  Owned<hb_font_t> base(hb_font_create(f->face));
  hb_font_set_scale(base.get(), fixed(size), fixed(size));
  hb_font_set_ptem(base.get(), size);
  Owned<hb_font_t> font(hb_font_create_sub_font(base.get()));
  hb_font_set_funcs(font.get(), funcs(), &sized, nullptr);

  thread_local Owned<hb_buffer_t> buffer(hb_buffer_create());
  hb_buffer_t *b = buffer.get();
  hb_buffer_reset(b);
  hb_buffer_add_utf8(b, text, int(len), start, int(end - start));
  hb_buffer_set_direction(b, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  if (script) hb_buffer_set_script(b, hb_script_from_iso15924_tag(script));
  if (lang_len) hb_buffer_set_language(b, hb_language_from_string(lang, int(lang_len)));
  hb_buffer_guess_segment_properties(b);
  static_assert(sizeof(nt_hb_feature) == sizeof(hb_feature_t));
  hb_shape(font.get(), b, reinterpret_cast<const hb_feature_t *>(features), unsigned(nf));

  unsigned n = 0;
  hb_glyph_info_t *info = hb_buffer_get_glyph_infos(b, &n);
  hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(b, &n);
  for (size_t i = 0; i < std::min(size_t(n), cap); i++) {
    o[i] = {info[i].codepoint, info[i].cluster, units(pos[i].x_advance), units(pos[i].y_advance), units(pos[i].x_offset), -units(pos[i].y_offset),
            hb_glyph_info_get_glyph_flags(&info[i]) & HB_GLYPH_FLAG_UNSAFE_TO_BREAK ? NT_HB_UNSAFE_TO_BREAK : 0};
  }
  return n;
}

int64_t nt_icu_breaks(int32_t kind, const char *text, size_t len, const char *lang, size_t lang_len, uint32_t *o, size_t cap) {
  if (kind < NT_ICU_GRAPHEME || kind > NT_ICU_LINE || len > kMaxText) return -1;
  if (!len) return 0;
  static constexpr UBreakIteratorType kTypes[] = {UBRK_CHARACTER, UBRK_WORD, UBRK_LINE};
  thread_local Breaker breakers[3];
  Breaker &k = breakers[kind];
  UErrorCode e = U_ZERO_ERROR;
  if (!k.it || k.lang.compare(0, std::string::npos, lang, lang_len) != 0) {
    if (k.it) ubrk_close(k.it);
    k.lang.assign(lang, lang_len);
    k.it = ubrk_open(kTypes[kind], k.lang.c_str(), nullptr, 0, &e);
    if (U_FAILURE(e)) { k.it = nullptr; return -1; }
  }
  Owned<UText> t(utext_openUTF8(nullptr, text, int64_t(len), &e));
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

int64_t nt_icu_bidi(const char *text, size_t len, int32_t base, nt_icu_run *o, size_t cap) {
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

int64_t nt_icu_scripts(const char *text, size_t len, nt_icu_run *o, size_t cap) {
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

int64_t nt_icu_case(int32_t how, const char *text, size_t len, const char *lang, size_t lang_len, uint8_t *o, size_t cap) {
  if (len > kMaxText || how < 0 || how > 2) return -1;
  UErrorCode e = U_ZERO_ERROR;
  Owned<UCaseMap> m(ucasemap_open(std::string(lang, lang_len).c_str(), how == 2 ? U_TITLECASE_NO_LOWERCASE : 0, &e));
  if (U_FAILURE(e)) return -1;
  auto *dst = reinterpret_cast<char *>(o);
  int32_t room = int32_t(std::min(cap, kMaxText)), n = int32_t(len);
  int32_t r = how == 0   ? ucasemap_utf8ToLower(m.get(), dst, room, text, n, &e)
              : how == 1 ? ucasemap_utf8ToUpper(m.get(), dst, room, text, n, &e)
                         : ucasemap_utf8ToTitle(m.get(), dst, room, text, n, &e);
  return U_FAILURE(e) && e != U_BUFFER_OVERFLOW_ERROR ? -1 : r;
}

int64_t nt_icu_host(const char *text, size_t len, uint8_t *o, size_t cap) {
  if (len > kMaxText) return -1;
  static UIDNA *idna = [] {
    UErrorCode e = U_ZERO_ERROR;
    return uidna_openUTS46(UIDNA_CHECK_BIDI | UIDNA_CHECK_CONTEXTJ | UIDNA_NONTRANSITIONAL_TO_ASCII | UIDNA_NONTRANSITIONAL_TO_UNICODE, &e);
  }();
  if (!idna) return -1;
  UErrorCode e = U_ZERO_ERROR;
  UIDNAInfo info = UIDNA_INFO_INITIALIZER;
  int32_t n = uidna_nameToASCII_UTF8(idna, text, int32_t(len), reinterpret_cast<char *>(o), int32_t(std::min(cap, kMaxText)), &info, &e);
  // URLs accept what these report: hyphens in odd places, and labels of unusual length.
  constexpr uint32_t kAllowed = UIDNA_ERROR_EMPTY_LABEL | UIDNA_ERROR_LABEL_TOO_LONG | UIDNA_ERROR_DOMAIN_NAME_TOO_LONG |
                                UIDNA_ERROR_LEADING_HYPHEN | UIDNA_ERROR_TRAILING_HYPHEN | UIDNA_ERROR_HYPHEN_3_4;
  if ((U_FAILURE(e) && e != U_BUFFER_OVERFLOW_ERROR) || (info.errors & ~kAllowed)) return -1;
  return n;
}

}  // extern "C"
