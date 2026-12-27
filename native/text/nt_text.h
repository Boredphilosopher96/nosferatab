/* C ABI for text: HarfBuzz shaping (nt_hb_*) and ICU segmentation (nt_icu_*).
 *
 * All text is UTF-8, and all offsets are byte offsets into it. Functions that fill an array take
 * its capacity and return how many entries the full answer has, so a result larger than `cap`
 * means: grow the array and ask again. A negative result is a failure. */
#ifndef NT_TEXT_H
#define NT_TEXT_H
#include <stddef.h>
#include <stdint.h>

#include "../skia/nt_sk.h"

#ifdef __cplusplus
extern "C" {
#endif

/* nt.text.Glyph. `flags` bit 0 is HarfBuzz's UNSAFE_TO_BREAK. */
typedef struct { uint32_t id, cluster, flags; float advance, dx, dy; } nt_hb_glyph;
/* start and end are byte offsets. UINT32_MAX as the end means the whole text. */
typedef struct { uint32_t tag, value, start, end; } nt_hb_feature;
typedef struct {
  uint32_t font; /* a number of nt_sk.h */
  float size;
  uint32_t rtl;
  uint32_t script; /* ISO 15924 tag */
  uint32_t start, end;
  uint32_t vs; /* one of nt_hb_vs */
  uint32_t upright; /* letters stand above each other: advances go down, dx and dy are physical */
  float ascent, descent; /* rounded, for upright letters of a font without vertical metrics */
} nt_hb_run;
/* What to do about variation selectors. All but NT_HB_VS_IGNORE answer with glyph UINT32_MAX for a
 * presentation that the font lacks. The last three also ask for one where the text has no selector. */
enum nt_hb_vs { NT_HB_VS_STRICT, NT_HB_VS_IGNORE, NT_HB_VS_TEXT, NT_HB_VS_EMOJI, NT_HB_VS_UNICODE };

/* Shapes text[start..end]; the rest is context. Advances and bounds come from Skia, with the
 * settings that will draw the glyphs, as in Blink. */
NT_API int64_t nt_hb_shape(const nt_hb_run *run, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len,
                           const nt_hb_feature *features, size_t nfeatures, nt_hb_glyph *out, size_t cap);

/* The glyph by the font's own character map, 0 when absent. CoreText also answers for characters that the
   map lacks, such as U+2010 with the glyph of "-", and shaping would then not find them. */
NT_API uint32_t nt_hb_char_glyph(uint32_t font, uint32_t codepoint);

/* The colors of one palette of the font, as 0xRRGGBBAA, and their number. */
NT_API uint32_t nt_hb_palette(uint32_t font, uint32_t palette, uint32_t *out, size_t cap);
/* The first palette that the font calls right for a light, or only for a dark background, or -1. */
NT_API int32_t nt_hb_themed_palette(uint32_t font, uint32_t dark);

/* Whether the font has this substitution for the script, both as tags, as in Blink's
 * OpenTypeCapsSupport. */
NT_API int32_t nt_hb_has_feature(uint32_t font, uint32_t script, uint32_t feature);

/* Whether the font shapes these characters one by one and pair by pair, so that the glyphs of any text
 * of them follow from those of each character and of each two. Reads script, font and features as
 * nt_hb_shape does. Sets alone[i] for a character for which that doesn't hold, and bit j of the n bits
 * from i * n on in pairs for two that may become one glyph. The first character must be the space.
 * 0 when it holds for none, and 2 when, besides, no glyph depends on characters beyond a space, except
 * for what a pair adds. Knows the rules of OpenType and those of Apple's `morx`, `kerx` and `kern`. */
NT_API int32_t nt_hb_pairwise(const nt_hb_run *run, const uint8_t *lang, size_t lang_len, const nt_hb_feature *features, size_t nfeatures,
                              const uint32_t *chars, size_t n, uint8_t *alone, uint8_t *pairs, size_t pairs_len);
/* How far above the alphabetic baseline the `BASE` table of a font has the hanging and the ideographic one, or NaN. */
NT_API void nt_hb_baselines(uint32_t font, float size, float out[2]);
/* How a font draws fullwidth punctuation, for `text-spacing-trim`: 0 when it can't be narrowed (no `halt`,
 * or `vhal` for upright text), or else bits as in nt_text.cc. Ports HanKerning::FontData of Blink.
 * Reads font, size, upright, ascent and descent. */
NT_API uint32_t nt_hb_han_kerning(const nt_hb_run *run, const uint8_t *lang, size_t lang_len);

enum nt_icu_break { NT_ICU_GRAPHEME, NT_ICU_WORD, NT_ICU_LINE };
/* Boundaries, without 0 and with the end. The top bit marks a word that has letters or numbers
 * (WORD) or a forced break (LINE). */
#define NT_ICU_MARK 0x80000000u
NT_API int64_t nt_icu_breaks(int32_t kind, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len, uint32_t *out, size_t cap);
typedef struct { uint32_t start, end, value; } nt_icu_run;
/* Embedding levels in logical order. `base` is 0, 1, or -1 to take it from the text. */
NT_API int64_t nt_icu_bidi(const uint8_t *text, size_t len, int32_t base, nt_icu_run *out, size_t cap);
/* Where the system would put a hyphen into the word, as ascending byte offsets. -1 for languages that
 * it can't hyphenate, also with an empty word. Only macOS can. */
NT_API int64_t nt_icu_hyphens(const uint8_t *word, size_t len, const uint8_t *lang, size_t lang_len, uint32_t *out, size_t cap);
/* Runs of one script; `value` is the ISO 15924 tag. Common characters join their neighbours. */
NT_API int64_t nt_icu_scripts(const uint8_t *text, size_t len, nt_icu_run *out, size_t cap);
/* Case mapping: 0 lower, 1 upper, 2 title. */
NT_API int64_t nt_icu_case(int32_t how, const uint8_t *text, size_t len, const uint8_t *lang, size_t lang_len, uint8_t *out, size_t cap);
/* The ASCII form of a host name (UTS 46, as URLs need it), or -1 when it is not valid. */
NT_API int64_t nt_icu_host(const uint8_t *text, size_t len, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
