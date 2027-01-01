// The inspector, and the callbacks that rusty_v8's binding object expects its embedder to define.
#include "nt_v8_internal.h"

#include <charconv>

#include "v8-inspector.h"

namespace vi = v8_inspector;

namespace {
struct Words3 { void *p[3]; };
}  // namespace

extern "C" {
const void *v8__JSON__Parse(const void *context, const void *text);
vi::V8Inspector *v8_inspector__V8Inspector__create(v8::Isolate *, vi::V8InspectorClient *);
void v8_inspector__V8Inspector__DELETE(vi::V8Inspector *);
vi::V8InspectorSession *v8_inspector__V8Inspector__connect(vi::V8Inspector *, int group, vi::V8Inspector::Channel *, vi::StringView state, vi::V8Inspector::ClientTrustLevel);
void v8_inspector__V8Inspector__contextCreated(vi::V8Inspector *, const v8::Context &, int group, vi::StringView name, vi::StringView aux);
void v8_inspector__V8Inspector__contextDestroyed(vi::V8Inspector *, const v8::Context &);
void v8_inspector__V8InspectorSession__DELETE(vi::V8InspectorSession *);
void v8_inspector__V8InspectorSession__dispatchProtocolMessage(vi::V8InspectorSession *, vi::StringView);
void v8_inspector__V8Inspector__Channel__BASE__CONSTRUCT(void *);
void v8_inspector__V8InspectorClient__BASE__CONSTRUCT(void *);
void v8_inspector__StringBuffer__DELETE(vi::StringBuffer *);
Words3 v8_inspector__StringBuffer__string(const vi::StringBuffer &);
vi::StringBuffer *v8_inspector__StringBuffer__create(vi::StringView);
bool v8_inspector__V8InspectorSession__unwrapObject(vi::V8InspectorSession *, vi::StringBuffer **error, vi::StringView id, const Value **, const v8::Context **, vi::StringBuffer **group);
void *v8_inspector__V8InspectorSession__wrapObject(vi::V8InspectorSession *, const v8::Context *, const Value *, vi::StringView group, bool preview);
void *v8_inspector__RemoteObject__toBytes(const void *);
void v8_inspector__RemoteObject__DELETE(void *);
unsigned v8_inspector__V8Inspector__exceptionThrown(vi::V8Inspector *, const v8::Context &, vi::StringView message, const Value *error, vi::StringView detailed, vi::StringView url, unsigned line, unsigned column, void *stack, int script);
void *v8_inspector__V8Inspector__createStackTrace(vi::V8Inspector *, const v8::StackTrace &);
// Byte vectors of V8's own C++ library.
void *crdtp__vec_u8__new();
void crdtp__vec_u8__DELETE(void *);
size_t crdtp__vec_u8__size(const void *);
void crdtp__vec_u8__copy(const void *, uint8_t *to);
bool crdtp__json__ConvertCBORToJSON(const uint8_t *cbor, size_t len, void *json);
}

// A channel or client is a C++ object of one pointer (its vtable) that rusty_v8 constructs in
// place. It comes first in its struct, so that a callback can get back to the struct.
struct Session {
  void *channel = nullptr;
  vi::V8InspectorSession *session = nullptr;
  Inspector *owner = nullptr;
  uint32_t group = 0;
  bool hears_worlds = false;  // after Runtime.enable
  bool is_odd = false;        // it said that in a way that isn't read here, so all of its worlds get globals at once
  std::deque<std::string> replies;
  size_t logged = 0;  // bytes of replies that are logs
  std::string taken;
};
struct Inspector {
  void *client = nullptr;
  nt_v8_rt *rt = nullptr;
  vi::V8Inspector *inspector = nullptr;
  bool paused = false;
  int32_t numbers = 0;  // given to worlds so far
  int32_t made = 0;     // of those V8 has given out
  int64_t names[2] = {};  // what V8 takes next for a world that clients know
  bool is_told = false;   // V8 makes such a world, and says so to clients
  // The long script that Playwright runs in every new document, as JSON has it between the quotes.
  std::string again;
  v8::Global<v8::UnboundScript> again_script;
  std::unordered_map<uint32_t, std::unique_ptr<Session>> sessions;
};

