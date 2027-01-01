// Where the text of long scripts is. Blink keeps it outside V8's heap too, and compresses it when nobody has
// used it for a while (platform/bindings/parkable_string.cc). Here the UTF-8 that came from the network stays,
// once for all pages, workers and threads. V8 reads plain ASCII as it is. For anything else it gets Latin-1 or, for
// a single character beyond that, two bytes for each character, which go again when V8 has stopped reading.
//
// A development server ends each script with its source map, as a comment of one long line that is often three
// quarters of the file. V8 would scan it and copy it twice, so it only hears its address.
#include <mutex>
#include <random>

#include "nt_v8_internal.h"

// Bytes that are here once, whoever has them. Never written to.
struct Shared {
  char *bytes;
  size_t len;
  uint64_t key;
  bool is_ascii;
  // What scripts know of them, whole and without a source map.
  mutable std::weak_ptr<const SharedText> known[2];
  mutable bool is_whole = false;  // it was searched and has no source map

  std::string_view view() const { return {bytes, len}; }
  Shared(std::string_view s, uint64_t k, bool a) : bytes(static_cast<char *>(malloc(s.size()))), len(s.size()), key(k), is_ascii(a) {
    if (!bytes) abort();
    memcpy(bytes, s.data(), len);
  }
  ~Shared() { free(bytes); }
  Shared(const Shared &) = delete;
};

namespace {
// So long nobody has read it. The next click in an app often runs functions that were never compiled, and getting the
// text of a bundle of 8 MB again takes 5 ms, so a pause between two commands must not count.
constexpr uint64_t kUnused = 4'000'000'000;

std::mutex g_texts_lock;
std::unordered_multimap<uint64_t, std::weak_ptr<const Shared>> &texts() {
  static auto *all = new std::unordered_multimap<uint64_t, std::weak_ptr<const Shared>>;
  return *all;
}
uint64_t load64(const char *p) { uint64_t v; memcpy(&v, p, 8); return v; }
// Pages choose the texts, so the numbers here must not be known to them.
uint64_t digest(std::string_view s, bool *is_ascii) {
  static const uint64_t seed = std::random_device{}() * 0x9e3779b97f4a7c15u ^ std::random_device{}();
  uint64_t a = seed, b = ~seed, seen = 0;
  auto mix = [](uint64_t &a, uint64_t &b, uint64_t x, uint64_t y) {
    unsigned __int128 m = static_cast<unsigned __int128>(x ^ a) * ((y ^ b) | 1);
    a = uint64_t(m) + 0xa0761d6478bd642fu;
    b ^= uint64_t(m >> 64);
  };
  size_t i = 0;
  // Four at a time that don't wait for each other: each page reads all of its megabytes here.
  if (s.size() >= 256) {
    uint64_t as[4], bs[4];
    for (int k = 0; k < 4; k++) { as[k] = seed + k * 0xe7037ed1a0b428dbu; bs[k] = ~as[k]; }
    for (; i + 64 <= s.size(); i += 64) {
      for (int k = 0; k < 4; k++) {
        uint64_t x = load64(s.data() + i + 16 * k), y = load64(s.data() + i + 16 * k + 8);
        seen |= x | y;
        mix(as[k], bs[k], x, y);
      }
    }
    for (int k = 0; k < 4; k++) mix(a, b, as[k], bs[k]);
  }
  for (; i + 16 <= s.size(); i += 16) {
    uint64_t x = load64(s.data() + i), y = load64(s.data() + i + 8);
    seen |= x | y;
    mix(a, b, x, y);
  }
  for (; i < s.size(); i++) { seen |= uint64_t(uint8_t(s[i])); a = (a ^ uint8_t(s[i])) * 0xe7037ed1a0b428dbu; }
  *is_ascii = !(seen & 0x8080808080808080u);
  return a ^ b ^ s.size();
}
std::shared_ptr<const Shared> share(std::string_view text) {
  bool is_ascii;
  uint64_t key = digest(text, &is_ascii);
  std::vector<std::shared_ptr<const Shared>> seen;  // goes after the lock, which its end may take
  auto find = [&]() -> std::shared_ptr<const Shared> {
    auto [i, end] = texts().equal_range(key);
    for (; i != end; ++i) {
      auto known = i->second.lock();
      if (!known) continue;
      if (known->view() == text) return known;
      seen.push_back(std::move(known));
    }
    return nullptr;
  };
  {
    std::lock_guard<std::mutex> l(g_texts_lock);
    if (auto known = find()) return known;
  }
  auto made = std::shared_ptr<const Shared>(new Shared(text, key, is_ascii), [](const Shared *t) {
    {
      std::lock_guard<std::mutex> l(g_texts_lock);
      auto [i, end] = texts().equal_range(t->key);
      while (i != end) i = i->second.expired() ? texts().erase(i) : std::next(i);
    }
    delete t;
  });
  std::shared_ptr<const Shared> other;
  std::lock_guard<std::mutex> l(g_texts_lock);
  // Another thread may have come first.
  if ((other = find())) return other;
  texts().emplace(key, made);
  return made;
}
// Reads one character. The text is valid UTF-8, see units_of.
inline uint32_t next(const uint8_t *&p) {
  uint32_t c = *p++;
  if (c < 0x80) return c;
  if (c < 0xe0) return (c & 0x1f) << 6 | (*p++ & 0x3f);
  if (c < 0xf0) { c = (c & 0xf) << 12 | (p[0] & 0x3fu) << 6 | (p[1] & 0x3fu); p += 2; return c; }
  c = (c & 7) << 18 | (p[0] & 0x3fu) << 12 | (p[1] & 0x3fu) << 6 | (p[2] & 0x3fu);
  p += 3;
  return c;
}
// How many UTF-16 units the text has, or 0 if it is no valid UTF-8, which V8 has to repair.
size_t units_of(std::string_view s, bool *is_latin) {
  const uint8_t *p = reinterpret_cast<const uint8_t *>(s.data()), *end = p + s.size();
  size_t n = 0;
  uint32_t most = 0;
  while (p < end) {
    if (end - p >= 8 && !(load64(reinterpret_cast<const char *>(p)) & 0x8080808080808080u)) { p += 8; n += 8; continue; }
    uint32_t c = *p;
    int more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : -1;
    if (more < 0 || end - p <= more) return 0;
    for (int i = 1; i <= more; i++) if ((p[i] & 0xc0) != 0x80) return 0;
    c = next(p);
    if ((more == 2 && (c < 0x800 || (c >= 0xd800 && c < 0xe000))) || (more == 3 && (c < 0x10000 || c > 0x10ffff))) return 0;
    most = std::max(most, c);
    n += c >= 0x10000 ? 2 : 1;
  }
  *is_latin = most < 0x100;
  return n;
}
template <class T>
void widen(std::string_view s, T *out) {
  const uint8_t *p = reinterpret_cast<const uint8_t *>(s.data()), *end = p + s.size();
  while (p < end) {
    if (end - p >= 8 && !(load64(reinterpret_cast<const char *>(p)) & 0x8080808080808080u)) {
      for (int i = 0; i < 8; i++) out[i] = T(p[i]);
      p += 8;
      out += 8;
      continue;
    }
    uint32_t c = next(p);
    if (c >= 0x10000) { *out++ = T(0xd800 + ((c - 0x10000) >> 10)); c = 0xdc00 + ((c - 0x10000) & 0x3ff); }
    *out++ = T(c);
  }
}

// A piece that is ASCII.
class Plain final : public v8::String::ExternalOneByteStringResource {
 public:
  Plain(std::shared_ptr<const SharedText> text, size_t from, size_t len) : text_(std::move(text)), from_(from), len_(len) {}
  const char *data() const override { return text_->bytes.data() + from_; }
  size_t length() const override { return len_; }

