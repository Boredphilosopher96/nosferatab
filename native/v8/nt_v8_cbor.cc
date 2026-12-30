// V8's inspector works with CBOR and converts JSON on both sides, byte by byte and through UTF-16. These
// do the same for messages of ours, a word at a time, and write the same bytes as V8 (crdtp's cbor.cc and
// json.cc). What isn't plain they leave to V8, by answering false.
#include <bit>
#include <charconv>
#include <cmath>

#include "nt_v8_internal.h"

namespace {
// Further in than any message goes, and less than V8's 300.
constexpr int kDeepest = 200;
// V8 gives values of a page with up to 1000 levels, but what turns them into JSON in Chromium ends here.
constexpr int kDeepestValue = 301;
constexpr uint64_t kOnes = 0x0101010101010101, kHighs = 0x8080808080808080;
constexpr uint64_t kOnes16 = 0x0001000100010001, kHighs16 = 0x8000800080008000;

template <class T>
T load(const void *p) { T v; memcpy(&v, p, sizeof v); return v; }

// Whether a character stands for itself in a JSON string of ASCII.
bool is_plain(uint32_t c) { return c >= 0x20 && c < 0x80 && c != '"' && c != '\\'; }
// The high bits of the bytes of `w` that are not plain. Right up to the first of them.
uint64_t specials(uint64_t w) {
  uint64_t q = w ^ kOnes * '"', b = w ^ kOnes * '\\';
  return ((w - kOnes * 0x20) | (q - kOnes) | (b - kOnes) | w) & kHighs;
}
// How many bytes from `s` on are plain.
size_t plain_run(const uint8_t *s, size_t n) {
  size_t k = 0;
  for (; k + 8 <= n; k += 8)
    if (uint64_t m = specials(load<uint64_t>(s + k))) return k + size_t(std::countr_zero(m) >> 3);
  while (k < n && is_plain(s[k])) k++;
  return k;
}
// Eight bytes as eight units.
void widen8(const uint8_t *s, char16_t *to) {
  typedef uint8_t Bytes __attribute__((vector_size(8)));
  typedef uint16_t Units __attribute__((vector_size(16)));
  Units u = __builtin_convertvector(load<Bytes>(s), Units);
  memcpy(to, &u, sizeof u);
}
bool is_plain4(uint64_t w) {
  uint64_t q = w ^ kOnes16 * '"', b = w ^ kOnes16 * '\\';
  return !((w & 0xff80ff80ff80ff80) | (((w - kOnes16 * 0x20) | (q - kOnes16) | (b - kOnes16)) & kHighs16));
}

// ---- JSON to CBOR

struct Reader {
  const uint8_t *at, *end;
  std::string &out;
  std::string narrow;
  std::u16string wide;