namespace {
// The inspector takes 0 for no group.
int number(uint32_t group) { return int(group) + 1; }
static_assert(sizeof(vi::V8Inspector::Channel) == sizeof(void *));
static_assert(sizeof(vi::V8InspectorClient) == sizeof(void *));

vi::StringView view(const void *s, size_t n) { return {static_cast<const uint8_t *>(s), n}; }

std::string bytes_of(void *v) {
  std::string r(crdtp__vec_u8__size(v), '\0');
  if (!r.empty()) crdtp__vec_u8__copy(v, reinterpret_cast<uint8_t *>(r.data()));
  crdtp__vec_u8__DELETE(v);
  return r;
}
Session *session_of(nt_v8_rt *rt, uint32_t id) {
  if (!rt->inspector) return nullptr;
  auto s = rt->inspector->sessions.find(id);
  return s == rt->inspector->sessions.end() ? nullptr : s->second.get();
}
// The text for the inspector. An 8-bit view is Latin-1, so text beyond ASCII goes over as UTF-16.
struct Wide {
  std::vector<uint16_t> units;
  vi::StringView text;
  Wide(v8::Isolate *iso, const uint8_t *s, size_t len) {
    bool ascii = true;
    for (size_t k = 0; k < len; k++) ascii &= s[k] < 0x80;
    if (ascii) { text = view(s, len); return; }
    Local<v8::String> t;
    if (!nt_str(iso, s, len).ToLocal(&t)) return;
    units.resize(size_t(t->Length()));
    t->Write(iso, 0, uint32_t(units.size()), units.data());
    text = {units.data(), units.size()};
  }
};
// CBOR of the inspector as JSON. `id` is that of the call that it answers, if any.
std::string json_of(const uint8_t *cbor, size_t len, int id = 0) {
  std::string r;
  size_t deep = 0;
  if (nt_to_json(cbor, len, &r, &deep)) return r;
  if (deep && id) {
    return "{\"id\":" + std::to_string(id) + ",\"error\":{\"code\":-32603,\"message\":\"Failed to convert response to JSON: CBOR: stack limit exceeded at position " +
           std::to_string(deep) + "\"}}";
  }
  void *v = crdtp__vec_u8__new();
  bool ok = crdtp__json__ConvertCBORToJSON(cbor, len, v);
  r = bytes_of(v);
  return ok ? r : std::string();
}
// A script that logs in a loop is not heard until it ends, so the oldest of its logs go.
constexpr size_t kLogBytes = 64 << 20;
bool is_log(const std::string &r) { return r.rfind("{\"method\":\"Runtime.consoleAPICalled\"", 0) == 0; }
bool is_new_world(std::string_view r) { return r.starts_with("{\"method\":\"Runtime.executionContextCreated\""); }
void queue(Session &s, std::string r) {
  if (is_log(r)) {
    s.logged += r.size();
    for (auto i = s.replies.begin(); s.logged > kLogBytes && i != s.replies.end();) {
      if (!is_log(*i)) { ++i; continue; }
      s.logged -= i->size();
      i = s.replies.erase(i);
    }
  }
  s.replies.push_back(std::move(r));
}
// What a client hears in place of one log longer than all that are kept. Empty for other messages.
std::string short_log(std::string_view all) {
  if (!is_log(std::string(all.substr(0, 64)))) return {};
  // The fields after the arguments. Quotes inside a text are escaped.
  size_t from = all.rfind("],\"executionContextId\":");
  if (from == all.npos) return {};
  return "{\"method\":\"Runtime.consoleAPICalled\",\"params\":{\"type\":\"warning\",\"args\":[{\"type\":\"string\",\"value\":\"A log of " +
         std::to_string(all.size() >> 20) + " MB was left out.\"}" + std::string(all.substr(from));
}
void deliver(void *channel, vi::StringBuffer *b, int id = 0) {
  Words3 raw = v8_inspector__StringBuffer__string(*b);
  vi::StringView v;
  static_assert(sizeof v == sizeof raw);
  memcpy(static_cast<void *>(&v), &raw, sizeof v);
  std::string r;
  if (v.is8Bit() && v.length() && v.characters8()[0] == 0xd8) {
    r = json_of(v.characters8(), v.length(), id);
  } else {
    // A session that has had no message in CBOR yet answers in JSON, which V8 writes in ASCII.
    for (size_t k = 0; k < v.length(); k++) r += char(v.is8Bit() ? v.characters8()[k] : v.characters16()[k]);
  }
  v8_inspector__StringBuffer__DELETE(b);
  if (static_cast<Session *>(channel)->owner->is_told && is_new_world(r)) return;
  if (r.size() > kLogBytes) {
    if (std::string less = short_log(r); !less.empty()) r = std::move(less);
  }
  if (!r.empty()) queue(*static_cast<Session *>(channel), std::move(r));
}
bool is_plain_ascii(char c) { return c >= 0x20 && c < 0x7f && c != '"' && c != '\\'; }
// Runtimes on several threads share the count, so no two of them give the same id.
int64_t next_name() {
  static std::atomic<int64_t> next;
  return ++next;
}
// The group whose sessions see the worlds of `g`.
uint32_t root_of(const Group &g) { return g.frame ? g.root : g.id; }
}  // namespace

static std::string aux_of(const World &w) {
  return std::string("{\"isDefault\":") + (w.main ? "true" : "false") + ",\"type\":\"" + (w.main ? "default" : "isolated") + "\"" + (w.group->frame ? ",\"frame\":" + std::to_string(w.group->frame) : "") + "}";
}
void nt_inspector_world(nt_v8_rt *rt, World *w, bool open) {
  Inspector *i = rt->inspector;
  if (!i) return;
  Local<v8::Context> cx = w->context.Get(rt->iso);
  auto &c = *static_cast<const v8::Context *>(raw(cx));
  if (!open) return v8_inspector__V8Inspector__contextDestroyed(i->inspector, c);
  i->is_told = w->told_as;
  if (!w->told_as) w->told_as = ++i->numbers;
  // V8 counts by itself. These numbers were of worlds that closed before any script needed them.
  for (; i->made + 1 < w->told_as; i->made++) {
    v8_inspector__V8Inspector__contextCreated(i->inspector, c, INT_MAX, {}, {});
    v8_inspector__V8Inspector__contextDestroyed(i->inspector, c);
  }
  if (i->is_told) std::copy_n(w->told_names, 2, i->names);
  std::string aux = aux_of(*w);
  v8_inspector__V8Inspector__contextCreated(i->inspector, c, number(root_of(*w->group)), view(w->name.data(), w->name.size()), view(aux.data(), aux.size()));
  i->made++;
  i->is_told = false;
  i->names[0] = i->names[1] = 0;
  if (vi::V8ContextInfo::executionContextId(cx) != w->told_as) nt_die("V8's inspector counts worlds in another way");
}

