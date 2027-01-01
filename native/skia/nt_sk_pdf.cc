// PDF files, which Skia writes from the same lists that it draws.
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <cstring>
#include <mutex>
#include <vector>

#include "include/codec/SkCodec.h"
#include "include/codec/SkJpegDecoder.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkStream.h"
#include "include/docs/SkPDFDocument.h"
#include "include/docs/SkPDFJpegHelpers.h"

#include "nt_sk.h"
#include "nt_sk_canvas.h"

namespace {
// What PDF can't say becomes a picture with this many px per inch, and photos keep as many.
constexpr float kDpi = 300;
constexpr float kLargest = 14400;  // the most points a side may have

struct Pdf {
  SkPDF::StructureElementNode root;
  std::vector<nt_sk_part> parts;
  SkDynamicMemoryWStream out;
  sk_sp<SkDocument> file;
  SkCanvas *page = nullptr;
  sk_sp<SkData> done;
  uint64_t until = 0;
  // Of the last list with a stamp, which was found sound. Without fixed boxes every sheet shows the same one, and going
  // through a long page for each sheet took longer than writing the file.
  std::vector<NtSkPlace> places;
  uint32_t stamp = 0;
  size_t len = 0;
  bool failed = false;
};

std::mutex lock;
std::map<uint32_t, std::shared_ptr<Pdf>> &open_files() { static auto *t = new std::map<uint32_t, std::shared_ptr<Pdf>>; return *t; }

std::shared_ptr<Pdf> find(uint32_t id) {
  std::lock_guard l(lock);
  auto it = open_files().find(id);
  return it == open_files().end() ? nullptr : it->second;
}
}  // namespace

extern "C" {

uint32_t nt_sk_pdf_open(const uint8_t *title, size_t len, const nt_sk_part *parts, size_t count, uint32_t outline, uint32_t limit_ms) {
  auto f = std::make_shared<Pdf>();
  SkPDF::Metadata about = SkPDF::JPEG::MetadataWithCallbacks();
  about.fTitle = SkString(reinterpret_cast<const char *>(title), len);
  about.fCreator = SkString("Nosferatab");
  about.fRasterDPI = kDpi;
  if (count) {
    f->parts.assign(parts, parts + count);
    f->root.fTypeString = SkString("Document");
    for (size_t i = 0; i < count; i++) {
      auto node = std::make_unique<SkPDF::StructureElementNode>();
      node->fTypeString = parts[i].kind >= 1 && parts[i].kind <= 6 ? SkStringPrintf("H%u", parts[i].kind) : SkString("P");
      node->fNodeId = int(i) + 1;
      f->root.fChildVector.push_back(std::move(node));
    }
    about.fStructureElementTreeRoot = &f->root;
    if (outline) about.fOutline = SkPDF::Metadata::Outline::StructureElementHeaders;
  }
  f->file = SkPDF::MakeDocument(&f->out, about);
  if (!f->file) return 0;
  f->until = limit_ms ? nt_sk_now() + uint64_t(limit_ms) * 1000000 : UINT64_MAX;
  static uint32_t last = 0;
  std::lock_guard l(lock);
  while (!++last || open_files().count(last)) {}
  open_files()[last] = std::move(f);
  return last;
}

int32_t nt_sk_pdf_page(uint32_t pdf, float w, float h) {
  auto f = find(pdf);
  if (!f || f->failed || f->done || !(w > 0 && h > 0 && w <= kLargest && h <= kLargest)) return 0;
  if (f->page) f->file->endPage();
  f->page = f->file->beginPage(w, h);
  return f->page != nullptr;
}

int32_t nt_sk_pdf_draw(uint32_t pdf, const uint8_t *list, size_t len, uint32_t stamp, const nt_sk_rect *from, float x, float y, float scale) {
  auto f = find(pdf);
  if (!f || f->failed || !f->page || len % 4 || !(scale > 0)) return 0;
  std::vector<NtSkPlace> own;
  if (!stamp || stamp != f->stamp || len != f->len) {
    if (!nt_sk_list_is_sound(list, len / 4)) return 0;
    own = nt_sk_places(list, len / 4);
    if (stamp) f->places = std::move(own), f->stamp = stamp, f->len = len;
  }
  SkCanvas &c = *f->page;
  SkAutoCanvasRestore restore(&c, true);
  c.translate(x, y);
  c.scale(scale, scale);
  c.translate(-from->left, -from->top);
  c.clipRect(SkRect::MakeLTRB(from->left, from->top, from->right, from->bottom), true);
  SkMatrix back;
  bool tells = !f->parts.empty() && c.getTotalMatrix().invert(&back);
  int now = 0;
  auto mark = [&](int id) { if (tells && id != now) SkPDF::SetNodeId(&c, now = id); };
  bool ok = nt_sk_play_seen(c, list, stamp ? f->places : own, [&](const SkPoint *text) {
    if (nt_sk_now() > f->until) return false;
    if (!tells) return true;
    int id = SkPDF::NodeID::OtherArtifact;
    if (text) {
      SkPoint at = back.mapPoint(*text);
      // Parts are in the order of the document, so the last one is the innermost.
      for (size_t i = f->parts.size(); i-- && id < 0;) {
        const nt_sk_part &p = f->parts[i];
        if (at.x() >= p.x && at.x() <= p.x + p.w && at.y() >= p.y && at.y() <= p.y + p.h) id = int(i) + 1;
      }
    }
    mark(id);
    return true;
  });
  mark(0);
  if (!ok) f->failed = true;
  return ok;
}

size_t nt_sk_pdf_end(uint32_t pdf) {
  auto f = find(pdf);
  if (!f) return 0;
  if (!f->failed && f->page && !f->done) {
    f->file->endPage();
    f->page = nullptr;
    f->file->close();
    f->done = f->out.detachAsData();
  }
  if (f->done && f->done->size()) return f->done->size();
  f->file->abort();
  std::lock_guard l(lock);
  open_files().erase(pdf);
  return 0;
}

void nt_sk_pdf_read(uint32_t pdf, uint8_t *out, size_t cap) {
  auto f = find(pdf);
  if (!f || !f->done) return;
  memcpy(out, f->done->data(), std::min(cap, f->done->size()));
  std::lock_guard l(lock);
  open_files().erase(pdf);
}

}  // extern "C"
