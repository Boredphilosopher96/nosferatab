// Bytecode from earlier runs. docs/compiled-scripts.md says who writes it and why it can be trusted.
#include <unistd.h>

#include <bit>
#if defined(__x86_64__)
#include <cpuid.h>
#include <immintrin.h>
#elif defined(__ARM_FEATURE_SHA2)
#include <arm_neon.h>
#endif

#include "nt_v8_internal.h"

// V8's own parts for compiling a function that nobody calls. An object is its address with the lowest bit set.
namespace v8::debug {
class Script { public: int Id() const; };
}
void nt_loaded_scripts(v8::Isolate *iso, void *vector)
    NT_SYMBOL("_ZN2v85debug16GetLoadedScriptsEPNS_7IsolateERNSt4__Cr6vectorINS_6GlobalINS0_6ScriptEEENS3_9allocatorIS7_EEEE");
void nt_functions_of(void *iterator, v8::Isolate *iso, uintptr_t script)
    NT_SYMBOL("_ZN2v88internal18SharedFunctionInfo14ScriptIteratorC1EPNS0_7IsolateENS0_6TaggedINS0_6ScriptEEE");
uintptr_t nt_next_function(void *iterator) NT_SYMBOL("_ZN2v88internal18SharedFunctionInfo14ScriptIterator4NextEv");
void nt_look_compiled(void *is_compiled, uintptr_t function, v8::Isolate *iso)
    NT_SYMBOL("_ZN2v88internal15IsCompiledScopeC2ENS0_6TaggedINS0_18SharedFunctionInfoEEEPNS0_7IsolateE");
int nt_function_start(const void *function) NT_SYMBOL("_ZNK2v88internal18SharedFunctionInfo13StartPositionEv");
bool nt_compile_function(v8::Isolate *iso, uintptr_t *function, int clear_exception, void *is_compiled, bool positions)
    NT_SYMBOL("_ZN2v88internal8Compiler7CompileEPNS0_7IsolateENS0_6HandleINS0_18SharedFunctionInfoEEENS1_18ClearExceptionFlagEPNS0_15IsCompiledScopeENS_4base11StrongAliasINS0_24CreateSourcePositionsTagEbEE");

