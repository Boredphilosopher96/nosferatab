// The last step of Chromium's software compositor: it draws layers in tiles of their own, and then puts the
// tiles on the window, where a transform turns them. After PictureLayerImpl and TilingCoverageIterator in cc,
// and SoftwareRenderer in viz.
#include "nt_sk_plane.h"

#include <algorithm>
#include <cmath>

#include "include/core/SkBitmap.h"
#include "include/core/SkImage.h"
#include "include/core/SkPath.h"
#include "include/core/SkRegion.h"
#include "include/core/SkShader.h"
#include "nt_sk_image.h"

thread_local SkIRect drawing_frame = SkIRect::MakeEmpty();
thread_local SkIPoint drawing_corner = {0, 0};

namespace {

// Hostile pages must not take all memory, nor all time.
constexpr float kMostPixels = 1 << 26;
constexpr int kMostTiles = 1 << 14;
constexpr int kTile = 256, kUntiled = 512, kSnap = 128;

// Unlike the tiles, the window says nothing about its colors, and Skia then rounds them otherwise.
SkImageInfo window_info(int w, int h) { return pixel_info(w, h).makeColorSpace(nullptr); }

// One picture or color on its place in the window. DrawQuad in viz.
struct Quad {
  SkRect rect;
  SkMatrix to;
  bool smooth;  // antialiased
  bool replaces;
  float opacity;
  std::optional<SkColor4f> color;
  const SkBitmap *tile = nullptr;
  SkRect from = SkRect::MakeEmpty();  // the part of the tile
};

// IsScaleAndIntegerTranslate in viz.
bool keeps_pixels(const SkMatrix &m) {
  return m.isScaleTranslate() && std::abs(m.getTranslateX() - std::round(m.getTranslateX())) < 1e-6f && std::abs(m.getTranslateY() - std::round(m.getTranslateY())) < 1e-6f;
}

// How far a layer lies off whole px, if it is only moved from its tiles. PixelAlignmentOffset in cc.
std::optional<SkVector> off_pixels(const SkMatrix &m, SkVector scale) {
  if (!m.isScaleTranslate() || std::abs(m.getScaleX() - scale.x()) > 1e-7f || std::abs(m.getScaleY() - scale.y()) > 1e-7f) return std::nullopt;
  return SkVector{m.getTranslateX() - std::floor(m.getTranslateX()), m.getTranslateY() - std::floor(m.getTranslateY())};
}

// SoftwareRenderer::DoDrawQuad and what follows it.
void put(SkCanvas &canvas, const Quad &q) {
  canvas.concat(q.to);
  SkPaint paint;
  paint.setAntiAlias(q.smooth);
  if (q.replaces) paint.setBlendMode(SkBlendMode::kSrc);
  else paint.setAlpha(U8CPU(q.opacity * 255));
  if (q.color) {
    paint.setColor4f(*q.color);
    paint.setAlphaf(q.opacity * q.color->fA);
    canvas.drawRect(q.rect, paint);
  } else if (q.from.isEmpty()) {
    paint.setShader(q.tile->makeShader(SkSamplingOptions(SkFilterMode::kLinear)));
    canvas.drawRect(q.rect, paint);
  } else {
    canvas.drawImageRect(q.tile->asImage(), q.from, q.rect, SkSamplingOptions(SkFilterMode::kLinear), &paint, SkCanvas::kStrict_SrcRectConstraint);
  }
}

// Draws on `canvas` what a canvas as large as the whole window would get. Skia cuts an edge where the canvas
// ends and rounds it again, so this one draws on a canvas of that size and takes over the px that it needs.
class Window {
 public:
  explicit Window(SkCanvas &canvas) : canvas_(canvas) {
    // The canvas may start anywhere on the page.
    page_ = canvas.getTotalMatrix();
    page_.postTranslate(SkIntToScalar(drawing_corner.x()), SkIntToScalar(drawing_corner.y()));
    SkIRect clip = canvas.getDeviceClipBounds();
    here_ = clip.makeOffset(drawing_corner);
    SkISize size = canvas.getBaseLayerSize();
    SkIRect all = SkIRect::MakeSize(size).makeOffset(drawing_corner);
    // A clip that ends with the canvas goes on behind it.
    limit_ = SkIRect::MakeLTRB(here_.left() == all.left() ? drawing_frame.left() : here_.left(), here_.top() == all.top() ? drawing_frame.top() : here_.top(),
                               here_.right() == all.right() ? drawing_frame.right() : here_.right(), here_.bottom() == all.bottom() ? drawing_frame.bottom() : here_.bottom());
    is_plain_ = canvas.isClipRect() && !limit_.isEmpty() && limit_.contains(here_);
  }
  const SkMatrix &page() const { return page_; }
  const SkIRect &limit() const { return limit_; }
  bool shows(const Quad &q) const {
    SkIRect r = q.to.mapRect(q.rect).roundOut();
    return SkIRect::Intersects(r.makeOutset(1, 1), here_);
  }
  void draw(const Quad &q, const std::vector<SkPoint> &cut) {
    if (here_.isEmpty()) return;
    if (cut.empty()) return draw_in(q, {});
    // DrawPolygon::ToQuads2D: a cut shape is a fan of quads.
    for (size_t i = 1; i + 1 < cut.size();) {
      size_t a = i + 1, b = i + 2 < cut.size() ? i + 2 : a;
      SkPoint corners[] = {cut[0], cut[i], cut[a], cut[b]};
      draw_in(q, SkPath::Polygon(corners, true));
      i = i + 2;
    }
  }

