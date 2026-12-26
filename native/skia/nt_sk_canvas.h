// What nt_sk.cc and nt_sk_canvas.cc need of each other.
#pragma once
#include <cstdint>

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"

// From nt_sk.cc.
bool nt_sk_glyph_font(uint32_t font, float size, SkFont *out);
void nt_sk_glyph_ink(SkPaint *paint);
// The largest scale at which the outline of a line is worked out.
float nt_sk_finest(const SkPath &path, const SkPaint &paint);
// Draws a line with that limit.
void nt_sk_draw_stroke(SkCanvas &canvas, const SkPath &path, SkPaint paint);

// Canvases have the top bit, images don't.
inline bool is_canvas(uint32_t id) { return id >> 31; }
// The pixels of a canvas as they are now, or null.
sk_sp<SkImage> nt_sk_canvas_image(uint32_t canvas);
// The same in the order of images.
sk_sp<SkImage> nt_sk_canvas_pixels(uint32_t canvas);