namespace {
struct Entry { uint8_t key[32], sum[32]; uint64_t at, size; };
static_assert(sizeof(Entry) == 80);
// Set once before the threads of pages start, and never freed.
struct Saved {
  int fd = -1;
  uint32_t tag = 0;
  std::vector<Entry> entries;
  std::atomic<int> fits = -1;  // whether this is the V8 that made them, once somebody asked
};
Saved &saved() {
  static Saved *s = new Saved;
  return *s;
}
// Where the recordings go, or empty. Set before the threads of pages start.
std::string &recording() {
  static std::string *s = new std::string;
  return *s;
}
std::atomic<int> g_notes{-1};  // set as `recording` is
std::atomic<bool> g_is_shut{false};  // see nt_v8_code_shut
std::atomic<uint32_t> g_used{0}, g_refused{0};

std::vector<int> numbers(const char *text, size_t len) {
  std::vector<int> all;
  int n = 0;
  bool open = false;
  for (size_t i = 0; i < len; i++) {
    if (text[i] >= '0' && text[i] <= '9' && n < 1 << 26) n = n * 10 + (text[i] - '0'), open = true;
    else if (open) all.push_back(n), n = 0, open = false;
  }
  if (open) all.push_back(n);
  std::sort(all.begin(), all.end());
  return all;
}
// Where the functions of a script begin that ran after it. V8's vector comes from another C++ library than
// ours, which keeps a size where ours has an end and frees with another allocator. So it is only read, and
// a recording process loses these few kB.
std::string ran(v8::Isolate *iso, Local<v8::Script> script) {
  union Theirs {
    std::vector<int> all;
    uintptr_t words[3];
    Theirs(v8::Isolate *i, Local<v8::Script> s) : all(s->GetCompileHintsCollector()->GetCompileHints(i)) {}
    ~Theirs() {}
  } v(iso, script);
  static_assert(sizeof v == sizeof v.words);
  auto *first = reinterpret_cast<const int *>(v.words[0]);
  size_t n = v.words[1] >= v.words[0] ? (v.words[1] - v.words[0]) / sizeof(int) : v.words[1];
  std::string out;
  for (size_t i = 0; first && i < n; i++) out += std::to_string(first[i]) + ' ';
  return out;
}
// A vector of V8's C++ library, which is only read and never freed.
struct TheirVector {
  uintptr_t words[3] = {};
  size_t size(size_t item) const { return words[1] >= words[0] ? (words[1] - words[0]) / item : words[1]; }
};
// V8's own record of a script, or NULL.
uintptr_t *script_of(v8::Isolate *iso, int id) {
  TheirVector scripts;
  nt_loaded_scripts(iso, &scripts);
  auto *first = reinterpret_cast<uintptr_t **>(scripts.words[0]);
  for (size_t i = 0; i < scripts.size(sizeof *first); i++)
    if (reinterpret_cast<v8::debug::Script *>(first[i])->Id() == id) return first[i];
  return nullptr;
}
// The same as `ran` for a script whose parser was told what to compile, since V8 then can't note what ran: whatever has
// bytecode by now.
std::string compiled(v8::Isolate *iso, int script_id) {
  std::string out;
  uintptr_t *script = script_of(iso, script_id);
  if (!script) return out;
  std::vector<int> all;
  v8::HandleScope hs(iso);
  alignas(16) uint8_t iterator[64] = {};
  nt_functions_of(iterator, iso, *script);
  while (uintptr_t f = nt_next_function(iterator)) {
    struct { uintptr_t code; bool is_compiled; uintptr_t room[2]; } scope = {};
    nt_look_compiled(&scope, f, iso);
    if (scope.is_compiled) all.push_back(nt_function_start(reinterpret_cast<void *>(f - 1)));
  }
  std::sort(all.begin(), all.end());
  for (int at : all) out += std::to_string(at) + ' ';
  return out;
}
// Compiles the functions that begin at `wanted`. The parser asks for most of them while it is there, but not for those
// around which it didn't compile, nor for many arrow functions: of the 1,400 that Excalidraw runs while it loads, a third.
void compile_wanted(v8::Isolate *iso, int script_id, const std::vector<int> &wanted) {
  uintptr_t *script = script_of(iso, script_id);
  if (!script) return;
  std::vector<bool> tried(wanted.size());
  // Functions within a function are there once it is compiled.
  for (bool is_new = true; is_new;) {
    is_new = false;
    v8::HandleScope hs(iso);
    alignas(16) uint8_t iterator[64] = {};
    nt_functions_of(iterator, iso, *script);
    std::vector<std::pair<size_t, uintptr_t *>> found;
    while (uintptr_t f = nt_next_function(iterator)) {
      int start = nt_function_start(reinterpret_cast<void *>(f - 1));
      size_t i = size_t(std::lower_bound(wanted.begin(), wanted.end(), start) - wanted.begin());
      if (i == wanted.size() || wanted[i] != start || tried[i]) continue;
      // A handle of V8's, which its collector keeps right.
      Local<Value> slot = v8::Object::New(iso);
      uintptr_t *at;
      static_assert(sizeof slot == sizeof at);
      memcpy(&at, &slot, sizeof at);
      *at = f;
      found.emplace_back(i, at);
    }
    for (auto [i, at] : found) {
      tried[i] = is_new = true;
      alignas(16) uintptr_t is_compiled[4] = {};
      nt_compile_function(iso, at, 1, is_compiled, false);
    }
  }
}
struct Wanted {
  const std::vector<int> &all;
  std::function<bool(int)> is_module;
};
bool is_wanted(int position, void *wanted) {
  auto *w = static_cast<Wanted *>(wanted);
  return std::binary_search(w->all.begin(), w->all.end(), position) || w->is_module(position);
}
}  // namespace

