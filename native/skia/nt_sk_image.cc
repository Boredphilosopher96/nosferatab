// Encoded images, and the pixels of the ones that were drawn last.
//
// Pixels are often the largest memory of a page: a photo of 12 megapixels is 3 MB as a file and 48 MB
// decoded, for the 300 px that a page shows of it. So the file is what stays, and pixels are kept only
// at the size that a drawing needs, up to a limit. The sizes are those of cc's software image decode
// cache, because the size that an image is scaled from shows in the result.
#include "nt_sk_image.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#ifdef __APPLE__
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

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
#include "include/core/SkGraphics.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#include "nt_sk.h"
#include "nt_sk_canvas.h"
#include "nt_sk_frames.h"

namespace {

// Pixels that stay between drawings, until `nt_sk_rest`. A drawing may hold more while it runs.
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

constexpr uint32_t kAsStored = 0x8000;
constexpr uint32_t kPages = 0x7fff;  // the highest bit of an id is for canvases
constexpr uint32_t kInFilter = 3;  // SAMPLE_IN_FILTER in engine/paint/ops.blood

struct File {
  sk_sp<SkData> bytes;
  SkEncodedOrigin origin;
  SkISize size;  // after the origin is applied
  uint64_t digest;
  uint32_t number;  // names it in the cache of pixels, where pages share it
  std::shared_ptr<const Frames> frames;  // null for a file that doesn't move
  int frame = 0;  // above 0 only for `nt_sk_image_frame`, whose files aren't in `contents`
  // Whether what shows isn't simply the image that a decoder gives.
  bool moves() const { return frames && (frame > 0 || frames->is_apart); }
  SkISize own_size() const { return SkEncodedOriginSwapsWidthHeight(origin) ? SkISize{size.height(), size.width()} : size; }
};
struct Key {
  uint32_t id;  // an image, or the number of its file in the cache
  SkIRect part;
  int level;  // each one halves the size
  bool upright = false;  // turned as the file says, instead of as it is stored
  int frame = 0;
  bool operator==(const Key &) const = default;
};
struct Hash {
  size_t operator()(const Key &k) const {
    uint64_t h = k.id;
    for (int v : {k.part.fLeft, k.part.fTop, k.part.fRight, k.part.fBottom, k.level * 2 + k.upright, k.frame}) h = (h ^ uint32_t(v)) * 0x9e3779b97f4a7c15, h ^= h >> 32;
    return size_t(h);
  }
};
struct Entry {
  Key key;
  bool ready = false;
  sk_sp<SkImage> image;  // null for a file that can't be decoded
  uint64_t used = 0;     // when it was asked for last
  size_t bytes() const { return image ? image->imageInfo().computeMinByteSize() : 0; }
};

struct Store {
  std::unordered_map<uint32_t, uint32_t> pages_with;  // how many images have a file, by its number
  std::mutex lock;
  std::condition_variable decoded;
  std::unordered_map<uint32_t, std::shared_ptr<const File>> files;
  // The same files by what is in them. Fifty pages of a shop show the same pictures, and each would
  // hold them again.
  std::unordered_multimap<uint64_t, std::weak_ptr<const File>> contents;
  uint32_t last_number = 0;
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
std::atomic<uint64_t> last_drawing;

#if defined(__GLIBC__)
// Memory that a thread frees stays with its part of malloc, up to 8 MB for each thread that drew, and
// malloc_trim skips the largest piece. Only the thread itself can give that back, by a call to free while
// the limit is low.
constexpr int kLimit = 8 << 20, kLow = 64 << 10;
std::atomic<bool> is_giving_back;
std::atomic<uint64_t> given_back;  // the last drawing after which that was done
#endif

// Never destroyed, because threads may still draw while the process exits.
Store &store() { static auto *s = new Store; return *s; }

}  // namespace
std::unique_ptr<SkCodec> codec_of(sk_sp<SkData> bytes) {
  static constexpr SkCodecs::Decoder kDecoders[] = {SkPngDecoder::Decoder(), SkJpegDecoder::Decoder(), SkWebpDecoder::Decoder(),
                                                    SkGifDecoder::Decoder(), SkBmpDecoder::Decoder(),  SkIcoDecoder::Decoder()};
  return SkCodec::MakeFromData(std::move(bytes), kDecoders);
}
namespace {

// A copy of a file. A PNG that says nothing about its colors but a gamma of 1/2.2 means sRGB, as in the
// png crate that Chromium reads it with, so that chunk is left out.
sk_sp<SkData> copy_of(const uint8_t *p, size_t n) {
  auto number = [&](size_t i) { return uint32_t(p[i]) << 24 | uint32_t(p[i + 1]) << 16 | uint32_t(p[i + 2]) << 8 | p[i + 3]; };
  size_t gamma = 0;
  if (n > 8 && !memcmp(p, "\x89PNG\r\n\x1a\n", 8)) {
    for (size_t i = 8; n - i >= 12;) {
      size_t size = number(i);
      const uint8_t *name = p + i + 4;
      if (size > n - i - 12 || !memcmp(name, "IDAT", 4)) break;
      if (!memcmp(name, "cHRM", 4) || !memcmp(name, "iCCP", 4) || !memcmp(name, "sRGB", 4) || !memcmp(name, "cICP", 4)) return SkData::MakeWithCopy(p, n);
      if (!memcmp(name, "gAMA", 4) && size == 4 && number(i + 8) == 45455) gamma = i;
      i += size + 12;
    }
  }
  if (!gamma) return SkData::MakeWithCopy(p, n);
  sk_sp<SkData> out = SkData::MakeUninitialized(n - 16);
  uint8_t *to = static_cast<uint8_t *>(out->writable_data());
  memcpy(to, p, gamma);
  memcpy(to + gamma, p + gamma + 16, n - gamma - 16);
  return out;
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
std::optional<SkBitmap> decode(const File &file, int level, bool upright) {
  std::unique_ptr<SkCodec> codec = codec_of(file.bytes);
  if (!codec) return {};
  SkISize size = at_level(codec->dimensions(), level);
  if (level > 0 && !(codec->getEncodedFormat() == SkEncodedImageFormat::kJPEG && level <= 3 && fills_blocks({file.bytes->bytes(), file.bytes->size()}))) return {};
  SkBitmap b;
  if (!allocate(b, size, codec->getInfo().alphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType : kPremul_SkAlphaType)) return {};
  SkCodec::Result r = codec->getPixels(b.pixmap());
  // What a damaged file gave before the damage is shown.
  if (r != SkCodec::kSuccess && r != SkCodec::kIncompleteInput && r != SkCodec::kErrorInInput) return {};
  if (!upright || file.origin == kTopLeft_SkEncodedOrigin) return b;
  SkBitmap turned;
  if (!allocate(turned, SkEncodedOriginSwapsWidthHeight(file.origin) ? SkISize{size.height(), size.width()} : size, b.alphaType())) return {};
  if (!SkPixmapUtils::Orient(turned.pixmap(), b.pixmap(), file.origin)) return {};
  return turned;
}

// Decodes and scales in one go, a row at a time. Null where the format can't, such as WebP and
// interlaced PNG.
sk_sp<SkImage> shrink(const File &file, SkISize to, bool upright) {
  std::unique_ptr<SkCodec> codec = codec_of(file.bytes);
  if (!codec) return nullptr;
  SkISize size = codec->dimensions();
  SkImageInfo info = pixel_info(size.width(), size.height()).makeAlphaType(codec->getInfo().alphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType : kPremul_SkAlphaType);
  Halves halves(size, times_to_halve(upright ? file.size : size, to));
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
  if (upright && file.origin != kTopLeft_SkEncodedOrigin) {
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

// The pixels of the latest frame that is still here and that drawing `file`'s can start from.
sk_sp<SkImage> frame_below(const File &file, int *which) {
  Store &s = store();
  std::lock_guard l(s.lock);
  sk_sp<SkImage> best;
  for (auto &e : s.recent) {
    const Key &k = e->key;
    if (k.id != file.number || k.level || k.upright || !e->ready || !e->image || k.frame <= *which || k.part != SkIRect::MakeSize(file.own_size())) continue;
    if (leads_to(*file.frames, k.frame, file.frame)) best = e->image, *which = k.frame;
  }
  return best;
}

// All pixels of a frame, as they are stored.
sk_sp<SkImage> make_frame(const File &file) {
  SkBitmap b;
  if (!allocate(b, file.own_size(), kPremul_SkAlphaType)) return nullptr;
  int below = -1;
  sk_sp<SkImage> had = frame_below(file, &below);
  if (had && !had->readPixels(nullptr, b.pixmap(), 0, 0)) below = -1;
  return draw_frame(file.bytes, *file.frames, file.frame, below, b) ? finished(b) : nullptr;
}

// SoftwareImageDecodeCache::DecodeImageIfNecessary.
sk_sp<SkImage> make(const File &file, const Key &key) {
  SkISize size = key.upright ? file.size : file.own_size();
  SkIRect all = SkIRect::MakeSize(size);
  bool whole = key.part == all;
  const bool moves = file.moves();
  if (moves && key.level == 0) {
    if (whole && !key.upright) return make_frame(file);
    sk_sp<SkImage> stored = pixels_of({key.id, SkIRect::MakeSize(file.own_size()), 0, false});
    SkPixmap from, part;
    SkBitmap out;
    if (!stored || !stored->peekPixels(&from)) return nullptr;
    if (key.upright && file.origin != kTopLeft_SkEncodedOrigin)
      return whole && allocate(out, size, from.alphaType()) && SkPixmapUtils::Orient(out.pixmap(), from, file.origin) ? finished(out) : nullptr;
    if (whole) return stored;
    return from.extractSubset(&part, key.part) && allocate(out, key.part.size(), from.alphaType()) && part.readPixels(out.pixmap()) ? finished(out) : nullptr;
  }
  if (key.level == 0 && whole) {
    auto b = decode(file, 0, key.upright);
    return b ? finished(*b) : nullptr;
  }
  if (whole && !moves) {
    if (auto b = decode(file, key.level, key.upright)) return finished(*b);
    if (auto small = shrink(file, at_level(size, key.level), key.upright)) return small;
  }
  if (key.level == 0) return key.upright ? nullptr : cut_out(file, key.part);
  // Other parts of the same image probably follow, so then all of it is worth keeping.
  sk_sp<SkImage> kept;
  SkBitmap alone;
  SkPixmap from, part;
  // A format that can't come row by row, as WebP. One large image at a time is enough memory.
  static std::mutex large;
  std::unique_lock<std::mutex> turn;
  // The next frame of an image that moves starts from this one.
  if (whole && !moves) {
    if (SkImageInfo::MakeN32Premul(size).computeMinByteSize() > 8 << 20) turn = std::unique_lock(large);
    auto b = decode(file, 0, key.upright);
    if (!b) return nullptr;
    alone = std::move(*b);
    from = alone.pixmap();
  } else {
    kept = pixels_of({key.id, all, 0, key.upright});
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

// Frames that no page shows any more go when another one is there, so that only one of a long film stays.
void drop_other_frames(Store &s, const File &file) {
  std::vector<int> shown;
  for (auto &f : s.files)
    if (f.second->number == file.number && f.second->frame) shown.push_back(f.second->frame);
  for (auto e = s.recent.begin(); e != s.recent.end();) {
    auto next = std::next(e);
    const Key &k = (*e)->key;
    if (k.id == file.number && k.frame != file.frame && (*e)->ready && std::find(shown.begin(), shown.end(), k.frame) == shown.end()) s.forget(e);
    e = next;
  }
}

// Threads that ask for the same pixels at once share one decode. With `ahead`, only starts one that
// nobody has, as long as what comes of it will still be there when it is drawn.
sk_sp<SkImage> pixels_of(Key key, bool ahead) {
  if (is_canvas(key.id)) return ahead ? nullptr : pixels_of_canvas(key);
  Store &s = store();
  std::unique_lock l(s.lock);
  auto file = s.files.find(key.id);
  if (file == s.files.end()) return nullptr;
  Key asked = key;
  key.id = file->second->number;
  key.frame = file->second->frame;
  if (auto known = s.entries.find(key); known != s.entries.end()) {
    if (ahead) return nullptr;
    s.recent.splice(s.recent.begin(), s.recent, known->second);
    std::shared_ptr<Entry> e = *known->second;
    e->used = nt_sk_now();
    s.decoded.wait(l, [&] { return e->ready; });
    return e->image;
  }
  bool whole = key.part == SkIRect::MakeSize(asked.upright ? file->second->size : file->second->own_size());
  bool large = is_large(file->second->size) && (key.level == 0) == whole;
  if (ahead && (large || s.kept > kKept / 2)) return nullptr;
  auto e = std::make_shared<Entry>(Entry{key, false, nullptr});
  s.recent.push_front(e);
  s.entries[key] = s.recent.begin();
  if (large) s.trim(0);
  std::shared_ptr<const File> f = file->second;
  l.unlock();
  sk_sp<SkImage> image = make(*f, asked);
  l.lock();
  e->image = image;
  e->ready = true;
  e->used = nt_sk_now();
  // The image may have been dropped meanwhile, and its number used again.
  if (auto here = s.entries.find(key); here != s.entries.end() && *here->second == e) {
    s.kept += e->bytes();
    s.recent.splice(s.recent.begin(), s.recent, here->second);
    if (f->frames) drop_other_frames(s, *f);
    s.trim();
  }
  s.decoded.notify_all();
  return image;
}

// How many files with the same digest are compared. Files that were made to collide are kept twice.
constexpr int kLooks = 8;
uint64_t digest_of(const uint8_t *p, size_t n) {
  uint64_t h = n;
  auto take = [&](size_t at) {
    uint64_t v = 0;
    memcpy(&v, p + at, std::min<size_t>(8, n - at));
    h = (h ^ v) * 0x9e3779b97f4a7c15;
    h ^= h >> 32;
  };
  // Enough of it to tell files of one site apart. Equal ones are compared whole.
  size_t step = std::max<size_t>(8, n / 512);
  for (size_t at = 0; at < n; at += step) take(at);
  if (n > 8) take(n - 8);
  return h;
}
std::shared_ptr<const File> same_file(Store &s, uint64_t digest, const uint8_t *p, size_t n, SkEncodedOrigin origin) {
  auto [at, end] = s.contents.equal_range(digest);
  for (int i = 0; at != end && i < kLooks; ++at, i++) {
    std::shared_ptr<const File> f = at->second.lock();
    if (f && f->origin == origin && f->bytes->size() == n && !memcmp(f->bytes->data(), p, n)) return f;
  }
  return nullptr;
}

void drop(Store &s, uint32_t id) {
  auto file = s.files.find(id);
  if (file == s.files.end()) return;
  std::shared_ptr<const File> f = std::move(file->second);
  s.files.erase(file);
  if (f->frame) return;
  // Threads that decode it hold it too, so ask the pages.
  for (auto [at, end] = s.contents.equal_range(f->digest); at != end; ++at) {
    if (at->second.lock() != f) continue;
    if (--s.pages_with[f->number]) return;
    s.pages_with.erase(f->number);
    s.contents.erase(at);
    break;
  }
  for (auto e = s.recent.begin(); e != s.recent.end();) {
    auto next = std::next(e);
    if ((*e)->key.id == f->number) s.forget(e);
    e = next;
  }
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
};
std::optional<Ready> ready_for(uint32_t id, const SkRect &from, const SkMatrix &to_device, uint32_t sampling, bool upright, bool ahead = false) {
  SkISize size;
  SkEncodedOrigin turn;
  if (!find(id, &size, &turn)) return {};
  if (!upright && SkEncodedOriginSwapsWidthHeight(turn)) size = {size.height(), size.width()};
  SkIRect all = SkIRect::MakeSize(size), part = from.roundOut();
  if (!part.intersect(all)) return {};
  SkSize scale;
  bool is_flat = to_device.decomposeScale(&scale);
  if (!is_flat) scale = {1, 1};
  SkISize target = {SkScalarRoundToInt(std::fabs(float(part.width()) * scale.width())), SkScalarRoundToInt(std::fabs(float(part.height()) * scale.height()))};
  if (target.isEmpty()) return {};
  int level = sampling == 0 || !is_flat ? 0 : level_for(part.size(), target);
  // Tiles of a turned photo are made from a turned copy, which cc doesn't scale.
  if (upright && turn != kTopLeft_SkEncodedOrigin) level = 0;
  // Of a large image in full size, only what the picture shows.
  if (SkMatrix back; level == 0 && !upright && !is_canvas(id) && is_large(size) && !drawing_picture.isEmpty() && !to_device.hasPerspective() && to_device.invert(&back)) {
    SkIRect seen = back.mapRect(drawing_picture).makeOutset(4, 4).roundOut();
    if (!seen.intersect(part)) return {};
    if (seen.width64() * seen.height64() < size.area() / 4)
      if (sk_sp<SkImage> image = pixels_of({id, seen, 0, false}, ahead)) return Ready{{}, std::move(image), {float(seen.x()), float(seen.y())}, {1, 1}};
    if (ahead) return {};
  }
  std::unique_lock<std::mutex> lock;
  if (!ahead && (level == 0 || part != all)) lock = large_turn(id, size);
  if (level == 0) {
    sk_sp<SkImage> image = pixels_of({id, all, 0, upright}, ahead);
    if (!image) return {};
    return Ready{std::move(lock), std::move(image), {0, 0}, {1, 1}};
  }
  sk_sp<SkImage> image = pixels_of({id, part, level, upright}, ahead);
  if (!image) return {};
  SkVector to_copy = {float(image->width()) / float(part.width()), float(image->height()) / float(part.height())};
  return Ready{std::move(lock), std::move(image), {float(part.x()), float(part.y())}, to_copy};
}

// Chromium draws some shaders with floats. A limit that changes nothing keeps Skia from its older code,
// which blends with 4 bits. Measured on x86-64 Linux; Chromium on an ARM64 Mac uses the older code here
// too (07-paint/border-image). Which of the two differences matters isn't known.
[[maybe_unused]] sk_sp<SkShader> in_floats(sk_sp<SkShader> s) {
  constexpr float kFar = 1 << 20;
  return SkShaders::CoordClamp(std::move(s), SkRect::MakeLTRB(-kFar, -kFar, kFar, kFar));
}

// Fills `shape` with an image that `local` places.
void fill_with(SkCanvas &canvas, const SkRRect &shape, const SkImage &image, const SkMatrix &local, SkTileMode across, SkTileMode down, bool blends) {
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setShader(image.makeShader(across, down, sampler(blends), local));
  if (paint.getShader()) canvas.drawRRect(shape, paint);
}

// BitmapImage::Draw turns a photo while it draws. Gives the parts of the stored image and of the turned
// canvas that belong to `from` and `to`.
SkMatrix turned(SkEncodedOrigin turn, SkISize size, SkRect *from, SkRect *to) {
  if (turn == kTopLeft_SkEncodedOrigin) return SkMatrix::I();
  if (auto back = SkEncodedOriginToMatrix(turn, size.width(), size.height()).invert()) *from = back->mapRect(*from);
  SkMatrix m = SkMatrix::Translate(to->left(), to->top());
  // Of sizes that need not be whole, as ImageOrientation::TransformFromDefault.
  SkMatrix unit = SkEncodedOriginToMatrix(turn, 0, 0);
  SkRect r = unit.mapRect(SkEncodedOriginSwapsWidthHeight(turn) ? SkRect::MakeWH(to->height(), to->width()) : SkRect::MakeWH(to->width(), to->height()));
  m.preTranslate(-r.left(), -r.top());
  m.preConcat(unit);
  *to = SkEncodedOriginSwapsWidthHeight(turn) ? SkRect::MakeWH(to->height(), to->width()) : SkRect::MakeWH(to->width(), to->height());
  return m;
}

}  // namespace

thread_local SkRect drawing_picture = SkRect::MakeEmpty();

uint64_t nt_sk_now() { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
void nt_sk_drew() {
#ifdef __GLIBC__
  // Until the first rest a buffer over 128 KB, such as each strip of a picture, would be mapped, zeroed by faults and unmapped
  // each time, and a browser that records doesn't rest. What is freed at the end of the heap goes back at 256 KB. That is said
  // again here, and saves each browser of the CI suite 3 MB. With 2 MB it needed 2 to 5 more, and nothing was faster.
  if (!last_drawing.exchange(nt_sk_now(), std::memory_order_relaxed)) mallopt(M_TRIM_THRESHOLD, 256 << 10), mallopt(M_MMAP_THRESHOLD, 1 << 20);
#else
  last_drawing.store(nt_sk_now(), std::memory_order_relaxed);
#endif
}

sk_sp<SkImage> picture_of(uint32_t id) {
  SkISize size;
  SkEncodedOrigin turn;
  return find(id, &size, &turn) ? pixels_of({id, SkIRect::MakeSize(size), 0, true}) : nullptr;
}
void prepare_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling) {
  SkISize size;
  SkEncodedOrigin turn;
  if (sampling == kInFilter || canvas.quickReject(to) || !find(id, &size, &turn)) return;
  SkRect source = from, target = to;
  SkMatrix m = SkMatrix::Concat(canvas.getTotalMatrix(), turned(turn, size, &source, &target));
  ready_for(id, source, SkMatrix::Concat(m, SkMatrix::RectToRect(source, target)), sampling, false, true);
}
void prepare_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room, const SkRect &part) {
  if (canvas.quickReject(target.rect()) || !(scale.x() > 0) || !(scale.y() > 0)) return;
  SkMatrix local = SkMatrix::Translate(first.x(), first.y());
  local.preScale(scale.x(), scale.y());
  // Copies of a part, or with room between them, are drawn from all pixels.
  constexpr float kAll = 1 << 30;
  ready_for(id, {0, 0, kAll, kAll}, SkMatrix::Concat(canvas.getTotalMatrix(), local), room.isZero() && part.isEmpty() ? sampling : 0, true, true);
}

// The image of an `feImage`, as cc's ImagePaintFilter draws it: from all pixels, and smoother the larger it gets.
void draw_filter_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to) {
  sk_sp<SkImage> image = picture_of(id);
  if (!image) return;
  bool grows = from.width() < to.width() && from.height() < to.height();
  SkSamplingOptions how = grows ? SkSamplingOptions(SkCubicResampler::Mitchell()) : SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
  canvas.drawImageRect(image, from, to, how, nullptr, SkCanvas::kStrict_SrcRectConstraint);
}

// As cc's DrawImageRectOp::RasterWithFlags.
void draw_image(SkCanvas &canvas, uint32_t id, const SkRect &from, const SkRect &to, uint32_t sampling, const SkPaint *paint) {
  if (sampling == kInFilter) return draw_filter_image(canvas, id, from, to);
  if (is_canvas(id)) {
    // Chromium's compositor draws canvases as viz's SoftwareRenderer does. It replaces what is below those without
    // alpha, which also scales them with exact weights. Others on a page are scaled as images, but for WebGL.
    sk_sp<SkImage> image = nt_sk_canvas_image(id);
    const bool low_first = nt_sk_canvas_low_first(id), solid = image && (image->isOpaque() || nt_sk_canvas_is_solid(id));
    if (image && !paint && (low_first || solid)) {
      SkAutoCanvasRestore restore(&canvas, true);
      canvas.translate(to.centerX(), to.centerY());
      // WebGL's pictures are upside down there, which decides how weights between rows round.
      canvas.scale(to.width(), low_first ? -to.height() : to.height());
      SkRect part = from;
      if (low_first) part.fTop = float(image->height()) - from.fBottom, part.fBottom = float(image->height()) - from.fTop;
      SkPaint how;
      how.setAntiAlias(true);
      if (solid) how.setBlendMode(SkBlendMode::kSrc);
      return canvas.drawImageRect(image, part, SkRect::MakeXYWH(-0.5f, -0.5f, 1, 1), sampler(sampling != 0), &how, SkCanvas::kStrict_SrcRectConstraint);
    }
  }
  SkISize size;
  SkEncodedOrigin turn;
  if (!find(id, &size, &turn)) return;
  SkRect part = from, target = to;
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.concat(turned(turn, size, &part, &target));
  auto r = ready_for(id, part, SkMatrix::Concat(canvas.getTotalMatrix(), SkMatrix::RectToRect(part, target)), sampling, false);
  if (!r) return;
  SkRect source = SkRect::MakeXYWH((part.x() - r->corner.x()) * r->scale.x(), (part.y() - r->corner.y()) * r->scale.y(), part.width() * r->scale.x(), part.height() * r->scale.y());
  SkPaint plain;
  plain.setAntiAlias(true);
  // On a canvas, what is beside the part mixes into its edges: kDoNotClampImageToSourceRect in Blink.
  canvas.drawImageRect(r->image, source, target, sampler(sampling != 0), paint ? paint : &plain, paint ? SkCanvas::kFast_SrcRectConstraint : SkCanvas::kStrict_SrcRectConstraint);
}

// As Image::DrawPattern.
void draw_image_tiles(SkCanvas &canvas, uint32_t id, uint32_t sampling, const SkRRect &target, SkPoint first, SkVector scale, SkVector room, const SkRect &part) {
  if (!(scale.x() > 0) || !(scale.y() > 0) || !(room.x() >= 0) || !(room.y() >= 0)) return;
  SkISize size;
  SkEncodedOrigin turn;
  if (!find(id, &size, &turn)) return;
  SkRect whole = SkRect::Make(size), dest = target.rect();
  if (!part.isEmpty() && !whole.intersect(SkRect::Make(part.roundOut()))) return;
  bool is_whole = whole == SkRect::Make(size);
  SkMatrix local = SkMatrix::Translate(first.x(), first.y());
  local.preScale(scale.x(), scale.y());
  float right = first.x() + whole.width() * scale.x() + room.x(), bottom = first.y() + whole.height() * scale.y() + room.y();
  SkTileMode across = dest.left() >= first.x() && dest.right() <= right ? SkTileMode::kClamp : SkTileMode::kRepeat;
  SkTileMode down = dest.top() >= first.y() && dest.bottom() <= bottom ? SkTileMode::kClamp : SkTileMode::kRepeat;
  if (room.isZero() && is_whole) {
    auto r = ready_for(id, whole, SkMatrix::Concat(canvas.getTotalMatrix(), local), sampling, true);
    if (!r) return;
    local.preScale(1 / r->scale.x(), 1 / r->scale.y());
    fill_with(canvas, target, *r->image, local, across, down, sampling != 0);
    return;
  }
  SkPaint paint;
  paint.setAntiAlias(true);
  // One copy is recorded, with the room up to the next one.
  std::unique_lock<std::mutex> lock = large_turn(id, size);
  sk_sp<SkImage> image = pixels_of({id, SkIRect::MakeSize(size), 0, true});
  if (!image) return;
  // A recording keeps the image itself instead of a decoded copy, and then blends two smaller sizes.
  SkSamplingOptions how = sampler(sampling);
  if (sampling == 2) {
    image = image->withDefaultMipmaps();
    how = SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
  }
  SkRect tile = SkRect::MakeWH(whole.width() + room.x() / scale.x(), whole.height() + room.y() / scale.y());
  SkPictureRecorder recorder;
  SkCanvas *one = recorder.beginRecording(tile);
  if (is_whole) {
    one->drawImageRect(image.get(), whole, SkRect::MakeWH(whole.width(), whole.height()), how, &paint, SkCanvas::kFast_SrcRectConstraint);
  } else {
    // Without the pixels around the part. The bitmaps share those of the image.
    SkBitmap all, alone;
    if (!image->asLegacyBitmap(&all) || !all.extractSubset(&alone, whole.round())) return;
    alone.setImmutable();
    paint.setShader(alone.asImage()->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, how));
    one->drawRect(SkRect::MakeWH(whole.width(), whole.height()), paint);
  }
  paint.setShader(recorder.finishRecordingAsPicture()->makeShader(across, down, SkFilterMode::kLinear, &local, &tile));
  if (!paint.getShader()) return;
#if !defined(__aarch64__)
  paint.setShader(in_floats(paint.refShader()));
#endif
  canvas.drawRRect(target, paint);
}

extern "C" {

int32_t nt_sk_image_read(uint32_t id, uint32_t w, uint32_t h, uint32_t how, uint8_t *out, size_t len) {
  std::shared_ptr<const File> file;
  {
    std::lock_guard l(store().lock);
    auto f = store().files.find(id);
    if (f == store().files.end()) return 0;
    file = f->second;
  }
  if (file->size != SkISize::Make(int(w), int(h)) || len != size_t(w) * h * 4) return 0;
  std::unique_ptr<SkCodec> codec = codec_of(file->bytes);
  if (!codec) return 0;
  if (file->moves()) {
    sk_sp<SkImage> image = picture_of(id);
    const SkImageInfo info = SkImageInfo::Make(int(w), int(h), kRGBA_8888_SkColorType, how & 1 ? kPremul_SkAlphaType : kUnpremul_SkAlphaType, SkColorSpace::MakeSRGB());
    return image && image->readPixels(nullptr, info, out, size_t(w) * 4, 0, 0);
  }
  const SkAlphaType alpha = codec->getInfo().alphaType() == kOpaque_SkAlphaType ? kOpaque_SkAlphaType : how & 1 ? kPremul_SkAlphaType : kUnpremul_SkAlphaType;
  const SkImageInfo info = SkImageInfo::Make(codec->dimensions(), kRGBA_8888_SkColorType, alpha, how & 2 ? SkColorSpace::MakeSRGB() : nullptr);
  SkPixmap whole(info.makeDimensions(file->size), out, size_t(w) * 4);
  SkBitmap stored;
  const bool turns = file->origin != kTopLeft_SkEncodedOrigin;
  if (turns && (info.computeMinByteSize() > kLargest || !stored.tryAllocPixels(info))) return 0;
  const SkCodec::Result r = codec->getPixels(turns ? stored.pixmap() : whole);
  if (r != SkCodec::kSuccess && r != SkCodec::kIncompleteInput && r != SkCodec::kErrorInInput) return 0;
  return !turns || SkPixmapUtils::Orient(whole, stored.pixmap(), file->origin);
}
int32_t nt_sk_image_put(uint32_t id, const uint8_t *p, size_t n, uint32_t orientation) {
  if (orientation < 1 || orientation > 8) return 0;
  Store &s = store();
  SkEncodedOrigin origin = SkEncodedOrigin(orientation);
  uint64_t digest = digest_of(p, n);
  std::unique_lock l(s.lock);
  std::shared_ptr<const File> same = same_file(s, digest, p, n, origin);
  if (!same) {
    l.unlock();
    sk_sp<SkData> bytes = copy_of(p, n);
    std::unique_ptr<SkCodec> codec = codec_of(bytes);
    if (!codec) return 0;
    std::shared_ptr<const Frames> frames = frames_of(*bytes, *codec);
    File f{std::move(bytes), origin, codec->dimensions(), digest, 0, std::move(frames)};
    if (SkEncodedOriginSwapsWidthHeight(origin)) f.size = {f.size.height(), f.size.width()};
    l.lock();
    // Another thread may have been quicker.
    same = same_file(s, digest, p, n, origin);
    if (!same) {
      // Numbers of canvases are not in the cache, so only those of other files matter.
      do f.number = ++s.last_number; while (s.pages_with.count(f.number) || is_canvas(f.number));
      same = std::make_shared<const File>(std::move(f));
      s.contents.emplace(digest, same);
    }
  }
  s.pages_with[same->number]++;
  drop(s, id);
  if (!(id & kAsStored)) drop(s, id | kAsStored);
  // The same file without its turn, for `image-orientation: none`: AS_STORED in engine/image/images.blood.
  if (origin != kTopLeft_SkEncodedOrigin && !(id & kAsStored)) {
    std::shared_ptr<const File> &plain = s.files[id | kAsStored] = same_file(s, digest, p, n, kTopLeft_SkEncodedOrigin);
    if (!plain) {
      File f{same->bytes, kTopLeft_SkEncodedOrigin, same->own_size(), digest, 0, same->frames};
      do f.number = ++s.last_number; while (s.pages_with.count(f.number) || is_canvas(f.number));
      plain = std::make_shared<const File>(std::move(f));
      s.contents.emplace(digest, plain);
    }
    s.pages_with[plain->number]++;
  }
  s.files[id] = std::move(same);
  return 1;
}
uint32_t nt_sk_image_timing(uint32_t id, uint32_t *out, size_t len) {
  std::lock_guard l(store().lock);
  auto f = store().files.find(id);
  if (f == store().files.end() || !f->second->frames) return 0;
  const Frames &frames = *f->second->frames;
  if (len) out[0] = frames.plays;
  for (size_t i = 0; i < frames.all.size() && i + 1 < len; i++) out[i + 1] = frames.all[i].ms;
  return uint32_t(frames.all.size()) + 1;
}
int32_t nt_sk_image_frame(uint32_t id, uint32_t of, uint32_t frame) {
  Store &s = store();
  std::lock_guard l(s.lock);
  for (uint32_t turn : {0u, kAsStored}) {
    drop(s, id | turn);
    auto from = s.files.find(of | turn);
    if (from == s.files.end() || !from->second->frames || frame == 0 || frame >= from->second->frames->all.size()) {
      if (!turn) return 0;
      continue;
    }
    File f = *from->second;
    f.frame = int(frame);
    s.files[id | turn] = std::make_shared<const File>(std::move(f));
  }
  return 1;
}
void nt_sk_image_drop(uint32_t id) {
  std::lock_guard l(store().lock);
  drop(store(), id);
  if (!is_canvas(id) && !(id & kAsStored)) drop(store(), id | kAsStored);
}
uint32_t nt_sk_page_open(void) {
  Store &s = store();
  std::lock_guard l(s.lock);
  // Not the lowest free number, so that a list of a closed page doesn't soon show another page's image.
  for (uint32_t tries = 0; tries < kPages; tries++) {
    s.last_page = s.last_page % kPages + 1;
    if (s.pages[s.last_page]) continue;
    s.pages[s.last_page] = true;
    return s.last_page;
  }
  return 0;
}
void nt_sk_page_close(uint32_t page) {
  if (page == 0 || page > kPages) return;
  Store &s = store();
  std::lock_guard l(s.lock);
  std::vector<uint32_t> ids;
  for (auto &f : s.files)
    if (f.first >> 16 == page) ids.push_back(f.first);
  for (uint32_t id : ids) drop(s, id);
  s.pages[page] = false;
}
size_t nt_sk_image_kept(void) {
  size_t copies = nt_sk_canvas_kept();
  std::lock_guard l(store().lock);
  return store().kept + copies;
}
int32_t nt_sk_rest(uint64_t quiet_ns, int32_t idle) {
  uint64_t now = nt_sk_now();
  auto is_old = [&](uint64_t used) { return now >= used && now - used >= quiet_ns; };
  Store &s = store();
  std::vector<std::shared_ptr<Entry>> gone;  // freed without the lock
  {
    std::lock_guard l(s.lock);
    // Those in the middle can be newer, where a decode took long.
    for (auto e = s.recent.begin(); e != s.recent.end();) {
      auto next = std::next(e);
      if ((*e)->ready && is_old((*e)->used)) {
        gone.push_back(*e);
        s.forget(e);
      }
      e = next;
    }
  }
  gone.clear();
  nt_sk_canvas_rest(now, quiet_ns);
  // Another thread that draws right now does this when it comes to rest itself.
  uint64_t drew = last_drawing.load(std::memory_order_relaxed);
  if (!idle || !is_old(drew)) return 0;
  SkGraphics::PurgeResourceCache();
#ifdef __APPLE__
  malloc_zone_pressure_relief(nullptr, 0);
#elif defined(__GLIBC__)
  if (given_back.load() != drew && !is_giving_back.exchange(true)) {
    given_back = drew;
    mallopt(M_TRIM_THRESHOLD, kLow);
    return 1;
  }
  malloc_trim(0);
#endif
  return 0;
}
void nt_sk_rest_thread(void) {
#if defined(__GLIBC__)
  // Large enough that free looks at the limit. A compiler may drop a pair of calls that it sees through.
  void *volatile p = malloc(100 << 10);
  free(p);
#endif
}
void nt_sk_rest_end(void) {
#if defined(__GLIBC__)
  // Setting a limit ends malloc's own search for good ones, so these are what it finds after a few pictures.
  mallopt(M_TRIM_THRESHOLD, kLimit);
  mallopt(M_MMAP_THRESHOLD, kLimit / 2);
  malloc_trim(0);
  is_giving_back = false;
#endif
}

}  // extern "C"
