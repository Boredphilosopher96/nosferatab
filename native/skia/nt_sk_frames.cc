// Frames of animated images. Most say only what differs from an earlier one, so a frame is drawn over the pixels of
// that one if they are still there, and else over all that lead to it. Skia knows the frames of GIF and WebP files.
// Chromium reads PNG with a decoder in Rust that knows theirs too, and the rules of SkPngRustCodec are here.
#include "nt_sk_frames.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <span>

#include "include/codec/SkCodecAnimation.h"
#include "include/codec/SkEncodedImageFormat.h"
#include "include/codec/SkPngDecoder.h"
#include "include/core/SkImageInfo.h"
#include "nt_sk_image.h"
#include "src/core/SkRasterPipeline.h"
#include "src/core/SkRasterPipelineOpContexts.h"
#include "src/core/SkRasterPipelineOpList.h"

std::unique_ptr<SkCodec> codec_of(sk_sp<SkData> bytes);

namespace {

using Bytes = std::span<const uint8_t>;
constexpr size_t kStart = 8, kHeader = kStart + 25;  // the signature, and IHDR behind it

uint32_t number(Bytes b, size_t at) { return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3]; }
uint32_t half(Bytes b, size_t at) { return uint32_t(b[at]) << 8 | b[at + 1]; }

struct Chunk {
  size_t at, size;  // of what is in it
  const uint8_t *name;
  bool is(const char *n) const { return !memcmp(name, n, 4); }
  size_t end() const { return at + size + 4; }
};
// The chunk at `at`, if it is whole.
bool chunk(Bytes b, size_t at, Chunk *c) {
  if (at > b.size() || b.size() - at < 12) return false;
  *c = {at + 8, number(b, at), b.data() + at + 4};
  return c->size <= b.size() - at - 12;
}

std::shared_ptr<const Frames> frames_of_png(Bytes b) {
  Chunk c;
  if (b.size() < kHeader || memcmp(b.data(), "\x89PNG\r\n\x1a\n", 8) || memcmp(b.data() + 12, "IHDR", 4)) return nullptr;
  const SkIRect whole = SkIRect::MakeWH(int(number(b, 16)), int(number(b, 20)));
  uint32_t count = 0, plays = 0, next = 0;
  // Most files have no `acTL`, and then all ends at the first pixels.
  for (size_t at = kHeader; !count; at = c.end()) {
    if (!chunk(b, at, &c) || c.is("IDAT")) return nullptr;
    if (!c.is("acTL")) continue;
    if (c.size != 8 || !(count = number(b, c.at))) return nullptr;
    plays = number(b, c.at + 4);
  }
  auto out = std::make_shared<Frames>();
  out->is_png = true;
  out->plays = plays;
  bool plain = false;     // the plain image has begun
  bool has_data = false;  // of the last frame
  int below = -1;         // the last frame that others can be drawn over
  for (size_t at = kHeader; chunk(b, at, &c) && !c.is("IEND"); at = c.end()) {
    std::vector<Frame> &all = out->all;
    if (c.is("fcTL")) {
      if (all.size() >= count || c.size != 26 || number(b, c.at) != next++ || (!all.empty() && !has_data)) break;
      Frame f;
      const uint32_t w = number(b, c.at + 4), h = number(b, c.at + 8), x = number(b, c.at + 12), y = number(b, c.at + 16);
      const uint8_t dispose = b[c.at + 24], blend = b[c.at + 25];
      if (!w || !h || x > uint32_t(whole.width()) || w > whole.width() - x || y > uint32_t(whole.height()) || h > whole.height() - y || dispose > 2 || blend > 1) break;
      f.box = SkIRect::MakeXYWH(int(x), int(y), int(w), int(h));
      if (!plain && f.box != whole) return nullptr;
      const uint32_t over = half(b, c.at + 20), under = half(b, c.at + 22);
      f.ms = under ? 1000 * over / under : 10 * over;
      f.blends = blend == 1 && !all.empty();
      f.clears = dispose == 1 || (dispose == 2 && all.empty());
      f.can_be_below = dispose != 2 || all.empty();
      f.from = f.to = c.end();
      if (f.blends || f.box != whole) {
        if (below >= 0 && !(all[size_t(below)].clears && all[size_t(below)].box == whole)) f.needs = below;
      }
      if (f.can_be_below) below = int(all.size());
      all.push_back(f);
      has_data = false;
      continue;
    }
    const bool is_plain = c.is("IDAT"), is_later = c.is("fdAT");
    if (is_plain) {
      if (!plain) out->is_apart = all.empty();
      plain = true;
    }
    if (is_later && (c.size < 4 || number(b, c.at) != next++)) break;
    if ((is_plain && !all.empty()) || (is_later && plain && !all.empty())) all.back().to = c.end(), has_data = true;
  }
  if (!out->all.empty() && !has_data) out->all.pop_back();
  return out->all.size() > 1 || (out->is_apart && out->all.size() == 1) ? out : nullptr;
}