 private:
  std::shared_ptr<const SharedText> text_;
  size_t from_, len_;
};
constexpr std::string_view kMap = "//# sourceMappingURL=";
}  // namespace

bool nt_line_of(std::string_view text, LineMarks *marks, size_t position, int *line, int *column) {
  constexpr size_t kBlock = 4096, kMark = 4 * kBlock;
  if (marks->is_odd) return false;
  const auto *s = reinterpret_cast<const uint8_t *>(text.data());
  size_t at = 0, units = 0, lines = 0, begin = 0;  // `begin` is where the line does
  // Goes on from the last place noted before the position.
  auto after = std::partition_point(marks->all.begin(), marks->all.end(), [&](const LineMark &m) { return m.units <= position; });
  if (after != marks->all.begin()) {
    const LineMark &m = after[-1];
    at = m.at, units = m.units, lines = m.lines, begin = m.begin;
  }
  // Simple loops, which the compiler turns into vectors. A block at a time until the one with the position.
  while (at + kBlock + 2 <= text.size()) {
    uint32_t n = 0, ends = 0;
    uint8_t odd = 0;
    for (size_t i = at; i < at + kBlock; i++) {
      n += uint32_t((s[i] & 0xc0) != 0x80) + uint32_t(s[i] >= 0xf0);
      ends += s[i] == '\n';
      odd |= uint8_t((s[i] == '\r') | ((s[i] == 0xe2) & (s[i + 1] == 0x80) & ((s[i + 2] & 0xfe) == 0xa8)));
    }
    if (odd) {
      marks->is_odd = true;
      return false;
    }
    if (units + n > position) break;
    if (ends) {
      size_t last = at + kBlock - 1, after = 0;
      for (; s[last] != '\n'; last--) after += size_t((s[last] & 0xc0) != 0x80) + size_t(s[last] >= 0xf0);
      begin = units + n - after;
      lines += ends;
    }
    units += n;
    at += kBlock;
    if (at % kMark == 0 && (marks->all.empty() || marks->all.back().at < at)) marks->all.push_back({at, units, lines, begin});
  }
  for (; at < text.size() && units < position; at++) {
    if (s[at] == '\r' || (s[at] == 0xe2 && at + 2 < text.size() && s[at + 1] == 0x80 && (s[at + 2] & 0xfe) == 0xa8)) return false;
    units += size_t((s[at] & 0xc0) != 0x80) + size_t(s[at] >= 0xf0);
    if (s[at] == '\n') lines++, begin = units;
  }
  if (units != position) return false;
  *line = int(lines) + 1;
  *column = int(position - begin) + 1;
  return true;
}
size_t nt_code_length(const uint8_t *s, size_t len) {
  size_t end = len;
  while (end && (s[end - 1] == '\n' || s[end - 1] == '\r')) end--;
  size_t at = end;
  // By blocks, as the last line can be all of a bundle: 2.8 ms for 4 MB otherwise.
  for (; at >= 256; at -= 256) {
    uint8_t hit = 0;
    for (size_t i = at - 256; i < at; i++) hit |= s[i] == '\n';
    if (hit) break;
  }
  while (at && s[at - 1] != '\n') at--;
  if (end - at < 1024 || memcmp(s + at, kMap.data(), kMap.size())) return len;
  // Only where all of the line is the address, whatever comes before it: nothing here ends a text or a comment.
  uint8_t odd = 0;
  for (size_t i = at + kMap.size(); i < end; i++) {
    uint8_t c = s[i];
    odd |= uint8_t((c <= ' ') | (c >= 0x7f) | (c == '"') | (c == '\'') | (c == '`') | (c == '*') | (c == '\\'));
  }
  return odd ? len : at;
}

