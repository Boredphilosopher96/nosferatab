// Encoded images, and the pixels of the ones that were drawn last.
//
// Pixels are often the largest memory of a page: a photo of 12 megapixels is 3 MB as a file and 48 MB
// decoded, for the 300 px that a page shows of it. So the file is what stays, and pixels are kept only
// at the size that a drawing needs, up to a limit. The sizes are those of cc's software image decode
// cache, because the size that an image is scaled from shows in the result.
#include "nt_sk_image.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <condition_variable>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "include/codec/SkBmpDecoder.h"
#include "include/codec/SkCodec.h"
#include "include/codec/SkEncodedImageFormat.h"
#include "include/codec/SkGifDecoder.h"
#include "include/codec/SkIcoDecoder.h"
#include "include/codec/SkJpegDecoder.h"
#include "include/codec/SkPixmapUtils.h"
#include "include/codec/SkPngDecoder.h"
#include "include/codec/SkWebpDecoder.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#include "nt_sk.h"
#include "nt_sk_canvas.h"

namespace {

// Pixels that stay between drawings. A drawing may hold more while it runs.
constexpr size_t kKept = 32 << 20;
// One decoded image. Nothing in a page is worth more, and a small file can claim any size.
constexpr size_t kLargest = 1 << 30;
// From this size on only one image at a time is in memory in full, or every thread that draws a strip
// could hold another one.
constexpr size_t kLarge = 64 << 20;
bool is_large(SkISize s) { return SkImageInfo::MakeN32Premul(s).computeMinByteSize() > kLarge; }
// Taken before the lock of the store, and held for as long as the pixels are drawn.
std::unique_lock<std::mutex> large_turn(uint32_t id, SkISize size) {
  static auto *turn = new std::mutex;
  return !is_canvas(id) && is_large(size) ? std::unique_lock(*turn) : std::unique_lock<std::mutex>();
}

struct File {
  sk_sp<SkData> bytes;
  SkEncodedOrigin origin;
  SkISize size;  // after the origin is applied
};
struct Key {
  uint32_t id;
  SkIRect part;
  int level;  // each one halves the size
  bool operator==(const Key &) const = default;
};
struct Hash {
  size_t operator()(const Key &k) const {
    uint64_t h = k.id;
    for (int v : {k.part.fLeft, k.part.fTop, k.part.fRight, k.part.fBottom, k.level}) h = (h ^ uint32_t(v)) * 0x9e3779b97f4a7c15, h ^= h >> 32;
    return size_t(h);
  }
};
struct Entry {
  Key key;
  bool ready = false;
  sk_sp<SkImage> image;  // null for a file that can't be decoded
  size_t bytes() const { return image ? image->imageInfo().computeMinByteSize() : 0; }
};

struct Store {
  std::mutex lock;
  std::condition_variable decoded;
  std::unordered_map<uint32_t, std::shared_ptr<const File>> files;
  std::list<std::shared_ptr<Entry>> recent;  // the last one drawn is in front
  std::unordered_map<Key, std::list<std::shared_ptr<Entry>>::iterator, Hash> entries;
  size_t kept = 0;
  std::vector<bool> pages = std::vector<bool>(1 << 16);
  uint32_t last_page = 0;