// ---- worlds without globals

// Each page that Playwright opens has two worlds for its empty document and two for the next one, and most never
// run a script. Globals cost 0.3 ms for each, so clients are told of a world as V8 would, and it gets them later.
static std::string new_world(const World &w) {
  return "{\"method\":\"Runtime.executionContextCreated\",\"params\":{\"context\":{\"id\":" + std::to_string(w.told_as) + ",\"origin\":\"\",\"name\":\"" + w.name + "\",\"uniqueId\":\"" +
         std::to_string(w.told_names[0]) + "." + std::to_string(w.told_names[1]) + "\",\"auxData\":" + aux_of(w) + "}}}";
}
static bool is_waiting(const World *w) { return w && w->told_as && w->context.IsEmpty(); }
bool nt_inspector_tell(nt_v8_rt *rt, World *w) {
  uint32_t group = root_of(*w->group);
  if (w->worker || !std::all_of(w->name.begin(), w->name.end(), [](char c) { return is_plain_ascii(c); })) return false;
  for (auto &[id, s] : rt->inspector->sessions)
    if (s->group == group && s->is_odd) return false;
  w->told_as = ++rt->inspector->numbers;
  for (int64_t &n : w->told_names) n = next_name();
  for (auto &[id, s] : rt->inspector->sessions)
    if (s->group == group && s->hears_worlds) queue(*s, new_world(*w));
  return true;
}
void nt_inspector_untell(nt_v8_rt *rt, World *w) {
  if (!rt->inspector) return;
  for (auto &[id, s] : rt->inspector->sessions)
    if (s->group == root_of(*w->group) && s->hears_worlds)
      queue(*s, "{\"method\":\"Runtime.executionContextDestroyed\",\"params\":{\"executionContextId\":" + std::to_string(w->told_as) + ",\"executionContextUniqueId\":\"" +
                    std::to_string(w->told_names[0]) + "." + std::to_string(w->told_names[1]) + "\"}}");
}
// Whether a message is a call of `method` and nothing else, as drivers write it. Quotes inside of a text are escaped.
static bool is_call(std::string_view asked, std::string_view method) {
  constexpr std::string_view kMethod = "\"method\":";
  size_t at = asked.size() < 256 ? asked.find(kMethod) : asked.npos;
  return at != asked.npos && asked.substr(at + kMethod.size()).starts_with(method) && asked.find(kMethod, at + 1) == asked.npos;
}

// ---- a script that comes again