  void head(uint8_t major, uint64_t n) {
    char b[9];
    int bytes = n < 24 ? 0 : n <= 0xff ? 1 : n <= 0xffff ? 2 : n <= 0xffffffff ? 4 : 8;
    b[0] = char(major << 5 | (bytes == 0 ? int(n) : bytes == 1 ? 24 : bytes == 2 ? 25 : bytes == 4 ? 26 : 27));
    for (int k = 0; k < bytes; k++) b[1 + k] = char(n >> 8 * (bytes - 1 - k));
    out.append(b, size_t(bytes) + 1);
  }
  void space() { while (at < end && (*at == ' ' || *at == '\n' || *at == '\r' || *at == '\t')) at++; }
  bool take(char c) {
    space();
    if (at == end || *at != uint8_t(c)) return false;
    at++;
    return true;
  }
  bool word(const char *w, size_t n, uint8_t token) {
    if (size_t(end - at) < n || memcmp(at, w, n)) return false;
    at += n;
    out += char(token);
    return true;
  }
  bool hex(uint32_t *c) {
    if (end - at < 4) return false;
    auto [stop, e] = std::from_chars(reinterpret_cast<const char *>(at), reinterpret_cast<const char *>(at) + 4, *c, 16);
    at += 4;
    return e == std::errc() && stop == reinterpret_cast<const char *>(at);
  }
  // After a backslash.
  bool escape(uint32_t *c) {
    if (at == end) return false;
    switch (*at++) {
      case '"': *c = '"'; return true;
      case '\\': *c = '\\'; return true;
      case '/': *c = '/'; return true;
      case 'b': *c = '\b'; return true;
      case 'f': *c = '\f'; return true;
      case 'n': *c = '\n'; return true;
      case 'r': *c = '\r'; return true;
      case 't': *c = '\t'; return true;
      case 'u': return hex(c);
    }
    return false;
  }
  // The rest of a character of several bytes, in one or two units.
  bool beyond_ascii(uint8_t first) {
    int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    if (first < 0xc2 || first > 0xf4 || end - at < more) return false;
    uint32_t c = first & (0x3f >> more);
    for (; more; more--, at++) {
      if ((*at & 0xc0) != 0x80) return false;
      c = c << 6 | (*at & 0x3f);
    }
    if (c >= 0x10000) {
      wide += char16_t(0xd7c0 + (c >> 10));
      c = 0xdc00 | (c & 0x3ff);
    }
    wide += char16_t(c);
    return true;
  }
  // V8 wants UTF-16 in the end and widens byte by byte, which shows for a driver's scripts of some 100 KB. So those
  // are widened here, many at a time. Names of fields are short and must stay in bytes.
  static constexpr size_t kLong = 1024;
  void units(const char16_t *s, size_t n) { out.append(reinterpret_cast<const char *>(s), n * 2); }
  void widen(const uint8_t *s, size_t n) {
    char16_t b[512];
    while (n >= 8) {
      size_t k = 0;
      for (; k < 512 && n >= 8; k += 8, s += 8, n -= 8) widen8(s, b + k);
      units(b, k);
    }
    for (size_t k = 0; k < n; k++) b[k] = s[k];
    units(b, n);
  }
  void ascii(const uint8_t *s, size_t n) {
    if (n < kLong) {
      head(3, n);
      out.append(reinterpret_cast<const char *>(s), n);
      return;
    }
    head(2, n * 2);
    widen(s, n);
  }
  // The rest of a long text that has escapes, after what `narrow` or `wide` holds of it. It goes straight to its
  // place, since such a script has an escape in every line. How long it gets shows at the end.
  bool long_text() {
    out += '\x5a';
    size_t from = out.size();
    out.append(4, '\0');
    if (wide.empty()) widen(reinterpret_cast<const uint8_t *>(narrow.data()), narrow.size()); else units(wide.data(), wide.size());
    constexpr size_t kRoom = 1024;
    char16_t b[kRoom + 8];
    size_t k = 0;
    for (;;) {
      if (k >= kRoom) {
        units(b, k);
        k = 0;
      }
      if (end - at >= 8) {
        widen8(at, b + k);
        uint64_t m = specials(load<uint64_t>(at));
        size_t n = m ? size_t(std::countr_zero(m) >> 3) : 8;
        k += n;
        at += n;
        if (!m) continue;
      }
      if (at == end) return false;
      uint8_t first = *at++;
      uint32_t c = first;
      if (c == '"') break;
      if (c < 0x20 || (c == '\\' && !escape(&c))) return false;
      if (first >= 0x80) {
        wide.clear();
        if (!beyond_ascii(first)) return false;
        for (char16_t u : wide) b[k++] = u;
      } else {
        b[k++] = char16_t(c);
      }
    }
    units(b, k);
    uint64_t size = out.size() - from - 4;
    if (size > UINT32_MAX) return false;
    uint32_t big = __builtin_bswap32(uint32_t(size));
    memcpy(&out[from], &big, 4);
    return true;
  }
  bool string() {
    if (!take('"')) return false;
    size_t n = plain_run(at, size_t(end - at));
    if (at + n < end && at[n] == '"') {
      ascii(at, n);
      at += n + 1;
      return true;
    }
    // Text stays in bytes until something in it needs more.
    bool is_wide = false;
    narrow.clear();
    wide.clear();
    for (;;) {
      n = plain_run(at, size_t(end - at));
      if (is_wide) wide.append(at, at + n); else narrow.append(reinterpret_cast<const char *>(at), n);
      at += n;
      if (narrow.size() >= kLong || wide.size() >= kLong) return long_text();
      if (at == end) return false;
      uint8_t first = *at++;
      uint32_t c = first;
      if (c == '"') break;
      if (c < 0x20 || (c == '\\' && !escape(&c))) return false;
      if (c >= 0x80 && !is_wide) {
        is_wide = true;
        wide.assign(narrow.begin(), narrow.end());
      }
      if (first >= 0x80) { if (!beyond_ascii(first)) return false; }
      else if (is_wide) wide += char16_t(c);
      else narrow += char(c);
    }
    if (!is_wide) {
      ascii(reinterpret_cast<const uint8_t *>(narrow.data()), narrow.size());
      return true;
    }
    head(2, wide.size() * 2);
    static_assert(std::endian::native == std::endian::little);
    out.append(reinterpret_cast<const char *>(wide.data()), wide.size() * 2);
    return true;
  }
  // Numbers whose value follows exactly from one division or multiplication of two exact ones.
  bool number() {
    static constexpr double kTens[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
    bool below = *at == '-';
    at += below;
    uint64_t all = 0;
    int digits = 0, after = 0;
    const uint8_t *first = at;
    auto run = [&] {
      const uint8_t *from = at;
      for (; at < end && *at >= '0' && *at <= '9'; at++, digits++) all = digits < 18 ? all * 10 + (*at - '0') : all;
      return int(at - from);
    };
    int before = run();
    if (!before || (before > 1 && *first == '0')) return false;
    if (at < end && *at == '.') {
      at++;
      if (!(after = run())) return false;
    }
    if (digits > 15 || (at < end && (*at == 'e' || *at == 'E'))) return false;
    double v = double(all) / kTens[after];
    if (below) v = -v;
    if (v >= INT32_MIN && v <= INT32_MAX && v == int32_t(v)) {
      int32_t i = int32_t(v);
      if (i >= 0) head(0, uint64_t(i)); else head(1, uint64_t(-(int64_t(i) + 1)));
      return true;
    }
    out += char(0xfb);
    uint64_t bits = __builtin_bswap64(load<uint64_t>(&v));
    out.append(reinterpret_cast<const char *>(&bits), 8);
    return true;
  }
  bool value(int depth) {
    space();
    if (at == end) return false;
    switch (*at) {
      case '"': return string();
      case 't': return word("true", 4, 0xf5);
      case 'f': return word("false", 5, 0xf4);
      case 'n': return word("null", 4, 0xf6);
      case '{': case '[': break;
      default: return (*at == '-' || (*at >= '0' && *at <= '9')) && number();
    }
    if (depth == kDeepest) return false;
    bool map = *at++ == '{';
    // An envelope says how long what is in it is.
    size_t from = out.size();
    out.append("\xd8\x18\x5a\0\0\0\0", 7);
    out += map ? '\xbf' : '\x9f';
    if (!take(map ? '}' : ']')) {
      do {
        if (map) { space(); if (!string() || !take(':')) return false; }
        if (!value(depth + 1)) return false;
      } while (take(','));
      if (!take(map ? '}' : ']')) return false;
    }
    out += '\xff';
    uint64_t size = out.size() - from - 7;
    if (size > UINT32_MAX) return false;
    uint32_t big = __builtin_bswap32(uint32_t(size));
    memcpy(&out[from + 3], &big, 4);
    return true;
  }
};

// ---- CBOR to JSON

void push_whole(std::string &out, int64_t v) {
  char b[24];
  out.append(b, std::to_chars(b, b + sizeof b, v).ptr);
}
// Whole numbers in full if they fit into 64 bits. Others as JavaScript writes them, with the fewest digits
// that name them, but still with a point or an exponent.
void push_double(std::string &out, double v) {
  if (!std::isfinite(v)) { out += "null"; return; }
  if (v >= -0x1p63 && v < 0x1p63 && v == std::trunc(v)) return push_whole(out, int64_t(v));
  char b[40];
  char *stop = std::to_chars(b, b + sizeof b, v, std::chars_format::scientific).ptr;
  char *p = b;
  if (*p == '-') out += *p++;
  char *e = stop;
  while (*--e != 'e') {}
  int power = 0;
  std::from_chars(e + 1 + (e[1] == '+'), stop, power);
  std::string digits(1, *p);
  if (p + 2 < e) digits.append(p + 2, e);
  int n = int(digits.size()), point = power + 1;
  if (point > 0 && point <= 21) {
    if (n <= point) out += digits + std::string(size_t(point - n), '0') + ".0";
    else out += digits.substr(0, size_t(point)) + "." + digits.substr(size_t(point));
  } else if (point <= 0 && point > -6) {
    out += "0." + std::string(size_t(-point), '0') + digits;
  } else {
    out += digits[0];
    if (n > 1) out += "." + digits.substr(1);
    out += power < 0 ? "e-" : "e+";
    out += std::to_string(std::abs(power));
  }
}

struct Writer {
  const uint8_t *at, *end;
  std::string &out;
  const uint8_t *start;
  size_t too_deep = 0;

