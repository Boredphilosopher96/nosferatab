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

// The channel and the client are C++ objects of one pointer (their vtable) that rusty_v8
// constructs in place. They come first, so that a callback can get back to the session.
struct nt_v8_inspector {
  void *channel;
  void *client;
  nt_v8_ctx *ctx;
  vi::V8Inspector *inspector;
  vi::V8InspectorSession *session;
  nt_v8_inspector_out out;
  nt_v8_inspector_pause pause;
  uint64_t user;
};

namespace {
constexpr int kGroup = 1;
static_assert(sizeof(vi::V8Inspector::Channel) == sizeof(void *));
static_assert(sizeof(vi::V8InspectorClient) == sizeof(void *));

nt_v8_inspector *of_channel(void *p) { return reinterpret_cast<nt_v8_inspector *>(p); }
nt_v8_inspector *of_client(void *p) { return reinterpret_cast<nt_v8_inspector *>(static_cast<void **>(p) - 1); }
vi::StringView view(const char *s, size_t n) { return {reinterpret_cast<const uint8_t *>(s), n}; }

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
void deliver(nt_v8_inspector *i, vi::StringBuffer *b) {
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
  i->out(i->user, r.data(), r.size());
}
}  // namespace

extern "C" {

nt_v8_inspector *nt_v8_inspector_new(nt_v8_ctx *c, const char *name, size_t len, nt_v8_inspector_out out_fn, nt_v8_inspector_pause pause, uint64_t user) {
  v8::Isolate *iso = c->rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  auto *i = new nt_v8_inspector{nullptr, nullptr, c, nullptr, nullptr, out_fn, pause, user};
  v8_inspector__V8Inspector__Channel__BASE__CONSTRUCT(&i->channel);
  v8_inspector__V8InspectorClient__BASE__CONSTRUCT(&i->client);
  i->inspector = v8_inspector__V8Inspector__create(iso, reinterpret_cast<vi::V8InspectorClient *>(&i->client));
  Local<v8::Context> cx = c->handle.Get(iso);
  auto *raw = static_cast<const v8::Context *>(out(cx));
  v8_inspector__V8Inspector__contextCreated(i->inspector, *raw, kGroup, view(name, len), view("{\"isDefault\":true}", 18));
  i->session = v8_inspector__V8Inspector__connect(i->inspector, kGroup, reinterpret_cast<vi::V8Inspector::Channel *>(&i->channel), {}, vi::V8Inspector::kFullyTrusted);
  return i;
}
void nt_v8_inspector_send(nt_v8_inspector *i, const char *json, size_t len) {
  v8::Isolate *iso = i->ctx->rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  // An 8-bit view is Latin-1, so text beyond ASCII goes over as UTF-16.
  bool ascii = true;
  for (size_t k = 0; k < len; k++) ascii &= uint8_t(json[k]) < 0x80;
  if (ascii) return v8_inspector__V8InspectorSession__dispatchProtocolMessage(i->session, view(json, len));
  Local<v8::String> s;
  if (!nt_str(iso, json, len).ToLocal(&s)) return;
  std::vector<uint16_t> wide(size_t(s->Length()));
  s->Write(iso, 0, uint32_t(wide.size()), wide.data());
  v8_inspector__V8InspectorSession__dispatchProtocolMessage(i->session, {wide.data(), wide.size()});
}
void nt_v8_inspector_free(nt_v8_inspector *i) {
  if (!i) return;
  v8::Isolate *iso = i->ctx->rt->iso;
  {
    v8::Isolate::Scope is(iso);
    v8::HandleScope hs(iso);
    v8_inspector__V8InspectorSession__DELETE(i->session);
    Local<v8::Context> cx = i->ctx->handle.Get(iso);
    v8_inspector__V8Inspector__contextDestroyed(i->inspector, *static_cast<const v8::Context *>(out(cx)));
    v8_inspector__V8Inspector__DELETE(i->inspector);
  }
  delete i;
}

// Callbacks of rusty_v8's channel and client.
void v8_inspector__V8Inspector__Channel__BASE__sendResponse(void *self, int, vi::StringBuffer *b) { deliver(of_channel(self), b); }
void v8_inspector__V8Inspector__Channel__BASE__sendNotification(void *self, vi::StringBuffer *b) { deliver(of_channel(self), b); }
void v8_inspector__V8Inspector__Channel__BASE__flushProtocolNotifications(void *) {}
int64_t v8_inspector__V8InspectorClient__BASE__generateUniqueId(void *) { static int64_t next; return ++next; }
void v8_inspector__V8InspectorClient__BASE__runMessageLoopOnPause(void *self, int) { if (auto *i = of_client(self); i->pause) i->pause(i->user, 1); }
void v8_inspector__V8InspectorClient__BASE__quitMessageLoopOnPause(void *self) { if (auto *i = of_client(self); i->pause) i->pause(i->user, 0); }
void v8_inspector__V8InspectorClient__BASE__runIfWaitingForDebugger(void *, int) {}
void v8_inspector__V8InspectorClient__BASE__consoleAPIMessage(void *, int, int, const vi::StringView &, const vi::StringView &, unsigned, unsigned, void *) {}
void *v8_inspector__V8InspectorClient__BASE__valueSubtype(void *, const void *, const void *) { return nullptr; }
void *v8_inspector__V8InspectorClient__BASE__descriptionForValueSubtype(void *, const void *, const void *) { return nullptr; }
const void *v8_inspector__V8InspectorClient__BASE__ensureDefaultContextInGroup(void *self, int) {
  nt_v8_inspector *i = of_client(self);
  return out(i->ctx->handle.Get(i->ctx->rt->iso));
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