  void forget(std::list<std::shared_ptr<Entry>>::iterator e) {
    kept -= (*e)->bytes();
    entries.erase((*e)->key);
    recent.erase(e);
  }
  void trim(size_t most = kKept) {
    for (auto e = recent.end(); kept > most && e != recent.begin();) {
      auto last = std::prev(e);
      // What just arrived stays, or parallel strips would decode a large image once each.
      if (last == recent.begin()) break;
      if ((*last)->ready) forget(last); else e = last;
    }
  }
};
// Never destroyed, because threads may still draw while the process exits.
Store &store() { static auto *s = new Store; return *s; }

std::unique_ptr<SkCodec> codec_of(sk_sp<SkData> bytes) {
  static constexpr SkCodecs::Decoder kDecoders[] = {SkPngDecoder::Decoder(), SkJpegDecoder::Decoder(), SkWebpDecoder::Decoder(),
                                                    SkGifDecoder::Decoder(), SkBmpDecoder::Decoder(),  SkIcoDecoder::Decoder()};
  return SkCodec::MakeFromData(std::move(bytes), kDecoders);
}

bool allocate(SkBitmap &b, SkISize size, SkAlphaType alpha) {
  SkImageInfo info = pixel_info(size.width(), size.height()).makeAlphaType(alpha);
  size_t bytes = info.computeMinByteSize();
  return bytes && bytes <= kLargest && b.tryAllocPixels(info);
}
sk_sp<SkImage> finished(SkBitmap &b) {
  b.setImmutable();  // so that the image shares the pixels instead of copying them
  return b.asImage();
}

// JPEGImageDecoder::ShouldDecodeToOriginalSize: blocks that the image doesn't fill may hold anything,
// which shows when they are scaled.
bool fills_blocks(std::span<const uint8_t> f) {
  for (size_t i = 2; i + 4 <= f.size();) {
    if (f[i] != 0xff) return false;
    uint8_t mark = f[i + 1];
    if (mark == 0xff) { i++; continue; }
    if (mark == 0x01 || (mark >= 0xd0 && mark <= 0xd8)) { i += 2; continue; }
    size_t len = size_t(f[i + 2]) << 8 | f[i + 3];
    if (mark >= 0xc0 && mark <= 0xcf && mark != 0xc4 && mark != 0xc8 && mark != 0xcc) {
      if (len < 8 || i + 2 + len > f.size()) return false;
      unsigned h = unsigned(f[i + 5]) << 8 | f[i + 6], w = unsigned(f[i + 7]) << 8 | f[i + 8], across = 1, down = 1;
      for (size_t c = 0; c < f[i + 9] && 8 + 3 * c + 3 <= len; c++) {
        across = std::max(across, unsigned(f[i + 11 + 3 * c] >> 4));
        down = std::max(down, unsigned(f[i + 11 + 3 * c] & 15));
      }
      return w % (across * 8) == 0 && h % (down * 8) == 0;
    }
    if (mark == 0xda || mark == 0xd9) return false;
    i += 2 + len;
  }
  return false;
}

// MipMapUtil: sizes round up, as in a JPEG decoder.
int at_level(int size, int level) { return std::max(1, int((int64_t(size) + (int64_t(1) << level) - 1) >> level)); }
SkISize at_level(SkISize s, int level) { return {at_level(s.width(), level), at_level(s.height(), level)}; }
int level_for(SkISize from, SkISize to) {
  for (int level = 0;; level++) {
    SkISize next = at_level(from, level + 1);
    if (next.height() < to.height() || next.width() < to.width() || at_level(from, level) == SkISize{1, 1}) return level;
  }
}

SkSamplingOptions sampler(uint32_t sampling) {
  if (sampling == 0) return SkSamplingOptions(SkFilterMode::kNearest);
  return sampling == 1 ? SkSamplingOptions(SkFilterMode::kLinear) : SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNearest);
}

// All pixels of a file, or `level` of them where the decoder itself can scale.
std::optional<SkBitmap> decode(const File &file, int level) {
  std::unique_ptr<SkCodec> codec = codec_of(file.bytes);
  if (!codec) return {};
  SkISize size = at_level(codec->dimensions(), level);
  if (level > 0 && !(codec->getEncodedFormat() == SkEncodedImageFormat::kJPEG && level <= 3 && fills_blocks({file.bytes->bytes(), file.bytes->size()}))) return {};
  SkBitmap b;
  if (!allocate(b, size, codec->getInfo().alphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType : kPremul_SkAlphaType)) return {};
  SkCodec::Result r = codec->getPixels(b.pixmap());
  // What a damaged file gave before the damage is shown.
  if (r != SkCodec::kSuccess && r != SkCodec::kIncompleteInput && r != SkCodec::kErrorInInput) return {};
  if (file.origin == kTopLeft_SkEncodedOrigin) return b;
  SkBitmap turned;
  if (!allocate(turned, SkEncodedOriginSwapsWidthHeight(file.origin) ? SkISize{size.height(), size.width()} : size, b.alphaType())) return {};
  if (!SkPixmapUtils::Orient(turned.pixmap(), b.pixmap(), file.origin)) return {};
  return turned;
}

