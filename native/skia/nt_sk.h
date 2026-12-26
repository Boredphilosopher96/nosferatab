/* C ABI over Skia's CPU rasterizer, shaped after the Raster service of nt.paint, plus what
 * native/text needs to know about fonts.
 *
 * Fonts and images live in tables of the process and are named by numbers, so a wrong or
 * old number draws nothing instead of touching freed memory. Every function may be called from any
 * thread at any time. Pixels are 8-bit premultiplied sRGB, in R G B A order. */
#ifndef NT_SK_H
#define NT_SK_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
#define NT_API __attribute__((visibility("default")))

typedef struct { float ascent, descent, leading, x_height, cap_height, underline_position, underline_thickness;
                 uint32_t units_per_em, tall_ascent;
                 float em_ascent; /* the part of the em box above the baseline, 0 to 1 */ } nt_sk_metrics;
typedef struct { float left, top, right, bottom; } nt_sk_rect;
typedef struct { uint32_t tag; float value; } nt_sk_axis;
/* nt.paint.Tile */
typedef struct { int32_t x, y, w, h; float scale;
                 uint32_t frame; /* of nt_sk_frame_open, or 0 */ } nt_sk_tile;

/* Fonts are never removed. Asking for the same font again gives the same number. 0 is no font.
 *
 * `weight` is 1..1000, `stretch` a percentage, `slant` 0 upright, 1 italic, 2 oblique. Match finds
 * an installed family by name, or `system-ui`, and adds the bold and the slant that Chromium draws
 * itself when the family lacks them. */
NT_API uint32_t nt_sk_font_match(const uint8_t *family, size_t len, uint32_t weight, float stretch, uint32_t slant);
/* Loads the first of these families that is installed, on a thread of its own. Their names are
 * separated by a zero byte. A match waits for loads that are under way. */
NT_API void nt_sk_font_prepare(const uint8_t *families, size_t len, uint32_t weight, float stretch, uint32_t slant);
/* The system's choice for a character that `base` lacks. */
NT_API uint32_t nt_sk_font_fallback(uint32_t codepoint, uint32_t base, uint32_t weight, float stretch, uint32_t slant, float size, int32_t emoji,
                                    const uint8_t *locale, size_t locale_len);
/* Copies the bytes of an OpenType font. */
// `file` is the font as it was served, by which every page finds it again, and `plain` the same as OpenType.
// The same file gives the same number, until nt_sk_font_drop was called once for each answer of the two. 0 also when the process has 1 GB of them.
NT_API uint32_t nt_sk_font_known(const uint8_t *file, size_t len);
NT_API uint32_t nt_sk_font_add(const uint8_t *file, size_t len, const uint8_t *plain, size_t plain_len);
/* Gives a web font back. With the last one its varied and tuned fonts go too. Other fonts stay. */
NT_API void nt_sk_font_drop(uint32_t font);
NT_API int32_t nt_sk_font_lives(uint32_t font);
/* The installed font with this full name or PostScript name. Always 0 on Linux. */
NT_API uint32_t nt_sk_font_local(const uint8_t *name, size_t len);
/* A web font as an element asks for it: `nt.text.Instance`, with NT_SK_* in `flags`. */
enum { NT_SK_WEIGHT_AUTO = 1, NT_SK_STRETCH_AUTO = 2, NT_SK_SLOPE_AUTO = 4, NT_SK_ITALIC = 8, NT_SK_EMBOLDEN = 16, NT_SK_SKEW = 32, NT_SK_OPTICAL = 64, NT_SK_NO_EMBOLDEN = 128, NT_SK_NO_SKEW = 256 };
typedef struct { uint32_t tag; float value; } nt_sk_setting;
NT_API uint32_t nt_sk_font_vary(uint32_t font, float weight, float stretch, float slope, float optical, uint32_t flags, const nt_sk_setting *settings, size_t n);
/* The font that vary or tune moved along its axes to get this one, or the font itself. Both have the same tables. */
NT_API uint32_t nt_sk_font_base(uint32_t font);
/* An installed font at an optical size and with the page's settings. */
NT_API uint32_t nt_sk_font_tune(uint32_t font, float optical, uint32_t flags, const nt_sk_setting *settings, size_t n);
NT_API uint32_t nt_sk_font_glyph(uint32_t font, uint32_t codepoint); /* 0 when absent */
NT_API void nt_sk_font_metrics(uint32_t font, float size, nt_sk_metrics *out);
/* Unrounded. `out` holds one entry per glyph. */
NT_API void nt_sk_font_advances(uint32_t font, float size, const uint16_t *glyphs, size_t n, float *out);
NT_API void nt_sk_font_bounds(uint32_t font, float size, const uint16_t *glyphs, size_t n, nt_sk_rect *out);
/* Where a variable font stands on its axes. Returns their number, or 0 for more than `cap`. */
NT_API size_t nt_sk_font_axes(uint32_t font, nt_sk_axis *out, size_t cap);
/* Copies a table of the font to `out` and returns its size, or 0 when the font has none. */
NT_API size_t nt_sk_font_table(uint32_t font, uint32_t tag, uint8_t *out, size_t cap);