bool nt_recording() { return !g_is_shut && !recording().empty(); }
bool nt_is_noted(std::string_view url) {
  if (g_notes < 0) return false;
  // Only files. What a page has inside may hold a person's tokens, and goes by the address of the page.
  url = url.substr(0, url.find_first_of("?#"));
  for (std::string_view end : {".js", ".mjs", ".cjs", ".ts", ".tsx", ".jsx", ".vue", ".svelte"}) if (url.ends_with(end)) return true;
  return false;
}
// SHA-256, for which std has nothing and V8 has 200 MB in a second. Processors do 2 GB.
namespace {
constexpr uint32_t kRounds[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
    0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
    0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
    0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
    0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
void sha_plain(uint32_t *h, const uint8_t *s, size_t blocks) {
  for (; blocks; blocks--, s += 64) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = uint32_t(s[i * 4]) << 24 | uint32_t(s[i * 4 + 1]) << 16 | uint32_t(s[i * 4 + 2]) << 8 | s[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      uint32_t a = w[i - 15], b = w[i - 2];
      w[i] = w[i - 16] + w[i - 7] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ a >> 3) + (std::rotr(b, 17) ^ std::rotr(b, 19) ^ b >> 10);
    }
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
      uint32_t x = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + kRounds[i] + w[i];
      uint32_t y = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      memmove(v + 1, v, 7 * sizeof *v);
      v[4] += x;
      v[0] = x + y;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
  }
}
#if defined(__x86_64__)
__attribute__((target("sha,sse4.1,ssse3"))) void sha_quick(uint32_t *h, const uint8_t *s, size_t blocks) {
  auto at = [](void *p) { return reinterpret_cast<__m128i *>(p); };
  const __m128i turn = _mm_set_epi64x(0x0c0d0e0f08090a0b, 0x0405060700010203);
  __m128i t = _mm_shuffle_epi32(_mm_loadu_si128(at(h)), 0xb1), b = _mm_shuffle_epi32(_mm_loadu_si128(at(h + 4)), 0x1b);
  __m128i a = _mm_alignr_epi8(t, b, 8);
  b = _mm_blend_epi16(b, t, 0xf0);
  for (; blocks; blocks--, s += 64) {
    __m128i m[4], was_a = a, was_b = b;
    for (int i = 0; i < 16; i++) {
      __m128i &w = m[i & 3];
      if (i < 4) w = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(s + i * 16)), turn);
      else w = _mm_sha256msg2_epu32(_mm_add_epi32(_mm_sha256msg1_epu32(w, m[(i + 1) & 3]), _mm_alignr_epi8(m[(i + 3) & 3], m[(i + 2) & 3], 4)), m[(i + 3) & 3]);
      __m128i k = _mm_add_epi32(w, _mm_loadu_si128(reinterpret_cast<const __m128i *>(kRounds + i * 4)));
      b = _mm_sha256rnds2_epu32(b, a, k);
      a = _mm_sha256rnds2_epu32(a, b, _mm_shuffle_epi32(k, 0x0e));
    }
    a = _mm_add_epi32(a, was_a);
    b = _mm_add_epi32(b, was_b);
  }
  t = _mm_shuffle_epi32(a, 0x1b);
  b = _mm_shuffle_epi32(b, 0xb1);
  _mm_storeu_si128(at(h), _mm_blend_epi16(t, b, 0xf0));
  _mm_storeu_si128(at(h + 4), _mm_alignr_epi8(b, t, 8));
}
bool is_quick() {
  static const bool yes = [] {
    unsigned a = 0, b = 0, c = 0, d = 0;
    return __get_cpuid_count(7, 0, &a, &b, &c, &d) && b & 1u << 29 && __builtin_cpu_supports("sse4.1");
  }();
  return yes;
}
#elif defined(__ARM_FEATURE_SHA2)
void sha_quick(uint32_t *h, const uint8_t *s, size_t blocks) {
  uint32x4_t a = vld1q_u32(h), b = vld1q_u32(h + 4);
  for (; blocks; blocks--, s += 64) {
    uint32x4_t m[4], was_a = a, was_b = b;
    for (int i = 0; i < 16; i++) {
      uint32x4_t &w = m[i & 3];
      if (i < 4) w = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(s + i * 16)));
      else w = vsha256su1q_u32(vsha256su0q_u32(w, m[(i + 1) & 3]), m[(i + 2) & 3], m[(i + 3) & 3]);
      uint32x4_t k = vaddq_u32(w, vld1q_u32(kRounds + i * 4)), before = a;
      a = vsha256hq_u32(a, b, k);
      b = vsha256h2q_u32(b, before, k);
    }
    a = vaddq_u32(a, was_a);
    b = vaddq_u32(b, was_b);
  }
  vst1q_u32(h, a);
  vst1q_u32(h + 4, b);
}
bool is_quick() { return true; }
#else
void sha_quick(uint32_t *h, const uint8_t *s, size_t blocks) { sha_plain(h, s, blocks); }
bool is_quick() { return false; }
#endif
void sha256(const uint8_t *s, size_t len, bool quick, uint8_t *out) {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  auto add = quick ? sha_quick : sha_plain;
  size_t whole = len / 64, left = len % 64, end = left < 56 ? 64 : 128;
  add(h, s, whole);
  uint8_t last[128] = {};
  if (left) memcpy(last, s + whole * 64, left);
  last[left] = 0x80;
  for (int i = 0; i < 8; i++) last[end - 1 - i] = uint8_t(uint64_t(len) * 8 >> i * 8);
  add(h, last, end / 64);
  for (int i = 0; i < 32; i++) out[i] = uint8_t(h[i / 4] >> (24 - i % 4 * 8));
}
}  // namespace

