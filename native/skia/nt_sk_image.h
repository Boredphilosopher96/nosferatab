/* Images for the replayer. Nothing here is visible outside the library. */
#pragma once
#include <cstdint>
#include <vector>

#include "include/codec/SkEncodedOrigin.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImageInfo.h"

inline SkImageInfo pixel_info(int w, int h) {
  static_assert(kN32_SkColorType == kRGBA_8888_SkColorType, "Skia's fast paths and the documented order must agree");
  static SkColorSpace *srgb = SkColorSpace::MakeSRGB().release();
  return SkImageInfo::Make(w, h, kN32_SkColorType, kPremul_SkAlphaType, sk_ref_sp(srgb));
}

/* Where the page's pixels that this thread draws start. */
extern thread_local SkIPoint drawing_corner;
/* All of the picture that this thread draws a part of, in px of its canvas, or empty when more may show. */
extern thread_local SkRect drawing_picture;

/* `sampling` is 0 nearest, 1 linear, 2 linear with smaller copies. `id` is an image or a canvas, here and
 * below. */
/* Decodes what draw_image or draw_image_tiles will need, unless some thread already does. */
void prepare_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling);
void prepare_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room);
void draw_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling);
/* All pixels, or null. */
sk_sp<SkImage> picture_of(uint32_t id);
/* `first` is the corner of a copy, `scale` px per pixel of the image, `room` px between copies. */
void draw_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room);

/* The pixels of `area` of the device when `from` is drawn with `to_device`, blended or by the nearest
 * pixel, as Chromium's Skia works them out. `corner` is where the device lies on the page, and `turn` what
 * was done to the pixels of the file, or nothing if Chromium does the same before it draws. Null where
 * the Skia here draws the same by itself. */
sk_sp<SkImage> sampled(const SkPixmap &from, const SkMatrix &to_device, const SkIRect &area, SkIPoint corner, SkEncodedOrigin turn, bool blends, bool repeats);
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