  void unit(uint32_t c) {
    static constexpr char kHex[] = "0123456789abcdef";
    char b[6] = {'\\', 'u', kHex[c >> 12 & 15], kHex[c >> 8 & 15], kHex[c >> 4 & 15], kHex[c & 15]};
    out.append(b, 6);
  }
  // One that is not plain.
  void special(uint32_t c) {
    switch (c) {
      case '"': out += "\\\""; return;
      case '\\': out += "\\\\"; return;
      case '\b': out += "\\b"; return;
      case '\f': out += "\\f"; return;
      case '\n': out += "\\n"; return;
      case '\r': out += "\\r"; return;
      case '\t': out += "\\t"; return;
    }
    unit(c);
  }
  bool text(size_t n) {
    out += '"';
    for (const uint8_t *stop = at + n; at < stop;) {
      size_t k = plain_run(at, size_t(stop - at));
      out.append(reinterpret_cast<const char *>(at), k);
      at += k;
      if (at == stop) break;
      // V8 writes no text beyond ASCII this way.
      if (*at >= 0x80) return false;
      special(*at++);
    }
    out += '"';
    return true;
  }
  bool wide_text(size_t n) {
    if (n & 1) return false;
    out += '"';
    const uint8_t *stop = at + n;
    while (at < stop) {
      char b[128];
      size_t k = 0;
      for (; k < sizeof b && stop - at >= 8; k += 4, at += 8) {
        uint64_t w = load<uint64_t>(at);
        if (!is_plain4(w)) break;
        w |= w >> 8;
        uint32_t four = uint32_t((w & 0xffff) | (w >> 16 & 0xffff0000));
        memcpy(b + k, &four, 4);
      }
      out.append(b, k);
      for (int i = 0; i < 4 && at < stop && k < sizeof b; i++, at += 2) {
        uint32_t c = load<uint16_t>(at);
        if (is_plain(c)) out += char(c); else special(c);
      }
    }
    out += '"';
    return true;
  }
  bool head(uint64_t *n) {
    int how = *at++ & 31;
    if (how < 24) { *n = uint64_t(how); return true; }
    if (how > 27 || end - at < 1 << (how - 24)) return false;
    *n = 0;
    for (int k = 1 << (how - 24); k; k--) *n = *n << 8 | *at++;
    return true;
  }
  bool value(int depth) {
    if (end - at >= 7 && at[0] == 0xd8 && at[1] == 0x18 && at[2] == 0x5a) at += 7;
    if (depth == kDeepestValue) too_deep = size_t(at - start);
    if (at == end || depth == kDeepestValue) return false;
    uint64_t n;
    switch (*at) {
      case 0xf4: out += "false"; at++; return true;
      case 0xf5: out += "true"; at++; return true;
      case 0xf6: out += "null"; at++; return true;
      case 0xfb: {
        if (end - at < 9) return false;
        uint64_t bits = __builtin_bswap64(load<uint64_t>(at + 1));
        push_double(out, load<double>(&bits));
        at += 9;
        return true;
      }
      case 0xbf: case 0x9f: {
        bool map = *at++ == 0xbf;
        out += map ? '{' : '[';
        for (bool first = true; at < end && *at != 0xff; first = false) {
          if (!first) out += ',';
          if (map) { if (!value(depth + 1)) return false; out += ':'; }
          if (!value(depth + 1)) return false;
        }
        if (at == end) return false;
        at++;
        out += map ? '}' : ']';
        return true;
      }
    }
    int major = *at >> 5;
    if (major > 3 || !head(&n)) return false;
    if (major < 2) {
      if (n > INT32_MAX) return false;
      push_whole(out, major ? -int64_t(n) - 1 : int64_t(n));
      return true;
    }
    if (n > uint64_t(end - at)) return false;
    return major == 3 ? text(size_t(n)) : wide_text(size_t(n));
  }
};
}  // namespace

bool nt_to_cbor(const uint8_t *json, size_t len, std::string *out) {
  out->reserve((len < 1024 ? len : 2 * len) + 64);
  Reader r{json, json + len, *out, {}, {}};
  if (!r.value(0)) return false;
  r.space();
  return r.at == r.end && uint8_t((*out)[0]) == 0xd8;
}
bool nt_to_json(const uint8_t *cbor, size_t len, std::string *out, size_t *deep) {
  out->reserve(len + len / 16 + 64);
  Writer w{cbor, cbor + len, *out, cbor};
  if (w.value(0)) return w.at == w.end;
  *deep = w.too_deep;
  return false;
}
