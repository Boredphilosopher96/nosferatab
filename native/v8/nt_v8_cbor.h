// The messages of V8's inspector between JSON, which drivers speak, and the CBOR that V8 turns them
// into. V8's own conversion takes half of a small Runtime.evaluate, and aborts at 300 nested values.
// Both directions write the same bytes as V8's json.cc and cbor.cc in inspector_protocol/crdtp.
#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace nt_cbor {

// A map or an array begins with its size in bytes: d8 18 5a, 32 bits, then bf or 9f, and ends with ff.
constexpr uint8_t kEnvelope = 0xd8, kTag = 0x18, kSize = 0x5a, kMap = 0xbf, kArray = 0x9f, kEnd = 0xff;
enum Major : uint8_t { kPositive, kNegative, kUtf16, kText };

// Reads the JSON that programs write. It gives up on everything rare, such as fractions, comments,
// characters beyond ASCII and mistakes, and V8 then reads the message by itself.
class Reader {
 public:
  Reader(const uint8_t *s, size_t n, std::string &out) : p_(s), end_(s + n), out_(out) {}
  bool all() {
    space();
    if (p_ == end_ || *p_ != '{' || !value(0)) return false;
    space();
    return p_ == end_;
  }

 private:
  static constexpr int kDeepest = 64;

  void space() { while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) p_++; }
  bool take(char c) {
    space();
    if (p_ == end_ || *p_ != uint8_t(c)) return false;
    p_++;
    return true;
  }
  bool word(const char *w, size_t n, uint8_t code) {
    if (size_t(end_ - p_) < n || memcmp(p_, w, n)) return false;
    p_ += n;
    out_ += char(code);
    return true;
  }
  void head(Major major, uint32_t n) {
    char type = char(major << 5);
    if (n < 24) { out_ += char(type | char(n)); return; }
    int bytes = n < 256 ? 1 : n < 65536 ? 2 : 4;
    out_ += char(type | (bytes == 1 ? 24 : bytes == 2 ? 25 : 26));
    while (bytes--) out_ += char(n >> (8 * bytes));
  }
  bool number() {
    bool minus = *p_ == '-';
    if (minus) p_++;
    const uint8_t *from = p_;
    uint32_t n = 0;
    while (p_ < end_ && *p_ >= '0' && *p_ <= '9' && p_ - from < 10) n = n * 10 + (*p_++ - '0');
    size_t digits = size_t(p_ - from);
    // Nine digits always fit.
    if (!digits || digits > 9 || (digits > 1 && *from == '0') || (minus && !n)) return false;
    if (p_ < end_ && (*p_ == '.' || *p_ == 'e' || *p_ == 'E')) return false;
    head(minus ? kNegative : kPositive, minus ? n - 1 : n);
    return true;
  }
  bool text() {
    const uint8_t *from = ++p_;
    size_t escapes = 0;
    for (;; p_++) {
      if (p_ == end_ || *p_ >= 0x80) return false;
      if (*p_ == '"') break;
      if (*p_ != '\\') continue;
      if (++p_ == end_ || !plain(*p_)) return false;
      escapes++;
    }
    size_t n = size_t(p_ - from) - escapes;
    if (n > UINT32_MAX) return false;
    head(kText, uint32_t(n));
    if (!escapes) out_.append(reinterpret_cast<const char *>(from), n);
    else for (; from < p_; from++) out_ += *from == '\\' ? plain(*++from) : char(*from);
    p_++;
    return true;
  }
  // What a character after a backslash stands for, or 0 for those that V8 must read.
  static char plain(uint8_t c) {
    switch (c) {
      case '"': case '\\': case '/': return char(c);
      case 'n': return '\n';
      case 't': return '\t';
      case 'r': return '\r';
      case 'b': return '\b';
      case 'f': return '\f';
      default: return 0;
    }
  }
  bool value(int depth) {
    space();
    if (p_ == end_) return false;
    switch (*p_) {
      case '"': return text();
      case 't': return word("true", 4, 0xf5);
      case 'f': return word("false", 5, 0xf4);
      case 'n': return word("null", 4, 0xf6);
      case '{': case '[': break;
      default: return (*p_ == '-' || (*p_ >= '0' && *p_ <= '9')) && number();
    }
    if (depth == kDeepest) return false;
    bool map = *p_++ == '{';
    const char start[] = {char(kEnvelope), char(kTag), char(kSize), 0, 0, 0, 0, char(map ? kMap : kArray)};
    out_.append(start, sizeof start);
    size_t from = out_.size() - 1;
    char close = map ? '}' : ']';
    if (!take(close)) {
      do {
        space();
        if (map && (p_ == end_ || *p_ != '"' || !text() || !take(':'))) return false;
        if (!value(depth + 1)) return false;
      } while (take(','));
      if (!take(close)) return false;
    }
    out_ += char(kEnd);
    size_t size = out_.size() - from;
    if (size > UINT32_MAX) return false;
    for (int i = 0; i < 4; i++) out_[from - 1 - size_t(i)] = char(size >> (8 * i));
    return true;
  }

  const uint8_t *p_, *end_;
  std::string &out_;
};

// Writes all that V8 can say, however deep its values are.
class Writer {
 public:
  Writer(const uint8_t *s, size_t n, std::string &out) : p_(s), end_(s + n), out_(out) {}
  bool all() {
    do {
      if (p_ == end_) return false;
      uint8_t c = *p_++;
      if (c == kEnd) {
        if (open_.empty()) return false;
        out_ += open_.back() == kInArray ? ']' : '}';
        open_.pop_back();
        first_ = false;
        continue;
      }
      if (c == kEnvelope) {
        if (p_ < end_ && *p_ == kTag) p_++;
        if (end_ - p_ < 6 || *p_ != kSize) return false;
        p_ += 5;
        c = *p_++;
        if (c != kMap && c != kArray) return false;
      }
      separate();
      if (c == kMap || c == kArray) {
        out_ += c == kMap ? '{' : '[';
        open_ += c == kMap ? kAtKey : kInArray;
        first_ = true;
        continue;
      }
      if (!scalar(c)) return false;
    } while (!open_.empty());
    return p_ == end_;
  }