 private:
  void draw_in(const Quad &q, const std::optional<SkPath> &cut) {
    SkImageInfo info;
    size_t row = 0;
    SkIPoint origin;
    void *pixels = canvas_.accessTopLayerPixels(&info, &row, &origin);
    SkIRect reach = q.to.mapRect(q.rect).roundOut().makeOutset(2, 2);
    SkIRect size = limit_;
    if (!is_plain_ || !pixels || info.colorType() != kN32_SkColorType || !reach.intersect(limit_)) return draw_there(q, cut);
    // The canvas starts where the window does, but nothing right of the picture or below it matters.
    size.fRight = reach.right(), size.fBottom = reach.bottom();
    size.fLeft = std::min(size.fLeft, drawing_frame.left()), size.fTop = std::min(size.fTop, drawing_frame.top());
    SkIPoint start = size.topLeft();
    SkBitmap all;
    if (float(size.width()) * float(size.height()) > kMostPixels * 4) return draw_there(q, cut);
    SkRegion shown(limit_.makeOffset(-start));
    shown.op(SkIRect::MakeWH(size.width(), size.height()), SkRegion::kIntersect_Op);
    if (cut) {
      SkRegion whole = shown;
      shown.setPath(cut->makeOffset(SkIntToScalar(-start.x()), SkIntToScalar(-start.y())), whole);
    }
    SkIRect wanted = here_.makeOffset(-start);
    if (shown.isEmpty() || !wanted.intersect(shown.getBounds())) return;
    // The memory of px that nobody touches costs nothing.
    if (!all.tryAllocPixels(window_info(size.width(), size.height()))) return draw_there(q, cut);
    // Only the wanted px are drawn, and one at each far end, for the region to reach as far as it would.
    SkRegion drawn = shown;
    drawn.op(wanted, SkRegion::kIntersect_Op);
    if (drawn.isEmpty()) return;
    SkIRect far = shown.getBounds();
    bool left = false, right = false, bottom = false;
    for (SkRegion::Iterator i(shown); !i.done(); i.next()) {
      SkIRect r = i.rect();
      auto keep = [&](int x, int y) { drawn.op(SkIRect::MakeXYWH(x, y, 1, 1), SkRegion::kUnion_Op); };
      if (r.top() == far.top()) keep(r.left(), r.top());
      if (r.left() == far.left() && !left) keep(r.left(), r.top()), left = true;
      if (r.right() == far.right() && !right) keep(r.right() - 1, r.top()), right = true;
      if (r.bottom() == far.bottom() && !bottom) keep(r.left(), r.bottom() - 1), bottom = true;
    }
    // From the page to the px of the canvas, and back.
    SkIPoint shift = start - drawing_corner - origin;
    auto at = [&](int y) { return static_cast<uint8_t *>(pixels) + size_t(y + shift.y()) * row + size_t(wanted.left() + shift.x()) * 4; };
    size_t bytes = size_t(wanted.width()) * 4;
    for (int y = wanted.top(); y < wanted.bottom(); y++) memcpy(all.getAddr32(wanted.left(), y), at(y), bytes);
    SkCanvas canvas(all);
    canvas.clipRegion(drawn);
    canvas.translate(SkIntToScalar(-start.x()), SkIntToScalar(-start.y()));
    put(canvas, q);
    for (int y = wanted.top(); y < wanted.bottom(); y++) memcpy(at(y), all.getAddr32(wanted.left(), y), bytes);
  }
  void draw_there(const Quad &q, const std::optional<SkPath> &cut) {
    SkAutoCanvasRestore restore(&canvas_, true);
    canvas_.resetMatrix();
    canvas_.translate(SkIntToScalar(-drawing_corner.x()), SkIntToScalar(-drawing_corner.y()));
    if (cut) canvas_.clipPath(*cut);
    put(canvas_, q);
  }

