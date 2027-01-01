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
                 float avg_width, max_width;
                 float em_ascent; /* the part of the em box above the baseline, 0 to 1 */ } nt_sk_metrics;
typedef struct { float left, top, right, bottom; } nt_sk_rect;
typedef struct { uint32_t tag; float value; } nt_sk_axis;
/* nt.paint.Tile */
typedef struct { int32_t x, y, w, h; float scale; } nt_sk_tile;
/* nt.paint.Grid */
typedef struct { uint32_t across, down, w, h; nt_sk_tile shown; uint32_t from, rows; } nt_sk_grid;

/* Fonts are never removed. Asking for the same font again gives the same number. 0 is no font.
 *
 * `weight` is 1..1000, `stretch` a percentage, `slant` 0 upright, 1 italic, 2 oblique. Match finds
 * an installed family by name, or `system-ui`, and adds the bold and the slant that Chromium draws
 * itself when the family lacks them. */
NT_API uint32_t nt_sk_font_match(const uint8_t *family, size_t len, uint32_t weight, float stretch, uint32_t slant);
/* Loads the first of these families that is installed, on a thread of its own. Their names are
 * separated by a zero byte. A match waits for loads that are under way. */
/* Reads the list of installed fonts on a thread of its own, and waits for it. Only Linux needs it. */
NT_API void nt_sk_font_list(void);
NT_API void nt_sk_font_list_wait(void);
NT_API void nt_sk_font_prepare(const uint8_t *families, size_t len, uint32_t weight, float stretch, uint32_t slant);
/* The system's choice for a character that `base` lacks. */
NT_API uint32_t nt_sk_font_fallback(uint32_t codepoint, uint32_t base, uint32_t weight, float stretch, uint32_t slant, float size, int32_t emoji,
                                    const uint8_t *locale, size_t locale_len);
/* Copies the bytes of an OpenType font: `file` as it was served, by which every page finds it again with
 * nt_sk_font_known, and `plain` the same as OpenType. Both count as a use, and a drop ends one. Fonts
 * without a use stay for the next page while they are few. Then the number stands for no font, nor do
 * those that nt_sk_font_vary and nt_sk_font_palette made of it. */
NT_API uint32_t nt_sk_font_known(const uint8_t *file, size_t len);
NT_API uint32_t nt_sk_font_add(const uint8_t *file, size_t len, const uint8_t *plain, size_t plain_len);
NT_API void nt_sk_font_drop(uint32_t font);
NT_API int32_t nt_sk_font_exists(uint32_t font);
/* Grows whenever fonts went away. */
NT_API uint32_t nt_sk_fonts_gone(void);
/* The installed font with this full name or PostScript name. Always 0 on Linux. */
NT_API uint32_t nt_sk_font_local(const uint8_t *name, size_t len);
/* A web font as an element asks for it: `nt.text.Instance`, with NT_SK_* in `flags`. */
enum { NT_SK_WEIGHT_AUTO = 1, NT_SK_STRETCH_AUTO = 2, NT_SK_SLOPE_AUTO = 4, NT_SK_ITALIC = 8, NT_SK_EMBOLDEN = 16, NT_SK_SKEW = 32, NT_SK_OPTICAL = 64, NT_SK_NO_EMBOLDEN = 128, NT_SK_NO_SKEW = 256 };
typedef struct { uint32_t tag; float value; } nt_sk_setting;
NT_API uint32_t nt_sk_font_vary(uint32_t font, float weight, float stretch, float slope, float optical, uint32_t flags, const nt_sk_setting *settings, size_t n);
/* An installed font for text of a size, with the page's settings. NT_SK_OPTICAL is `font-optical-sizing: auto`. */
NT_API uint32_t nt_sk_font_tune(uint32_t font, float size, uint32_t flags, const nt_sk_setting *settings, size_t n);
/* A font with one of its color palettes, and other colors in some of its places: `slots` with 0xAARRGGBB in
 * `colors`. A font without colors stays as it is. */