// Playwright sends 330 KB to every document that it looks into, always the same. V8 keeps the compiled script, but
// reading the message, copying the text four times and looking it up took longer than running it. So when the same
// text comes again, the script that is there runs. Its answer is the inspector's own.
// Only the last such text is kept, and only Playwright's: if it throws, V8 runs it once more to say so.
struct Again {
  int id = 0, world = 0;
  std::string_view text;  // as JSON, without its quotes
};
static bool read_again(const nt_v8_rt *rt, std::string_view asked, Again *o) {
  constexpr size_t kLong = 64 << 10, kEnd = 200;
  constexpr std::string_view kId = "{\"id\":", kCall = ",\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":\"", kWorld = "\",\"contextId\":", kSession = ",\"sessionId\":\"";
  if (asked.size() < kLong || rt->shows_sources || !asked.starts_with(kId)) return false;
  size_t digits = 0, end = asked.size() - kEnd;
  auto number_at = [&](size_t at) {
    int n = 0;
    auto [stop, e] = std::from_chars(asked.data() + at, asked.data() + asked.size(), n);
    digits = e == std::errc() ? size_t(stop - asked.data()) - at : 0;
    return n;
  };
  o->id = number_at(kId.size());
  size_t from = kId.size() + digits + kCall.size();
  if (!digits || !asked.substr(from - kCall.size()).starts_with(kCall) || asked.substr(from, 100).find("const module = {};") == asked.npos) return false;
  size_t to = asked.find(kWorld, end);
  if (to == asked.npos || asked[to - 1] == '\\') return false;
  o->world = number_at(to + kWorld.size());
  std::string_view rest = asked.substr(to + kWorld.size() + digits);
  if (!digits || !rest.starts_with("}") || !rest.ends_with("}")) return false;
  rest = rest.substr(1, rest.size() - 2);
  if (!rest.empty() && (!rest.starts_with(kSession) || !rest.ends_with("\"") || rest.find('"', kSession.size()) != rest.size() - 1)) return false;
  o->text = asked.substr(from, to - from);
  return true;
}
// As the inspector compiles it, so that V8 finds what it has. `text` is a JSON string without its quotes, inside of more.
static Local<v8::String> source_of(v8::Isolate *iso, Local<v8::Context> cx, std::string_view text) {
  Local<v8::String> quoted;
  if (!nt_str(iso, text.data() - 1, text.size() + 2).ToLocal(&quoted)) return {};
  // Nothing comes of it if the text ended before.
  Local<Value> all = local<Value>(v8__JSON__Parse(raw(cx), raw(quoted)));
  return !all.IsEmpty() && all->IsString() ? all.As<v8::String>() : Local<v8::String>();
}
static Local<v8::UnboundScript> compile_again(v8::Isolate *iso, Local<v8::String> source, const Bytecode &code = {}, bool notes = false) {
  Local<v8::UnboundScript> made;
  if (source.IsEmpty()) return made;
  v8::ScriptOrigin origin(v8::String::Empty(iso), 0, 0, true);
  v8::ScriptCompiler::Source all(source, origin, nt_saved_code(code.bytes.get(), code.len));
  (void)v8::ScriptCompiler::CompileUnboundScript(iso, &all, code.len ? v8::ScriptCompiler::kConsumeCodeCache : notes ? v8::ScriptCompiler::kProduceCompileHints : v8::ScriptCompiler::kNoCompileOptions).ToLocal(&made);
  nt_count_code(all.GetCachedData());
  return made;
}
// What a JSON string without its quotes says. False for half a character, which UTF-8 can't say.
static bool unescape(std::string_view text, std::string *o) {
  o->clear();
  o->reserve(text.size());
  for (size_t at = 0;;) {
    size_t next = text.find('\\', at);
    o->append(text.substr(at, next == text.npos ? next : next - at));
    if (next == text.npos) return true;
    if (next + 1 >= text.size()) return false;
    char c = text[next + 1];
    at = next + 2;
    constexpr std::string_view kNames = "\"\\/bfnrt", kMeans = "\"\\/\b\f\n\r\t";
    if (size_t i = kNames.find(c); i != kNames.npos) {
      o->push_back(kMeans[i]);
      continue;
    }
    unsigned u = 0;
    if (c != 'u' || at + 4 > text.size()) return false;
    auto [stop, e] = std::from_chars(text.data() + at, text.data() + at + 4, u, 16);
    if (e != std::errc() || stop != text.data() + at + 4 || (u >= 0xd800 && u < 0xe000)) return false;
    at += 4;
    if (u < 0x80) o->push_back(char(u));
    else if (u < 0x800) o->append({char(0xc0 | u >> 6), char(0x80 | (u & 63))});
    else o->append({char(0xe0 | u >> 12), char(0x80 | (u >> 6 & 63)), char(0x80 | (u & 63))});
  }
}
// Keeps the script among those that [[nt_v8_code_recorded]] tells of.
static void note_driver(nt_v8_rt *rt, std::string text, Local<v8::String> source, Local<v8::UnboundScript> made) {
  size_t units = size_t(source->Length());
  rt->known.all.push_back({{}, std::move(text), {}, 0, 0, 0, units, v8::Global<v8::String>(rt->iso, source), v8::Global<v8::UnboundScript>(rt->iso, made), {}});
  Known &k = rt->known.all.back();
  k.is_driver = true;
  rt->known.by_url.emplace(k.url, std::prev(rt->known.all.end()));
  rt->known.units += units;
}
static bool run_again(nt_v8_rt *rt, Session &s, std::string_view asked, bool *is_new, std::string_view *text) {
  Again a;
  if (!read_again(rt, asked, &a)) return false;
  int id = a.id, world = a.world;
  Inspector *i = s.owner;
  *text = a.text;
  *is_new = i->again != *text;
  // What is new is V8's to run, unless its bytecode is here or somebody notes what runs.
  bool is_first = *is_new && i->again.empty(), is_noted = is_first && (nt_recording() || nt_v8_code_notes() >= 0);
  if (*is_new && !(is_first && (is_noted || nt_has_code()))) return false;
  v8::Isolate *iso = rt->iso;
  Local<v8::Context> cx;
  if (!i->inspector->contextById(world).ToLocal(&cx)) return false;
  bool is_ours = false;
  for (auto &w : rt->worlds) is_ours |= w && w->told_as == world && !w->context.IsEmpty() && root_of(*w->group) == s.group;
  if (!is_ours) return false;
  v8::Context::Scope cs(cx);
  v8::TryCatch caught(iso);
  if (std::string plain; is_first && unescape(*text, &plain)) {
    Bytecode code = nt_find_code(plain, false);
    Local<v8::String> source;
    Local<v8::UnboundScript> made;
    if ((code.len || is_noted) && nt_str(iso, plain.data(), plain.size()).ToLocal(&source)) made = compile_again(iso, source, code, is_noted);
    if (!made.IsEmpty()) {
      if (!code.len) note_driver(rt, std::move(plain), source, made);
      i->again = *text;
      i->again_script.Reset(iso, made);
      *is_new = false;
    }
  }
  if (*is_new) return false;
  if (i->again_script.IsEmpty()) {
    Local<v8::UnboundScript> made = compile_again(iso, source_of(iso, cx, *text));
    if (made.IsEmpty()) return false;
    i->again_script.Reset(iso, made);
  }
  Local<Value> value;
  {
    v8::MicrotasksScope microtasks(cx, v8::MicrotasksScope::kRunMicrotasks);
    // A driver may do so whatever the page's policy says.
    bool may = cx->IsCodeGenerationFromStringsAllowed();
    cx->AllowCodeGenerationFromStrings(true);
    bool ran = i->again_script.Get(iso)->BindToCurrentContext()->Run(cx).ToLocal(&value);
    cx->AllowCodeGenerationFromStrings(may);
    if (!ran) return false;
  }
  void *made = v8_inspector__V8InspectorSession__wrapObject(s.session, static_cast<const v8::Context *>(raw(cx)), static_cast<const Value *>(raw(value)), {}, false);
  if (!made) return false;
  std::string cbor = bytes_of(v8_inspector__RemoteObject__toBytes(made));
  v8_inspector__RemoteObject__DELETE(made);
  queue(s, "{\"id\":" + std::to_string(id) + ",\"result\":{\"result\":" + json_of(reinterpret_cast<const uint8_t *>(cbor.data()), cbor.size()) + "}}");
  return true;
}

