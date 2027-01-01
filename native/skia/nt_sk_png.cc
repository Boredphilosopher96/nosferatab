// PNG files of canvases. libpng with zlib took most of the time of an export, and Chromium has a quicker writer for
// them as well. This one works as the writer of screenshots does (agent/capture/squeeze.blood): it looks for a repeat
// one pixel back, one row up, and where the same 4 bytes were last. That finds nearly all that pages, charts and
// drawings repeat.
#include "nt_sk_png.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

extern "C" {
unsigned long Cr_z_crc32(unsigned long crc, const unsigned char *p, unsigned int n);
unsigned long Cr_z_adler32(unsigned long adler, const unsigned char *p, unsigned int n);
}

namespace {

constexpr size_t kWindow = 32768, kLongest = 258, kLiterals = 286, kDistances = 30, kEnd = 256;
constexpr int kHashBits = 13;
// How many literals and repeats share one pair of codes.
constexpr size_t kTokens = 16384;
// Rows that are filtered at once, in bytes.
constexpr size_t kPart = 128 << 10;

uint32_t four(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
uint64_t eight(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

// Extra bits of a length or a distance follow from how large it is.
constexpr uint32_t log_of(uint32_t v) { return uint32_t(31 - std::countl_zero(v)); }
constexpr uint32_t length_extra(uint32_t len) { return len < 11 || len == kLongest ? 0 : log_of(len - 3) - 2; }
constexpr uint32_t length_code(uint32_t len) {
  if (len < 11) return 254 + len;
  if (len == kLongest) return 285;
  uint32_t e = length_extra(len);
  return 257 + e * 4 + 4 + ((len - 3) >> e & 3);
}
constexpr uint32_t distance_extra(uint32_t back) { return back < 5 ? 0 : log_of(back - 1) - 1; }
constexpr uint32_t distance_code(uint32_t back) {
  if (back < 5) return back - 1;
  uint32_t e = distance_extra(back);
  return e * 2 + 2 + ((back - 1) >> e & 1);
}

struct Code { uint16_t bits; uint16_t size; };

// Huffman codes of at most `limit` bits. A symbol that doesn't occur gets size 0. The bits are mirrored, as deflate
// writes them.
void codes_for(const uint32_t *counts, size_t symbols, size_t limit, Code *codes) {
  std::array<uint64_t, kLiterals> used;
  std::array<uint32_t, kLiterals> a;
  size_t n = 0;
  std::fill_n(codes, symbols, Code{});
  for (size_t s = 0; s < symbols; s++)
    if (counts[s]) used[n++] = uint64_t(counts[s]) << 16 | s;
  if (!n) return;
  std::sort(used.begin(), used.begin() + long(n));
  for (size_t i = 0; i < n; i++) a[i] = uint32_t(used[i] >> 16);
  // Counts, smallest first, become the depths of an optimal tree, deepest first, after Moffat and Katajainen.
  if (n == 1) {
    a[0] = 1;
  } else {
    a[0] += a[1];
    size_t root = 0, leaf = 2;
    for (size_t next = 1; next < n - 1; next++) {
      if (leaf >= n || a[root] < a[leaf]) a[next] = a[root], a[root++] = uint32_t(next); else a[next] = a[leaf++];
      if (leaf >= n || (root < next && a[root] < a[leaf])) a[next] += a[root], a[root++] = uint32_t(next); else a[next] += a[leaf++];
    }
    a[n - 2] = 0;
    for (size_t i = n - 2; i-- > 0;) a[i] = a[a[i]] + 1;
    size_t free = 1, inner = n - 1, next = n;
    for (uint32_t depth = 0; free > 0; depth++) {
      size_t taken = 0;
      while (inner > 0 && a[inner - 1] == depth) taken++, inner--;
      for (; free > taken; free--) a[--next] = depth;
      free = taken * 2;
    }
  }
  std::array<uint32_t, 17> by_size{};
  for (size_t i = 0; i < n; i++) by_size[std::min<size_t>(a[i], limit)]++;
  if (n > 1) {
    // Cutting long codes made too many short ones. Lengthen others until all fit.
    uint32_t room = 1u << limit, total = 0;
    for (size_t k = 1; k <= limit; k++) total += by_size[k] << (limit - k);
    for (; total > room; total--) {
      by_size[limit]--;
      size_t k = limit - 1;
      while (!by_size[k]) k--;
      by_size[k]--;
      by_size[k + 1] += 2;
    }
  }
  size_t next = 0;
  for (size_t k = limit; k > 0; k--)
    for (uint32_t j = 0; j < by_size[k]; j++) codes[used[next++] & 0xffff].size = uint16_t(k);
  std::array<uint32_t, 18> first{};
  for (size_t b = 1; b <= limit; b++) first[b + 1] = (first[b] + by_size[b]) << 1;
  for (size_t s = 0; s < symbols; s++) {
    if (!codes[s].size) continue;
    uint32_t v = first[codes[s].size]++, out = 0;
    for (int i = 0; i < codes[s].size; i++) out |= (v >> i & 1) << (codes[s].size - 1 - i);
    codes[s].bits = uint16_t(out);
  }
}

// Writes bits into memory that has 8 bytes more than it needs.
struct Bits {
  uint8_t *at;
  uint64_t hold = 0;
  uint32_t count = 0;
  void put(uint32_t v, uint32_t n) { hold |= uint64_t(v) << count, count += n; }
  void put(Code c) { put(c.bits, c.size); }
  // Leaves at most 7 bits, so 57 more have room.
  void flush() {
    memcpy(at, &hold, 8);
    at += count >> 3;
    hold >>= count & ~7u;
    count &= 7;
  }
};

class Squeezer {
 public:
  Squeezer(std::vector<uint8_t> &out, size_t pixel, size_t line) : out_(out), pixel_(pixel), line_(line), seen_(size_t(1) << kHashBits), tokens_(kTokens + kStep), size_(out.size()) {}

  // Compresses `raw[from..n]`, of which the first byte is number `base` of all.
  void text(const uint8_t *raw, size_t from, size_t n, size_t base) {
    size_t misses = 0;
    for (size_t i = from; i < n;) {
      if (used_ >= kTokens) block(false);
      size_t len = 0, back = 0;
      if (i + 4 <= n) {
        const uint32_t here = four(raw + i);
        const auto look = [&](size_t distance) {
          if (four(raw + i - distance) != here) return;
          if (size_t l = same(raw + i - distance, raw + i, n - i); l > len) len = l, back = distance;
        };
        if (i >= pixel_) look(pixel_);
        if (len < 32 && line_ <= kWindow && i >= line_) look(line_);
        if (len < 32) {
          // Numbers count from 1, so that 0 is an empty place.
          uint32_t &place = seen_[here * 0x9e3779b1u >> (32 - kHashBits)];
          size_t distance = base + i + 1 - place;
          if (place && distance <= kWindow && distance <= i) look(distance);
          place = uint32_t(base + i + 1);
        }
      }
      if (len >= 4) {
        tokens_[used_++] = uint32_t(len << 16 | back);
        i += len;
        misses = 0;
        continue;
      }
      // Where nothing repeats, look less often.
      const size_t end = std::min(n, i + 1 + std::min(++misses >> 5, kStep - 1));
      while (i < end) tokens_[used_++] = raw[i++];
    }
  }

  void finish() {
    block(true);
    bits_.at = out_.data() + size_;
    bits_.count += 7;
    bits_.flush();
    out_.resize(size_t(bits_.at - out_.data()));
  }

 private:
  static constexpr size_t kStep = 64;

  static size_t same(const uint8_t *a, const uint8_t *b, size_t left) {
    const size_t most = std::min(kLongest, left);
    size_t len = 4;
    for (; len + 8 <= most; len += 8)
      if (uint64_t differs = eight(a + len) ^ eight(b + len)) return len + size_t(std::countr_zero(differs) >> 3);
    while (len < most && a[len] == b[len]) len++;
    return len;
  }

  // Writes the tokens as one block with codes of its own.
  void block(bool is_last) {
    // The most that a token takes is 48 bits.
    if (out_.size() < size_ + used_ * 6 + 1024) out_.resize(std::max(out_.size() + out_.size() / 2, size_ + used_ * 6 + 1024));
    std::array<uint32_t, kLiterals> counts{};
    std::array<uint32_t, kDistances> far{};
    for (size_t i = 0; i < used_; i++) {
      const uint32_t t = tokens_[i];
      if (t < 256) counts[t]++; else counts[length_code(t >> 16)]++, far[distance_code(t & 0xffff)]++;
    }
    counts[kEnd] = 1;
    // Decoders want at least one distance.
    if (std::all_of(far.begin(), far.end(), [](uint32_t c) { return !c; })) far[0] = 1;
    std::array<Code, kLiterals> literals;
    std::array<Code, kDistances> distances;
    codes_for(counts.data(), kLiterals, 15, literals.data());
    codes_for(far.data(), kDistances, 15, distances.data());

    size_t literal_count = kLiterals, distance_count = kDistances;
    while (literal_count > 257 && !literals[literal_count - 1].size) literal_count--;
    while (distance_count > 1 && !distances[distance_count - 1].size) distance_count--;
    std::array<uint8_t, kLiterals + kDistances> sizes;
    for (size_t i = 0; i < literal_count; i++) sizes[i] = uint8_t(literals[i].size);
    for (size_t i = 0; i < distance_count; i++) sizes[literal_count + i] = uint8_t(distances[i].size);
    // Runs of the same size: a symbol, and how often for those that take a number.
    struct Run { uint8_t symbol, times; };
    std::array<Run, kLiterals + kDistances> runs;
    size_t run_count = 0;
    std::array<uint32_t, 19> run_uses{};
    const auto add = [&](size_t symbol, size_t times) { runs[run_count++] = {uint8_t(symbol), uint8_t(times)}, run_uses[symbol]++; };
    for (size_t i = 0, all = literal_count + distance_count; i < all;) {
      const uint8_t size = sizes[i];
      size_t left = 1;
      while (i + left < all && sizes[i + left] == size) left++;
      i += left;
      if (size) add(size, 0), left--;
      while (left) {
        const size_t take = left < 3 ? 1 : std::min<size_t>(left, size ? 6 : 138);
        add(left < 3 ? size : size ? 16 : take < 11 ? 17 : 18, take);
        left -= take;
      }
    }
    std::array<Code, 19> run_codes;
    codes_for(run_uses.data(), 19, 7, run_codes.data());
    static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    size_t kept = 19;
    while (kept > 4 && !run_codes[kOrder[kept - 1]].size) kept--;

    Bits b = bits_;
    b.at = out_.data() + size_;
    b.put(is_last ? 5 : 4, 3);
    b.put(uint32_t(literal_count - 257), 5);
    b.put(uint32_t(distance_count - 1), 5);
    b.put(uint32_t(kept - 4), 4);
    b.flush();
    for (size_t k = 0; k < kept; k++) b.put(run_codes[kOrder[k]].size, 3), b.flush();
    for (size_t i = 0; i < run_count; i++) {
      const Run r = runs[i];
      b.put(run_codes[r.symbol]);
      if (r.symbol == 16) b.put(r.times - 3u, 2);
      if (r.symbol == 17) b.put(r.times - 3u, 3);
      if (r.symbol == 18) b.put(r.times - 11u, 7);
      b.flush();
    }
    for (size_t i = 0; i < used_;) {
      const uint32_t t = tokens_[i++];
      if (t < 256) {
        b.put(literals[t]);
        // Three literals fit between two looks at the memory.
        if (i < used_ && tokens_[i] < 256) b.put(literals[tokens_[i++]]);
        if (i < used_ && tokens_[i] < 256) b.put(literals[tokens_[i++]]);
      } else {
        const uint32_t len = t >> 16, back = t & 0xffff, le = length_extra(len), de = distance_extra(back);
        b.put(literals[length_code(len)]);
        b.put((len - 3) & ((1u << le) - 1), le);
        b.put(distances[distance_code(back)]);
        b.put((back - 1) & ((1u << de) - 1), de);
      }
      b.flush();
    }
    b.put(literals[kEnd]);
    b.flush();
    bits_ = b;
    size_ = size_t(b.at - out_.data());
    used_ = 0;
  }

  std::vector<uint8_t> &out_;
  const size_t pixel_, line_;
  std::vector<uint32_t> seen_;    // where the same 4 bytes were last, by their hash
  std::vector<uint32_t> tokens_;  // a literal, or a length above 16 bits of distance
  size_t used_ = 0;
  size_t size_;  // the bytes of `out_` that are written
  Bits bits_{};
};

void put_number(std::vector<uint8_t> &out, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(v >> shift));
}
// `at` is where the chunk's length stands.
void end_chunk(std::vector<uint8_t> &out, size_t at) {
  const size_t len = out.size() - at - 8;
  for (size_t i = 0; i < 4; i++) out[at + i] = uint8_t(len >> (24 - 8 * i));
  put_number(out, uint32_t(Cr_z_crc32(0, out.data() + at + 4, unsigned(len + 4))));
}
void put_chunk(std::vector<uint8_t> &out, const char *name, std::initializer_list<uint8_t> data) {
  const size_t at = out.size();
  out.resize(at + 4);
  out.insert(out.end(), name, name + 4);
  out.insert(out.end(), data);
  end_chunk(out, at);
}

// Whether at least half of the pixels are as their left or upper neighbor. Repeats of these take less than what any
// filter leaves.
bool is_flat(const uint8_t *row, const uint8_t *above, size_t bytes) {
  uint32_t same = 0;
  for (size_t i = 4; i < bytes; i += 4) same += uint32_t(four(row + i) == four(row + i - 4)) | uint32_t(four(row + i) == four(above + i));
  return same * 2 >= bytes / 4 - 1;
}

uint8_t paeth(int a, int b, int c) {
  const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
  return uint8_t(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

// Takes the filter that leaves the smallest numbers, of those that look at the left, the upper, or both neighbors.
void filter(const uint8_t *row, const uint8_t *above, size_t pixel, size_t bytes, uint8_t *out) {
  uint32_t costs[3] = {};
  const auto size = [](uint8_t v) { return uint32_t(std::min<uint8_t>(v, uint8_t(-v))); };
  // A fourth of the row tells enough.
  for (size_t from = pixel; from + 16 <= bytes; from += 64)
    for (size_t i = from; i < from + 16; i++) {
      costs[0] += size(uint8_t(row[i] - row[i - pixel]));
      costs[1] += size(uint8_t(row[i] - above[i]));
      costs[2] += size(uint8_t(row[i] - paeth(row[i - pixel], above[i], above[i - pixel])));
    }
  if (costs[2] < costs[0] && costs[2] < costs[1]) {
    *out++ = 4;
    for (size_t i = 0; i < pixel; i++) out[i] = uint8_t(row[i] - above[i]);
    for (size_t i = pixel; i < bytes; i++) out[i] = uint8_t(row[i] - paeth(row[i - pixel], above[i], above[i - pixel]));
  } else if (costs[1] < costs[0]) {
    *out++ = 2;
    for (size_t i = 0; i < bytes; i++) out[i] = uint8_t(row[i] - above[i]);
  } else {
    *out++ = 1;
    memcpy(out, row, pixel);
    for (size_t i = pixel; i < bytes; i++) out[i] = uint8_t(row[i] - row[i - pixel]);
  }
}

}  // namespace

bool nt_sk_png_of(const SkPixmap &px, std::vector<uint8_t> &out) {
  const uint32_t w = uint32_t(px.width()), h = uint32_t(px.height());
  if (px.colorType() != kRGBA_8888_SkColorType || !w || !h || (px.colorSpace() && !px.colorSpace()->isSRGB())) return false;
  const bool opaque = px.alphaType() == kOpaque_SkAlphaType;
  const size_t pixel = opaque ? 3 : 4, bytes = w * pixel, line = bytes + 1;
  static constexpr uint8_t kStart[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  out.assign(std::begin(kStart), std::end(kStart));
  const auto byte = [](uint32_t v, int shift) { return uint8_t(v >> shift); };
  put_chunk(out, "IHDR", {byte(w, 24), byte(w, 16), byte(w, 8), byte(w, 0), byte(h, 24), byte(h, 16), byte(h, 8), byte(h, 0), 8, uint8_t(opaque ? 2 : 6), 0, 0, 0});
  if (px.colorSpace()) put_chunk(out, "sRGB", {0});
  const size_t idat = out.size();
  out.resize(idat + 4);
  out.insert(out.end(), {'I', 'D', 'A', 'T', 0x78, 0x01});

  const SkImageInfo plain = SkImageInfo::Make(int(w), 1, kRGBA_8888_SkColorType, opaque ? kOpaque_SkAlphaType : kUnpremul_SkAlphaType, px.refColorSpace());
  const size_t wide = size_t(w) * 4;
  std::vector<uint8_t> colors(wide * 2), thin(opaque ? bytes * 2 : 0);
  uint8_t *row = colors.data(), *above = row + wide;
  // What was compressed last and rows that come next. Repeats reach back over the first.
  const size_t rows = std::max<size_t>(kPart / line, 1);
  std::vector<uint8_t> raw(kWindow + rows * line);
  size_t kept = 0, base = 0;
  // Without memory they only look at what the processor can do.
  Cr_z_crc32(0, nullptr, 0);
  unsigned long adler = Cr_z_adler32(0, nullptr, 0);
  Squeezer s(out, pixel, line);
  for (uint32_t y = 0; y < h;) {
    size_t end = kept;
    for (size_t k = 0; k < rows && y < h; k++, y++, end += line) {
      std::swap(row, above);
      if (!px.readPixels(plain, row, wide, 0, int(y))) return false;
      const uint8_t *samples = row, *samples_above = above;
      if (opaque) {
        uint8_t *to = thin.data() + (y & 1) * bytes;
        for (size_t i = 0; i < w; i++) memcpy(to + i * 3, row + i * 4, 3);
        samples = to, samples_above = thin.data() + (~y & 1) * bytes;
      }
      uint8_t *to = raw.data() + end;
      if (y && !is_flat(row, above, wide)) {
        filter(samples, samples_above, pixel, bytes, to);
      } else {
        *to = 0;
        memcpy(to + 1, samples, bytes);
      }
    }
    adler = Cr_z_adler32(adler, raw.data() + kept, unsigned(end - kept));
    s.text(raw.data(), kept, end, base);
    const size_t keep = std::min(end, kWindow);
    memmove(raw.data(), raw.data() + end - keep, keep);
    base += end - keep;
    kept = keep;
  }
  s.finish();
  put_number(out, uint32_t(adler));
  end_chunk(out, idat);
  put_chunk(out, "IEND", {});
  return true;
}
