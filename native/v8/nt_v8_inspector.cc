// The inspector, and the callbacks that rusty_v8's binding object expects its embedder to define.
#include "nt_v8_internal.h"

#include "v8-inspector.h"

namespace vi = v8_inspector;

namespace {
struct Words3 { void *p[3]; };
}  // namespace

extern "C" {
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
}

// A channel or client is a C++ object of one pointer (its vtable) that rusty_v8 constructs in
// place. It comes first in its struct, so that a callback can get back to the struct.
struct Session {
  void *channel = nullptr;
  vi::V8InspectorSession *session = nullptr;
  std::deque<std::string> replies;
  std::string taken;
};
struct Inspector {
  void *client = nullptr;
  nt_v8_rt *rt = nullptr;
  vi::V8Inspector *inspector = nullptr;
  bool paused = false;
  std::unordered_map<uint32_t, std::unique_ptr<Session>> sessions;
};

namespace {
constexpr int kGroup = 1;
static_assert(sizeof(vi::V8Inspector::Channel) == sizeof(void *));
static_assert(sizeof(vi::V8InspectorClient) == sizeof(void *));

vi::StringView view(const void *s, size_t n) { return {static_cast<const uint8_t *>(s), n}; }

void append(std::string &r, uint32_t c) {
  if (c < 0x80) { r += char(c); return; }
  if (c < 0x800) { r += char(0xc0 | c >> 6); }
  else {
    if (c < 0x10000) r += char(0xe0 | c >> 12);
    else { r += char(0xf0 | c >> 18); r += char(0x80 | (c >> 12 & 63)); }
    r += char(0x80 | (c >> 6 & 63));
  }
  r += char(0x80 | (c & 63));
}
void deliver(void *channel, vi::StringBuffer *b) {
  Words3 raw = v8_inspector__StringBuffer__string(*b);
  vi::StringView v;
  static_assert(sizeof v == sizeof raw);
  memcpy(static_cast<void *>(&v), &raw, sizeof v);
  std::string r;
  r.reserve(v.length());
  for (size_t k = 0; k < v.length(); k++) {
    uint32_t c = v.is8Bit() ? v.characters8()[k] : v.characters16()[k];
    if (!v.is8Bit() && c >= 0xd800 && c < 0xe000) {
      uint32_t d = k + 1 < v.length() ? v.characters16()[k + 1] : 0;
      if (c < 0xdc00 && d >= 0xdc00 && d < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); k++; }
      else c = 0xfffd;
    }
    append(r, c);
  }
  v8_inspector__StringBuffer__DELETE(b);
  static_cast<Session *>(channel)->replies.push_back(std::move(r));
}
}  // namespace

