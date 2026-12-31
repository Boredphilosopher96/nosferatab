// Bytecode from earlier runs. docs/compiled-scripts.md says who writes it and why it can be trusted.
#include <unistd.h>

#include "nt_v8_internal.h"

namespace {
struct Entry { uint8_t key[32], sum[32]; uint64_t at, size; };
static_assert(sizeof(Entry) == 80);
// Set once before the threads of pages start, and never freed.
struct Saved {
  int fd = -1;
  uint32_t tag = 0;
  std::vector<Entry> entries;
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
bool is_wanted(int position, void *wanted) {
  auto *all = static_cast<std::vector<int> *>(wanted);
  return std::binary_search(all->begin(), all->end(), position);
}
}  // namespace

bool nt_recording() { return !recording().empty(); }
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
void nt_v8_code_recording(nt_v8_text *out) { *out = {recording().data(), recording().size()}; }
void nt_v8_code_open(int32_t fd, uint32_t tag, const uint8_t *entries, size_t len) {
  Saved &s = saved();
  s.fd = fd;
  s.tag = tag;
  s.entries.resize(len / sizeof(Entry));
  if (!s.entries.empty()) memcpy(s.entries.data(), entries, s.entries.size() * sizeof(Entry));
}
int32_t nt_v8_code_wanted(nt_v8_rt *rt, size_t len, const uint8_t *url, size_t url_len, uint32_t line, int32_t module) {
  if (saved().entries.empty() || len < NT_V8_LONG_SCRIPT) return 0;
  std::string_view from(reinterpret_cast<const char *>(url), url_len);
  if (rt->known.has(from, module, line)) return 0;
  // Asked here because it starts V8, which a browser without pages puts off.
  return saved().tag == nt_v8_code_tag();
}
uint64_t nt_v8_code_find(const uint8_t *key, size_t key_len, uint8_t *sum, size_t sum_len, uint64_t *at) {
  if (key_len != 32 || sum_len != 32) return 0;
  for (const Entry &e : saved().entries) {
    if (memcmp(e.key, key, 32)) continue;
    memcpy(sum, e.sum, 32);
    *at = e.at;
    return e.size;
  }
  return 0;
}
int32_t nt_v8_code_read(uint64_t at, uint8_t *out, size_t len) {
  for (size_t done = 0; done < len;) {
    ssize_t n = pread(saved().fd, out + done, len - done, off_t(at + done));
    if (n <= 0) return 0;
    done += size_t(n);
  }
  return 1;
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
  size_t split = rt->lent.size();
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
  v8::ScriptOrigin origin(v8::String::Empty(iso), 0, 0, false, -1, {}, false, false, module != 0);
  v8::ScriptCompiler::Source from(s, origin, is_wanted, &wanted);
  std::unique_ptr<v8::ScriptCompiler::CachedData> code;
  if (module) {
    Local<v8::Module> m;
    if (!v8::ScriptCompiler::CompileModule(iso, &from, v8::ScriptCompiler::kConsumeCompileHints).ToLocal(&m)) return 0;
    code.reset(v8::ScriptCompiler::CreateCodeCache(m->GetUnboundModuleScript()));
  } else {
    Local<v8::UnboundScript> script;
    if (!v8::ScriptCompiler::CompileUnboundScript(iso, &from, v8::ScriptCompiler::kConsumeCompileHints).ToLocal(&script)) return 0;
    code.reset(v8::ScriptCompiler::CreateCodeCache(script));
  }
  if (!code || code->length <= 0) return 0;
  rt->lent.assign(reinterpret_cast<const char *>(code->data), size_t(code->length));
  *out = {rt->lent.data(), rt->lent.size()};
  return 1;
}

}  // extern "C"