bool nt_has_code() {
  Saved &s = saved();
  if (g_is_shut || s.entries.empty()) return false;
  // Asked here because it starts V8, which a browser without pages puts off.
  if (s.fits < 0) s.fits = s.tag == nt_v8_code_tag();
  return s.fits > 0;
}
// Hashing and reading 4 MB takes 5 ms, and compiling the script that it is for 170 ms.
Bytecode nt_find_code(std::string_view text, bool module) {
  Bytecode code;
  code.was_asked = true;
  if (text.size() < NT_V8_LONG_SCRIPT || !nt_has_code()) return code;
  uint8_t key[32], sum[32];
  sha256(reinterpret_cast<const uint8_t *>(text.data()), text.size(), is_quick(), key);
  key[0] ^= module;  // as code_key in code.blood
  const Saved &s = saved();
  for (const Entry &e : s.entries) {
    if (memcmp(e.key, key, 32)) continue;
    std::unique_ptr<uint8_t[]> all(new uint8_t[e.size]);
    for (size_t done = 0; done < e.size;) {
      ssize_t n = pread(s.fd, all.get() + done, e.size - done, off_t(e.at + done));
      if (n <= 0) return code;
      done += size_t(n);
    }
    sha256(all.get(), e.size, is_quick(), sum);
    if (!memcmp(sum, e.sum, 32)) code.bytes = std::move(all), code.len = e.size;
    return code;
  }
  return code;
}
v8::ScriptCompiler::CachedData *nt_saved_code(const uint8_t *code, size_t len) {
  // V8 reads it where it is, so it has to outlive the compiling only.
  return len ? new v8::ScriptCompiler::CachedData(code, int(len)) : nullptr;
}
void nt_count_code(const v8::ScriptCompiler::CachedData *code) {
  if (code) (code->rejected ? g_refused : g_used).fetch_add(1, std::memory_order_relaxed);
}