NT_API uint32_t nt_sk_font_palette(uint32_t font, uint32_t palette, const uint32_t *slots, const uint32_t *colors, size_t n);
NT_API uint32_t nt_sk_font_glyph(uint32_t font, uint32_t codepoint); /* 0 when absent */
NT_API float nt_sk_font_reach(uint32_t font); /* of any glyph from its origin, in font sizes, at least 3 */
/* Whether the font draws letters in colors of its own, by its tables. */
NT_API int32_t nt_sk_font_has_color(uint32_t font);
NT_API void nt_sk_font_metrics(uint32_t font, float size, nt_sk_metrics *out);
/* Unrounded. `out` holds one entry per glyph. */
NT_API void nt_sk_font_advances(uint32_t font, float size, const uint16_t *glyphs, size_t n, float *out);
NT_API void nt_sk_font_bounds(uint32_t font, float size, const uint16_t *glyphs, size_t n, nt_sk_rect *out);
/* Where a variable font stands on its axes. Returns their number, or 0 for more than `cap`. */
NT_API size_t nt_sk_font_axes(uint32_t font, nt_sk_axis *out, size_t cap);
/* Copies a table of the font to `out` and returns its size, or 0 when the font has none. */
NT_API size_t nt_sk_font_table(uint32_t font, uint32_t tag, uint8_t *out, size_t cap);
/* The same without a copy where the system has the font's file in memory. The bytes stay until nt_sk_font_table_drop gets
 * what this returns, which is NULL when the font has no such table. */
NT_API void *nt_sk_font_table_hold(uint32_t font, uint32_t tag, const uint8_t **bytes, size_t *n);
NT_API void nt_sk_font_table_drop(void *held);

/* Keeps a copy of a PNG, JPEG, WebP, GIF, BMP or ICO file under a number that the caller picks, in
 * place of what had that number before. Returns 0 when it is none of them. `orientation` is EXIF's,
 * 1..8. Pixels are made while a list is drawn, at about the size drawn, and up to 32 MB of them stay
 * for the next drawing, until nt_sk_rest. */
NT_API int32_t nt_sk_image_put(uint32_t image, const uint8_t *bytes, size_t len, uint32_t orientation);
/* How a file moves: how often it plays, 0 for ever, and the milliseconds of each frame, as the file says them.
 * Fills up to `len` of `out` and returns how many there are, or 0 for a file that stands still. */
NT_API uint32_t nt_sk_image_timing(uint32_t image, uint32_t *out, size_t len);
/* Makes `image` frame `frame`, above 0, of the file `of`, which itself shows the first one. It holds no copy of the
 * file. Returns 0 when there is no such frame. nt_sk_image_drop forgets it. */
NT_API int32_t nt_sk_image_frame(uint32_t image, uint32_t of, uint32_t frame);
NT_API void nt_sk_image_drop(uint32_t image);
// All pixels of an image, upright, in R G B A, multiplied by alpha or as the file has them. 0 when it has another size.
NT_API int32_t nt_sk_image_read(uint32_t image, uint32_t w, uint32_t h, uint32_t how, uint8_t *out, size_t len);  // how: 1 multiplied by alpha, 2 converted to sRGB
/* Pages that share the process keep their images apart by the upper 16 bits of the number. Open gives
 * a number that no open page has, or 0 when all are taken, and close drops the images of a page. */
NT_API uint32_t nt_sk_page_open(void);
NT_API void nt_sk_page_close(uint32_t page);
/* Bytes of the pixels that stay, with copies of canvases that were drawn as images. */
NT_API size_t nt_sk_image_kept(void);
/* Drops pixels that no drawing asked for in the last `quiet_ns`. They are made again when needed. With
 * `idle`, also gives the system what malloc holds and doesn't use, unless something was drawn since. That
 * takes some milliseconds, so it is for a moment when nobody waits. After a 1, call nt_sk_rest_thread on
 * the threads that draw, then nt_sk_rest_end. */
NT_API int32_t nt_sk_rest(uint64_t quiet_ns, int32_t idle);
NT_API void nt_sk_rest_thread(void);
NT_API void nt_sk_rest_end(void);

/* Finds out what the parts of a display list, as described in engine/paint/ops.blood, have in common, so that
 * drawing many takes less time, and bounds what they take together. All parts have to lie in `area`. They come
 * from tiles of about `across` by `down` px. After `limit_ms`, unless it is 0, they return 0 with nothing sure about
 * their pixels, and the close answers 1. 0 is no drawing: the list is malformed. The list must stay as it is until
 * the drawing is closed. */
NT_API uint32_t nt_sk_drawing_open(const uint8_t *list, size_t len, const nt_sk_tile *area, int32_t across, int32_t down, uint32_t limit_ms);
NT_API int32_t nt_sk_drawing_close(uint32_t drawing);
/* Draws a part of a display list. `drawing` is 0, or that of the list or of one that shows the same in this part. `stride` is in bytes. Returns 0, when the
 * list is malformed or the pixels are too few, and then leaves the pixels alone. Unless the grid is of zeros,
 * it starts from nothing and takes each pixel from the tile that shows it. Then only the `rows` of the tile that begin
 * `from` rows below its top have to be right, or all when `rows` is 0. */
