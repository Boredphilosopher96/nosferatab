/* Layers that Chromium's compositor draws, for the replayer. Nothing here is visible outside the library. */
#pragma once
#include <functional>
#include <optional>
#include <vector>

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPixmap.h"

/* What the compositor joins into one picture, in the same px as `drawing_corner`: the window, or the layer
 * around a layer. */
extern thread_local SkIRect drawing_frame;
/* Where on the page the corner of what is drawn lies, in px. */
extern thread_local SkIPoint drawing_corner;

struct Plane {
  SkMatrix to;                      /* from the layer to the window, where `cut` lies too */
  float down[2];                    /* how far x and y go away from the viewer */
  float opacity;
  float least;                      /* the px of the device in a CSS px, and the least scale in perspective */
  bool is_straight;                 /* nothing turns it, nor gives it perspective, also in depth */
  bool passes;                      /* it becomes one picture first: a box that ends a scene with depth */
  std::vector<SkPoint> cut;         /* the part that shows, around the layer, or nothing for all */
  SkIRect bounds;                   /* what is on it, also what shows nothing */
  SkIRect drawn;                    /* what is drawn on it */
  std::optional<SkColor4f> color;   /* set if that is one color */
  std::optional<SkColor4f> ground;  /* the color behind all else, set if the layer is opaque */
  bool has_text;
  bool keeps_scale;                 /* `will-change: transform` */
  bool snaps;                       /* what scrolls */
  std::optional<SkRect> window;     /* the part of the layer that shows, set if it lies turned */
};
/* How a plane gets its px. */
struct PlaneContent {
  /* Draws the layer, moved and scaled by a matrix. */
  std::function<bool(const SkPixmap &, const SkMatrix &)> draw;
  /* The one color in this part of the layer, if there is no more to it. */
  std::function<std::optional<SkColor4f>(const SkIRect &)> color;
};
void draw_plane(SkCanvas &canvas, const Plane &plane, const PlaneContent &content);
/* How much larger the layer is drawn than it is. */
SkVector plane_scale(const Plane &plane);
