/* C ABI over Skia's CPU rasterizer for Nosferatab.
 *
 * Handles are reference counted by Skia and may be shared between threads. Free each one exactly
 * once. nt_sk_replay may run on several threads at the same time, with different pixels.
 * Pixels are 8-bit premultiplied sRGB in Skia's native order: nt_sk_bgra says which. */
#ifndef NT_SK_H
#define NT_SK_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
#define NT_API __attribute__((visibility("default")))

typedef struct nt_sk_face nt_sk_face;   /* a typeface, without a size */
typedef struct nt_sk_image nt_sk_image;
typedef struct nt_sk_blob nt_sk_blob;   /* owned bytes */

/* Bits of `font_flags`, used by text operations and by the functions that measure. */
#define NT_SK_EDGE_ALIAS 0u
#define NT_SK_EDGE_AA 1u
#define NT_SK_EDGE_LCD 2u
#define NT_SK_HINT(n) ((uint32_t)(n) << 2) /* 0 none, 1 slight, 2 normal, 3 full */
#define NT_SK_SUBPIXEL 0x10u
#define NT_SK_EMBOLDEN 0x20u
#define NT_SK_LINEAR_METRICS 0x40u

typedef struct { float ascent, descent, leading, x_height, cap_height, avg_width, max_width,
                       underline_pos, underline_size, strike_pos, strike_size;
                 uint32_t units_per_em; } nt_sk_metrics;
typedef struct { float left, top, right, bottom; } nt_sk_rect;
typedef struct { uint32_t tag; float value; } nt_sk_axis;
typedef struct { uint32_t width, height, frames, opaque; } nt_sk_image_info;

NT_API void nt_sk_init(void);
NT_API int32_t nt_sk_bgra(void);

/* Fonts. Weight 1..1000, width 1..9, slant 0 upright, 1 italic, 2 oblique. Match returns NULL when
 * no such family is installed (an empty name asks for the system default). */
NT_API nt_sk_face *nt_sk_face_match(const char *family, size_t len, int32_t weight, int32_t width, int32_t slant);
/* The system's choice for a character that the page's fonts lack. */
NT_API nt_sk_face *nt_sk_face_fallback(const char *family, size_t len, int32_t weight, int32_t width, int32_t slant,
                                       const char *lang, size_t lang_len, uint32_t codepoint);
/* Copies the bytes. NULL when they are not a font. */
NT_API nt_sk_face *nt_sk_face_bytes(const uint8_t *bytes, size_t len, int32_t index);
NT_API nt_sk_face *nt_sk_face_vary(const nt_sk_face *, const nt_sk_axis *axes, size_t naxes);
NT_API nt_sk_face *nt_sk_face_ref(const nt_sk_face *);
NT_API void nt_sk_face_free(nt_sk_face *);
/* Equal for two handles of the same font. */
NT_API uint32_t nt_sk_face_id(const nt_sk_face *);
/* weight | width << 16 | slant << 24, as the font reports itself */
NT_API uint32_t nt_sk_face_style(const nt_sk_face *);
NT_API nt_sk_blob *nt_sk_face_family(const nt_sk_face *);
NT_API nt_sk_blob *nt_sk_face_table(const nt_sk_face *, uint32_t tag); /* NULL when absent */
NT_API uint32_t nt_sk_face_glyph(const nt_sk_face *, uint32_t codepoint); /* 0 when absent */
NT_API void nt_sk_font_metrics(const nt_sk_face *, float size, uint32_t font_flags, nt_sk_metrics *out);
/* `out` holds one entry per glyph. */
NT_API void nt_sk_advances(const nt_sk_face *, float size, uint32_t font_flags, const uint16_t *glyphs, size_t n, float *out);
NT_API void nt_sk_glyph_bounds(const nt_sk_face *, float size, uint32_t font_flags, const uint16_t *glyphs, size_t n, nt_sk_rect *out);

/* Images. Decoding happens on first use. NULL when no decoder knows the format: PNG, JPEG, WebP,
 * GIF, BMP and ICO are built in. */
NT_API nt_sk_image *nt_sk_image_decode(const uint8_t *bytes, size_t len);
/* Copies premultiplied pixels. */
NT_API nt_sk_image *nt_sk_image_pixels(const uint8_t *pixels, size_t len, uint32_t width, uint32_t height, size_t stride);
NT_API nt_sk_image *nt_sk_image_ref(const nt_sk_image *);
NT_API void nt_sk_image_free(nt_sk_image *);
NT_API void nt_sk_image_describe(const nt_sk_image *, nt_sk_image_info *out);

/* Encodes pixels. Format 0 is PNG (quality: zlib level 0..9), and 1 is JPEG (quality 0..100). */
NT_API nt_sk_blob *nt_sk_encode(const uint8_t *pixels, size_t len, uint32_t width, uint32_t height, size_t stride, uint32_t format, int32_t quality);
NT_API const uint8_t *nt_sk_blob_data(const nt_sk_blob *);
NT_API size_t nt_sk_blob_len(const nt_sk_blob *);
NT_API void nt_sk_blob_free(nt_sk_blob *);