void nt_inspector_world(nt_v8_rt *rt, World *w, bool open) {
  Inspector *i = rt->inspector;
  if (!i) return;
  Local<v8::Context> cx = w->context.Get(rt->iso);
  auto &c = *static_cast<const v8::Context *>(raw(cx));
  if (!open) return v8_inspector__V8Inspector__contextDestroyed(i->inspector, c);
  std::string aux = std::string("{\"isDefault\":") + (w->id ? "false" : "true") + ",\"type\":\"" + (w->id ? "isolated" : "default") + "\"}";
  v8_inspector__V8Inspector__contextCreated(i->inspector, c, kGroup, view(w->name.data(), w->name.size()), view(aux.data(), aux.size()));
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

void nt_v8_on_pause(nt_v8_rt *rt, nt_v8_pause pause) { rt->pause = pause; }
void nt_v8_inspect(nt_v8_rt *rt, uint32_t id, const uint8_t *json, size_t len) {
  Enter e(rt);
  v8::Isolate *iso = rt->iso;
  if (!rt->inspector) {
    Inspector *i = rt->inspector = new Inspector;
    i->rt = rt;
    v8_inspector__V8InspectorClient__BASE__CONSTRUCT(&i->client);
    i->inspector = v8_inspector__V8Inspector__create(iso, reinterpret_cast<vi::V8InspectorClient *>(&i->client));
    for (auto &w : rt->worlds)
      if (w) nt_inspector_world(rt, w.get(), true);
  }
  Inspector *i = rt->inspector;
  std::unique_ptr<Session> &s = i->sessions[id];
  if (!s) {
    s = std::make_unique<Session>();
    v8_inspector__V8Inspector__Channel__BASE__CONSTRUCT(&s->channel);
    s->session = v8_inspector__V8Inspector__connect(i->inspector, kGroup, reinterpret_cast<vi::V8Inspector::Channel *>(&s->channel), {}, vi::V8Inspector::kFullyTrusted);
  }
  // An 8-bit view is Latin-1, so text beyond ASCII goes over as UTF-16.
  bool ascii = true;
  for (size_t k = 0; k < len; k++) ascii &= json[k] < 0x80;
  if (ascii) return v8_inspector__V8InspectorSession__dispatchProtocolMessage(s->session, view(json, len));
  Local<v8::String> text;
  if (!nt_str(iso, json, len).ToLocal(&text)) return;
  std::vector<uint16_t> wide(size_t(text->Length()));
  text->Write(iso, 0, uint32_t(wide.size()), wide.data());
  v8_inspector__V8InspectorSession__dispatchProtocolMessage(s->session, {wide.data(), wide.size()});
}
void nt_v8_inspect_close(nt_v8_rt *rt, uint32_t id) {
  if (!rt->inspector) return;
  auto s = rt->inspector->sessions.find(id);
  if (s == rt->inspector->sessions.end()) return;
  Enter e(rt);
  v8_inspector__V8InspectorSession__DELETE(s->second->session);
  rt->inspector->sessions.erase(s);
}
int32_t nt_v8_take_inspected(nt_v8_rt *rt, uint32_t id, nt_v8_text *o) {
  *o = {nullptr, 0};
  if (!rt->inspector) return 0;
  auto s = rt->inspector->sessions.find(id);
  if (s == rt->inspector->sessions.end() || s->second->replies.empty()) return 0;
  s->second->taken = std::move(s->second->replies.front());
  s->second->replies.pop_front();
  *o = {s->second->taken.data(), s->second->taken.size()};
  return 1;
}

// Callbacks of rusty_v8's channel and client.
void v8_inspector__V8Inspector__Channel__BASE__sendResponse(void *self, int, vi::StringBuffer *b) { deliver(self, b); }
void v8_inspector__V8Inspector__Channel__BASE__sendNotification(void *self, vi::StringBuffer *b) { deliver(self, b); }
void v8_inspector__V8Inspector__Channel__BASE__flushProtocolNotifications(void *) {}
int64_t v8_inspector__V8InspectorClient__BASE__generateUniqueId(void *) { static int64_t next; return ++next; }
void v8_inspector__V8InspectorClient__BASE__runMessageLoopOnPause(void *self, int) {
  auto *i = static_cast<Inspector *>(self);
  if (i->paused || !i->rt->pause) return;
  i->paused = true;
  while (i->paused) i->rt->pause(i->rt->user);
}
void v8_inspector__V8InspectorClient__BASE__quitMessageLoopOnPause(void *self) { static_cast<Inspector *>(self)->paused = false; }
void v8_inspector__V8InspectorClient__BASE__runIfWaitingForDebugger(void *, int) {}
void v8_inspector__V8InspectorClient__BASE__consoleAPIMessage(void *, int, int, const vi::StringView &, const vi::StringView &, unsigned, unsigned, void *) {}
void *v8_inspector__V8InspectorClient__BASE__valueSubtype(void *, const void *, const void *) { return nullptr; }
void *v8_inspector__V8InspectorClient__BASE__descriptionForValueSubtype(void *, const void *, const void *) { return nullptr; }
const void *v8_inspector__V8InspectorClient__BASE__ensureDefaultContextInGroup(void *self, int) {
  nt_v8_rt *rt = static_cast<Inspector *>(self)->rt;
  for (auto &w : rt->worlds)
    if (w) return raw(w->context.Get(rt->iso));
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

#ifdef __APPLE__
// The unwind tables of Rust's core library, which comes with V8's Temporal, name this function. No
// Rust code here unwinds: it is built to abort on a panic.
[[gnu::weak]] void rust_eh_personality() { nt_die("a Rust panic"); }
#endif

}  // extern "C"
