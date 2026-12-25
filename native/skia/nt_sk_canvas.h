// What nt_sk.cc and nt_sk_canvas.cc need of each other.
#pragma once
#include <cstdint>

#include "include/core/SkFont.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"

// From nt_sk.cc.
bool nt_sk_glyph_font(uint32_t font, float size, SkFont *out);
void nt_sk_glyph_ink(SkPaint *paint);
sk_sp<SkImage> nt_sk_picture(uint32_t image);

// The pixels of a canvas as they are now, or null.
sk_sp<SkImage> nt_sk_canvas_image(uint32_t canvas);