  SkCanvas &canvas_;
  SkMatrix page_;
  SkIRect here_, limit_;  // what is wanted, and what there would be on a canvas for all
  bool is_plain_;
};

// Sizes and places beyond this are as good as endless.
int whole(float v) { return int(std::clamp(std::isnan(v) ? 0.f : v, -float(1 << 29), float(1 << 29))); }

// Where the tiles of a layer lie along one side. `scale` and then `shift` lead from the layer to the px of the
// tiles, `cover` to the px that the quads count in. Tiles cover what is drawn, `from` to `to` in the layer, only.
struct Side {
  int all, size = kTile, base = 0, first = 0, covered;
  float shift, back;  // from the tiles to the quads
  Side(int length, int from, int to, float scale, float shift, float cover)
      : all(whole(std::ceil(float(length) * scale + shift))), covered(whole(std::ceil(float(length) * cover))), shift(shift), back(cover / scale) {
    if (from <= 0 && to >= length) return;
    // PictureLayerTiling::ComputeTilingRect and TilingCoverageIterator::ComputeCoverageRectMaxBounds.
    base = std::max(whole(std::floor(float(from) * scale + shift)), 0) / kSnap * kSnap;
    int end = whole(std::ceil(float(to) * scale + shift));
    if (end + kSnap <= all) {
      covered = whole(std::ceil(std::min(std::ceil((float(end) - shift) / scale), float(length)) * cover));
      all = end;
    }
    all -= base;
    if (base) first = whole(std::floor(std::floor((float(base) - shift) / scale) * cover));
  }
  int count() const { return all <= size ? 1 : std::max(1, 1 + (all - 3) / (size - 2)); }
  int from(int k) const { return base + k * (size - 2); }
  int to(int k) const { return std::min(from(k) + size, base + all); }
  // TilingCoverageIterator::AdvanceUntilTileIsRelevant. Tiles overlap by 2 px, and the first one wins.
  int end(int k) const { return k + 1 >= count() ? covered : std::min(whole(std::floor((float(to(k)) - 0.5f + 1.f / 1024 - shift) * back)), covered); }
  int start(int k) const { return k ? std::max(end(k - 1), whole(std::ceil((float(from(k)) + 0.5f - 1.f / 1024 - shift) * back))) : first; }
  // A tile no further along than the one that shows `at`, and at most two before it.
  int near(float at) const { return std::clamp(whole(std::floor(in_tile(0, at))) / (size - 2) - 1, 0, count() - 1); }
  // The px of a tile, and up to two more: its memory ends where the default tile does, or at a multiple of 64.
  int room(int k) const { return to(k) - from(k) + std::min(2, (count() == 1 ? std::min((all + 63) / 64 * 64, size) : size) - (to(k) - from(k))); }
  float in_tile(int k, float at) const { return at / back + shift - float(from(k)); }
};

// RasterSource::ClearForOpaqueRaster: the px at the ends of an opaque layer that it only covers in part are
// filled up. `all` is the size of the layer in px.
void fill_ends(const SkBitmap &pixels, SkISize all, SkVector scale, SkVector shift, const SkIRect &tile, const SkColor4f &color) {
  bool left = shift.x() != 0, top = shift.y() != 0, right = scale.x() != 1, bottom = scale.y() != 1;
  SkIRect inner = SkIRect::MakeLTRB(left, top, all.width() - right, all.height() - bottom);
  if (inner.contains(tile)) return;
  SkCanvas canvas(pixels);
  canvas.clipIRect(SkIRect::MakeWH(all.width() + right, all.height() + bottom).makeOffset(-tile.topLeft()));
  canvas.clipIRect(inner.makeOffset(-tile.topLeft()), SkClipOp::kDifference);
  canvas.drawColor(color, SkBlendMode::kSrc);
}

// PictureLayerImpl::AppendQuads. `lies_flat`: nothing around the canvas turns or scales it.
void draw_layer(SkCanvas &canvas, const Plane &plane, const PlaneContent &content, SkVector scale, float opacity, bool lies_flat, const std::vector<SkPoint> &cut) {
  Window window(canvas);
  SkMatrix to = window.page();
  to.preTranslate(SkIntToScalar(plane.bounds.x()), SkIntToScalar(plane.bounds.y()));
  SkISize size = plane.bounds.size();
  // LayerImpl::visible_layer_rect. A layer that goes on beyond the window has hard edges.
  SkRect seen = SkRect::Make(size);
  if (!SkRect::Make(window.limit()).contains(to.mapRect(seen))) {
    std::optional<SkMatrix> back = to.invert();
    if (back && !to.hasPerspective() && !seen.intersect(SkRect::Make(back->mapRect(SkRect::Make(window.limit())).roundOut()))) return;
  }
  if (plane.color) {
    if (plane.color->fA * opacity <= 0) return;
    Quad q{seen, to, !keeps_pixels(to) && seen == SkRect::Make(size), plane.color->fA * opacity >= 1, opacity, plane.color};
    return window.draw(q, cut);
  }
  float cover = std::max(scale.x(), scale.y());
  // PictureLayerImpl::CalculateRasterTranslation: text is drawn where it lies on the px of the window.
  SkVector shift = {0, 0};
  if (plane.has_text && lies_flat) shift = off_pixels(to, scale).value_or(shift);
  // TileSizeCalculator::CalculateTileSize.
  SkIRect drawn = plane.drawn.makeOffset(-plane.bounds.topLeft());
  if (drawn.isEmpty()) return;
  if (drawn.contains(SkIRect::MakeSize(size))) drawn = SkIRect::MakeSize(size);
  Side across(size.width(), drawn.left(), drawn.right(), scale.x(), shift.x(), cover), down(size.height(), drawn.top(), drawn.bottom(), scale.y(), shift.y(), cover);
  bool one = across.all < kUntiled && down.all < kUntiled;
  across.size = one || down.all < kTile ? kUntiled : kTile, down.size = one || across.all < kTile ? kUntiled : kTile;
  to.preScale(1 / cover, 1 / cover);
  SkRect covered = SkRect::MakeWH(std::ceil(float(size.width()) * cover), std::ceil(float(size.height()) * cover)), wanted = covered;
  if (!wanted.intersect(SkRect::Make(SkRect::MakeLTRB(seen.left() * cover, seen.top() * cover, seen.right() * cover, seen.bottom() * cover).roundOut()))) return;
  SkIPoint corner = drawing_corner;
  int left = kMostTiles;
  for (int j = down.near(wanted.top()); j < down.count() && float(down.start(j)) < wanted.bottom(); j++) {
    for (int i = across.near(wanted.left()); i < across.count() && float(across.start(i)) < wanted.right(); i++) {
      SkRect r = SkRect::MakeLTRB(SkIntToScalar(across.start(i)), SkIntToScalar(down.start(j)), SkIntToScalar(across.end(i)), SkIntToScalar(down.end(j)));
      if (!r.intersect(wanted)) continue;
      Quad q{r, to, !keeps_pixels(to) && r == covered, false, opacity, {}};
      if (!window.shows(q)) continue;
      if (!left--) return;
      SkRect tile = SkRect::MakeLTRB(SkIntToScalar(across.from(i)), SkIntToScalar(down.from(j)), SkIntToScalar(across.to(i)), SkIntToScalar(down.to(j)));
      SkRect layer = SkRect::MakeLTRB((tile.left() - shift.x()) / scale.x(), (tile.top() - shift.y()) / scale.y(), (tile.right() - shift.x()) / scale.x(), (tile.bottom() - shift.y()) / scale.y());
      SkBitmap pixels;
      if (std::optional<SkColor4f> c = content.color(layer.makeOffset(SkIntToScalar(plane.bounds.x()), SkIntToScalar(plane.bounds.y())).roundOut())) {
        if (c->fA * opacity <= 0) continue;
        q.color = c;
        q.replaces = c->fA * opacity >= 1;
      } else {
        if (!pixels.tryAllocPixels(window_info(across.room(i), down.room(j)))) return;
        pixels.eraseColor(SK_ColorTRANSPARENT);
        if (plane.ground) fill_ends(pixels, {whole(std::ceil(float(size.width()) * scale.x())), whole(std::ceil(float(size.height()) * scale.y()))}, scale, shift, tile.round(), *plane.ground);
        SkMatrix in = SkMatrix::Translate(shift.x() - tile.left(), shift.y() - tile.top());
        in.preScale(scale.x(), scale.y()).preTranslate(SkIntToScalar(-plane.bounds.x()), SkIntToScalar(-plane.bounds.y()));
        SkIRect frame = std::exchange(drawing_frame, SkIRect::MakeWH(int(tile.width()), int(tile.height())));
        bool ok = content.draw({pixel_info(int(tile.width()), int(tile.height())), pixels.getPixels(), pixels.rowBytes()}, in);
        drawing_corner = corner;
        drawing_frame = frame;
        if (!ok) return;
        q.tile = &pixels;
        q.from = SkRect::MakeLTRB(across.in_tile(i, r.left()), down.in_tile(j, r.top()), across.in_tile(i, r.right()), down.in_tile(j, r.bottom()));
        q.replaces = opacity >= 1 && plane.ground.has_value();
      }
      window.draw(q, cut);
    }
  }
}

// How much a plane scales, unless perspective makes that differ. TryComputeTransform2dScaleComponents in gfx.
std::optional<SkVector> scale_of(const Plane &plane) {
  const SkMatrix &m = plane.to;
  if (m.getPerspX() != 0 || m.getPerspY() != 0 || !std::isnormal(m.get(SkMatrix::kMPersp2))) return std::nullopt;
  float back = 1 / m.get(SkMatrix::kMPersp2);
  auto length = [](float a, float b, float c) { return (a != 0) + (b != 0) + (c != 0) == 1 ? std::abs(a + b + c) : std::sqrt(a * a + b * b + c * c); };
  return SkVector{length(m.getScaleX(), m.getSkewY(), plane.down[0]) * back, length(m.getSkewX(), m.getScaleY(), plane.down[1]) * back};
}

// LayerImpl::GetIdealContentsScale.
SkVector ideal_scale(const Plane &plane) {
  const SkMatrix &m = plane.to;
  if (std::optional<SkVector> by = scale_of(plane)) {
    float x = by->x(), y = by->y(), most = std::min(5 * std::min(x, y), std::max(x, y)), least = 1 / std::max(1.f, float(std::min(plane.bounds.width(), plane.bounds.height())));
    return {std::clamp(std::min(x, most), least, 10000.f), std::clamp(std::min(y, most), least, 10000.f)};
  }
  SkRect one = m.mapRect(SkRect::MakeXYWH(SkIntToScalar(plane.bounds.x()), SkIntToScalar(plane.bounds.y()), 1, 1));
  float cap = 5 * float(kTile - 2), scale = std::max(one.width(), one.height());
  scale = std::min({scale, cap / float(plane.bounds.width()), cap / float(plane.bounds.height())});
  scale = std::max(std::isfinite(scale) ? std::round(scale) : 1, plane.least);
  return {scale, scale};
}

}  // namespace