/* Keeps a copy of a PNG, JPEG, WebP, GIF, BMP or ICO file under a number that the caller picks, in
 * place of what had that number before. Returns 0 when it is none of them. `orientation` is EXIF's,
 * 1..8. Pixels are made while a list is drawn, at about the size drawn, and up to 32 MB of them stay
 * for the next drawing. */
NT_API int32_t nt_sk_image_put(uint32_t image, const uint8_t *bytes, size_t len, uint32_t orientation);
NT_API void nt_sk_image_drop(uint32_t image);
/* Pages that share the process keep their images apart by the upper 16 bits of the number. Open gives
 * a number that no open page has, or 0 when all are taken, and close drops the images of a page. */
NT_API uint32_t nt_sk_page_open(void);
NT_API void nt_sk_page_close(uint32_t page);
/* Bytes of the pixels that stay. */
NT_API size_t nt_sk_image_kept(void);

/* What the tiles of one picture share. `area` is the whole picture, `rows` the height of its strips
 * or 0 when it is drawn in tiles, and `limit_ms` how long drawing may take
 * from now on, or 0. Tiles that name the frame must lie inside `area`, and must be of the same list. When the
 * time is over, they return 0 with nothing sure about their pixels. The list must stay until the close, which
 * answers whether the time was over. */
NT_API uint32_t nt_sk_frame_open(const uint8_t *list, size_t len, const nt_sk_tile *area, uint32_t rows, uint32_t limit_ms);
NT_API int32_t nt_sk_frame_close(uint32_t frame);
/* Draws a display list as described in engine/paint/ops.blood. `stride` is in bytes. Returns 0,
 * when the list is malformed or the pixels are too few, and then leaves the pixels alone. With `across`,
 * it starts from nothing and draws tiles of that width, which overlap by 2 px, as Chromium does. */
NT_API void nt_sk_decode(const uint8_t *list, size_t len, const nt_sk_tile *tile);
NT_API int32_t nt_sk_replay(const uint8_t *list, size_t len, const nt_sk_tile *tile, uint32_t across, uint8_t *pixels, size_t pixels_len, uint32_t stride);

/* The bitmap of a canvas element, under a number that a page's display list can draw as an image. It is
 * unlike those of images. `opaque` starts it black instead of clear. Returns 0 when Chromium does not
 * allow the size, or when all canvases together would take more than 2 GB. */
NT_API uint32_t nt_sk_canvas_open(uint32_t w, uint32_t h, int32_t opaque);
/* Another bitmap with the same pixels, which are shared until one of the two changes. 0 when canvases
 * take too much already. */
NT_API uint32_t nt_sk_canvas_copy(uint32_t canvas);
NT_API void nt_sk_canvas_close(uint32_t canvas);
/* Runs a command list of nt.canvas, and gives the bitmap a new number, which it returns: whoever
 * compares display lists then sees the change. The state of the context stays for the next list. For a
 * malformed list it does nothing and returns 0. */
NT_API uint32_t nt_sk_canvas_draw(uint32_t canvas, const uint8_t *list, size_t len);
/* R G B A, not premultiplied. What lies outside the canvas is transparent black. `len` is w * h * 4. */
NT_API int32_t nt_sk_canvas_read(uint32_t canvas, int32_t x, int32_t y, uint32_t w, uint32_t h, uint8_t *out, size_t len);
/* `kind` 0 PNG, 1 JPEG. This Skia has no WebP encoder. A quality outside of 0..1 asks for the default. Returns the size, and
 * writes what fits. */
NT_API size_t nt_sk_canvas_encode(uint32_t canvas, uint32_t kind, float quality, uint8_t *out, size_t cap);
/* Whether a point is inside a path of nt.canvas, or on its line: width, cap, join, miter, dash offset. */
NT_API int32_t nt_sk_canvas_hit(const uint8_t *path, size_t len, uint32_t rule, float x, float y);
NT_API int32_t nt_sk_canvas_hit_line(const uint8_t *path, size_t len, const float *line, size_t numbers, const float *dash, size_t dashes, float x, float y);
/* Left, top, right and bottom of what the glyphs of a list cover, without what the canvas does to them. */
NT_API void nt_sk_canvas_ink(const uint8_t *list, size_t len, float *out, size_t numbers);

/* Encodes pixels as PNG, with zlib level 0..9. Returns the size of the file. When that is more than
 * `cap`, only the start was written. 0 is a failure. */
NT_API size_t nt_sk_png(const uint8_t *pixels, size_t len, uint32_t width, uint32_t height, uint32_t stride, int32_t level, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
