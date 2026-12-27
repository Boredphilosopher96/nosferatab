/* The frames of animated GIF, WebP and PNG files. Nothing here is visible outside the library. */
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "include/codec/SkCodec.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkData.h"

struct Frame {
  uint32_t ms = 0;
  int needs = -1;             // the frame that this one is drawn over, or -1
  bool can_be_below = false;  // of frames that don't put back what was there before them
  // Only of PNG files, whose frames Skia's decoder for libpng doesn't know.
  SkIRect box = SkIRect::MakeEmpty();
  bool clears = false, blends = false;
  size_t from = 0, to = 0;  // the chunks with its pixels
};

struct Frames {
  uint32_t plays = 0;  // 0 for ever
  bool is_png = false;
  bool is_apart = false;  // a PNG file whose plain image isn't one of the frames
  std::vector<Frame> all;
};

/* Null for a file that doesn't move. */
std::shared_ptr<const Frames> frames_of(const SkData &file, SkCodec &codec);
/* Draws frame `k` into `b`, which shows frame `below` so far, or anything if that is -1. */
bool draw_frame(const sk_sp<SkData> &file, const Frames &frames, int k, int below, SkBitmap &b);
/* Whether drawing `k` can start from what `below` showed. */
bool leads_to(const Frames &frames, int below, int k);