NT_API int32_t nt_sk_replay(const uint8_t *list, size_t len, const nt_sk_tile *tile, uint32_t drawing, const nt_sk_grid *grid, uint8_t *pixels, size_t pixels_len, uint32_t stride);
/* What the sheets of a list should say, which drawing them would otherwise find out from their contents every time:
 * how far their letters reach, and whether they show nothing but a canvas. For each it gives the word where the sheet
 * starts and then its words. Returns how many there are, at most `most`, and 0 when the list is malformed. */
typedef struct { uint32_t at; float bounds[8]; uint32_t told; } nt_sk_sheet;
NT_API size_t nt_sk_settle(const uint8_t *list, size_t len, nt_sk_sheet *out, size_t most);
/* Decodes the images that `tile` shows and that no other thread has begun. */
NT_API void nt_sk_decode(const uint8_t *list, size_t len, const nt_sk_tile *tile);

/* The bitmap of a canvas element, under a number that a page's display list can draw as an image. It is
 * unlike those of images. Bit 0 of `format` starts it black instead of clear, bits 1 and 2 are the color
 * space (sRGB, Display P3, and the two without a curve), and bit 3 gives it half floats. Returns 0 when
 * Chromium does not allow the size, or when all canvases together would take more than 2 GB. */
NT_API uint32_t nt_sk_canvas_open(uint32_t w, uint32_t h, uint32_t format);
/* Another bitmap with the same pixels, which are shared until one of the two changes. 0 when canvases
 * take too much already. */
NT_API uint32_t nt_sk_canvas_copy(uint32_t canvas);
// A copy of pixels in R G B A that are not multiplied by alpha, and stay so. Nothing can draw on it.
NT_API uint32_t nt_sk_canvas_keep(uint32_t w, uint32_t h, const uint8_t *rgba, size_t len);
// What a display list draws in a tile, as a canvas that can only be shown. 0 when it is too large or the list is malformed.
NT_API uint32_t nt_sk_canvas_picture(const uint8_t *list, size_t len, const nt_sk_tile *tile);
NT_API void nt_sk_canvas_close(uint32_t canvas);
/* Runs a command list of nt.canvas, and gives the bitmap a new number, which it returns: whoever
 * compares display lists then sees the change. The state of the context stays for the next list. For a
 * malformed list it does nothing and returns 0. */
NT_API uint32_t nt_sk_canvas_draw(uint32_t canvas, const uint8_t *list, size_t len);
/* R G B A, not premultiplied. What lies outside the canvas is transparent black. `len` is w * h * 4,
 * or twice that for a `format` of half floats. */
NT_API int32_t nt_sk_canvas_read(uint32_t canvas, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t format, uint8_t *out, size_t len);
/* The same into memory that nt_v8_new_bytes made. */
NT_API int32_t nt_sk_canvas_read_to(uint32_t canvas, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t format, uint64_t at, size_t len);
/* Copies a part of a page's pixels, `width` in a row, at that address. Its six numbers are the part's x y w h, and where the
 * whole goes. Answers as nt_sk_canvas_draw does. 0 when the part is not within the pixels. */
NT_API uint32_t nt_sk_canvas_write(uint32_t canvas, uint64_t at, size_t len, uint32_t width, const int32_t *part, size_t numbers, uint32_t format);
/* `kind` 0 PNG, 1 JPEG, 2 WebP. A quality outside of 0..1 asks for the default. Returns the size, and
 * writes what fits. When that isn't all, the same call again with more room gets the file at once. */
/* Has another thread make that file, as the canvas is now. The answer stands for it: nt_sk_canvas_encode waits for the file
 * and gives it, nt_sk_canvas_close frees it. 0 when that wouldn't pay: a small canvas, one processor. */
NT_API uint32_t nt_sk_canvas_encode_ahead(uint32_t canvas, uint32_t kind, float quality);
NT_API size_t nt_sk_canvas_encode(uint32_t canvas, uint32_t kind, float quality, uint8_t *out, size_t cap);
/* A WebP file of `w` by `h` pixels without gaps between rows. `quality` is from 0 to 100, which keeps every pixel. Returns the
 * size, and writes what fits. 0 when it fails, as with more than 16383 pixels on a side. */
