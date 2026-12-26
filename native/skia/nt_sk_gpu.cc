// Study only: what Skia's GPU layers would cost and gain. Runs in place of the first replay.
#import <Metal/Metal.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendContext.h"
#include "include/gpu/ganesh/mtl/GrMtlDirectContext.h"
#include "include/gpu/graphite/Context.h"
#include "include/gpu/graphite/ContextOptions.h"
#include "include/gpu/graphite/GraphiteTypes.h"
#include "include/gpu/graphite/Recorder.h"
#include "include/gpu/graphite/Recording.h"
#include "include/gpu/graphite/Surface.h"
#include "include/gpu/graphite/mtl/MtlBackendContext.h"

using Draw = std::function<void(SkCanvas &)>;
static double now() { return double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e6; }
static double cpu() { return double(clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID)) / 1e6; }
static double mb() {
  task_vm_info_data_t i; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&i), &n);
  return double(i.phys_footprint) / 1048576;
}
static SkImageInfo info_of(int w, int h) { return SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB()); }
static const SkSurfaceProps kProps(0, kUnknown_SkPixelGeometry, 0.0f, 0.0f);

struct Times { double first = 0, median = 0, low = 0, cpu = 0; };
static Times timed(int runs, const std::function<void()> &f) {
  std::vector<double> v; Times t;
  double a = now(); f(); t.first = now() - a;
  double c = cpu();
  for (int i = 0; i < runs; i++) { a = now(); f(); v.push_back(now() - a); }
  t.cpu = (cpu() - c) / runs;
  std::sort(v.begin(), v.end());
  t.median = v[v.size() / 2]; t.low = v[0];
  return t;
}
static void say(const char *what, const char *how, Times t) {
  fprintf(stderr, "gpu-study | %-12s | %-34s | first %7.2f | median %7.2f | min %7.2f | cpu %7.2f ms\n", what, how, t.first, t.median, t.low, t.cpu);
}
static void differ(const char *what, const char *how, const SkBitmap &a, const SkBitmap &b) {
  size_t any = 0, more2 = 0, more16 = 0; int most = 0;
  for (int y = 0; y < a.height(); y++) for (int x = 0; x < a.width(); x++) {
    const uint8_t *p = static_cast<const uint8_t *>(a.getAddr(x, y)), *q = static_cast<const uint8_t *>(b.getAddr(x, y));
    int d = 0; for (int c = 0; c < 4; c++) d = std::max(d, std::abs(p[c] - q[c]));
    any += d > 0; more2 += d > 2; more16 += d > 16; most = std::max(most, d);
  }
  fprintf(stderr, "gpu-study | %-12s | %-34s | differ from CPU: %zu px, over 2: %zu, over 16: %zu, most %d of 255\n", what, how, any, more2, more16, most);
}

static id<MTLDevice> device; static id<MTLCommandQueue> queue;
static sk_sp<GrDirectContext> ganesh;
static std::unique_ptr<skgpu::graphite::Context> graphite;
static std::unique_ptr<skgpu::graphite::Recorder> recorder;

static void start() {
  double m = mb(), a = now();
  device = MTLCreateSystemDefaultDevice(); double b = now(), m1 = mb();
  if (!device) { fprintf(stderr, "gpu-study | no Metal device\n"); exit(3); }
  queue = [device newCommandQueue]; double c = now();
  GrMtlBackendContext g; g.fDevice.retain((__bridge GrMTLHandle)device); g.fQueue.retain((__bridge GrMTLHandle)queue);
  ganesh = GrDirectContexts::MakeMetal(g); double d = now(), m2 = mb();
  skgpu::graphite::MtlBackendContext n; n.fDevice.retain((__bridge CFTypeRef)device); n.fQueue.retain((__bridge CFTypeRef)queue);
  graphite = skgpu::graphite::ContextFactory::MakeMetal(n, {}); recorder = graphite->makeRecorder(); double e = now(), m3 = mb();
  fprintf(stderr, "gpu-study | start: device %.2f ms (+%.1f MB), queue %.2f ms, Ganesh %.2f ms (+%.1f MB), Graphite %.2f ms (+%.1f MB); footprint before %.1f MB\n",
          b - a, m1 - m, c - b, d - c, m2 - m1, e - d, m3 - m2, m);
}

static void with_ganesh(sk_sp<SkSurface> &s, int w, int h, const Draw &draw, SkBitmap *read) {
  if (!s) s = SkSurfaces::RenderTarget(ganesh.get(), skgpu::Budgeted::kYes, info_of(w, h), 0, kTopLeft_GrSurfaceOrigin, &kProps);
  s->getCanvas()->clear(SK_ColorTRANSPARENT);
  draw(*s->getCanvas());
  ganesh->flushAndSubmit(s.get(), read ? GrSyncCpu::kNo : GrSyncCpu::kYes);
  if (read) s->readPixels(*read, 0, 0);
}
struct Got { SkBitmap *to; bool done = false; };
static void with_graphite(sk_sp<SkSurface> &s, int w, int h, const Draw &draw, SkBitmap *read) {
  namespace g = skgpu::graphite;
  if (!s) s = SkSurfaces::RenderTarget(recorder.get(), info_of(w, h), skgpu::Mipmapped::kNo, &kProps);
  s->getCanvas()->clear(SK_ColorTRANSPARENT);
  draw(*s->getCanvas());
  std::unique_ptr<g::Recording> r = recorder->snap();
  g::InsertRecordingInfo i; i.fRecording = r.get();
  graphite->insertRecording(i);
  Got got{read};
  if (read) graphite->asyncRescaleAndReadPixels(s.get(), read->info(), SkIRect::MakeWH(w, h), SkImage::RescaleGamma::kSrc, SkImage::RescaleMode::kNearest,
    [](void *u, std::unique_ptr<const SkImage::AsyncReadResult> r) {
      Got *g = static_cast<Got *>(u); g->done = true;
      if (r) SkPixmap(g->to->info(), r->data(0), r->rowBytes(0)).readPixels(g->to->pixmap());
    }, &got);
  graphite->submit(g::SyncToCpu::kYes);
}