// The text as V8 wants to have it, for one isolate. Only the isolate's own thread lets go of it, while no script
// runs. Other threads of V8 that read it hold the lock meanwhile.
class Widened {
 public:
  Widened(nt_v8_rt *rt, std::shared_ptr<const SharedText> text, size_t unit) : text_(std::move(text)), unit_(unit), rt_(rt) { rt->widened.push_back(this); }
  ~Widened() {
    if (rt_) std::erase(rt_->widened, this);
    free(wide_.load(std::memory_order_relaxed));
  }
  const void *get() const {
    // Reading the clock here would cost more than the rest.
    if (!is_used_.load(std::memory_order_relaxed)) is_used_.store(true, std::memory_order_relaxed);
    if (const void *p = wide_.load(std::memory_order_acquire)) return p;
    std::lock_guard<std::mutex> l(lock_);
    void *p = wide_.load(std::memory_order_relaxed);
    if (p) return p;
    p = malloc(text_->units * unit_);
    if (!p) abort();
    std::string_view code(text_->bytes.data(), text_->code);
    if (unit_ == 1) widen(code, static_cast<uint8_t *>(p));
    else widen(code, static_cast<uint16_t *>(p));
    wide_.store(p, std::memory_order_release);
    return p;
  }
  void hold() const { std::lock_guard<std::mutex> l(lock_); holds_++; }
  void let_go() const { std::lock_guard<std::mutex> l(lock_); holds_--; }
  void park(uint64_t now) {
    if (!wide_.load(std::memory_order_relaxed)) return;
    if (is_used_.exchange(false, std::memory_order_relaxed)) { seen_ = now; return; }
    if (now < seen_ + kUnused) return;
    std::lock_guard<std::mutex> l(lock_);
    if (!holds_) free(wide_.exchange(nullptr, std::memory_order_relaxed));
  }
  size_t length() const { return text_->units; }
  void leave() { rt_ = nullptr; }

 private:
  std::shared_ptr<const SharedText> text_;
  size_t unit_;
  nt_v8_rt *rt_;
  mutable std::mutex lock_;
  mutable int holds_ = 0;
  mutable std::atomic<void *> wide_{nullptr};
  mutable std::atomic<bool> is_used_{false};
  uint64_t seen_ = 0;  // when it was last found used
};

namespace {
template <class Base, class Char>
class Parked final : public Base {
 public:
  Parked(nt_v8_rt *rt, std::shared_ptr<const SharedText> text) : text_(rt, std::move(text), sizeof(Char)) {}
  const Char *data() const override { return static_cast<const Char *>(text_.get()); }
  size_t length() const override { return text_.length(); }
  bool IsCacheable() const override { return false; }

 protected:
  void Lock() const override { text_.hold(); }
  void Unlock() const override { text_.let_go(); }

 private:
  Widened text_;
};
}  // namespace

