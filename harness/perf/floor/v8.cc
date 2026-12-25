// The fixed cost of V8, stage by stage. Usage: v8 VARIANT [--v8-flag...]
//   plain   no web interfaces
//   eager   120 interfaces of 25 members on every global object, about the size of a DOM
//   lazy    the same, each built when a script first names it. The script here uses 10
//   snap    the interfaces come out of a startup snapshot
// Memory is what the process adds: phys_footprint on macOS, anonymous memory on Linux.
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include "v8.h"
#include "v8-snapshot.h"
#ifdef __APPLE__
#include <mach/mach.h>
static double megabytes() {
  task_vm_info_data_t i;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n);
  return double(i.phys_footprint) / 1048576;
}
#else
static double megabytes() {
  FILE *f = fopen("/proc/self/smaps_rollup", "r");
  char l[256];
  unsigned long kb = 0;
  while (fgets(l, sizeof l, f) && sscanf(l, "Anonymous: %lu", &kb) != 1) {}
  fclose(f);
  return double(kb) / 1024;
}
#endif
extern "C" {
v8::Platform *v8__Platform__NewUnprotectedDefaultPlatform(int, bool);
v8::ArrayBuffer::Allocator *v8__ArrayBuffer__Allocator__NewDefaultAllocator();
}
using namespace v8;

static double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
}
static double start, last_time, last_mb, spent_measuring;
static void mark(const char *stage) {
  double t = now(), m = megabytes();
  printf("  %-20s %7.2f ms %7.2f MB\n", stage, t - last_time, m - last_mb);
  last_mb = m;
  last_time = now();
  spent_measuring += last_time - t;
}

static void call(const FunctionCallbackInfo<Value> &i) { i.GetReturnValue().Set(1); }
static intptr_t references[4];
static Local<String> text(Isolate *iso, const std::string &s) {
  return String::NewFromUtf8(iso, s.c_str(), NewStringType::kInternalized, int(s.size())).ToLocalChecked();
}
static Local<FunctionTemplate> interface(Isolate *iso, int c) {
  auto t = FunctionTemplate::New(iso, call);
  t->SetClassName(text(iso, "Iface" + std::to_string(c)));
  t->InstanceTemplate()->SetInternalFieldCount(5);
  for (int m = 0; m < 25; m++) {
    auto name = text(iso, "member" + std::to_string((c * 7 + m) % 900));
    if (m % 2) t->PrototypeTemplate()->SetAccessorProperty(name, FunctionTemplate::New(iso, call), FunctionTemplate::New(iso, call));
    else t->PrototypeTemplate()->Set(name, FunctionTemplate::New(iso, call));
  }
  return t;
}
static void on_first_use(Local<Name>, const PropertyCallbackInfo<Value> &i) {
  auto *iso = i.GetIsolate();
  i.GetReturnValue().Set(interface(iso, i.Data().As<Int32>()->Value())->GetFunction(iso->GetCurrentContext()).ToLocalChecked().As<Value>());
}
static Local<ObjectTemplate> global(Isolate *iso, bool lazy) {
  auto g = ObjectTemplate::New(iso);
  for (int c = 0; c < 120; c++) {
    auto name = text(iso, "Iface" + std::to_string(c));
    if (lazy) g->SetLazyDataProperty(name, on_first_use, Int32::New(iso, c));
    else g->Set(name, interface(iso, c));
  }
  return g;
}
static void run(Local<Context> cx, const char *source) {
  Context::Scope in(cx);
  Local<Script> s;
  if (!Script::Compile(cx, text(Isolate::GetCurrent(), source)).ToLocal(&s) || s->Run(cx).IsEmpty()) { puts("the script failed"); exit(1); }
}

int main(int argc, char **argv) {
  std::string variant = argc > 1 ? argv[1] : "plain";
  bool snap = variant == "snap", lazy = variant == "lazy", eager = variant == "eager", quick = getenv("QUICK");
  if (quick && !freopen("/dev/null", "w", stdout)) return 1;
  references[0] = reinterpret_cast<intptr_t>(call);
  references[1] = reinterpret_cast<intptr_t>(on_first_use);
  for (int i = 2; i < argc; i++) V8::SetFlagsFromString(argv[i]);
  std::string blob_path = "/tmp/nt-v8-floor.blob";
  start = last_time = now();
  last_mb = megabytes();
  mark("(measuring itself)");
  V8::InitializePlatform(v8__Platform__NewUnprotectedDefaultPlatform(0, false));
  V8::Initialize();
  mark("V8 starts");
  auto *allocator = v8__ArrayBuffer__Allocator__NewDefaultAllocator();
  Isolate::CreateParams params;
  params.array_buffer_allocator = allocator;
  params.external_references = references;
  if (variant == "make-snap") {
    SnapshotCreator creator(params);
    {
      HandleScope hs(creator.GetIsolate());
      creator.SetDefaultContext(Context::New(creator.GetIsolate(), nullptr, global(creator.GetIsolate(), false)));
    }
    auto b = creator.CreateBlob(SnapshotCreator::FunctionCodeHandling::kKeep);
    FILE *f = fopen(blob_path.c_str(), "wb");
    fwrite(b.data, 1, size_t(b.raw_size), f);
    fclose(f);
    printf("snapshot: %d bytes\n", b.raw_size);
    fflush(stdout);
    _exit(0);
  }
  StartupData blob{nullptr, 0};
  if (snap) {
    FILE *f = fopen(blob_path.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *d = new char[size_t(n)];
    if (fread(d, 1, size_t(n), f) != size_t(n)) return 1;
    blob = {d, int(n)};
    params.snapshot_blob = &blob;
    mark("read the snapshot");
  }
  for (int k = 0; k < 3; k++) {
    Isolate *iso = Isolate::New(params);
    mark(k ? "another isolate" : "first isolate");
    iso->Enter();
    HandleScope hs(iso);
    auto open = [&] { return eager || lazy ? Context::New(iso, nullptr, global(iso, lazy)) : Context::New(iso); };
    auto cx = open();
    mark("  context");
    if (variant != "plain") run(cx, "for (let i = 0; i < 10; i++) if (!globalThis['Iface' + i * 7].prototype) throw 1");
    run(cx, "var a = []; for (let i = 0; i < 1000; i++) a.push({ i, s: 'x' + i }); a.map((x) => x.i).filter((x) => x & 1).length");
    mark("  small script");
    if (quick) {
      double ms = now() - start - spent_measuring;
      fprintf(stderr, "%.2f ms %.2f MB\n", ms, megabytes());
      _exit(0);
    }
    if (k) continue;
    open();
    mark("  second context");
    run(cx, "function f(n) { let s = 0; for (let i = 0; i < n; i++) s += i % 7; return s } for (let j = 0; j < 200; j++) f(100000)");
    mark("  hot loop");
    run(cx, "var o = []; for (let i = 0; i < 200000; i++) o.push({ a: i, b: [i] }); o = 0");
    mark("  200,000 objects");
    iso->LowMemoryNotification();
    mark("  after collecting");
  }
  printf("  %-20s %7.2f ms %7.2f MB\n", "total", now() - start, megabytes());
  fflush(stdout);
  _exit(0);
}