void study_page(const char *what, int w, int h, const std::function<void(SkCanvas &, int top)> &draw_from, int runs) {
  SkBitmap ref, out; ref.allocPixels(info_of(w, h)); out.allocPixels(info_of(w, h));
  auto strip = [&](int y, int n) {
    std::unique_ptr<SkCanvas> c = SkCanvas::MakeRasterDirect(info_of(w, n), ref.getAddr(0, y), ref.rowBytes(), &kProps);
    c->clear(SK_ColorTRANSPARENT); draw_from(*c, y);
  };
  say(what, "CPU, 1 thread", timed(runs, [&] { strip(0, h); }));
  Draw all = [&](SkCanvas &c) { SkAutoCanvasRestore r(&c, true); draw_from(c, 0); };
  for (int sized : {128}) {
    size_t n = size_t((h + sized - 1) / sized);
    say(what, "CPU, strips on all cores", timed(runs, [&] { dispatch_apply(n, DISPATCH_APPLY_AUTO, ^(size_t k) { int y = int(k) * sized; strip(y, std::min(sized, h - y)); }); }));
  }
  strip(0, h);
  double m = mb();
  { sk_sp<SkSurface> s; say(what, "Ganesh, stays on the GPU", timed(runs, [&] { with_ganesh(s, w, h, all, nullptr); })); }
  { sk_sp<SkSurface> s; say(what, "Ganesh, with reading back", timed(runs, [&] { with_ganesh(s, w, h, all, &out); })); differ(what, "Ganesh", ref, out); }
  double m2 = mb();
  { sk_sp<SkSurface> s; say(what, "Graphite, stays on the GPU", timed(runs, [&] { with_graphite(s, w, h, all, nullptr); })); }
  { sk_sp<SkSurface> s; say(what, "Graphite, with reading back", timed(runs, [&] { with_graphite(s, w, h, all, &out); })); differ(what, "Graphite", ref, out); }
  fprintf(stderr, "gpu-study | %-12s | %dx%d, memory: Ganesh +%.1f MB, then Graphite +%.1f MB\n", what, w, h, m2 - m, mb() - m2);
}

// A chart as chart libraries draw it: `n` points as one line, then a circle for each of `dots`.
static void chart(const char *what, int w, int h, int n, int dots, int runs) {
  study_page(what, w, h, [&](SkCanvas &c, int top) {
    c.translate(0, SkScalar(-top));
    SkPaint p; p.setAntiAlias(true); p.setColor(SK_ColorWHITE); c.drawRect(SkRect::MakeWH(w, h), p);
    float phase = 0.0f;
    p.setColor(0xffdddddd); p.setStyle(SkPaint::kStroke_Style); p.setStrokeWidth(1);
    for (int i = 0; i <= 10; i++) c.drawLine(40, 20.5f + float(i * (h - 60) / 10), w - 20, 20.5f + float(i * (h - 60) / 10), p);
    auto at = [&](int i, int of) { float x = 40 + float(w - 60) * float(i) / float(of);
      return SkPoint{x, float(h) / 2 + float(h) * 0.3f * sinf(float(i) * 12.0f / float(of) + phase) + 12 * sinf(float(i) * 1.7f)}; };
    if (n) { SkPathBuilder b; b.moveTo(at(0, n)); for (int i = 1; i < n; i++) b.lineTo(at(i, n));
      p.setColor(0xff2266cc); p.setStrokeWidth(1.5f); c.drawPath(b.detach(), p); }
    p.setStyle(SkPaint::kFill_Style); p.setColor(0x9900aa66);
    for (int i = 0; i < dots; i++) { SkPoint q = at(i, dots); SkPathBuilder b; b.addCircle(q.x(), q.y(), 3); c.drawPath(b.detach(), p); }
  }, runs);
}

void study(const std::function<void(SkCanvas &, int top)> &page, int w, int h, const char *name) {
  @autoreleasepool {
    start();
    study_page(name, w, h, page, 15);
    if (getenv("NT_GPU_CHARTS")) {
      chart("line 5,000", 1280, 720, 5000, 0, 15);
      chart("line 50,000", 1280, 720, 50000, 0, 7);
      chart("dots 5,000", 1280, 720, 0, 5000, 15);
      chart("dots 50,000", 1280, 720, 0, 50000, 5);
    }
  }
  exit(0);
}
#include "include/pathops/SkPathOps.h"
std::optional<SkPath> Op(const SkPath&, const SkPath&, SkPathOp) { return std::nullopt; }