uint32_t check(Bytes b) {
  static const auto table = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t v = i;
      for (int k = 0; k < 8; k++) v = v & 1 ? 0xedb88320 ^ v >> 1 : v >> 1;
      t[i] = v;
    }
    return t;
  }();
  uint32_t sum = ~0u;
  for (uint8_t v : b) sum = table[(sum ^ v) & 255] ^ sum >> 8;
  return ~sum;
}

void put(std::vector<uint8_t> &to, uint32_t v) { for (int shift = 24; shift >= 0; shift -= 8) to.push_back(uint8_t(v >> shift)); }
void put_chunk(std::vector<uint8_t> &to, const char *name, Bytes what) {
  put(to, uint32_t(what.size()));
  const size_t from = to.size();
  to.insert(to.end(), name, name + 4);
  to.insert(to.end(), what.begin(), what.end());
  put(to, check(Bytes(to).subspan(from)));
}

// A frame as a PNG file of its own, with the colors of the whole.
sk_sp<SkData> alone(Bytes b, const Frame &f) {
  std::vector<uint8_t> out;
  out.reserve(f.to - f.from + 1024);
  out.insert(out.end(), b.begin(), b.begin() + kStart);
  std::vector<uint8_t> header(b.begin() + kStart + 8, b.begin() + kStart + 8 + 13);
  for (int i = 0; i < 4; i++) header[size_t(i)] = uint8_t(f.box.width() >> (24 - 8 * i)), header[size_t(4 + i)] = uint8_t(f.box.height() >> (24 - 8 * i));
  put_chunk(out, "IHDR", header);
  Chunk c;
  for (size_t at = kHeader; chunk(b, at, &c) && !c.is("IDAT"); at = c.end())
    if (!c.is("acTL") && !c.is("fcTL") && !c.is("eXIf") && !c.is("fdAT")) out.insert(out.end(), b.begin() + long(at), b.begin() + long(c.end()));
  for (size_t at = f.from; at < f.to && chunk(b, at, &c); at = c.end()) {
    if (c.is("IDAT")) out.insert(out.end(), b.begin() + long(at), b.begin() + long(c.end()));
    else if (c.is("fdAT")) put_chunk(out, "IDAT", b.subspan(c.at + 4, c.size - 4));
  }
  put_chunk(out, "IEND", {});
  return SkData::MakeWithCopy(out.data(), out.size());
}

void clear(SkBitmap &b, const SkIRect &box) {
  for (int y = box.top(); y < box.bottom(); y++) memset(b.getAddr32(box.left(), y), 0, size_t(box.width()) * 4);
}

bool is_drawn(SkCodec::Result r) { return r == SkCodec::kSuccess || r == SkCodec::kIncompleteInput || r == SkCodec::kErrorInInput; }

