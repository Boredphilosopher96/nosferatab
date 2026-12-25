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

typedef struct nt_hb_face nt_hb_face;
typedef struct { uint32_t glyph, cluster; float advance_x, advance_y, offset_x, offset_y; uint32_t flags; } nt_hb_glyph;
#define NT_HB_UNSAFE_TO_BREAK 1u
/* start and end are clusters (byte offsets). UINT32_MAX as the end means the whole text. */
typedef struct { uint32_t tag, value, start, end; } nt_hb_feature;

/* Keeps its own reference to the typeface. */
NT_API nt_hb_face *nt_hb_face_new(const nt_sk_face *);
NT_API void nt_hb_face_free(nt_hb_face *);
/* Shapes text[start..end]; the rest is context. `script` is an ISO 15924 tag, or 0 to guess.
 * Advances come from Skia with the same size and flags that will draw the glyphs, like Blink. */
NT_API int64_t nt_hb_shape(nt_hb_face *, float size, uint32_t font_flags, const char *text, size_t len, uint32_t start, uint32_t end,
                           int32_t rtl, uint32_t script, const char *lang, size_t lang_len,
                           const nt_hb_feature *features, size_t nfeatures, nt_hb_glyph *out, size_t cap);

enum nt_icu_break { NT_ICU_GRAPHEME, NT_ICU_WORD, NT_ICU_LINE };
/* Boundaries, without 0 and with the end. The top bit marks a word that has letters or numbers
 * (WORD) or a forced break (LINE). */
#define NT_ICU_MARK 0x80000000u
NT_API int64_t nt_icu_breaks(int32_t kind, const char *text, size_t len, const char *lang, size_t lang_len, uint32_t *out, size_t cap);
typedef struct { uint32_t start, end, value; } nt_icu_run;
/* Embedding levels in logical order. `base` is 0, 1, or -1 to take it from the text. */
NT_API int64_t nt_icu_bidi(const char *text, size_t len, int32_t base, nt_icu_run *out, size_t cap);
/* Runs of one script; `value` is the ISO 15924 tag. Common characters join their neighbours. */
NT_API int64_t nt_icu_scripts(const char *text, size_t len, nt_icu_run *out, size_t cap);
/* Case mapping: 0 lower, 1 upper, 2 title. */
NT_API int64_t nt_icu_case(int32_t how, const char *text, size_t len, const char *lang, size_t lang_len, uint8_t *out, size_t cap);
/* The ASCII form of a host name (UTS 46, as URLs need it), or -1 when it is not valid. */
NT_API int64_t nt_icu_host(const char *text, size_t len, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