 private:
  static constexpr char kInArray = 0, kAtKey = 1, kAtValue = 2;

  void separate() {
    if (open_.empty()) return;
    char &in = open_.back();
    if (in == kAtValue) out_ += ':';
    else if (!first_) out_ += ',';
    if (in != kInArray) in = in == kAtKey ? kAtValue : kAtKey;
    first_ = false;
  }
  bool scalar(uint8_t c) {
    if (c == 0xf4) { out_ += "false"; return true; }
    if (c == 0xf5) { out_ += "true"; return true; }
    if (c == 0xf6) { out_ += "null"; return true; }
    uint64_t n = c & 31;
    if (n >= 24) {
      if (n > 27) return false;
      size_t bytes = size_t(1) << (n - 24);
      if (size_t(end_ - p_) < bytes) return false;
      for (n = 0; bytes--;) n = n << 8 | *p_++;
    }
    if (c == 0xfb) { real(n); return true; }
    if (c >> 5 == kPositive && n <= INT32_MAX) { whole(int64_t(n)); return true; }
    if (c >> 5 == kNegative && n <= INT32_MAX) { whole(-int64_t(n) - 1); return true; }
    if ((c >> 5 != kText && c >> 5 != kUtf16) || n > size_t(end_ - p_)) return false;
    const uint8_t *stop = p_ + n;
    out_ += '"';
    if (c >> 5 == kUtf16) {
      if (n & 1) return false;
      for (; p_ < stop; p_ += 2) unit(uint32_t(p_[0] | p_[1] << 8));
    } else {
      while (p_ < stop) {
        const uint8_t *from = p_;
        while (p_ < stop && is_plain(*p_)) p_++;
        out_.append(reinterpret_cast<const char *>(from), size_t(p_ - from));
        if (p_ < stop && !utf8(stop)) return false;
      }
    }
    out_ += '"';
    return true;
  }
  static bool is_plain(uint32_t c) { return c >= 32 && c <= 127 && c != '"' && c != '\\'; }
  // One character that isn't plain.
  bool utf8(const uint8_t *stop) {
    uint32_t c = *p_++;
    if (c < 0x80) { unit(c); return true; }
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
    if (c < 0xc0 || c >= 0xf8 || stop - p_ < more) return false;
    c &= 0x3fu >> more;
    while (more--) c = c << 6 | (*p_++ & 63);
    if (c >= 0x10000) {
      unit(0xd800 + ((c - 0x10000) >> 10));
      c = 0xdc00 + (c & 0x3ff);
    }
    unit(c);
    return true;
  }
  void unit(uint32_t c) {
    if (is_plain(c)) { out_ += char(c); return; }
    out_ += '\\';
    switch (c) {
      case '"': case '\\': out_ += char(c); return;
      case '\n': out_ += 'n'; return;
      case '\r': out_ += 'r'; return;
      case '\t': out_ += 't'; return;
      case '\b': out_ += 'b'; return;
      case '\f': out_ += 'f'; return;
    }
    out_ += 'u';
    for (int s = 12; s >= 0; s -= 4) out_ += "0123456789abcdef"[c >> s & 15];
  }
  void whole(int64_t v) {
    char text[24];
    out_.append(text, std::to_chars(text, text + sizeof text, v).ptr);
  }
  // As JavaScript writes it. A whole number beyond 64 bits gets a fraction, so that it's read as a double.
  void real(uint64_t bits) {
    double v;
    memcpy(&v, &bits, sizeof v);
    if (!std::isfinite(v)) { out_ += "null"; return; }
    if (v < 0x1p63 && v >= -0x1p63 && std::floor(v) == v) return whole(int64_t(v));
    // Such as 1.25e-07. The first digit then moves to the others.
    char text[32];
    char *stop = std::to_chars(text, text + sizeof text, std::fabs(v), std::chars_format::scientific).ptr, *e = stop;
    while (*--e != 'e') {}
    int point = 0;
    for (char *d = e + 2; d < stop; d++) point = point * 10 + (*d - '0');
    point = (e[1] == '-' ? -point : point) + 1;
    const char *digits = text;
    if (e > text + 1) { text[1] = text[0]; digits = text + 1; }
    int count = int(e - digits);
    if (v < 0) out_ += '-';
    if (point > 21 || point <= -6) {
      out_ += digits[0];
      if (count > 1) (out_ += '.').append(digits + 1, size_t(count - 1));
      out_ += point > 0 ? "e+" : "e-";
      whole(std::abs(point - 1));
    } else if (point <= 0) {
      (out_ += "0.").append(size_t(-point), '0').append(digits, size_t(count));
    } else if (point >= count) {
      out_.append(digits, size_t(count)).append(size_t(point - count), '0') += ".0";
    } else {
      (out_.append(digits, size_t(point)) += '.').append(digits + point, size_t(count - point));
    }
  }

  const uint8_t *p_, *end_;
  std::string &out_, open_;
  bool first_ = true;
};

// False leaves `out` half written.
inline bool from_json(const uint8_t *s, size_t n, std::string &out) {
  out.reserve(n + 64);
  return Reader(s, n, out).all();
}
inline bool to_json(const uint8_t *s, size_t n, std::string &out) {
  out.reserve(out.size() + n + n / 8 + 32);
  return Writer(s, n, out).all();
}

}  // namespace nt_cbor