bool draw_png_frame(Bytes file, const Frames &frames, int k, int below, SkBitmap &b) {
  const Frame &f = frames.all[size_t(k)];
  if (below < 0) clear(b, b.bounds());
  else if (frames.all[size_t(below)].clears) clear(b, frames.all[size_t(below)].box);
  std::unique_ptr<SkCodec> codec = SkPngDecoder::Decode(alone(file, f), nullptr);
  if (!codec) return false;
  const SkImageInfo info = b.info().makeDimensions(f.box.size());
  const SkPixmap to(info, b.getAddr32(f.box.left(), f.box.top()), b.rowBytes());
  if (!f.blends || codec->getInfo().isOpaque()) return is_drawn(codec->getPixels(to));
  SkBitmap over;
  if (!over.tryAllocPixels(info)) return false;
  over.eraseColor(SK_ColorTRANSPARENT);
  if (!is_drawn(codec->getPixels(over.pixmap()))) return false;
  // `blendRow` of that decoder.
  for (int y = 0; y < info.height(); y++) {
    SkRasterPipeline_<256> p;
    SkRasterPipelineContexts::MemoryCtx dst = {to.writable_addr32(0, y), 0}, src = {over.getAddr32(0, y), 0};
    p.appendLoadDst(info.colorType(), &dst);
    p.appendLoad(info.colorType(), &src);
    p.append(SkRasterPipelineOp::srcover);
    p.appendStore(info.colorType(), &dst);
    p.run(0, 0, size_t(info.width()), 1);
  }
  return true;
}

}  // namespace

std::shared_ptr<const Frames> frames_of(const SkData &file, SkCodec &codec) {
  const SkEncodedImageFormat format = codec.getEncodedFormat();
  if (format == SkEncodedImageFormat::kPNG) return frames_of_png({file.bytes(), file.size()});
  if (format != SkEncodedImageFormat::kGIF && format != SkEncodedImageFormat::kWEBP) return nullptr;
  const int count = codec.getFrameCount();
  if (count < 2) return nullptr;
  auto out = std::make_shared<Frames>();
  // Skia counts how often it is repeated.
  const int more = codec.getRepetitionCount();
  out->plays = more == SkCodec::kRepetitionCountInfinite ? 0 : uint32_t(more) + 1;
  out->all.resize(size_t(count));
  for (int k = 0; k < count; k++) {
    SkCodec::FrameInfo info;
    if (!codec.getFrameInfo(k, &info)) return nullptr;
    Frame &f = out->all[size_t(k)];
    f.ms = uint32_t(std::max(info.fDuration, 0));
    f.needs = info.fRequiredFrame == SkCodec::kNoFrame ? -1 : info.fRequiredFrame;
    f.can_be_below = info.fDisposalMethod != SkCodecAnimation::DisposalMethod::kRestorePrevious;
  }
  return out;
}

bool leads_to(const Frames &frames, int below, int k) {
  const Frame &f = frames.all[size_t(k)];
  return f.needs >= 0 && below >= f.needs && below < k && frames.all[size_t(below)].can_be_below;
}

bool draw_frame(const sk_sp<SkData> &file, const Frames &frames, int k, int below, SkBitmap &b) {
  std::vector<int> steps = {k};
  while (true) {
    const int step = steps.back();
    if (below >= 0 && leads_to(frames, below, step)) break;
    const int needs = frames.all[size_t(step)].needs;
    if (needs < 0) { below = -1; break; }
    steps.push_back(needs);
  }
  std::unique_ptr<SkCodec> codec = frames.is_png ? nullptr : codec_of(file);
  if (!frames.is_png && !codec) return false;
  for (; !steps.empty(); steps.pop_back()) {
    const int step = steps.back();
    if (frames.is_png) {
      if (!draw_png_frame({file->bytes(), file->size()}, frames, step, below, b)) return false;
    } else {
      SkCodec::Options how;
      how.fFrameIndex = step;
      how.fPriorFrame = below < 0 ? SkCodec::kNoFrame : below;
      if (!is_drawn(codec->getPixels(b.pixmap(), &how))) return false;
    }
    below = step;
  }
  return true;
}