extern "C" {

uint32_t nt_v8_code_tag(void) {
  nt_v8_init(nullptr, 0, 0);
  return v8::ScriptCompiler::CachedDataVersionTag();
}
void nt_v8_code_build(nt_v8_text *out) { *out = {NT_V8_BUILD, sizeof NT_V8_BUILD - 1}; }
void nt_v8_code_record(const uint8_t *folder, size_t len) { recording().assign(reinterpret_cast<const char *>(folder), len); }
void nt_v8_code_note(int32_t fd) { g_notes = fd; }
int32_t nt_v8_code_notes(void) { return g_notes; }
void nt_v8_code_shut(void) { g_is_shut = true, g_notes = -1; }
void nt_v8_code_recording(nt_v8_text *out) { *out = {recording().data(), recording().size()}; }
void nt_v8_code_open(int32_t fd, uint32_t tag, const uint8_t *entries, size_t len) {
  Saved &s = saved();
  g_is_shut = false;
  s.fd = fd;
  s.tag = tag;
  s.fits = -1;
  s.entries.resize(len / sizeof(Entry));
  if (!s.entries.empty()) memcpy(s.entries.data(), entries, s.entries.size() * sizeof(Entry));
}
void nt_v8_sha256(const uint8_t *text, size_t len, int32_t quick, uint8_t *out, size_t out_len) {
  if (out_len == 32) sha256(text, len, quick && is_quick(), out);
}
uint32_t nt_v8_known(nt_v8_rt *rt) { return uint32_t(rt->known.all.size()); }
void nt_v8_code_counts(uint32_t *used, uint32_t *refused) {
  *used = g_used.load(std::memory_order_relaxed);
  *refused = g_refused.load(std::memory_order_relaxed);
}

int32_t nt_v8_code_recorded(nt_v8_rt *rt, size_t i, nt_v8_text *source, nt_v8_text *functions, int32_t *module) {
  if (i >= rt->known.all.size()) return 0;
  Enter e(rt);
  v8::Isolate *iso = rt->iso;
  const Known &k = *std::next(rt->known.all.begin(), ptrdiff_t(i));
  if (!nt_recording() && (k.is_saved || k.units < NT_V8_LONG_SCRIPT || !(k.is_driver || nt_is_noted(k.url)))) return 2;
  *module = k.script.IsEmpty();
  // Both are the same kind of thing inside V8, a function without a page. Only for a script the API
  // tells which of its functions ran. Neither is run here.
  Local<v8::UnboundScript> all;
  if (!*module) all = k.script.Get(iso);
  else {
    Local<v8::UnboundModuleScript> m = k.module.Get(iso);
    static_assert(sizeof m == sizeof all);
    memcpy(&all, &m, sizeof all);
  }
  v8::Local<v8::Context> cx = v8::Context::New(iso);
  v8::Context::Scope in_context(cx);
  rt->lent = ran(iso, all->BindToCurrentContext());
  if (rt->lent.empty()) rt->lent = compiled(iso, all->GetId());
  size_t split = rt->lent.size();
  if (!nt_recording()) {
    rt->lent += k.text ? k.text->bytes : std::string_view(k.own);
    *functions = {rt->lent.data(), split};
    *source = {rt->lent.data() + split, rt->lent.size() - split};
    return 1;
  }
  Local<v8::String> text = k.source.Get(iso);
  size_t size = text->Utf8Length(iso);
  rt->lent.resize(split + size);
  text->WriteUtf8(iso, rt->lent.data() + split, size, v8::String::WriteFlags::kReplaceInvalidUtf8);
  *functions = {rt->lent.data(), split};
  *source = {rt->lent.data() + split, rt->lent.size() - split};
  return 1;
}
int32_t nt_v8_code_make(nt_v8_rt *rt, const uint8_t *source, size_t len, const uint8_t *functions, size_t functions_len, int32_t module, nt_v8_text *out) {
  Enter e(rt);
  v8::Isolate *iso = rt->iso;
  v8::TryCatch tc(iso);
  v8::Local<v8::Context> cx = v8::Context::New(iso);
  v8::Context::Scope in_context(cx);
  Local<v8::String> s;
  if (!nt_str(iso, source, nt_code_length(source, len)).ToLocal(&s)) return 0;  // as nt_share_text has it
  std::vector<int> wanted = numbers(reinterpret_cast<const char *>(functions), functions_len);
  Wanted both{wanted, nt_bundle_modules({reinterpret_cast<const char *>(source), len})};
  v8::ScriptOrigin origin(v8::String::Empty(iso), 0, 0, false, -1, {}, false, false, module != 0);
  v8::ScriptCompiler::Source from(s, origin, is_wanted, &both);
  std::unique_ptr<v8::ScriptCompiler::CachedData> code;
  if (module) {
    Local<v8::Module> m;
    if (!v8::ScriptCompiler::CompileModule(iso, &from, v8::ScriptCompiler::kConsumeCompileHints).ToLocal(&m)) return 0;
    Local<v8::UnboundModuleScript> u = m->GetUnboundModuleScript();
    Local<v8::UnboundScript> all;  // both are a function without a page inside V8
    memcpy(&all, &u, sizeof all);
    compile_wanted(iso, all->GetId(), wanted);
    code.reset(v8::ScriptCompiler::CreateCodeCache(u));
  } else {
    Local<v8::UnboundScript> script;
    if (!v8::ScriptCompiler::CompileUnboundScript(iso, &from, v8::ScriptCompiler::kConsumeCompileHints).ToLocal(&script)) return 0;
    compile_wanted(iso, script->GetId(), wanted);
    code.reset(v8::ScriptCompiler::CreateCodeCache(script));
  }
  if (!code || code->length <= 0) return 0;
  rt->lent.assign(reinterpret_cast<const char *>(code->data), size_t(code->length));
  *out = {rt->lent.data(), rt->lent.size()};
  return 1;
}

}  // extern "C"