// Decodes and scales in one go, a row at a time. Null where the format can't, such as WebP and
// interlaced PNG.
sk_sp<SkImage> shrink(const File &file, SkISize to) {
  std::unique_ptr<SkCodec> codec = codec_of(file.bytes);
  if (!codec) return nullptr;
  SkISize size = codec->dimensions();
  SkImageInfo info = pixel_info(size.width(), size.height()).makeAlphaType(codec->getInfo().alphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType : kPremul_SkAlphaType);
  Halves halves(size, times_to_halve(file.size, to));
  // As for whole images, a small file must not make the page wait for pixels without end.
  if (halves.size == size || info.computeMinByteSize() > kLargest) return nullptr;
  if (codec->startScanlineDecode(info) != SkCodec::kSuccess || codec->getScanlineOrder() != SkCodec::kTopDown_SkScanlineOrder) return nullptr;
  SkBitmap small, turned, out;
  if (!allocate(small, halves.size, info.alphaType())) return nullptr;
  std::vector<uint32_t> row(size_t(size.width()));
  // Rows that a damaged file lacks are filled by the codec.
  for (int y = 0, done = 0; y < size.height() && done < halves.size.height(); y++) {
    codec->getScanlines(row.data(), 1, row.size() * 4);
    done += halves.take(row.data(), small.getAddr32(0, done));
  }
  if (file.origin != kTopLeft_SkEncodedOrigin) {
    SkISize s = halves.size;
    if (!allocate(turned, SkEncodedOriginSwapsWidthHeight(file.origin) ? SkISize{s.height(), s.width()} : s, small.alphaType())) return nullptr;
    if (!SkPixmapUtils::Orient(turned.pixmap(), small.pixmap(), file.origin)) return nullptr;
    small = std::move(turned);
  }
  if (!allocate(out, to, small.alphaType()) || !small.pixmap().scalePixels(out.pixmap(), SkSamplingOptions(SkFilterMode::kLinear))) return nullptr;
  return finished(out);
}

// Some pixels of a large file in full size, a row at a time. Null where the format can't.
sk_sp<SkImage> cut_out(const File &file, const SkIRect &part) {
  std::unique_ptr<SkCodec> codec = codec_of(file.bytes);
  if (!codec) return nullptr;
  SkISize size = codec->dimensions();
  SkImageInfo info = pixel_info(size.width(), size.height()).makeAlphaType(codec->getInfo().alphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType : kPremul_SkAlphaType);
  // As for whole images.
  SkBitmap out;
  if (info.computeMinByteSize() > kLargest || !allocate(out, part.size(), info.alphaType())) return nullptr;
  // PNG has a way of its own.
  SkCodec::Options some;
  some.fSubset = &part;
  if (codec->startIncrementalDecode(info, out.getPixels(), out.rowBytes(), &some) == SkCodec::kSuccess) {
    // What a damaged file lacks stays clear, as in a whole image.
    codec->incrementalDecode();
    return finished(out);
  }
  if (codec->startScanlineDecode(info) != SkCodec::kSuccess || codec->getScanlineOrder() != SkCodec::kTopDown_SkScanlineOrder) return nullptr;
  std::vector<uint32_t> row(size_t(size.width()));
  if (part.y() > 0 && !codec->skipScanlines(part.y())) return nullptr;
  for (int y = 0; y < part.height(); y++) {
    codec->getScanlines(row.data(), 1, row.size() * 4);
    memcpy(out.getAddr32(0, y), row.data() + part.x(), size_t(part.width()) * 4);
  }
  return finished(out);
}

sk_sp<SkImage> pixels_of(Key key, bool ahead = false);