NT_API size_t nt_sk_webp(const uint8_t *pixels, size_t len, uint32_t w, uint32_t h, uint32_t quality, uint8_t *out, size_t cap);
/* WebGL. After nt_sk_gl_allow(0) there are no contexts. */
NT_API void nt_sk_gl_allow(int32_t on);
/* `attributes`: 1 alpha, 2 depth, 4 stencil, 8 antialias, 16 preserveDrawingBuffer, 1024 WebGL 2. 0 when there can be none. */
NT_API uint32_t nt_sk_gl_open(uint32_t w, uint32_t h, uint32_t attributes);
NT_API void nt_sk_gl_close(uint32_t context);
/* Makes calls, soon: an operation of nt_sk_gl_calls.h, the number of its words, and those. 0 when the context is lost. */
NT_API int32_t nt_sk_gl_run(uint32_t context, const uint8_t *words, size_t len);
/* Clears it and gives it another size. */
NT_API int32_t nt_sk_gl_resize(uint32_t context, uint32_t w, uint32_t h);
/* Waits for all calls, and says how many bytes the last one answered. -1 when the context is lost. */
NT_API int64_t nt_sk_gl_wait(uint32_t context, int32_t *is_text);
NT_API void nt_sk_gl_take(uint32_t context, uint8_t *out, size_t len);
/* What was drawn becomes what the canvas shows. */
NT_API void nt_sk_gl_present(uint32_t context, int32_t gives);
/* Copies that, or with `back` what scripts drew since, into a bitmap of the same size, and returns its new
 * number, or 0. */
NT_API uint32_t nt_sk_gl_show(uint32_t context, uint32_t canvas, int32_t back, int32_t premultiplied);
/* Whether a point is inside a path of nt.canvas, or on its line: width, cap, join, miter, dash offset. */
NT_API int32_t nt_sk_canvas_hit(const uint8_t *path, size_t len, uint32_t rule, float x, float y);
NT_API int32_t nt_sk_canvas_hit_line(const uint8_t *path, size_t len, const float *line, size_t numbers, const float *dash, size_t dashes, float x, float y);
/* Left, top, right and bottom of what the glyphs of a list cover, without what the canvas does to them. */
NT_API void nt_sk_canvas_ink(const uint8_t *list, size_t len, float *out, size_t numbers);

/* Encodes pixels as PNG, with zlib level 0..9. Returns the size of the file. When that is more than
 * `cap`, only the start was written. 0 is a failure. */
NT_API size_t nt_sk_png(const uint8_t *pixels, size_t len, uint32_t width, uint32_t height, uint32_t stride, int32_t level, uint8_t *out, size_t cap);

/* PDF files. `title` is UTF-8. With `parts`, which are in px of the page's lists, text lies in elements that readers
 * know: `kind` is 1 to 6 for a heading of that level and 7 for a paragraph. With `outline`, headings are listed as chapters.
 * Lists that take longer than `limit_ms` in all end the file. 0 is a failure. */
typedef struct { float x, y, w, h; uint32_t kind; } nt_sk_part;
NT_API uint32_t nt_sk_pdf_open(const uint8_t *title, size_t len, const nt_sk_part *parts, size_t count, uint32_t outline, uint32_t limit_ms);
/* Begins a page of this size in points. */
NT_API int32_t nt_sk_pdf_page(uint32_t pdf, float w, float h);
/* Draws the part of a list inside of `from` on the page, with its corner at `x`, `y` and `scale` points for a px.
 * Lists of one file with the same `stamp` are equal, unless that is 0. */
NT_API int32_t nt_sk_pdf_draw(uint32_t pdf, const uint8_t *list, size_t len, uint32_t stamp, const nt_sk_rect *from, float x, float y, float scale);
/* Ends the file and returns its size, or 0. Then `read` copies it and forgets it. */
NT_API size_t nt_sk_pdf_end(uint32_t pdf);
NT_API void nt_sk_pdf_read(uint32_t pdf, uint8_t *out, size_t cap);

/* zlib. `format` is 0 gzip, 1 zlib or 2 neither. All state is in `room`, which may not move, and which nobody
 * has to close. 256 kB and some are needed to compress, and 64 kB to decompress. 0 is a failure. */
NT_API int32_t nt_sk_zip_open(uint8_t *room, size_t len, uint32_t format, uint32_t opens);
/* Takes some of `data` and writes some of the answer: `told` gets how much of each. Answers 1 at the end
 * of what was compressed, 0 before it, and -1 for bad data, with the reason in `out`. */
NT_API int32_t nt_sk_zip_feed(uint8_t *room, size_t len, const uint8_t *data, size_t size, uint32_t ends, uint8_t *out, size_t cap, uint64_t *told, size_t numbers);

#ifdef __cplusplus
}
#endif
#endif
