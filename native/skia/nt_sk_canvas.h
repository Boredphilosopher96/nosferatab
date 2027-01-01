// What nt_sk.cc and nt_sk_canvas.cc need of each other.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"

// From nt_sk.cc.
bool nt_sk_glyph_font(uint32_t font, float size, SkFont *out);
// The largest scale at which the outline of a line is worked out.
float nt_sk_finest(const SkPath &path, const SkPaint &paint);
// Whether a line can be drawn as it is. nt_sk_draw_stroke does something about the others.
bool nt_sk_is_fine(const SkCanvas &canvas, const SkPath &path, const SkPaint &paint);
// Draws a line with that limit.
void nt_sk_draw_stroke(SkCanvas &canvas, const SkPath &path, SkPaint paint);

// A list of nt.paint, checked and drawn. Below 2^24 words.
bool nt_sk_list_is_sound(const uint8_t *list, size_t words);
void nt_sk_play(SkCanvas &canvas, const uint8_t *list, size_t words);
// The same without what lies outside of the clip. `before` hears where on the page each piece of text starts,
// with null before other things, and stops the drawing with false. `places` are those of this list.
//
// One operation of a list: where it stands, its first word, and where it draws before transforms and clips. That is not
// finite when it isn't known. Most of a long page is skipped, and then its words are never read.
struct NtSkPlace {
  SkRect reach;
  uint32_t at, head;
};
std::vector<NtSkPlace> nt_sk_places(const uint8_t *list, size_t words);
bool nt_sk_play_seen(SkCanvas &canvas, const uint8_t *list, const std::vector<NtSkPlace> &places, const std::function<bool(const SkPoint *)> &before);

// Canvases have the top bit, images don't.
inline bool is_canvas(uint32_t id) { return id >> 31; }
// The pixels of a canvas as they are now, or null.
sk_sp<SkImage> nt_sk_canvas_image(uint32_t canvas);
// Whether its lowest row is the first, as Chromium's compositor gets the pictures of WebGL. Only what
// draws a canvas in a page knows about that.
bool nt_sk_canvas_low_first(uint32_t canvas);
// Whether it belongs to a WebGL context without alpha.
bool nt_sk_canvas_is_solid(uint32_t canvas);
// The same in the order of images.
sk_sp<SkImage> nt_sk_canvas_pixels(uint32_t canvas);
// Drops the copies that the one above made, if nobody asked for them since.
void nt_sk_canvas_rest(uint64_t now, uint64_t quiet_ns);
size_t nt_sk_canvas_kept();  // their bytes

// From nt_sk_image.cc: nanoseconds on a clock that never goes back, and a note that something was drawn.
uint64_t nt_sk_now();
void nt_sk_drew();