// SoftwareImageDecodeCache::DecodeImageIfNecessary.
sk_sp<SkImage> make(const File &file, const Key &key) {
  SkIRect all = SkIRect::MakeSize(file.size);
  bool whole = key.part == all;
  if (key.level == 0 && whole) {
    auto b = decode(file, 0);
    return b ? finished(*b) : nullptr;
  }
  if (whole) {
    if (auto b = decode(file, key.level)) return finished(*b);
    if (auto small = shrink(file, at_level(file.size, key.level))) return small;
  }
  if (key.level == 0) return cut_out(file, key.part);
  // Other parts of the same image probably follow, so then all of it is worth keeping.
  sk_sp<SkImage> kept;
  SkBitmap alone;
  SkPixmap from, part;
  // A format that can't come row by row, as WebP. One large image at a time is enough memory.
  static std::mutex large;
  std::unique_lock<std::mutex> turn;
  if (whole) {
    if (SkImageInfo::MakeN32Premul(file.size).computeMinByteSize() > 8 << 20) turn = std::unique_lock(large);
    auto b = decode(file, 0);
    if (!b) return nullptr;
    alone = std::move(*b);
    from = alone.pixmap();
  } else {
    kept = pixels_of({key.id, all, 0});
    if (!kept || !kept->peekPixels(&from)) return nullptr;
  }
  SkBitmap out;
  if (!from.extractSubset(&part, key.part) || !allocate(out, at_level(key.part.size(), key.level), from.alphaType())) return nullptr;
  return scale_down(part, out.pixmap()) ? finished(out) : nullptr;
}

// The pixels of a canvas are there already, and scaling them is quicker than keeping another copy.
sk_sp<SkImage> pixels_of_canvas(const Key &key) {
  sk_sp<SkImage> all = nt_sk_canvas_pixels(key.id);
  if (!all || (key.level == 0 && key.part == all->bounds())) return all;
  SkPixmap from, part;
  SkBitmap out;
  if (!all->peekPixels(&from) || !from.extractSubset(&part, key.part) || !allocate(out, at_level(key.part.size(), key.level), from.alphaType())) return nullptr;
  return scale_down(part, out.pixmap()) ? finished(out) : nullptr;
}

// Threads that ask for the same pixels at once share one decode. With `ahead`, only starts one that
// nobody has, as long as what comes of it will still be there when it is drawn.
sk_sp<SkImage> pixels_of(Key key, bool ahead) {
  if (is_canvas(key.id)) return ahead ? nullptr : pixels_of_canvas(key);
  Store &s = store();
  std::unique_lock l(s.lock);
  auto file = s.files.find(key.id);
  if (file == s.files.end()) return nullptr;
  if (auto known = s.entries.find(key); known != s.entries.end()) {
    if (ahead) return nullptr;
    s.recent.splice(s.recent.begin(), s.recent, known->second);
    std::shared_ptr<Entry> e = *known->second;
    s.decoded.wait(l, [&] { return e->ready; });
    return e->image;
  }
  bool whole = key.part == SkIRect::MakeSize(file->second->size);
  bool large = is_large(file->second->size) && (key.level == 0) == whole;
  if (ahead && (large || s.kept > kKept / 2)) return nullptr;
  auto e = std::make_shared<Entry>(Entry{key, false, nullptr});
  s.recent.push_front(e);
  s.entries[key] = s.recent.begin();
  if (large) s.trim(0);
  std::shared_ptr<const File> f = file->second;
  l.unlock();
  sk_sp<SkImage> image = make(*f, key);
  l.lock();
  e->image = image;
  e->ready = true;
  // The image may have been dropped meanwhile, and its number used again.
  if (auto here = s.entries.find(key); here != s.entries.end() && *here->second == e) {
    s.kept += e->bytes();
    s.recent.splice(s.recent.begin(), s.recent, here->second);
    s.trim();
  }
  s.decoded.notify_all();
  return image;
}