// V8 keeps what a group logged for sessions to come. Another page can get the number of one that is gone, and
// must not find its words.
void nt_inspector_forget(nt_v8_rt *rt, uint32_t group) {
  if (!rt->inspector || rt->groups.count(group)) return;
  for (auto &[id, s] : rt->inspector->sessions)
    if (s->group == group) return;
  rt->inspector->inspector->resetContextGroup(number(group));
}
bool nt_inspected(const nt_v8_rt *rt, uint32_t group) {
  if (!rt->inspector) return false;
  auto g = rt->groups.find(group);
  if (g != rt->groups.end()) group = root_of(*g->second);
  for (auto &[id, s] : rt->inspector->sessions)
    if (s->group == group) return true;
  return false;
}
void nt_inspector_free(nt_v8_rt *rt) {
  Inspector *i = rt->inspector;
  if (!i) return;
  Enter e(rt);
  for (auto &[id, s] : i->sessions) v8_inspector__V8InspectorSession__DELETE(s->session);
  v8_inspector__V8Inspector__DELETE(i->inspector);
  rt->inspector = nullptr;
  delete i;
}

extern "C" {

void nt_v8_inspect_frame(nt_v8_rt *rt, uint32_t group, uint32_t root, uint32_t frame) {
  std::unique_ptr<Group> &g = rt->groups[group];
  if (!g) {
    g = std::make_unique<Group>();
    g->id = group;
  }
  g->root = root;
  g->frame = frame;
}
uint32_t nt_v8_inspected_as(nt_v8_rt *rt, uint32_t world) {
  if (!rt->inspector || world >= rt->worlds.size() || !rt->worlds[world]) return 0;
  return uint32_t(rt->worlds[world]->told_as);
}
void nt_v8_on_pause(nt_v8_rt *rt, nt_v8_pause pause) { rt->pause = pause; }
void nt_v8_inspect(nt_v8_rt *rt, uint32_t group, uint32_t id, const uint8_t *json, size_t len) {
  Enter e(rt);
  v8::Isolate *iso = rt->iso;
  // Playwright and Puppeteer write the method first, and what follows can be a script of some 100 KB.
  std::string_view asked(reinterpret_cast<const char *>(json), len);
  size_t start = asked.starts_with("{\"id\":") ? asked.find_first_not_of("0123456789", 6) : 0;
  if (start != asked.npos && asked.substr(start).starts_with(",\"method\":\"Runtime.")) asked = {};
  if (!rt->shows_sources) rt->shows_sources = asked.find("\"Debugger.") != asked.npos || asked.find("\"Profiler.") != asked.npos;
  if (!rt->inspector) {
    Inspector *i = rt->inspector = new Inspector;
    i->rt = rt;
    v8_inspector__V8InspectorClient__BASE__CONSTRUCT(&i->client);
    i->inspector = v8_inspector__V8Inspector__create(iso, reinterpret_cast<vi::V8InspectorClient *>(&i->client));
    for (auto &w : rt->worlds)
      if (w && !w->context.IsEmpty()) nt_inspector_world(rt, w.get(), true);
  }
  Inspector *i = rt->inspector;
  std::string_view message(reinterpret_cast<const char *>(json), len);
  // Only this runs no script of a world that has no globals.
  bool enables = is_call(message, "\"Runtime.enable\"");
  std::unique_ptr<Session> &s = i->sessions[id];
  bool is_first = !s;
  if (is_first) {
    s = std::make_unique<Session>();
    s->owner = i;
    s->group = group;
  }
  if (is_first || !enables)
    for (size_t k = 0; k < rt->worlds.size(); k++) {
      World *w = rt->worlds[k].get();
      if (w && w->context.IsEmpty() && root_of(*w->group) == group && (!enables || (!w->told_as && !nt_inspector_tell(rt, w)))) nt_world(rt, uint32_t(k));
    }
  if (is_first) {
    v8_inspector__V8Inspector__Channel__BASE__CONSTRUCT(&s->channel);
    s->session = v8_inspector__V8Inspector__connect(i->inspector, number(group), reinterpret_cast<vi::V8Inspector::Channel *>(&s->channel), {}, vi::V8Inspector::kFullyTrusted);
  }
  bool is_new = false;
  std::string_view script;
  if (run_again(rt, *s, message, &is_new, &script)) return;
  size_t before = s->replies.size();
  std::string cbor;
  if (nt_to_cbor(json, len, &cbor)) {
    v8_inspector__V8InspectorSession__dispatchProtocolMessage(s->session, view(cbor.data(), cbor.size()));
  } else {
    Wide text(iso, json, len);
    v8_inspector__V8InspectorSession__dispatchProtocolMessage(s->session, text.text);
  }
  // At a breakpoint the host goes on, and the client may have left.
  Session *left = session_of(rt, id);
  if (!left) return;
  if (is_new && left->replies.size() > before && left->replies.back().find(",\"result\":{\"result\":{\"type\":\"object\"") < 20) {
    i->again = script;
    i->again_script.Reset();
  }
  if (enables && !left->hears_worlds) {
    left->hears_worlds = true;
    // After the worlds that V8 told of, and before what they logged.
    size_t at = std::min(before, left->replies.size());
    while (at < left->replies.size() && is_new_world(left->replies[at])) at++;
    std::vector<World *> waiting;
    for (auto &w : rt->worlds)
      if (is_waiting(w.get()) && root_of(*w->group) == left->group) waiting.push_back(w.get());
    std::sort(waiting.begin(), waiting.end(), [](World *a, World *b) { return a->told_as < b->told_as; });
    for (World *w : waiting) left->replies.insert(left->replies.begin() + ptrdiff_t(at++), new_world(*w));
  } else if (is_call(message, "\"Runtime.disable\"")) {
    left->hears_worlds = false;
  } else if (!enables && len < 4096 && (message.find("Runtime.enable") != message.npos || message.find("Runtime.disable") != message.npos)) {
    left->is_odd = true;
  }
}
void nt_v8_inspect_close(nt_v8_rt *rt, uint32_t id) {
  if (!rt->inspector) return;
  auto s = rt->inspector->sessions.find(id);
  if (s == rt->inspector->sessions.end()) return;
  Enter e(rt);
  uint32_t group = s->second->group;
  v8_inspector__V8InspectorSession__DELETE(s->second->session);
  rt->inspector->sessions.erase(s);
  nt_inspector_forget(rt, group);
}
int32_t nt_v8_take_inspected(nt_v8_rt *rt, uint32_t id, nt_v8_text *o) {
  *o = {nullptr, 0};
  Session *s = session_of(rt, id);
  if (!s || s->replies.empty()) return 0;
  s->taken = std::move(s->replies.front());
  s->replies.pop_front();
  if (is_log(s->taken)) s->logged -= s->taken.size();
  *o = {s->taken.data(), s->taken.size()};
  return 1;
}
int32_t nt_v8_inspected_node(nt_v8_rt *rt, uint32_t session, const uint8_t *id, size_t len, nt_v8_node *o) {
  Session *s = session_of(rt, session);
  if (!s) return 0;
  Enter e(rt);
  Wide text(rt->iso, id, len);
  const Value *v = nullptr;
  const v8::Context *cx = nullptr;
  vi::StringBuffer *error = nullptr, *group = nullptr;
  bool found = v8_inspector__V8InspectorSession__unwrapObject(s->session, &error, text.text, &v, &cx, &group);
  if (error) v8_inspector__StringBuffer__DELETE(error);
  if (group) v8_inspector__StringBuffer__DELETE(group);
  return found && nt_node_of(v, o);
}
int32_t nt_v8_inspected_home(nt_v8_rt *rt, uint32_t session, const uint8_t *id, size_t len, nt_v8_page *page, uint32_t *world, nt_v8_arg *what, nt_v8_text *o) {
  *what = {NT_V8_UNDEFINED, 0, 0, 0, 0, 0};
  *o = {nullptr, 0};
  Session *s = session_of(rt, session);
  if (!s) return 0;
  Enter e(rt);
  Wide text(rt->iso, id, len);
  const Value *v = nullptr;
  const v8::Context *cx = nullptr;
  vi::StringBuffer *error = nullptr, *group = nullptr;
  bool found = v8_inspector__V8InspectorSession__unwrapObject(s->session, &error, text.text, &v, &cx, &group);
  if (error) v8_inspector__StringBuffer__DELETE(error);
  rt->lent.clear();
  if (group) {
    Words3 raw = v8_inspector__StringBuffer__string(*group);
    vi::StringView t;
    memcpy(static_cast<void *>(&t), &raw, sizeof t);
    Local<v8::String> name;
    bool made = t.is8Bit() ? v8::String::NewFromOneByte(rt->iso, t.characters8(), v8::NewStringType::kNormal, int(t.length())).ToLocal(&name)
                           : v8::String::NewFromTwoByte(rt->iso, t.characters16(), v8::NewStringType::kNormal, int(t.length())).ToLocal(&name);
    if (made) {
      rt->lent.resize(name->Utf8Length(rt->iso));
      rt->lent.resize(name->WriteUtf8(rt->iso, rt->lent.data(), rt->lent.size(), v8::String::WriteFlags::kReplaceInvalidUtf8));
    }
    v8_inspector__StringBuffer__DELETE(group);
  }
  if (!found) return 0;
  *o = {rt->lent.data(), rt->lent.size()};
  nt_describe(rt, local<v8::Context>(cx), local<Value>(v), page, world, what);
  return 1;
}
nt_v8_val nt_v8_inspected_place(nt_v8_rt *rt, nt_v8_val function, uint32_t *script, int32_t *line, int32_t *column) {
  *script = 0;
  *line = *column = -1;
  Enter e(rt);
  Local<Value> v = nt_value(rt, function);
  if (!v->IsFunction()) return 0;
  Local<v8::Function> f = v.As<v8::Function>();
  Local<Value> inner = f->GetBoundFunction();
  if (inner->IsFunction()) f = inner.As<v8::Function>();
  *script = uint32_t(f->ScriptId());
  *line = f->GetScriptLineNumber();
  *column = f->GetScriptColumnNumber();
  return nt_make(rt, f);
}
int32_t nt_v8_inspected_object(nt_v8_rt *rt, uint32_t session, uint32_t world, nt_v8_val value, const uint8_t *group, size_t len, nt_v8_text *o) {
  *o = {nullptr, 0};
  Session *s = session_of(rt, session);
  if (!s) return 0;
  Enter e(rt);
  Local<v8::Context> cx = nt_world(rt, world)->context.Get(rt->iso);
  v8::Context::Scope cs(cx);
  Wide text(rt->iso, group, len);
  void *made = v8_inspector__V8InspectorSession__wrapObject(s->session, static_cast<const v8::Context *>(raw(cx)), static_cast<const Value *>(raw(nt_value(rt, value))), text.text, false);
  if (!made) return 0;
  std::string cbor = bytes_of(v8_inspector__RemoteObject__toBytes(made));
  v8_inspector__RemoteObject__DELETE(made);
  rt->lent = json_of(reinterpret_cast<const uint8_t *>(cbor.data()), cbor.size());
  if (rt->lent.empty()) return 0;
  *o = {rt->lent.data(), rt->lent.size()};
  return 1;
}
void nt_v8_inspect_error(nt_v8_rt *rt, uint32_t world, nt_v8_val error, const uint8_t *message, size_t len, const uint8_t *url, size_t url_len, uint32_t line, uint32_t column, uint32_t script, uint32_t muted) {
  Inspector *i = rt->inspector;
  if (!i) return;
  Enter e(rt);
  Local<v8::Context> cx = nt_world(rt, world)->context.Get(rt->iso);
  v8::Context::Scope cs(cx);
  Local<Value> v = nt_value(rt, error);
  Wide text(rt->iso, message, len), from(rt->iso, url, url_len);
  Local<v8::StackTrace> stack = v8::Exception::GetStackTrace(v);
  // Only errors know their stack. That of anything else is the one of the last that was thrown.
  if (stack.IsEmpty() && !v->IsNativeError() && !rt->thrown_at.IsEmpty()) {
    stack = rt->thrown_at.Get(rt->iso);
    if (!stack->GetFrameCount() || uint32_t(stack->GetFrame(rt->iso, 0)->GetLineNumber()) != line || uint32_t(stack->GetFrame(rt->iso, 0)->GetScriptId()) != script) stack.Clear();
  }
  void *trace = stack.IsEmpty() ? nullptr : v8_inspector__V8Inspector__createStackTrace(i->inspector, *static_cast<const v8::StackTrace *>(raw(stack)));
  constexpr std::string_view kRejected = "Uncaught (in promise)";
  bool rejected = std::string_view(reinterpret_cast<const char *>(message), len).substr(0, kRejected.size()) == kRejected;
  vi::StringView title = view(kRejected.data(), rejected ? kRejected.size() : 8);
  if (muted) title = text.text;
  v8_inspector__V8Inspector__exceptionThrown(i->inspector, *static_cast<const v8::Context *>(raw(cx)), title, muted ? nullptr : static_cast<const Value *>(raw(v)), text.text, from.text, line, column, trace, int(script));
}

// Callbacks of rusty_v8's channel and client.
void v8_inspector__V8Inspector__Channel__BASE__sendResponse(void *self, int id, vi::StringBuffer *b) { deliver(self, b, id); }
void v8_inspector__V8Inspector__Channel__BASE__sendNotification(void *self, vi::StringBuffer *b) { deliver(self, b); }
void v8_inspector__V8Inspector__Channel__BASE__flushProtocolNotifications(void *) {}
int64_t v8_inspector__V8InspectorClient__BASE__generateUniqueId(void *self) {
  // A world that clients know keeps its name. V8 asks for the two halves in turn.
  for (int64_t &n : static_cast<Inspector *>(self)->names)
    if (n) return std::exchange(n, 0);
  return next_name();
}
void v8_inspector__V8InspectorClient__BASE__runMessageLoopOnPause(void *self, int) {
  auto *i = static_cast<Inspector *>(self);
  if (i->paused || !i->rt->pause) return;
  i->paused = true;
  // A script at a breakpoint isn't one without an end.
  bool was = i->rt->watch.held.exchange(true);
  while (i->paused) i->rt->pause(i->rt->user);
  i->rt->watch.held.store(was);
}
void v8_inspector__V8InspectorClient__BASE__quitMessageLoopOnPause(void *self) { static_cast<Inspector *>(self)->paused = false; }
void v8_inspector__V8InspectorClient__BASE__runIfWaitingForDebugger(void *, int) {}
void v8_inspector__V8InspectorClient__BASE__consoleAPIMessage(void *, int, int, const vi::StringView &, const vi::StringView &, unsigned, unsigned, void *) {}
void *v8_inspector__V8InspectorClient__BASE__valueSubtype(void *, const void *, const Value *v) {
  nt_v8_node node;
  if (nt_node_of(v, &node)) return v8_inspector__StringBuffer__create(view("node", 4));
  Local<Value> l;
  memcpy(static_cast<void *>(&l), &v, sizeof v);
  return nt_is_dom_exception(l) ? v8_inspector__StringBuffer__create(view("error", 5)) : nullptr;
}
// The inspector ignores the subtype of an object without a description. Chromium's is like `div#id.class`.
void *v8_inspector__V8InspectorClient__BASE__descriptionForValueSubtype(void *self, const void *, const Value *v) {
  nt_v8_node node;
  if (!nt_node_of(v, &node)) return nullptr;
  Local<Value> l;
  memcpy(static_cast<void *>(&l), &v, sizeof v);
  v8::Isolate *iso = static_cast<Inspector *>(self)->rt->iso;
  v8::String::Utf8Value name(iso, l.As<v8::Object>()->GetConstructorName());
  return v8_inspector__StringBuffer__create(view(*name, *name ? size_t(name.length()) : 0));
}
const void *v8_inspector__V8InspectorClient__BASE__ensureDefaultContextInGroup(void *self, int group) {
  nt_v8_rt *rt = static_cast<Inspector *>(self)->rt;
  for (auto &w : rt->worlds)
    if (w && w->main && number(w->group->id) == group) return raw(nt_world(rt, w->id)->context.Get(rt->iso));
  return nullptr;
}
void *v8_inspector__V8InspectorClient__BASE__resourceNameToUrl(void *, const vi::StringView &) { return nullptr; }

// Parts of rusty_v8 that the shim never constructs, so nothing can call these.
#define NT_UNUSED(name) [[noreturn]] void name() { nt_die(#name); }
NT_UNUSED(v8_inspector__V8InspectorSession__Inspectable__BASE__DROP)
NT_UNUSED(v8_inspector__V8InspectorSession__Inspectable__BASE__get)
NT_UNUSED(crdtp__DomainDispatcher__BASE__Dispatch)
NT_UNUSED(crdtp__DomainDispatcher__BASE__Drop)
NT_UNUSED(crdtp__FallthroughCallback__Drop)
NT_UNUSED(crdtp__FallthroughCallback__Run)
NT_UNUSED(crdtp__FrontendChannel__BASE__flushProtocolNotifications)
NT_UNUSED(crdtp__FrontendChannel__BASE__sendProtocolNotification)
NT_UNUSED(crdtp__FrontendChannel__BASE__sendProtocolResponse)
NT_UNUSED(rusty_v8_RustObj_drop)
NT_UNUSED(rusty_v8_RustObj_get_name)
NT_UNUSED(rusty_v8_RustObj_trace)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__DROP)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnAllocatePages)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnDecommitPages)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnFreePages)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnPagesAllocated)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnRecommitPages)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnReleasePages)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__OnSetPermissions)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__PostDelayedTask)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__PostIdleTask)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__PostNonNestableDelayedTask)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__PostNonNestableTask)
NT_UNUSED(v8__Platform__CustomPlatform__BASE__PostTask)
NT_UNUSED(v8__ValueDeserializer__Delegate__GetSharedArrayBufferFromId)
NT_UNUSED(v8__ValueDeserializer__Delegate__GetWasmModuleFromId)
NT_UNUSED(v8__ValueDeserializer__Delegate__ReadHostObject)
NT_UNUSED(v8__ValueSerializer__Delegate__FreeBufferMemory)
NT_UNUSED(v8__ValueSerializer__Delegate__GetSharedArrayBufferId)
NT_UNUSED(v8__ValueSerializer__Delegate__GetWasmModuleTransferId)
NT_UNUSED(v8__ValueSerializer__Delegate__HasCustomHostObject)
NT_UNUSED(v8__ValueSerializer__Delegate__IsHostObject)
NT_UNUSED(v8__ValueSerializer__Delegate__ReallocateBufferMemory)
NT_UNUSED(v8__ValueSerializer__Delegate__ThrowDataCloneError)
NT_UNUSED(v8__ValueSerializer__Delegate__WriteHostObject)

}  // extern "C"
