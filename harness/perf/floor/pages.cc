// What does one more page with script cost V8? Opens pages with 120 interfaces built on first use,
// runs the same small app in each, and keeps all of them open.
//   pages PAGES PAGES_PER_ISOLATE [collect] [--v8-flag...]
// `collect` asks V8 to give memory back after each page has loaded, as a browser can while it's idle.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "common.h"
using namespace v8;

static void call(const FunctionCallbackInfo<Value> &i) { i.GetReturnValue().Set(1); }
static Local<String> text(Isolate *iso, const std::string &s) {
  return String::NewFromUtf8(iso, s.c_str(), NewStringType::kInternalized, int(s.size())).ToLocalChecked();
}
struct Table { Global<FunctionTemplate> made[120]; Global<ObjectTemplate> global; };
static void on_first_use(Local<Name>, const PropertyCallbackInfo<Value> &i) {
  auto *iso = i.GetIsolate();
  auto &slot = static_cast<Table *>(iso->GetData(0))->made[i.Data().As<Int32>()->Value()];
  if (slot.IsEmpty()) {
    int c = i.Data().As<Int32>()->Value();
    auto t = FunctionTemplate::New(iso, call);
    t->SetClassName(text(iso, "Iface" + std::to_string(c)));
    t->InstanceTemplate()->SetInternalFieldCount(5);
    for (int m = 0; m < 25; m++) {
      auto name = text(iso, "member" + std::to_string((c * 7 + m) % 900));
      if (m % 2) t->PrototypeTemplate()->SetAccessorProperty(name, FunctionTemplate::New(iso, call), FunctionTemplate::New(iso, call));
      else t->PrototypeTemplate()->Set(name, FunctionTemplate::New(iso, call));
    }
    slot.Reset(iso, t);
  }
  i.GetReturnValue().Set(slot.Get(iso)->GetFunction(iso->GetCurrentContext()).ToLocalChecked().As<Value>());
}
// Touches 10 interfaces, makes 200 wrappers and 1,000 small objects, and keeps some closures.
static const char *kApp =
    "const nodes = []; for (let i = 0; i < 200; i++) nodes.push(new globalThis['Iface' + i % 10 * 7]);"
    "const items = []; for (let i = 0; i < 1000; i++) items.push({ id: i, name: 'item ' + i, on: () => i });"
    "const view = items.map((x) => `<li>${x.name}</li>`).join('');"
    "globalThis.app = { nodes, items, length: view.length }; items.filter((x) => x.id & 1).length";

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: pages PAGES PAGES_PER_ISOLATE [collect] [--flag...]\n"); return 2; }
  int pages = atoi(argv[1]), share = atoi(argv[2]);
  bool collect = false;
  for (int i = 3; i < argc; i++) {
    if (std::string(argv[i]) == "collect") collect = true;
    else V8::SetFlagsFromString(argv[i]);
  }
  V8::InitializePlatform(v8__Platform__NewUnprotectedDefaultPlatform(0, false));
  V8::Initialize();
  Isolate::CreateParams params;
  params.array_buffer_allocator = v8__ArrayBuffer__Allocator__NewDefaultAllocator();
  std::vector<Global<Context>> open;
  std::vector<double> times;
  Isolate *iso = nullptr;
  double first = 0;
  for (int p = 0; p < pages; p++) {
    double t = now();
    if (p % share == 0) {
      if (iso) iso->Exit();
      iso = Isolate::New(params);
      iso->Enter();
      iso->SetData(0, new Table);
      HandleScope hs(iso);
      auto g = ObjectTemplate::New(iso);
      for (int c = 0; c < 120; c++) g->SetLazyDataProperty(text(iso, "Iface" + std::to_string(c)), on_first_use, Int32::New(iso, c));
      static_cast<Table *>(iso->GetData(0))->global.Reset(iso, g);
    }
    {
      HandleScope hs(iso);
      auto cx = Context::New(iso, nullptr, static_cast<Table *>(iso->GetData(0))->global.Get(iso));
      Context::Scope in(cx);
      Local<Script> s;
      if (!Script::Compile(cx, text(iso, kApp)).ToLocal(&s) || s->Run(cx).IsEmpty()) { puts("the script failed"); return 1; }
      open.emplace_back(iso, cx);
    }
    times.push_back(now() - t);
    if (collect) iso->LowMemoryNotification();
    if (p == 0) first = megabytes();
  }
  double all = megabytes();
  std::sort(times.begin(), times.end());
  printf("%2d per isolate%s: 1 page %5.2f MB, %d pages %6.1f MB, each more %.2f MB, open and run %.2f ms (p95 %.2f)\n", share,
         collect ? ", collected" : "           ", first, pages, all, (all - first) / std::max(1, pages - 1), times[times.size() / 2], times[times.size() * 95 / 100]);
  fflush(stdout);
  _exit(0);
}