/* ---- Display lists
 *
 * A list is a sequence of 32-bit little-endian words. Each operation starts with
 *     op | total words << 8
 * and all numbers are f32 unless marked u32. Every read is checked against the operation's size,
 * so a damaged list is refused instead of read out of bounds. Colors are r g b a, unpremultiplied.
 *
 *   paint = flags(u32) r g b a stroke_width miter mask_sigma
 *   path  = fill(u32: 0 nonzero, 1 evenodd) nverbs(u32) nfloats(u32) verbs(bytes, padded) floats
 *           verbs: 0 move(2) 1 line(2) 2 quad(4) 3 conic(4 + weight) 4 cubic(6) 5 close(0)
 *   resource numbers index the `res` array of nt_sk_replay (faces and images).
 */
enum nt_sk_op {
  NT_SK_SAVE = 1, NT_SK_RESTORE = 2,
  NT_SK_LAYER = 3,        /* flags(u32: 1 has bounds, 2 use filter, 4 use backdrop filter) alpha blend(u32) l t r b */
  NT_SK_TRANSLATE = 4,    /* x y */
  NT_SK_CONCAT = 5,       /* 16, column major */
  NT_SK_CLIP_RECT = 6,    /* flags(u32: 1 antialias, 2 difference) l t r b */
  NT_SK_CLIP_RRECT = 7,   /* flags l t r b, then x y radii: top left, top right, bottom right, bottom left */
  NT_SK_CLIP_PATH = 8,    /* flags path */
  NT_SK_CLEAR = 9,        /* r g b a */
  NT_SK_FILL = 10,        /* l t r b r g b a: a source-over rectangle without antialiasing */
  NT_SK_RECT = 11,        /* paint l t r b */
  NT_SK_RRECT = 12,       /* paint l t r b, 8 radii */
  NT_SK_DRRECT = 13,      /* paint, outer (12), inner (12) */
  NT_SK_PATH = 14,        /* paint path */
  NT_SK_LINE = 15,        /* paint x0 y0 x1 y1 */
  NT_SK_GLYPHS = 16,      /* paint face(u32) size skew scale_x font_flags(u32) n(u32), n u16 glyphs (padded), n x y pairs */
  NT_SK_IMAGE = 17,       /* paint image(u32) sampling(u32) src l t r b dst l t r b */
  /* State used by the next operations whose paint asks for it. */
  NT_SK_LINEAR = 18,      /* x0 y0 x1 y1, gradient */
  NT_SK_RADIAL = 19,      /* x0 y0 r0 x1 y1 r1, gradient */
  NT_SK_SWEEP = 20,       /* x y start_degrees end_degrees, gradient */
  /* gradient = tile(u32) space(u32) hue(u32) matrix(9, row major) n(u32), n rgba, n positions */
  NT_SK_PATTERN = 21,     /* image(u32) tile_x(u32) tile_y(u32) sampling(u32) matrix(9) */
  NT_SK_DASH = 22,        /* phase n(u32) intervals */
  NT_SK_FILTER_RESET = 23,
  /* Each one adds to the end of the chain. */
  NT_SK_FILTER_BLUR = 24,   /* sigma_x sigma_y tile(u32) */
  NT_SK_FILTER_SHADOW = 25, /* dx dy sigma r g b a */
  NT_SK_FILTER_MATRIX = 26  /* 20, row major; the fifth column is in 0..1 */
};
/* paint flags */
#define NT_SK_P_STROKE 1u
#define NT_SK_P_AA 2u
#define NT_SK_P_SHADER 4u
#define NT_SK_P_DASH 8u
#define NT_SK_P_FILTER 0x10u
#define NT_SK_P_DITHER 0x20u
#define NT_SK_P_CAP(n) ((uint32_t)(n) << 8)    /* 0 butt, 1 round, 2 square */
#define NT_SK_P_JOIN(n) ((uint32_t)(n) << 10)  /* 0 miter, 1 round, 2 bevel */
#define NT_SK_P_BLEND(n) ((uint32_t)(n) << 16) /* SkBlendMode; 3 is source-over */
/* sampling: 0 nearest, 1 linear, 2 linear with mipmaps, 3 cubic (Mitchell) */
/* tile: 0 clamp, 1 repeat, 2 mirror, 3 decal */
/* space: SkGradient's color space number, plus 0x100 to interpolate premultiplied */

/* Draws a list into the caller's pixels. The point (x, y) of the page lands on the first pixel,
 * and one page unit covers `scale` pixels. Returns 0; or -1 for bad arguments; or the 1-based word
 * offset of the first operation that was refused, after drawing the ones before it. */
NT_API int64_t nt_sk_replay(const uint8_t *list, size_t len, const uint64_t *res, size_t nres, uint8_t *pixels, size_t pixels_len,
                            uint32_t width, uint32_t height, size_t stride, float x, float y, float scale);

#ifdef __cplusplus
}
#endif
#endif