void drop(Store &s, uint32_t id) {
  for (auto e = s.recent.begin(); e != s.recent.end();) {
    auto next = std::next(e);
    if ((*e)->key.id == id) s.forget(e);
    e = next;
  }
  s.files.erase(id);
}

bool find(uint32_t id, SkISize *size, SkEncodedOrigin *turn) {
  if (is_canvas(id)) {
    sk_sp<SkImage> c = nt_sk_canvas_image(id);
    if (c) *size = c->dimensions();
    *turn = kTopLeft_SkEncodedOrigin;
    return c != nullptr;
  }
  std::lock_guard l(store().lock);
  auto f = store().files.find(id);
  if (f == store().files.end()) return false;
  *size = f->second->size;
  *turn = f->second->origin;
  return true;
}

// The pixels to draw `from` with, and the size of one of them in pixels of the image.
struct Ready {
  std::unique_lock<std::mutex> turn;  // outlives the image
  sk_sp<SkImage> image;
  SkPoint corner;
  SkVector scale;
  SkEncodedOrigin origin;
};
std::optional<Ready> ready_for(uint32_t id, const SkRect &from, const SkMatrix &to_device, uint32_t sampling, bool tiles, bool ahead = false) {
  SkISize size;
  SkEncodedOrigin turn;
  if (!find(id, &size, &turn)) return {};
  SkIRect all = SkIRect::MakeSize(size), part = from.roundOut();
  if (!part.intersect(all)) return {};
  SkSize scale;
  bool is_flat = to_device.decomposeScale(&scale);
  if (!is_flat) scale = {1, 1};
  SkISize target = {SkScalarRoundToInt(std::fabs(float(part.width()) * scale.width())), SkScalarRoundToInt(std::fabs(float(part.height()) * scale.height()))};
  if (target.isEmpty()) return {};
  int level = sampling == 0 || !is_flat ? 0 : level_for(part.size(), target);
  // Tiles of a turned photo are made from a turned copy, which cc doesn't scale.
  if (tiles && turn != kTopLeft_SkEncodedOrigin) level = 0;
  // Of a large image in full size, only what the picture shows.
  if (SkMatrix back; level == 0 && !tiles && turn == kTopLeft_SkEncodedOrigin && !is_canvas(id) && is_large(size) && !drawing_picture.isEmpty() && !to_device.hasPerspective() && to_device.invert(&back)) {
    SkIRect seen = back.mapRect(drawing_picture).makeOutset(4, 4).roundOut();
    if (!seen.intersect(part)) return {};
    if (seen.width64() * seen.height64() < size.area() / 4)
      if (sk_sp<SkImage> image = pixels_of({id, seen, 0}, ahead)) return Ready{{}, std::move(image), {float(seen.x()), float(seen.y())}, {1, 1}, turn};
    if (ahead) return {};
  }
  std::unique_lock<std::mutex> lock;
  if (!ahead && (level == 0 || part != all)) lock = large_turn(id, size);
  if (level == 0) {
    sk_sp<SkImage> image = pixels_of({id, all, 0}, ahead);
    if (!image) return {};
    return Ready{std::move(lock), std::move(image), {0, 0}, {1, 1}, turn};
  }
  sk_sp<SkImage> image = pixels_of({id, part, level}, ahead);
  if (!image) return {};
  SkVector to_copy = {float(image->width()) / float(part.width()), float(image->height()) / float(part.height())};
  return Ready{std::move(lock), std::move(image), {float(part.x()), float(part.y())}, to_copy, turn};
}

