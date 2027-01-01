// Finds drawing that nobody can ever see, so that it costs next to nothing. Scripts hand over whole frames faster than
// a processor draws them. While one waits, what comes after it often says that it is gone before anyone looked: the
// next frame clears everything and is shown in its place.
//
// `Watch` reads each list of calls once, when it arrives, and writes down the few that matter for the canvas's own
// picture. Everything else, such as textures, shaders and framebuffers of the page, is always done.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace unseen {

// The planes of the back picture.
constexpr uint8_t kColor = 1, kDeep = 2, kCut = 4, kAll = 7;

struct Event {
  enum What : uint8_t {
    kSees,      // something reads the back picture
    kKills,     // `planes` of it are written all over, whatever was there
    kUses,      // something is drawn on it, and depth or stencil decide where
    kPresents,  // it takes the place of the picture that the page shows
    kShows,     // somebody looks at that one
    kEnds       // both are gone
  };
  uint32_t at;  // the word of the call in its list
  What what;
  uint8_t planes;
};
using Events = std::vector<Event>;

// Follows the state that decides what a clear covers. It believes less than OpenGL allows: a call that fails
// can only make it miss drawing that could be left out.
class Watch {
 public:
  Watch(int w, int h, bool keeps) : w_(w), h_(h), keeps_(keeps) {}

  void read(const uint32_t *words, size_t n, Events &out) {
    for (size_t i = 0; i + 2 <= n && words[i + 1] <= n - i - 2; i += 2 + size_t(words[i + 1])) call(words[i], words + i + 2, words[i + 1], uint32_t(i), out);
  }
  // `gives` as for Context::present.
  void present(bool gives, Events &out) {
    if (dirty_) out.push_back({0, Event::kPresents, 0});
    if (!asked_ && (gives || (dirty_ && !keeps_))) out.push_back({0, Event::kKills, kAll});
    dirty_ = false;
  }

 private:
  void call(uint32_t op, const uint32_t *a, uint32_t n, uint32_t at, Events &out) {
    const auto sees = [&] { out.push_back({at, Event::kSees, 0}); };
    const auto writes = [&] { dirty_ = dirty_ || !bound_; };
    const auto kills = [&](uint8_t planes) {
      if (bound_ || asked_ || discards_ || (cuts_ && !box_covers_)) return;
      if (!colors_ || masks_apart_ || no_color_) planes &= uint8_t(~kColor);
      if (!deep_) planes &= uint8_t(~kDeep);
      if ((cut_ & 255) != 255) planes &= uint8_t(~kCut);
      if (planes) out.push_back({at, Event::kKills, planes});
      if (planes & kColor) apart_ = planes != kAll;
    };
    // Only needed when the color of what came before is gone, and its depth isn't.
    const auto uses = [&] {
      if (!bound_ && apart_) out.push_back({at, Event::kUses, 0});
      if (!bound_) apart_ = false;
      writes();
    };
    switch (op) {
      case kOpBindFramebuffer:
        if (n != 2) return;
        if (a[0] != GL_READ_FRAMEBUFFER) bound_ = a[1];
        if (a[0] != GL_DRAW_FRAMEBUFFER) read_ = a[1];
        return;
      case kOpCapability:
        if (n != 2) return;
        if (a[0] == GL_SCISSOR_TEST) cuts_ = a[1];
        if (a[0] == GL_RASTERIZER_DISCARD) discards_ = a[1];
        return;
      case kCallScissor: {
        if (n != 4) return;
        const int32_t x = int32_t(a[0]), y = int32_t(a[1]), w = int32_t(a[2]), h = int32_t(a[3]);
        if (w >= 0 && h >= 0) box_covers_ = x <= 0 && y <= 0 && int64_t(x) + w >= w_ && int64_t(y) + h >= h_;
        return;
      }
      case kCallColorMask: colors_ = n == 4 && a[0] && a[1] && a[2] && a[3]; return;
      case kCallColorMaskiOES: masks_apart_ = true; return;
      case kCallDepthMask: deep_ = n == 1 && a[0]; return;
      case kCallStencilMask: if (n == 1) cut_ = a[0]; return;
      case kCallStencilMaskSeparate: if (n == 2 && a[0] != GL_BACK) cut_ = a[1]; return;
      case kOpDrawBuffers: if (!bound_) no_color_ = n != 1 || a[0] == GL_NONE; return;
      case kCallClear:
        writes();
        if (n == 1 && !(a[0] & ~uint32_t(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT))) {
          kills((a[0] & GL_COLOR_BUFFER_BIT ? kColor : 0) | (a[0] & GL_DEPTH_BUFFER_BIT ? kDeep : 0) | (a[0] & GL_STENCIL_BUFFER_BIT ? kCut : 0));
        }
        return;
      case kCallDrawArrays: case kCallDrawElements: case kCallDrawArraysInstanced: case kCallDrawElementsInstanced: case kCallDrawRangeElements:
      case kCallDrawArraysInstancedANGLE: case kCallDrawElementsInstancedANGLE: case kOpMultiDraw:
        return uses();
      case kOpClearBuffer: case kCallClearBufferfi:
        return writes();
      case kCallBlitFramebuffer:
        writes();
        if (!read_) sees();
        return;
      // How many samples pass depends on what was drawn before, and on every draw until the end of the query.
      case kCallBeginQuery: if (n == 2) asked_ |= counts(a[0]); return;
      case kCallEndQuery:
        if (n != 1 || !(asked_ & counts(a[0]))) return;
        asked_ &= uint8_t(~counts(a[0]));
        return sees();
      case kOpReadPixels: case kOpReadInto: case kCallCopyTexImage2D: case kCallCopyTexSubImage2D: case kCallCopyTexSubImage3D:
        if (!read_) sees();
        return;
      case kOpResize:
        if (n != 2) return;
        w_ = int(a[0]);
        h_ = int(a[1]);
        box_covers_ = false;  // the page's box stays as it is
        dirty_ = false;
        if (asked_) sees();
        out.push_back({at, Event::kEnds, 0});
        return;
      default: return;
    }
  }

  // The bit of a query that counts samples.
  static uint8_t counts(uint32_t target) { return target == GL_ANY_SAMPLES_PASSED ? 1 : target == GL_ANY_SAMPLES_PASSED_CONSERVATIVE ? 2 : 0; }

  int w_, h_;
  uint8_t asked_ = 0;  // those that run
  bool keeps_, dirty_ = false;
  uint32_t bound_ = 0, read_ = 0, cut_ = ~0u;
  bool cuts_ = false, box_covers_ = true, colors_ = true, masks_apart_ = false, deep_ = true, discards_ = false, no_color_ = false, apart_ = false;
};

// What becomes of drawing, as one goes through the events after it.
class Fate {
 public:
  enum Is { kOpen, kSeen, kGone };
  // `back` has the planes that matter. With `front` the question is about the picture that is shown.
  Fate(uint8_t back, bool front) : back_(back), front_(front) {}
  Is after(const Event &e) {
    switch (e.what) {
      case Event::kSees: return back_ ? kSeen : kOpen;
      case Event::kShows: return front_ ? kSeen : kOpen;
      case Event::kKills: back_ &= uint8_t(~e.planes); break;
      case Event::kUses: if (back_) back_ = kAll; break;
      case Event::kPresents: front_ = back_ & kColor; break;
      case Event::kEnds: return kGone;
    }
    return back_ || front_ ? kOpen : kGone;
  }

 private:
  uint8_t back_;
  bool front_;
};

}  // namespace unseen