static std::shared_ptr<const SharedText> text_of(nt_v8_rt *rt, std::shared_ptr<const Shared> all) {
  std::string_view text = all->view();
  size_t len = text.size();
  bool wants_all = rt->shows_sources || nt_recording();
  {
    std::lock_guard<std::mutex> l(g_texts_lock);
    if (auto t = all->known[wants_all || all->is_whole].lock()) return t;
  }
  size_t code = wants_all ? len : nt_code_length(reinterpret_cast<const uint8_t *>(text.data()), len);
  auto &known = all->known[code == len];
  {
    std::lock_guard<std::mutex> l(g_texts_lock);
    if (!wants_all && code == len) all->is_whole = true;
    if (auto t = known.lock()) return t;
  }
  bool is_latin = true;
  size_t units = all->is_ascii ? code : units_of(text.substr(0, code), &is_latin);
  if (!units) return nullptr;
  // Where the address of the source map ends, which can be megabytes away.
  size_t end = code == len ? len : text.find_first_of("\r\n", code + kMap.size());
  auto made = std::make_shared<const SharedText>(all, all->view(), code, std::min(end, len), units, all->is_ascii, is_latin);
  std::lock_guard<std::mutex> l(g_texts_lock);
  if (auto t = known.lock()) return t;
  known = made;
  return made;
}
std::shared_ptr<const SharedText> nt_share_text(nt_v8_rt *rt, const uint8_t *s, size_t len) {
  if (len < kShareText || len > size_t(v8::String::kMaxLength)) return nullptr;
  return text_of(rt, share({reinterpret_cast<const char *>(s), len}));
}
std::shared_ptr<const SharedText> nt_kept_text(nt_v8_rt *rt, uint64_t name) {
  auto &all = *reinterpret_cast<const std::shared_ptr<const Shared> *>(name);
  if (all->len < kShareText || all->len > size_t(v8::String::kMaxLength) || all->view().starts_with("\xef\xbb\xbf")) return nullptr;
  return text_of(rt, all);
}
extern "C" int32_t nt_v8_text_is_plain(nt_v8_rt *rt, uint64_t name) { return nt_kept_text(rt, name) != nullptr; }
extern "C" uint64_t nt_v8_text_size(uint64_t name) { return (*reinterpret_cast<const std::shared_ptr<const Shared> *>(name))->len; }
extern "C" uint64_t nt_v8_text_keep(const uint8_t *bytes, size_t len) {
  return reinterpret_cast<uintptr_t>(new std::shared_ptr<const Shared>(share({reinterpret_cast<const char *>(bytes), len})));
}
extern "C" void nt_v8_text_read(uint64_t name, uint8_t *out, size_t cap) {
  auto &t = *reinterpret_cast<const std::shared_ptr<const Shared> *>(name);
  memcpy(out, t->bytes, std::min(cap, t->len));
}
extern "C" void nt_v8_text_drop(uint64_t name) { delete reinterpret_cast<const std::shared_ptr<const Shared> *>(name); }
v8::MaybeLocal<v8::String> nt_source(nt_v8_rt *rt, const std::shared_ptr<const SharedText> &text, const uint8_t *s, size_t len) {
  if (!text) return nt_str(rt->iso, s, len);
  if (text->is_ascii) {
    auto *r = new Plain(text, 0, text->code);
    v8::MaybeLocal<v8::String> made = v8::String::NewExternalOneByte(rt->iso, r);
    if (made.IsEmpty()) delete r;
    return made;
  }
  if (text->is_latin) {
    auto *r = new Parked<v8::String::ExternalOneByteStringResource, char>(rt, text);
    v8::MaybeLocal<v8::String> made = v8::String::NewExternalOneByte(rt->iso, r);
    if (made.IsEmpty()) delete r;
    return made;
  }
  auto *r = new Parked<v8::String::ExternalStringResource, uint16_t>(rt, text);
  v8::MaybeLocal<v8::String> made = v8::String::NewExternalTwoByte(rt->iso, r);
  if (made.IsEmpty()) delete r;
  return made;
}

Local<Value> nt_source_map(nt_v8_rt *rt, const std::shared_ptr<const SharedText> &text) {
  if (!text || text->code == text->bytes.size()) return {};
  size_t from = text->code + kMap.size();
  auto *r = new Plain(text, from, text->map_end - from);
  Local<v8::String> made;
  if (!v8::String::NewExternalOneByte(rt->iso, r).ToLocal(&made)) delete r;
  return made;
}

// V8 drops its strings only with the isolate, after the runtime.
void nt_sources_end(nt_v8_rt *rt) {
  for (Widened *w : rt->widened) w->leave();
}
extern "C" void nt_v8_park(nt_v8_rt *rt, uint64_t now) {
  if (!rt->iso || rt->frame) return;
  for (Widened *w : rt->widened) w->park(now);
}