SkVector plane_scale(const Plane &plane) {
  SkVector scale = ideal_scale(plane);
  if (!plane.keeps_scale) return scale;
  // PictureLayerImpl::MinimumRasterContentsScaleForWillChangeTransform.
  float ideal = std::max(scale.x(), scale.y()), least = ideal < plane.least * 0.25f ? ideal * 0.25f : plane.least;
  return {std::max(scale.x(), least), std::max(scale.y(), least)};
}

void draw_plane(SkCanvas &canvas, const Plane &plane, const PlaneContent &content) {
  if (plane.bounds.isEmpty() || !(plane.opacity > 0)) return;
  SkVector scale = plane_scale(plane);
  const std::vector<SkPoint> &cut = plane.cut;
  SkAutoCanvasRestore restore(&canvas, true);
  SkMatrix to = plane.to;
  // TransformTree::UpdateSnapping.
  if (plane.snaps && to.isScaleTranslate()) to.setTranslateX(std::round(to.getTranslateX())).setTranslateY(std::round(to.getTranslateY()));
  canvas.setMatrix(to.postTranslate(SkIntToScalar(-drawing_corner.x()), SkIntToScalar(-drawing_corner.y())));
  if (!plane.passes && !plane.window) return draw_layer(canvas, plane, content, scale, plane.opacity, plane.is_straight, cut);
  // With CcEffectType::kSyntheticFor2dAxisAlignment, what a turned rectangle cuts becomes one picture as well.
  // EffectTree::UpdateSurfaceContentsScale, then SoftwareRenderer::DrawRenderPassQuad.
  SkVector pass = scale_of(plane).value_or(SkVector{plane.least, plane.least});
  if (!(pass.x() > 0 && pass.y() > 0)) return;
  Window window(canvas);
  Quad q{{}, window.page(), true, false, plane.opacity, {}};
  q.to.preScale(1 / pass.x(), 1 / pass.y());
  // The picture lies on whole px if it can, and what is in it moves the other way.
  std::optional<SkVector> shift = plane.is_straight ? off_pixels(q.to, {1, 1}) : std::nullopt;
  SkVector by = shift.value_or(SkVector{0, 0});
  q.to.preTranslate(-by.x(), -by.y());
  auto in_picture = [&](const SkRect &r) { return SkRect::MakeLTRB(r.left() * pass.x(), r.top() * pass.y(), r.right() * pass.x(), r.bottom() * pass.y()).makeOffset(by).roundOut(); };
  SkIRect area = in_picture(SkRect::Make(plane.bounds));
  if (plane.window && !area.intersect(in_picture(*plane.window))) return;
  if (float(area.width()) * float(area.height()) > kMostPixels) {
    if (plane.window) canvas.clipRect(*plane.window, true);
    return draw_layer(canvas, plane, content, scale, plane.opacity, plane.is_straight, cut);
  }
  q.rect = SkRect::Make(area.size());
  q.to.preTranslate(SkIntToScalar(area.x()), SkIntToScalar(area.y()));
  q.smooth = !keeps_pixels(q.to);
  if (!window.shows(q)) return;
  SkBitmap picture;
  if (!picture.tryAllocPixels(window_info(area.width(), area.height()))) return;
  picture.eraseColor(SK_ColorTRANSPARENT);
  SkIPoint corner = std::exchange(drawing_corner, SkIPoint{0, 0});
  SkIRect frame = std::exchange(drawing_frame, SkIRect::MakeSize(area.size()));
  {
    SkCanvas inside(picture);
    inside.translate(by.x() - SkIntToScalar(area.x()), by.y() - SkIntToScalar(area.y()));
    inside.scale(pass.x(), pass.y());
    draw_layer(inside, plane, content, scale, 1, shift.has_value(), {});
  }
  drawing_corner = corner;
  drawing_frame = frame;
  q.tile = &picture;
  window.draw(q, cut);
}