// Fills `shape` with an image that `local` places.
void fill_with(SkCanvas &canvas, const SkRRect &shape, const SkPixmap &from, const SkImage &image, const SkMatrix &local, SkTileMode across, SkTileMode down, SkEncodedOrigin turn, bool blends) {
  SkPaint paint;
  paint.setAntiAlias(true);
  SkMatrix ctm = canvas.getTotalMatrix(), back;
  SkIRect area = ctm.mapRect(shape.rect()).roundOut();
  if (!area.intersect(canvas.getDeviceClipBounds())) return;
  sk_sp<SkImage> ready;
  if (across == down && ctm.isScaleTranslate() && ctm.invert(&back)) ready = sampled(from, SkMatrix::Concat(ctm, local), area, drawing_corner, turn, blends, across == SkTileMode::kRepeat);
  if (ready) {
    back.preTranslate(float(area.left()), float(area.top()));
    paint.setShader(ready->makeShader(SkSamplingOptions(SkFilterMode::kNearest), back));
  } else {
    paint.setShader(image.makeShader(across, down, sampler(blends), local));
  }
  if (paint.getShader()) canvas.drawRRect(shape, paint);
}

}  // namespace

thread_local SkIPoint drawing_corner;
thread_local SkRect drawing_picture = SkRect::MakeEmpty();

sk_sp<SkImage> picture_of(uint32_t id) {
  SkISize size;
  SkEncodedOrigin turn;
  return find(id, &size, &turn) ? pixels_of({id, SkIRect::MakeSize(size), 0}) : nullptr;
}
void prepare_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling) {
  if (!canvas.quickReject(to)) ready_for(id, from, SkMatrix::Concat(canvas.getTotalMatrix(), SkMatrix::RectToRect(from, to)), sampling, false, true);
}
void prepare_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room) {
  if (canvas.quickReject(target.rect()) || !(scale.x() > 0) || !(scale.y() > 0)) return;
  SkMatrix local = SkMatrix::Translate(first.x(), first.y());
  local.preScale(scale.x(), scale.y());
  // Copies with room between them are drawn from all pixels.
  constexpr float kAll = 1 << 30;
  ready_for(id, {0, 0, kAll, kAll}, SkMatrix::Concat(canvas.getTotalMatrix(), local), room.isZero() ? sampling : 0, true, true);
}

// As cc's DrawImageRectOp::RasterWithFlags.
void draw_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling) {
  if (is_canvas(id)) {
    // Chromium scales canvases without alpha with exact weights, and others as images.
    sk_sp<SkImage> image = nt_sk_canvas_image(id);
    if (image && image->isOpaque()) return canvas.drawImageRect(image, from, to, sampler(sampling != 0), nullptr, SkCanvas::kFast_SrcRectConstraint);
  }
  auto r = ready_for(id, from, SkMatrix::Concat(canvas.getTotalMatrix(), SkMatrix::RectToRect(from, to)), sampling, false);
  if (!r) return;
  SkRect source = SkRect::MakeXYWH((from.x() - r->corner.x()) * r->scale.x(), (from.y() - r->corner.y()) * r->scale.y(), from.width() * r->scale.x(), from.height() * r->scale.y());
  // As SkBitmapDevice::drawImageRect: a part of an image must not blend with the pixels around it.
  SkMatrix local = SkMatrix::RectToRect(source, to);
  SkRect seen = source, target = to;
  if (!r->image->bounds().contains(source.roundOut())) {
    if (!seen.intersect(SkRect::Make(r->image->bounds()))) return;
    target = local.mapRect(seen);
  }
  SkIRect part = seen.roundOut();
  sk_sp<SkImage> image = r->image;
  SkPixmap pixels;
  if (!image->peekPixels(&pixels)) return;
  if (part != image->bounds()) {
    if (!pixels.extractSubset(&pixels, part)) return;
    // The pixels belong to `r`, which outlives the drawing.
    image = SkImages::RasterFromPixmap(pixels, nullptr, nullptr);
    if (!image) return;
    local.preTranslate(float(part.left()), float(part.top()));
  }
  fill_with(canvas, SkRRect::MakeRect(target), pixels, *image, local, SkTileMode::kClamp, SkTileMode::kClamp, r->origin, sampling != 0);
}

