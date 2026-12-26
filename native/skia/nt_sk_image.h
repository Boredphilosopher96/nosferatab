/* Images for the replayer. Nothing here is visible outside the library. */
#pragma once
#include <cstdint>
#include <mutex>
#include <vector>

#include "include/codec/SkEncodedOrigin.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkImageInfo.h"

/* Has to come before anything else of Skia: the first caller of SkContexts::GetGlobalSkContext decides
 * whether Skia uses the CPU's wide instructions, and only this one asks for them. Without them drawing is
 * slower and rounds ties in gradients in another way than Chromium. */
inline void start_skia() {
  static std::once_flag once;
  std::call_once(once, SkGraphics::Init);
}

inline SkImageInfo pixel_info(int w, int h) {
  static_assert(kN32_SkColorType == kRGBA_8888_SkColorType, "Skia's fast paths and the documented order must agree");
  static SkColorSpace *srgb = SkColorSpace::MakeSRGB().release();
  return SkImageInfo::Make(w, h, kN32_SkColorType, kPremul_SkAlphaType, sk_ref_sp(srgb));
}

/* `sampling` is 0 nearest, 1 linear, 2 linear with smaller copies. `id` is an image or a canvas, here and
 * below. */
/* Decodes what draw_image or draw_image_tiles will need, unless some thread already does. */
void prepare_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling);
void prepare_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room, const SkRect &part);
/* `paint` has what a canvas adds. */
void draw_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling, const SkPaint *paint = nullptr);
/* All pixels, or null. */
sk_sp<SkImage> picture_of(uint32_t id);
/* `first` is the corner of a copy, `scale` px per pixel of the image, `room` px between copies. */
void draw_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room, const SkRect &part);

/* Halves both sides of an image a number of times, from one row at a time, so that a large file never
 * has to be in memory as pixels. */
class Halves {
 public:
  Halves(SkISize from, int times);
  ~Halves();
  /* Takes the next row. Answers whether `to` got a row of the small image. */
  bool take(const uint32_t *row, uint32_t *to);
  SkISize size; /* of the small image */

 private:
  class Step;
  std::vector<Step> steps;
  std::vector<std::vector<uint32_t>> rows;
};
/* How often `scale_down` halves before it blends. */
int times_to_halve(SkISize from, SkISize to);
/* Fills `to` with a smaller copy of `from`, as SkPixmap::scalePixels does in Chromium's Skia. */
bool scale_down(const SkPixmap &from, const SkPixmap &to);