// As Image::DrawPattern.
void draw_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room) {
  if (!(scale.x() > 0) || !(scale.y() > 0) || !(room.x() >= 0) || !(room.y() >= 0)) return;
  SkISize size;
  SkEncodedOrigin turn;
  if (!find(id, &size, &turn)) return;
  SkRect whole = SkRect::Make(size), dest = target.rect();
  SkMatrix local = SkMatrix::Translate(first.x(), first.y());
  local.preScale(scale.x(), scale.y());
  float right = first.x() + whole.width() * scale.x() + room.x(), bottom = first.y() + whole.height() * scale.y() + room.y();
  SkTileMode across = dest.left() >= first.x() && dest.right() <= right ? SkTileMode::kClamp : SkTileMode::kRepeat;
  SkTileMode down = dest.top() >= first.y() && dest.bottom() <= bottom ? SkTileMode::kClamp : SkTileMode::kRepeat;
  if (room.isZero()) {
    auto r = ready_for(id, whole, SkMatrix::Concat(canvas.getTotalMatrix(), local), sampling, true);
    if (!r) return;
    local.preScale(1 / r->scale.x(), 1 / r->scale.y());
    SkPixmap pixels;
    if (r->image->peekPixels(&pixels)) fill_with(canvas, target, pixels, *r->image, local, across, down, kTopLeft_SkEncodedOrigin, sampling != 0);
    return;
  }
  SkPaint paint;
  paint.setAntiAlias(true);
  // One copy is recorded, with the room up to the next one.
  std::unique_lock<std::mutex> lock = large_turn(id, size);
  sk_sp<SkImage> image = pixels_of({id, SkIRect::MakeSize(size), 0});
  if (!image) return;
  // A recording keeps the image itself instead of a decoded copy, and then blends two smaller sizes.
  SkSamplingOptions how = sampler(sampling);
  if (sampling == 2) {
    image = image->withDefaultMipmaps();
    how = SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
  }
  SkRect tile = SkRect::MakeWH(whole.width() + room.x() / scale.x(), whole.height() + room.y() / scale.y());
  SkPictureRecorder recorder;
  recorder.beginRecording(tile)->drawImageRect(image.get(), whole, whole, how, &paint, SkCanvas::kFast_SrcRectConstraint);
  paint.setShader(recorder.finishRecordingAsPicture()->makeShader(across, down, SkFilterMode::kLinear, &local, &tile));
  if (paint.getShader()) canvas.drawRRect(target, paint);
}

extern "C" {

int32_t nt_sk_image_put(uint32_t id, const uint8_t *p, size_t n, uint32_t orientation) {
  if (orientation < 1 || orientation > 8) return 0;
  sk_sp<SkData> bytes = SkData::MakeWithCopy(p, n);
  std::unique_ptr<SkCodec> codec = codec_of(bytes);
  if (!codec) return 0;
  File f{std::move(bytes), SkEncodedOrigin(orientation), codec->dimensions()};
  if (SkEncodedOriginSwapsWidthHeight(f.origin)) f.size = {f.size.height(), f.size.width()};
  Store &s = store();
  std::lock_guard l(s.lock);
  drop(s, id);
  s.files[id] = std::make_shared<const File>(std::move(f));
  return 1;
}
void nt_sk_image_drop(uint32_t id) {
  std::lock_guard l(store().lock);
  drop(store(), id);
}
uint32_t nt_sk_page_open(void) {
  Store &s = store();
  std::lock_guard l(s.lock);
  // Not the lowest free number, so that a list of a closed page doesn't soon show another page's image.
  for (uint32_t tries = 0; tries < 0xffff; tries++) {
    s.last_page = s.last_page % 0xffff + 1;
    if (s.pages[s.last_page]) continue;
    s.pages[s.last_page] = true;
    return s.last_page;
  }
  return 0;
}
void nt_sk_page_close(uint32_t page) {
  if (page == 0 || page > 0xffff) return;
  Store &s = store();
  std::lock_guard l(s.lock);
  std::vector<uint32_t> ids;
  for (auto &f : s.files)
    if (f.first >> 16 == page) ids.push_back(f.first);
  for (uint32_t id : ids) drop(s, id);
  s.pages[page] = false;
}
size_t nt_sk_image_kept(void) {
  std::lock_guard l(store().lock);
  return store().kept;
}

}  // extern "C"
