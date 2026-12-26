// WebGL contexts, after Blink's WebGLRenderingContextBase and DrawingBuffer. ANGLE makes the calls and
// SwiftShader draws, both in a library of their own that is opened for the first context.
//
// A page's calls arrive as words: an operation, the number of words after these two, and the words. This is the
// only way in, and nothing in it is a pointer, so what reads them can move to a process of its own. A list that
// this file can't read ends the context: only our own JavaScript writes them, so somebody tampered with it.
// Everything runs on one thread, because a context of ANGLE belongs to one, and scripts go on meanwhile.
#include "nt_sk_gl.h"

#include <dlfcn.h>
#include <pthread.h>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#include <unistd.h>
// Not in a public header. native/guard/nt_guard.c says more about it.
extern "C" int csops(pid_t pid, unsigned int what, void *out, size_t out_len);
#endif

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES2/gl2ext_angle.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <optional>
#include <unordered_map>
#include <vector>

#include "nt_sk.h"

namespace {

// ---- limits

constexpr size_t kMostContexts = 64;                 // in the process. A page has a lower limit of its own
constexpr size_t kMostWaiting = size_t(256) << 20;   // bytes of calls that the thread didn't get to yet
constexpr size_t kMostNames = size_t(1) << 22;       // objects of one context
constexpr size_t kMostShader = size_t(4) << 20;      // bytes of one shader
constexpr size_t kMostAnswer = size_t(1) << 30;
constexpr size_t kMostHeld = size_t(2) << 30;       // bytes of all pictures, textures and buffers in the process
constexpr auto kPatience = std::chrono::seconds(10);  // for one list of calls

struct Context;
void gl_bind(GLuint framebuffer);

int32_t integer(uint32_t v) { return int32_t(v); }
float real(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
GLboolean flag(uint32_t v) { return v ? GL_TRUE : GL_FALSE; }
// Buffers take the place of client memory, which is off, so these are offsets.
const void *at(uint32_t v) { return reinterpret_cast<const void *>(uintptr_t(v)); }

struct Drawing {  // the default framebuffer
  int w = 0, h = 0;
  GLuint picture[2] = {}, plain[2] = {};  // textures, and a framebuffer for each
  GLuint many = 0, samples = 0, deep = 0;  // with antialiasing: a framebuffer and its colors
  int back = 0;  // which picture is drawn to. The other one is shown
};
struct Answer {
  std::vector<uint8_t> bytes;
  bool is_text = false;
};
struct Context {
  uint32_t id = 0;
  EGLContext egl = EGL_NO_CONTEXT;
  bool alpha, depth, stencil, smooth, keeps;
  Drawing drawing;
  std::vector<GLuint> names{0};
  std::vector<uint8_t> kinds{0};
  GLuint bound = 0;  // the framebuffer that the page bound, or 0
  bool wants_depth = false, wants_stencil = false;  // enable() of these, which do nothing without such a buffer
  bool needs_clear = false, dirty = false;
  bool draws_nothing = false;  // the page took the back picture off the list of what it draws on
  GLuint placed = 0;  // the program whose uniforms are in `places`, by location with their types, and how often it was linked then
  uint32_t placed_links = 0;
  std::unordered_map<GLint, GLenum> places;
  // Bytes of what the page made, by kind and name, then by target and level, for the limit on all of them.
  std::unordered_map<uint64_t, std::unordered_map<uint32_t, size_t>> held;
  size_t held_bytes = 0;
  Answer answer;
  bool broken = false;             // seen by the thread alone
  std::atomic<bool> lost{false};   // seen by everybody

  GLuint name(uint32_t kind, uint32_t id) {
    if (!id) return 0;
    if (id >= names.size() || kinds[id] != kind) { broken = true; return 0; }
    return names[id];
  }
  ~Context();
  void hold(uint32_t kind, GLuint name, uint32_t part, size_t bytes);
  void let_go(uint32_t kind, GLuint name);
  void hold_texture(GLenum target, uint32_t level, uint32_t w, uint32_t h, size_t pixel);
  void before_draw();
  void clear(GLbitfield mask);
  void bind_back();
  void bind_again() { if (bound) gl_bind(bound); else bind_back(); }
  void resolve();
  void blank();
  bool make(int w, int h);
  void unmake();
  void present(bool gives);
  void run(const uint32_t *w, size_t n);
  bool by_hand(uint32_t op, const uint32_t *a, size_t n);
  void apply_tests();
};
// Lets the calls in its life read what was drawn to the default framebuffer.
struct Reading {
  explicit Reading(Context &c);
  ~Reading();
  Context &c;
};
#include "nt_sk_gl_calls.h"
void gl_bind(GLuint framebuffer) { gl.BindFramebuffer(GL_FRAMEBUFFER, framebuffer); }

#define NT_EGL_FUNCTIONS(X) \
  X(GetPlatformDisplayEXT, PFNEGLGETPLATFORMDISPLAYEXTPROC) X(Initialize, PFNEGLINITIALIZEPROC) X(ChooseConfig, PFNEGLCHOOSECONFIGPROC) \
  X(CreateContext, PFNEGLCREATECONTEXTPROC) X(DestroyContext, PFNEGLDESTROYCONTEXTPROC) X(MakeCurrent, PFNEGLMAKECURRENTPROC)
struct {
#define NT_DECLARE(name, type) type name;
  NT_EGL_FUNCTIONS(NT_DECLARE)
#undef NT_DECLARE
} egl;

// ---- the default framebuffer

void Context::bind_back() { gl_bind(smooth ? drawing.many : drawing.plain[drawing.back]); }

// Undoes changes to state that scripts can see.
// Memory. OpenGL says nothing about how much there is, so this counts what pages ask for. A context that asks for
// more than there may be is lost, as in Chromium when its GPU process runs out.
std::atomic<size_t> all_held{0};
Context::~Context() { all_held -= held_bytes; }
void Context::let_go(uint32_t kind, GLuint name) {
  const auto it = held.find(uint64_t(kind) << 32 | name);
  if (it == held.end()) return;
  size_t bytes = 0;
  for (const auto &part : it->second) bytes += part.second;
  held.erase(it);
  held_bytes -= bytes;
  all_held -= bytes;
}
void Context::hold(uint32_t kind, GLuint name, uint32_t part, size_t bytes) {
  if (!name) return;
  size_t &now = held[uint64_t(kind) << 32 | name][part];
  held_bytes += bytes - now;
  all_held += bytes - now;
  now = bytes;
  if (all_held > kMostHeld) broken = true;
}
void Context::hold_texture(GLenum target, uint32_t level, uint32_t w, uint32_t h, size_t pixel) {
  GLint name = 0;
  gl.GetIntegervRobustANGLE(target == GL_TEXTURE_2D ? GL_TEXTURE_BINDING_2D : GL_TEXTURE_BINDING_CUBE_MAP, 1, nullptr, &name);
  // More than ANGLE takes is an error, and holds nothing.
  if (w > 1 << 14 || h > 1 << 14 || level > 14) return;
  hold(4, GLuint(name), target << 4 | level, size_t(w) * h * pixel);
}
struct Bindings {
  GLint texture = 0, renderbuffer = 0;
  Bindings() {
    gl.GetIntegervRobustANGLE(GL_TEXTURE_BINDING_2D, 1, nullptr, &texture);
    gl.GetIntegervRobustANGLE(GL_RENDERBUFFER_BINDING, 1, nullptr, &renderbuffer);
  }
  ~Bindings() {
    gl.BindTexture(GL_TEXTURE_2D, GLuint(texture));
    gl.BindRenderbuffer(GL_RENDERBUFFER, GLuint(renderbuffer));
  }
};
bool Context::make(int w, int h) {
  Bindings before;
  unmake();
  // Two pictures, their samples, and depth.
  hold(8, 1, 0, size_t(w) * size_t(h) * 4 * (2 + (smooth ? 4 : 0) + (depth || stencil ? (smooth ? 4 : 1) : 0)));
  if (broken) return false;
  Drawing &d = drawing;
  d.w = w;
  d.h = h;
  const GLenum format = alpha ? GL_RGBA8_OES : GL_RGBX8_ANGLE;
  gl.GenTextures(2, d.picture);
  gl.GenFramebuffers(2, d.plain);
  if (depth || stencil) {
    // Both together, as in Chromium. Where the page asked for one, the other's test stays off.
    gl.GenRenderbuffers(1, &d.deep);
    gl.BindRenderbuffer(GL_RENDERBUFFER, d.deep);
    if (smooth) gl.RenderbufferStorageMultisampleANGLE(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8_OES, w, h);
    else gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, w, h);
  }
  auto deepen = [&] {
    if (!d.deep) return;
    // WebGL 1 calls a framebuffer with both a depth and a stencil attachment incomplete; 0x821A is DEPTH_STENCIL_ATTACHMENT.
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, 0x821A, GL_RENDERBUFFER, d.deep);
  };
  bool whole = true;
  for (int i = 0; i < 2; i++) {
    gl.BindTexture(GL_TEXTURE_2D, d.picture[i]);
    gl.TexStorage2DEXT(GL_TEXTURE_2D, 1, format, w, h);
    gl_bind(d.plain[i]);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, d.picture[i], 0);
    if (!smooth) deepen();
    whole = whole && gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }
  if (smooth) {
    gl.GenFramebuffers(1, &d.many);
    gl.GenRenderbuffers(1, &d.samples);
    gl.BindRenderbuffer(GL_RENDERBUFFER, d.samples);
    gl.RenderbufferStorageMultisampleANGLE(GL_RENDERBUFFER, 4, format, w, h);
    gl_bind(d.many);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, d.samples);
    deepen();
    whole = whole && gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }
  needs_clear = true;
  dirty = false;
  bind_again();
  return whole;
}
void Context::unmake() {
  Drawing &d = drawing;
  gl.DeleteFramebuffers(2, d.plain);
  gl.DeleteFramebuffers(1, &d.many);
  gl.DeleteTextures(2, d.picture);
  gl.DeleteRenderbuffers(1, &d.samples);
  gl.DeleteRenderbuffers(1, &d.deep);
  d = {};
}
// Clears the back buffer, whatever the page has set for its own clears.
void Context::blank() {
  GLfloat color[4], deep = 1;
  GLint mask[4], writes = 1, front = 0, value = 0;
  gl.GetFloatvRobustANGLE(GL_COLOR_CLEAR_VALUE, 4, nullptr, color);
  gl.GetFloatvRobustANGLE(GL_DEPTH_CLEAR_VALUE, 1, nullptr, &deep);
  gl.GetIntegervRobustANGLE(GL_COLOR_WRITEMASK, 4, nullptr, mask);
  gl.GetIntegervRobustANGLE(GL_DEPTH_WRITEMASK, 1, nullptr, &writes);
  gl.GetIntegervRobustANGLE(GL_STENCIL_WRITEMASK, 1, nullptr, &front);
  gl.GetIntegervRobustANGLE(GL_STENCIL_CLEAR_VALUE, 1, nullptr, &value);
  const bool cuts = gl.IsEnabled(GL_SCISSOR_TEST);
  gl.Disable(GL_SCISSOR_TEST);
  gl.ClearColor(0, 0, 0, 0);
  gl.ClearDepthf(1);
  gl.ClearStencil(0);
  gl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  gl.DepthMask(GL_TRUE);
  gl.StencilMaskSeparate(GL_FRONT, ~0u);
  bind_back();
  const GLenum color_too = GL_COLOR_ATTACHMENT0, nothing = GL_NONE;
  if (draws_nothing) gl.DrawBuffersEXT(1, &color_too);
  gl.Clear(GL_COLOR_BUFFER_BIT | (drawing.deep ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT : 0));
  if (draws_nothing) gl.DrawBuffersEXT(1, &nothing);
  if (cuts) gl.Enable(GL_SCISSOR_TEST);
  gl.ClearColor(color[0], color[1], color[2], color[3]);
  gl.ClearDepthf(deep);
  gl.ClearStencil(value);
  gl.ColorMask(flag(mask[0]), flag(mask[1]), flag(mask[2]), flag(mask[3]));
  gl.DepthMask(flag(writes));
  gl.StencilMaskSeparate(GL_FRONT, GLuint(front));
  bind_again();
  needs_clear = false;
}
void Context::before_draw() {
  if (bound) return;
  if (needs_clear) blank();
  dirty = true;
}
void Context::clear(GLbitfield mask) {
  before_draw();
  gl.Clear(mask);
}
// Brings the back picture up to date with the samples.
void Context::resolve() {
  const bool cuts = gl.IsEnabled(GL_SCISSOR_TEST);
  if (cuts) gl.Disable(GL_SCISSOR_TEST);
  gl.BindFramebuffer(GL_READ_FRAMEBUFFER_ANGLE, drawing.many);
  gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER_ANGLE, drawing.plain[drawing.back]);
  gl.BlitFramebufferANGLE(0, 0, drawing.w, drawing.h, 0, 0, drawing.w, drawing.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  if (cuts) gl.Enable(GL_SCISSOR_TEST);
  bind_again();
}
Reading::Reading(Context &c) : c(c) {
  if (c.bound) return;
  if (c.needs_clear) c.blank();
  if (!c.smooth) return;
  c.resolve();
  gl_bind(c.drawing.plain[c.drawing.back]);
}
Reading::~Reading() { c.bind_again(); }
// What was drawn is what the page shows from now on. With `gives` it is gone from the context, even if that keeps its drawing.
void Context::present(bool gives) {
  if (gives) needs_clear = true;
  if (!dirty) return;
  dirty = false;
  Drawing &d = drawing;
  if (smooth) {
    resolve();
  } else if (keeps) {
    const bool cuts = gl.IsEnabled(GL_SCISSOR_TEST);
    if (cuts) gl.Disable(GL_SCISSOR_TEST);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER_ANGLE, d.plain[d.back]);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER_ANGLE, d.plain[1 - d.back]);
    gl.BlitFramebufferANGLE(0, 0, d.w, d.h, 0, 0, d.w, d.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    if (cuts) gl.Enable(GL_SCISSOR_TEST);
  }
  if (smooth || !keeps) {
    // Each framebuffer has a list of its own.
    const GLenum color = GL_COLOR_ATTACHMENT0, nothing = GL_NONE;
    if (draws_nothing && !smooth) gl_bind(d.plain[d.back]), gl.DrawBuffersEXT(1, &color);
    d.back = 1 - d.back;
    if (draws_nothing && !smooth) gl_bind(d.plain[d.back]), gl.DrawBuffersEXT(1, &nothing);
  }
  if (!keeps) needs_clear = true;
  bind_again();
  // ANGLE puts the resolve off to the end of a render pass, and what is cleared next can then get into it. A flush
  // isn't enough. Only this thread waits.
  gl.Finish();
}
void Context::apply_tests() {
  (wants_depth && (bound || depth) ? gl.Enable : gl.Disable)(GL_DEPTH_TEST);
  (wants_stencil && (bound || stencil) ? gl.Enable : gl.Disable)(GL_STENCIL_TEST);
}

// ---- pixels for textures

struct Layout { uint32_t bytes = 0, channels = 0; };  // of one pixel. No bytes for what this file can't convert
uint32_t channels_of(GLenum format) {
  switch (format) {
    case GL_ALPHA: case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: case GL_SRGB_EXT: return 3;
    case GL_RGBA: case GL_SRGB_ALPHA_EXT: return 4;
    default: return 0;
  }
}
Layout layout_of(GLenum format, GLenum type) {
  const uint32_t n = channels_of(format);
  switch (type) {
    case GL_UNSIGNED_BYTE: return {n, n};
    case GL_FLOAT: return {n * 4, n};
    case GL_HALF_FLOAT_OES: return {n * 2, n};
    case GL_UNSIGNED_SHORT_5_6_5: return {n == 3 ? 2u : 0u, n};
    case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_5_5_5_1: return {n == 4 ? 2u : 0u, n};
    // Depths only turn upside down.
    case GL_UNSIGNED_SHORT: return {format == GL_DEPTH_COMPONENT ? 2u : 0u, 0};
    case GL_UNSIGNED_INT: return {format == GL_DEPTH_COMPONENT ? 4u : 0u, 0};
    case GL_UNSIGNED_INT_24_8_OES: return {4, 0};
    default: return {};
  }
}
uint16_t half_of(float v) {
  uint32_t b;
  memcpy(&b, &v, 4);
  const uint32_t sign = b >> 16 & 0x8000, size = b & 0x7fffffff;
  if (size > 0x7f800000) return uint16_t(sign | 0x7e00);
  if (size >= 0x47800000) return uint16_t(sign | 0x7c00);
  if (size < 0x33000000) return uint16_t(sign);
  if (size < 0x38800000) return uint16_t(sign | uint32_t(std::lrint(std::ldexp(double(std::fabs(v)), 24))));
  // Rounds to even, and up into the exponent when it has to.
  uint32_t whole = (size - 0x38000000) >> 13, rest = size & 0x1fff;
  if (rest > 0x1000 || (rest == 0x1000 && (whole & 1))) whole++;
  return uint16_t(sign | std::min(whole, 0x7c00u));
}
float whole_of(uint16_t h) {
  const int e = h >> 10 & 31, m = h & 1023;
  const float v = e == 31 ? (m ? NAN : INFINITY) : e ? std::ldexp(float(m | 1024), e - 25) : std::ldexp(float(m), -24);
  return h & 0x8000 ? -v : v;
}
// As WebGLImageConversion does it, which cuts off instead of rounding.
uint8_t dim(uint8_t v, uint8_t alpha) { return uint8_t(float(v) * (float(alpha) / 255.0f)); }
void premultiply_row(uint8_t *p, size_t n, GLenum type, uint32_t channels) {
  switch (type) {
    case GL_UNSIGNED_BYTE:
      for (; n--; p += channels) for (uint32_t k = 0; k + 1 < channels; k++) p[k] = dim(p[k], p[channels - 1]);
      break;
    case GL_FLOAT:
      for (; n--; p += channels * 4) {
        float v[4];
        memcpy(v, p, channels * 4);
        for (uint32_t k = 0; k + 1 < channels; k++) v[k] *= v[channels - 1];
        memcpy(p, v, channels * 4);
      }
      break;
    case GL_HALF_FLOAT_OES:
      for (; n--; p += channels * 2) {
        uint16_t v[4];
        memcpy(v, p, channels * 2);
        for (uint32_t k = 0; k + 1 < channels; k++) v[k] = half_of(whole_of(v[k]) * whole_of(v[channels - 1]));
        memcpy(p, v, channels * 2);
      }
      break;
    case GL_UNSIGNED_SHORT_4_4_4_4:
      for (; n--; p += 2) {
        uint16_t v;
        memcpy(&v, p, 2);
        auto wide = [&](int shift) { return uint8_t((v >> shift & 15) * 17); };
        const uint8_t a = wide(0);
        v = uint16_t((dim(wide(12), a) & 0xf0) << 8 | (dim(wide(8), a) & 0xf0) << 4 | (dim(wide(4), a) & 0xf0) | a >> 4);
        memcpy(p, &v, 2);
      }
      break;
    case GL_UNSIGNED_SHORT_5_5_5_1:
      for (; n--; p += 2) {
        uint16_t v;
        memcpy(&v, p, 2);
        if (!(v & 1)) v = 0;
        memcpy(p, &v, 2);
      }
      break;
    default: break;
  }
}
// A row of R G B A bytes in the format that the page wants for it.
void pack_row(const uint8_t *from, uint8_t *to, size_t n, GLenum format, GLenum type) {
  const uint32_t channels = channels_of(format);
  for (; n--; from += 4) {
    const uint8_t *r = from;
    if (type == GL_UNSIGNED_SHORT_5_6_5 || type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1) {
      const uint16_t v = type == GL_UNSIGNED_SHORT_5_6_5     ? uint16_t((r[0] & 0xf8) << 8 | (r[1] & 0xfc) << 3 | r[2] >> 3)
                         : type == GL_UNSIGNED_SHORT_4_4_4_4 ? uint16_t((r[0] & 0xf0) << 8 | (r[1] & 0xf0) << 4 | (r[2] & 0xf0) | r[3] >> 4)
                                                             : uint16_t((r[0] & 0xf8) << 8 | (r[1] & 0xf8) << 3 | (r[2] & 0xf8) >> 2 | r[3] >> 7);
      memcpy(to, &v, 2);
      to += 2;
      continue;
    }
    const uint8_t v[4] = {format == GL_ALPHA ? r[3] : r[0], format == GL_LUMINANCE_ALPHA ? r[3] : r[1], r[2], r[3]};
    for (uint32_t k = 0; k < channels; k++) {
      if (type == GL_UNSIGNED_BYTE) { *to++ = v[k]; continue; }
      const float f = float(v[k]) / 255.0f;
      if (type == GL_FLOAT) { memcpy(to, &f, 4); to += 4; continue; }
      const uint16_t h = half_of(f);
      memcpy(to, &h, 2);
      to += 2;
    }
  }
}
enum : uint32_t { kHasPixels = 1, kFlip = 2, kPremultiply = 4, kPlainPixels = 8 };  // the last: tight R G B A bytes
struct Upload {
  const uint8_t *data = nullptr;
  size_t size = 0;
  bool tight = false;
  std::vector<uint8_t> made;
};
// A row of R G B A bytes for a format without alpha, which takes the colors times the alpha.
void pack_faint_row(const uint8_t *from, uint8_t *to, size_t n, GLenum format, GLenum type) {
  if (format == GL_ALPHA) { pack_row(from, to, n, format, type); return; }
  const bool real = type == GL_FLOAT || type == GL_HALF_FLOAT_OES;
  const Layout one = layout_of(format, type);
  uint8_t v[16];
  for (; n--; from += 4, to += one.bytes) {
    if (real) {
      pack_row(from, v, 1, GL_RGBA, type);
      premultiply_row(v, 1, type, 4);
      memcpy(to, v, one.bytes);
    } else {
      memcpy(v, from, 4);
      premultiply_row(v, 1, GL_UNSIGNED_BYTE, 4);
      pack_row(v, to, 1, format, type);
    }
  }
}
// False when there are too few bytes, which the page's own checks should have found.
bool prepare(Upload &u, uint32_t how, int w, int h, GLenum format, GLenum type, uint32_t alignment, const uint8_t *bytes, size_t len) {
  if (!(how & kHasPixels)) return true;
  u.data = bytes;
  u.size = len;
  if (!(how & (kFlip | kPremultiply | kPlainPixels)) || w <= 0 || h <= 0) return true;
  const Layout one = layout_of(format, type);
  if (!one.bytes || alignment == 0 || alignment > 8) return true;  // OpenGL says what is wrong with it
  const size_t row = size_t(w) * one.bytes, columns = size_t(w), rows = size_t(h);
  const size_t from = how & kPlainPixels ? columns * 4 : (row + alignment - 1) / alignment * alignment;
  const size_t needs = from * (rows - 1) + (how & kPlainPixels ? from : row);
  if (row > kMostAnswer / rows || len < needs) return false;
  if (how & kPlainPixels && !one.channels) return false;
  u.made.resize(row * rows);
  for (size_t y = 0; y < rows; y++) {
    const uint8_t *in = bytes + from * (how & kFlip ? rows - 1 - y : y);
    uint8_t *out = u.made.data() + row * y;
    if (how & kPlainPixels && how & kPremultiply && one.channels != 2 && one.channels != 4) pack_faint_row(in, out, columns, format, type);
    else if (how & kPlainPixels) pack_row(in, out, columns, format, type);
    else memcpy(out, in, row);
    if (how & kPremultiply && (one.channels == 2 || one.channels == 4)) premultiply_row(out, columns, type, one.channels);
  }
  u.data = u.made.data();
  u.size = u.made.size();
  u.tight = true;
  return true;
}
struct Alignment {  // of a tight upload, for as long as it takes
  uint32_t before;
  bool on;
  Alignment(bool on, uint32_t before) : before(before), on(on) { if (on) gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1); }
  ~Alignment() { if (on) gl.PixelStorei(GL_UNPACK_ALIGNMENT, GLint(before)); }
};

// ---- calls

template <class T> void answer_with(Context &c, const T *v, size_t n) {
  c.answer.is_text = false;
  c.answer.bytes.resize(n * sizeof(T));
  if (n) memcpy(c.answer.bytes.data(), v, n * sizeof(T));
}
void answer_number(Context &c, uint32_t v) { answer_with(c, &v, 1); }
void answer_text(Context &c, const char *text, size_t n) {
  c.answer.is_text = true;
  c.answer.bytes.assign(text, text + n);
}
size_t padded(size_t bytes) { return (bytes + 3) / 4; }
// The bytes behind `at` words, as `a[at - 1]` says how many there are.
const uint8_t *tail(const uint32_t *a, size_t n, size_t at, size_t *len) {
  if (n < at || padded(a[at - 1]) != n - at) return nullptr;
  *len = a[at - 1];
  return reinterpret_cast<const uint8_t *>(a + at);
}
std::string text_at(const uint8_t *p, size_t len) { return std::string(reinterpret_cast<const char *>(p), len); }

void create(Context &c, uint32_t kind, uint32_t id, GLenum type) {
  // Scripts count upwards, so an object is always the next one.
  if (id != c.names.size() || id > kMostNames) { c.broken = true; return; }
  GLuint name = 0;
  switch (kind) {
    case 1: gl.GenBuffers(1, &name); break;
    case 2: gl.GenFramebuffers(1, &name); break;
    case 3: gl.GenRenderbuffers(1, &name); break;
    case 4: gl.GenTextures(1, &name); break;
    case 5: name = gl.CreateProgram(); break;
    case 6: name = gl.CreateShader(type); break;
    case 7: gl.GenVertexArraysOES(1, &name); break;
    default: c.broken = true; return;
  }
  c.names.push_back(name);
  c.kinds.push_back(uint8_t(kind));
}
void remove(Context &c, uint32_t kind, uint32_t id) {
  const GLuint name = c.name(kind, id);
  if (!name) return;
  switch (kind) {
    case 1: gl.DeleteBuffers(1, &name); c.let_go(1, name); break;
    case 2:
      gl.DeleteFramebuffers(1, &name);
      if (c.bound == name) {
        c.bound = 0;
        c.bind_back();
        c.apply_tests();
      }
      break;
    case 3: gl.DeleteRenderbuffers(1, &name); c.let_go(3, name); break;
    case 4: gl.DeleteTextures(1, &name); c.let_go(4, name); break;
    case 5: gl.DeleteProgram(name); c.placed = 0; break;
    case 6: gl.DeleteShader(name); break;
    case 7: gl.DeleteVertexArraysOES(1, &name); break;
    default: break;
  }
}
// The type of the uniform at a place, with its value.
void get_uniform(Context &c, GLuint program, uint32_t links, GLint place) {
  if (c.placed != program || c.placed_links != links) {
    c.placed = program;
    c.placed_links = links;
    c.places.clear();
    GLint count = 0, most = 0;
    gl.GetProgramivRobustANGLE(program, GL_ACTIVE_UNIFORMS, 1, nullptr, &count);
    gl.GetProgramivRobustANGLE(program, GL_ACTIVE_UNIFORM_MAX_LENGTH, 1, nullptr, &most);
    std::string name(size_t(std::max(most, 1)), 0);
    for (GLint i = 0; i < count; i++) {
      GLsizei len = 0;
      GLint size = 0;
      GLenum type = 0;
      gl.GetActiveUniform(program, GLuint(i), GLsizei(name.size()), &len, &size, &type, name.data());
      std::string stem = name.substr(0, size_t(len));
      const bool many = stem.size() > 3 && stem.compare(stem.size() - 3, 3, "[0]") == 0;
      if (many) stem.resize(stem.size() - 3);
      for (GLint k = 0; k < (many ? size : 1); k++) {
        const GLint at = gl.GetUniformLocation(program, many ? (stem + "[" + std::to_string(k) + "]").c_str() : stem.c_str());
        if (at >= 0) c.places[at] = type;
      }
    }
  }
  const auto found = c.places.find(place);
  if (found == c.places.end()) return;
  uint32_t v[17] = {found->second};
  GLsizei n = 0;
  switch (found->second) {
    case GL_FLOAT: case GL_FLOAT_VEC2: case GL_FLOAT_VEC3: case GL_FLOAT_VEC4: case GL_FLOAT_MAT2: case GL_FLOAT_MAT3: case GL_FLOAT_MAT4:
      gl.GetUniformfvRobustANGLE(program, place, 64, &n, reinterpret_cast<GLfloat *>(v + 1));
      break;
    default: gl.GetUniformivRobustANGLE(program, place, 64, &n, reinterpret_cast<GLint *>(v + 1));
  }
  answer_with(c, v, 1 + size_t(std::clamp(n, 0, 16)));
}
// Answers false for a list that no script of ours writes.
bool Context::by_hand(uint32_t op, const uint32_t *a, size_t n) {
  size_t len = 0;
  const uint8_t *bytes;
  switch (op) {
    case kOpCreate: if (n != 3) return false; create(*this, a[0], a[1], a[2]); return true;
    case kOpRemove: if (n != 2) return false; remove(*this, a[0], a[1]); return true;
    case kOpShaderSource: {
      if (!(bytes = tail(a, n, 2, &len)) || len > kMostShader) return false;
      const char *text = reinterpret_cast<const char *>(bytes);
      const GLint size = GLint(len);
      gl.ShaderSource(name(6, a[0]), 1, &text, &size);
      return true;
    }
    case kOpBindAttribLocation:
      if (!(bytes = tail(a, n, 3, &len))) return false;
      gl.BindAttribLocation(name(5, a[0]), a[1], text_at(bytes, len).c_str());
      return true;
    case kOpBufferData:  // target, usage, whether there are bytes, how many
      if (n < 4 || (a[2] ? !(bytes = tail(a, n, 4, &len)) : (n != 4))) return false;
      {
        GLint into = 0;
        gl.GetIntegervRobustANGLE(a[0] == GL_ARRAY_BUFFER ? GL_ARRAY_BUFFER_BINDING : GL_ELEMENT_ARRAY_BUFFER_BINDING, 1, nullptr, &into);
        hold(1, GLuint(into), 0, a[3]);
        if (broken) return true;
      }
      gl.BufferData(a[0], GLsizeiptr(a[3]), a[2] ? bytes : nullptr, a[1]);
      return true;
    case kOpBufferSubData:
      if (!(bytes = tail(a, n, 3, &len))) return false;
      gl.BufferSubData(a[0], GLintptr(a[1]), GLsizeiptr(len), bytes);
      return true;
    case kOpTexImage: {  // how, target, level, internal format, width, height, border, format, type, alignment, bytes
      if (!(bytes = tail(a, n, 11, &len))) return false;
      Upload u;
      if (!prepare(u, a[0], integer(a[4]), integer(a[5]), a[7], a[8], a[9], bytes, len)) return false;
      hold_texture(a[1], a[2], a[4], a[5], std::max(layout_of(a[7], a[8]).bytes, 4u));
      if (broken) return true;
      Alignment tight(u.tight, a[9]);
      gl.TexImage2DRobustANGLE(a[1], integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), a[7], a[8], GLsizei(u.size), u.data);
      return true;
    }
    case kOpTexSubImage: {  // how, target, level, x, y, width, height, format, type, alignment, bytes
      if (!(bytes = tail(a, n, 11, &len))) return false;
      Upload u;
      if (!prepare(u, a[0], integer(a[5]), integer(a[6]), a[7], a[8], a[9], bytes, len)) return false;
      Alignment tight(u.tight, a[9]);
      gl.TexSubImage2DRobustANGLE(a[1], integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), a[7], a[8], GLsizei(u.size), u.data);
      return true;
    }
    case kOpCompressedImage:
      if (!(bytes = tail(a, n, 7, &len))) return false;
      hold_texture(a[0], a[1], uint32_t(len), 1, 1);
      if (broken) return true;
      gl.CompressedTexImage2D(a[0], integer(a[1]), a[2], integer(a[3]), integer(a[4]), integer(a[5]), GLsizei(len), bytes);
      return true;
    case kOpCompressedSubImage:
      if (!(bytes = tail(a, n, 8, &len))) return false;
      gl.CompressedTexSubImage2D(a[0], integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), a[6], GLsizei(len), bytes);
      return true;
    case kOpCapability:
      if (n != 2) return false;
      if (a[0] == GL_DEPTH_TEST || a[0] == GL_STENCIL_TEST) {
        (a[0] == GL_DEPTH_TEST ? wants_depth : wants_stencil) = a[1] != 0;
        apply_tests();
      } else {
        (a[1] ? gl.Enable : gl.Disable)(a[0]);
      }
      return true;
    case kOpBindFramebuffer:
      if (n != 1) return false;
      bound = name(2, a[0]);
      bind_again();
      apply_tests();
      return true;
    case kOpBindVertexArray: if (n != 1) return false; gl.BindVertexArrayOES(name(7, a[0])); return true;
    case kOpVector: {  // numbers of each, whether they are whole, place, values
      if (n < 4 || a[0] < 1 || a[0] > 4 || (n - 3) % a[0]) return false;
      const GLsizei count = GLsizei((n - 3) / a[0]);
      if (a[1]) {
        const auto f = a[0] == 1 ? gl.Uniform1iv : a[0] == 2 ? gl.Uniform2iv : a[0] == 3 ? gl.Uniform3iv : gl.Uniform4iv;
        f(integer(a[2]), count, reinterpret_cast<const GLint *>(a + 3));
      } else {
        const auto f = a[0] == 1 ? gl.Uniform1fv : a[0] == 2 ? gl.Uniform2fv : a[0] == 3 ? gl.Uniform3fv : gl.Uniform4fv;
        f(integer(a[2]), count, reinterpret_cast<const GLfloat *>(a + 3));
      }
      return true;
    }
    case kOpMatrix: {  // side, whether to transpose, place, values
      if (n < 4 || a[0] < 2 || a[0] > 4 || (n - 3) % (a[0] * a[0])) return false;
      const auto f = a[0] == 2 ? gl.UniformMatrix2fv : a[0] == 3 ? gl.UniformMatrix3fv : gl.UniformMatrix4fv;
      f(integer(a[2]), GLsizei((n - 3) / (a[0] * a[0])), flag(a[1]), reinterpret_cast<const GLfloat *>(a + 3));
      return true;
    }
    case kOpDrawBuffers: {
      std::vector<GLenum> all(a, a + n);
      // The default framebuffer is one of ours, where the back is the first color.
      if (!bound) for (GLenum &b : all) if (b == GL_BACK) b = GL_COLOR_ATTACHMENT0;
      gl.DrawBuffersEXT(GLsizei(n), all.data());
      if (!bound && n == 1) draws_nothing = all[0] == GL_NONE;
      return true;
    }
    case kOpMultiDraw: {  // which, mode, type, draws, and lists as long as that
      if (n < 4 || a[0] > 3) return false;
      const size_t each = a[3];
      if (each > n || n - 4 != each * (a[0] < 2 ? 2 : 3)) return false;
      const GLint *one = reinterpret_cast<const GLint *>(a + 4), *two = one + each, *three = two + each;
      const GLsizei draws = GLsizei(each);
      std::vector<const void *> offsets;
      if (a[0] & 1) for (size_t i = 0; i < each; i++) offsets.push_back(at(uint32_t(two[i])));
      before_draw();
      switch (a[0]) {
        case 0: gl.MultiDrawArraysANGLE(a[1], one, two, draws); break;
        case 1: gl.MultiDrawElementsANGLE(a[1], one, a[2], offsets.data(), draws); break;
        case 2: gl.MultiDrawArraysInstancedANGLE(a[1], one, two, three, draws); break;
        default: gl.MultiDrawElementsInstancedANGLE(a[1], one, a[2], offsets.data(), three, draws);
      }
      return true;
    }
    case kOpReadPixels: {  // x, y, width, height, format, type, and what is there, since pixels outside stay
      if (!(bytes = tail(a, n, 7, &len)) || len > kMostAnswer) return false;
      answer_with(*this, bytes, len);
      Reading r(*this);
      gl.ReadPixelsRobustANGLE(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3]), a[4], a[5], GLsizei(len), nullptr, nullptr, nullptr, answer.bytes.data());
      return true;
    }
    case kOpExtension: {
      if (!(bytes = tail(a, n, 1, &len))) return false;
      const std::string name = text_at(bytes, len);
      const auto *all = reinterpret_cast<const char *>(gl.GetString(GL_REQUESTABLE_EXTENSIONS_ANGLE));
      // Asking for one that is on already is an error, which the page would see.
      if (all && (' ' + std::string(all) + ' ').find(' ' + name + ' ') != std::string::npos) gl.RequestExtensionANGLE(name.c_str());
      return true;
    }
    case kOpResize:
      if (n != 2 || a[0] < 1 || a[1] < 1 || a[0] > 1 << 14 || a[1] > 1 << 14) return false;
      if (!make(integer(a[0]), integer(a[1]))) broken = true;
      return true;
    case kOpRenderbufferStorage:
      if (n != 4) return false;
      {
        GLint into = 0;
        gl.GetIntegervRobustANGLE(GL_RENDERBUFFER_BINDING, 1, nullptr, &into);
        if (a[2] <= 1 << 14 && a[3] <= 1 << 14) hold(3, GLuint(into), 0, size_t(a[2]) * a[3] * (a[1] == 0x8814 || a[1] == 0x881A ? 16 : 4));
        if (broken) return true;
      }
      gl.RenderbufferStorage(a[0], a[1], integer(a[2]), integer(a[3]));
      return true;
    case kOpIsEnabled: if (n != 1) return false; answer_number(*this, gl.IsEnabled(a[0])); return true;
    case kOpIs: {
      if (n != 2) return false;
      const GLuint v = name(a[0], a[1]);
      const PFNGLISBUFFERPROC all[] = {gl.IsBuffer, gl.IsFramebuffer, gl.IsRenderbuffer, gl.IsTexture, gl.IsProgram, gl.IsShader, gl.IsVertexArrayOES};
      if (a[0] < 1 || a[0] > 7) return false;
      answer_number(*this, all[a[0] - 1](v));
      return true;
    }
    case kOpGetInteger: case kOpGetFloat: {
      if (n != 1) return false;
      uint32_t v[64] = {};
      GLsizei count = 0;
      if (op == kOpGetInteger) gl.GetIntegervRobustANGLE(a[0], 64, &count, reinterpret_cast<GLint *>(v));
      else gl.GetFloatvRobustANGLE(a[0], 64, &count, reinterpret_cast<GLfloat *>(v));
      answer_with(*this, v, size_t(std::clamp(count, 0, 64)));
      return true;
    }
    case kOpGetString: {
      if (n != 1) return false;
      const char *text = reinterpret_cast<const char *>(gl.GetString(a[0]));
      if (text) answer_text(*this, text, strlen(text));
      return true;
    }
    case kOpGetProgram: case kOpGetShader: {
      if (n != 2) return false;
      GLint v = 0;
      if (op == kOpGetProgram) gl.GetProgramivRobustANGLE(name(5, a[0]), a[1], 1, nullptr, &v);
      else gl.GetShaderivRobustANGLE(name(6, a[0]), a[1], 1, nullptr, &v);
      answer_number(*this, uint32_t(v));
      return true;
    }
    case kOpGetLog: case kOpGetSource: {  // of a program or a shader
      if (n != 2 || (a[0] != 5 && a[0] != 6)) return false;
      const GLuint v = name(a[0], a[1]);
      GLint size = 0;
      const GLenum what = op == kOpGetSource ? GL_TRANSLATED_SHADER_SOURCE_LENGTH_ANGLE : GL_INFO_LOG_LENGTH;
      if (a[0] == 5) gl.GetProgramivRobustANGLE(v, what, 1, nullptr, &size);
      else gl.GetShaderivRobustANGLE(v, what, 1, nullptr, &size);
      std::string text(size_t(std::max(size, 1)), 0);
      GLsizei got = 0;
      (op == kOpGetSource ? gl.GetTranslatedShaderSourceANGLE : a[0] == 5 ? gl.GetProgramInfoLog : gl.GetShaderInfoLog)(v, GLsizei(text.size()), &got, text.data());
      answer_text(*this, text.data(), size_t(std::clamp(got, 0, GLsizei(text.size()))));
      return true;
    }
    case kOpGetActive: {  // whether it is a uniform, program, index: "type size name"
      if (n != 3) return false;
      const GLuint program = name(5, a[1]);
      GLint most = 0, size = 0;
      gl.GetProgramivRobustANGLE(program, a[0] ? GL_ACTIVE_UNIFORM_MAX_LENGTH : GL_ACTIVE_ATTRIBUTE_MAX_LENGTH, 1, nullptr, &most);
      std::string text(size_t(std::max(most, 1)), 0);
      GLsizei got = 0;
      GLenum type = 0;
      (a[0] ? gl.GetActiveUniform : gl.GetActiveAttrib)(program, a[2], GLsizei(text.size()), &got, &size, &type, text.data());
      text = std::to_string(type) + " " + std::to_string(size) + " " + text.substr(0, size_t(got));
      if (type) answer_text(*this, text.data(), text.size());
      else answer_number(*this, uint32_t(most));
      return true;
    }
    case kOpGetAttribLocation: case kOpGetUniformLocation: {
      if (!(bytes = tail(a, n, 2, &len))) return false;
      const std::string text = text_at(bytes, len);
      answer_number(*this, uint32_t((op == kOpGetAttribLocation ? gl.GetAttribLocation : gl.GetUniformLocation)(name(5, a[0]), text.c_str())));
      return true;
    }
    case kOpGetUniform: if (n != 3) return false; get_uniform(*this, name(5, a[0]), a[1], integer(a[2])); return true;
    case kOpGetBuffer: case kOpGetRenderbuffer: {
      if (n != 2) return false;
      GLint v = 0;
      (op == kOpGetBuffer ? gl.GetBufferParameterivRobustANGLE : gl.GetRenderbufferParameterivRobustANGLE)(a[0], a[1], 1, nullptr, &v);
      answer_number(*this, uint32_t(v));
      return true;
    }
    case kOpGetAttachment: {
      if (n != 3) return false;
      GLint v = 0;
      gl.GetFramebufferAttachmentParameterivRobustANGLE(a[0], a[1], a[2], 1, nullptr, &v);
      answer_number(*this, uint32_t(v));
      return true;
    }
    case kOpGetTexture: {
      if (n != 2) return false;
      GLfloat v = 0;
      gl.GetTexParameterfvRobustANGLE(a[0], a[1], 1, nullptr, &v);
      answer_with(*this, &v, 1);
      return true;
    }
    case kOpGetVertex: {
      if (n != 2) return false;
      GLfloat v[4] = {};
      GLsizei count = 0;
      gl.GetVertexAttribfvRobustANGLE(a[0], a[1], 4, &count, v);
      answer_with(*this, v, size_t(std::clamp(count, 0, 4)));
      return true;
    }
    case kOpGetVertexOffset: {
      if (n != 2) return false;
      void *v = nullptr;
      gl.GetVertexAttribPointerv(a[0], a[1], &v);
      answer_number(*this, uint32_t(reinterpret_cast<uintptr_t>(v)));
      return true;
    }
    case kOpGetPrecision: {
      if (n != 2) return false;
      GLint v[3] = {};
      gl.GetShaderPrecisionFormat(a[0], a[1], v, v + 2);
      answer_with(*this, v, 3);
      return true;
    }
    case kOpCheckFramebuffer: if (n != 1) return false; answer_number(*this, gl.CheckFramebufferStatus(a[0])); return true;
    case kOpStorage:
      if (n != 2) return false;
      gl.PixelStorei(a[0], integer(a[1]));
      return true;
    case kOpGetError: if (n != 0) return false; answer_number(*this, gl.GetError()); return true;
    default: return false;
  }
}
void Context::run(const uint32_t *w, size_t n) {
  for (size_t i = 0; i < n && !broken;) {
    if (n - i < 2 || w[i + 1] > n - i - 2) { broken = true; return; }
    const uint32_t op = w[i], words = w[i + 1];
    if (!plain_call(*this, op, w + i + 2, words) && !by_hand(op, w + i + 2, words)) broken = true;
    i += 2 + size_t(words);
  }
}

// ---- the thread

struct Machine {
  std::mutex lock;
  std::condition_variable work, done;
  std::deque<std::pair<std::function<void()>, size_t>> jobs;
  size_t waiting = 0;  // bytes
  uint64_t given = 0, finished = 0;
  std::chrono::steady_clock::time_point since;  // when the job began that runs now
  enum { kNew, kOn, kOff } state = kNew;
  bool allowed = true, failed = false;
  uint32_t last = 0;
  std::unordered_map<uint32_t, std::shared_ptr<Context>> contexts;
  // The thread's own.
  EGLDisplay display = EGL_NO_DISPLAY;
  EGLConfig config = nullptr;
  Context *current = nullptr;

  bool load();
  void loop();
  void start();
  // False when WebGL is off, or went off because a job took too long. A page can write a shader that never
  // ends, and nothing can stop that thread, so then there is no WebGL until the program ends.
  bool post(std::function<void()> job, size_t bytes, bool wait);
  bool enter(Context &c) {
    if (current == &c) return true;
    current = nullptr;
    if (!egl.MakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, c.egl)) return false;
    current = &c;
    return true;
  }
  std::shared_ptr<Context> find(uint32_t id) {
    std::lock_guard l(lock);
    auto c = contexts.find(id);
    return c == contexts.end() ? nullptr : c->second;
  }
};
Machine &machine() { static auto *m = new Machine; return *m; }

std::string library_path() {
  if (const char *given = getenv("NOSFERATAB_WEBGL_LIBRARY")) return given;
#ifdef __APPLE__
  constexpr const char *kName = "libnt_angle.dylib";
#else
  constexpr const char *kName = "libnt_angle.so";
#endif
  Dl_info here;
  // The program itself, since this file is linked into it.
  if (!dladdr(reinterpret_cast<void *>(&library_path), &here) || !here.dli_fname) return {};
  std::unique_ptr<char, decltype(&free)> real(realpath(here.dli_fname, nullptr), &free);
#ifndef __APPLE__
  // Linux names a program here as it was started, which can be without its folder.
  std::unique_ptr<char, decltype(&free)> self(realpath("/proc/self/exe", nullptr), &free);
  if (self) real = std::move(self);
#endif
  if (!real) return {};
  std::string path = real.get();
  return path.substr(0, path.rfind('/') + 1) + kName;
}
#ifdef __APPLE__
// tools/sign-mac.sh lets the program load a library that isn't Apple's, since a signature without a name can't
// vouch for another one. So the signed program checks itself that this is the library it was built with. Someone
// with this user's rights could still exchange the file between the check and the loader's own look at it.
bool is_ours(const std::string &path) {
  uint32_t flags = 0;
  // CS_STATUS and CS_RUNTIME. Without the second one nobody trusts the program with anything yet.
  if (csops(getpid(), 0, &flags, sizeof flags) == 0 && !(flags & 0x10000)) return true;
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return false;
  CC_SHA256_CTX hash;
  CC_SHA256_Init(&hash);
  std::vector<uint8_t> room(1 << 18);
  for (size_t n; (n = fread(room.data(), 1, room.size(), f)) > 0;) CC_SHA256_Update(&hash, room.data(), CC_LONG(n));
  const bool whole = !ferror(f);
  fclose(f);
  uint8_t sum[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256_Final(sum, &hash);
  std::string text;
  for (uint8_t b : sum) text += "0123456789abcdef"[b >> 4], text += "0123456789abcdef"[b & 15];
  return whole && text == NT_GL_LIBRARY;
}
#else
bool is_ours(const std::string &) { return true; }
#endif
bool Machine::load() {
  const std::string path = library_path();
  if (!is_ours(path)) {
    fprintf(stderr, "nosferatab: %s is not the library that this program was built with, so there is no WebGL\n", path.c_str());
    return false;
  }
  void *library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!library) return false;
  using Function = void (*)();
  auto find = reinterpret_cast<Function (*)(const char *)>(dlsym(library, "nt_angle_find"));
  if (!find) return false;
  bool whole = true;
#define NT_FIND(name, type) if (!(gl.name = reinterpret_cast<type>(find("gl" #name)))) { fprintf(stderr, "nosferatab: WebGL's library has no gl%s\n", #name); whole = false; }
  NT_GL_FUNCTIONS(NT_FIND)
#undef NT_FIND
#define NT_FIND(name, type) whole = (egl.name = reinterpret_cast<type>(find("egl" #name))) && whole;
  NT_EGL_FUNCTIONS(NT_FIND)
#undef NT_FIND
  if (!whole) return false;
  const EGLint kind[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_SWIFTSHADER_ANGLE, EGL_NONE};
  display = egl.GetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, nullptr, kind);
  if (!display || !egl.Initialize(display, nullptr, nullptr)) return false;
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
  EGLint n = 0;
  return egl.ChooseConfig(display, want, &config, 1, &n) && n > 0;
}
void Machine::loop() {
  std::unique_lock l(lock);
  for (;;) {
    work.wait(l, [&] { return !jobs.empty(); });
    auto [job, bytes] = std::move(jobs.front());
    jobs.pop_front();
    since = std::chrono::steady_clock::now();
    l.unlock();
    job();
    job = nullptr;
    l.lock();
    waiting -= bytes;
    finished++;
    since = std::chrono::steady_clock::now();
    done.notify_all();
  }
}
void Machine::start() {
  state = kOn;
  pthread_attr_t how;
  pthread_attr_init(&how);
  pthread_attr_setstacksize(&how, size_t(8) << 20);  // ANGLE's compiler goes deep
  pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  if (pthread_create(&thread, &how, [](void *m) -> void * { static_cast<Machine *>(m)->loop(); return nullptr; }, this)) state = kOff;
  pthread_attr_destroy(&how);
}
bool Machine::post(std::function<void()> job, size_t bytes, bool wait) {
  std::unique_lock l(lock);
  if (!allowed) return false;
  if (state == kNew) start();
  auto until = [&](auto ready) {
    while (state == kOn && !ready()) {
      if (done.wait_for(l, std::chrono::milliseconds(200)) == std::cv_status::timeout && finished < given && std::chrono::steady_clock::now() - since > kPatience) {
        fprintf(stderr, "nosferatab: a page's drawing took more than 10 seconds, so WebGL is off from now on\n");
        state = kOff;
        for (auto &c : contexts) c.second->lost = true;
        done.notify_all();
      }
    }
    return state == kOn;
  };
  if (!until([&] { return waiting == 0 || waiting + bytes <= kMostWaiting; })) return false;
  if (finished == given) since = std::chrono::steady_clock::now();
  waiting += bytes;
  const uint64_t mine = ++given;
  jobs.emplace_back(std::move(job), bytes);
  work.notify_one();
  return !wait || until([&] { return finished >= mine; });
}

}  // namespace

extern "C" {

size_t nt_sk_gl_library(uint8_t *out, size_t cap) {
  {
    std::lock_guard l(machine().lock);
    if (!machine().allowed) return 0;
  }
  const std::unique_ptr<char, decltype(&free)> real(realpath(library_path().c_str(), nullptr), &free);
  if (!real) return 0;
  const size_t len = strlen(real.get());
  memcpy(out, real.get(), std::min(len, cap));
  return len;
}
void nt_sk_gl_allow(int32_t on) {
  std::lock_guard l(machine().lock);
  machine().allowed = on != 0;
}
uint32_t nt_sk_gl_open(uint32_t w, uint32_t h, uint32_t attributes) {
  Machine &m = machine();
  if (w < 1 || h < 1 || w > 1 << 14 || h > 1 << 14) return 0;
  auto c = std::make_shared<Context>();
  c->alpha = attributes & 1;
  c->depth = attributes & 2;
  c->stencil = attributes & 4;
  c->smooth = attributes & 8;
  c->keeps = attributes & 16;
  {
    std::lock_guard l(m.lock);
    if (m.contexts.size() >= kMostContexts || m.state == Machine::kOff) return 0;
  }
  auto made = std::make_shared<bool>(false);
  const bool done = m.post([&m, c, w, h, made] {
    if (m.failed || (!m.display && (m.failed = !m.load()))) return;
    const EGLint how[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_CONTEXT_WEBGL_COMPATIBILITY_ANGLE, EGL_TRUE, EGL_ROBUST_RESOURCE_INITIALIZATION_ANGLE, EGL_TRUE,
                          EGL_CONTEXT_CLIENT_ARRAYS_ENABLED_ANGLE, EGL_FALSE, EGL_CONTEXT_BIND_GENERATES_RESOURCE_CHROMIUM, EGL_FALSE, EGL_EXTENSIONS_ENABLED_ANGLE, EGL_FALSE, EGL_NONE};
    c->egl = egl.CreateContext(m.display, m.config, EGL_NO_CONTEXT, how);
    if (c->egl == EGL_NO_CONTEXT || !m.enter(*c)) return;
    for (const char *e : {"GL_ANGLE_framebuffer_multisample", "GL_ANGLE_framebuffer_blit", "GL_OES_rgb8_rgba8", "GL_EXT_texture_storage"}) gl.RequestExtensionANGLE(e);
    *made = c->make(int(w), int(h)) && gl.GetError() == GL_NO_ERROR;
    if (!*made) {
      c->unmake();
      m.current = nullptr;
      egl.MakeCurrent(m.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      egl.DestroyContext(m.display, c->egl);
      return;
    }
    gl.Viewport(0, 0, GLsizei(w), GLsizei(h));
    gl.Scissor(0, 0, GLsizei(w), GLsizei(h));
  }, 0, true);
  if (!done || !*made) return 0;
  std::lock_guard l(m.lock);
  do c->id = ++m.last; while (!c->id || m.contexts.count(c->id));
  m.contexts[c->id] = c;
  return c->id;
}
void nt_sk_gl_close(uint32_t id) {
  Machine &m = machine();
  auto c = m.find(id);
  if (!c) return;
  {
    std::lock_guard l(m.lock);
    m.contexts.erase(id);
  }
  m.post([&m, c] {
    if (m.enter(*c)) c->unmake();
    m.current = nullptr;
    egl.MakeCurrent(m.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    egl.DestroyContext(m.display, c->egl);
  }, 0, false);
}
int32_t nt_sk_gl_run(uint32_t id, const uint8_t *words, size_t len) {
  Machine &m = machine();
  auto c = m.find(id);
  if (!c || c->lost || len % 4) return 0;
  auto copy = std::make_shared<std::vector<uint32_t>>(len / 4);
  if (len) memcpy(copy->data(), words, len);
  return m.post([&m, c, copy] {
    if (c->broken || !m.enter(*c)) { c->lost = true; return; }
    c->run(copy->data(), copy->size());
    if (c->broken) c->lost = true;
  }, len, false) && !c->lost;
}
int32_t nt_sk_gl_resize(uint32_t id, uint32_t w, uint32_t h) {
  const uint32_t words[] = {kOpResize, 2, w, h};
  return nt_sk_gl_run(id, reinterpret_cast<const uint8_t *>(words), sizeof words);
}
int64_t nt_sk_gl_wait(uint32_t id, int32_t *is_text) {
  Machine &m = machine();
  auto c = m.find(id);
  if (!c || !m.post([] {}, 0, true) || c->lost) return -1;
  *is_text = c->answer.is_text;
  return int64_t(c->answer.bytes.size());
}
void nt_sk_gl_take(uint32_t id, uint8_t *out, size_t len) {
  auto c = machine().find(id);
  // The thread has nothing more to do for a context whose script waits here.
  if (!c || c->lost) return;
  memcpy(out, c->answer.bytes.data(), std::min(len, c->answer.bytes.size()));
  c->answer = {};
}
void nt_sk_gl_present(uint32_t id, int32_t gives) {
  Machine &m = machine();
  if (auto c = m.find(id); c && !c->lost) m.post([&m, c, gives] { if (!c->broken && m.enter(*c)) c->present(gives != 0); }, 0, false);
}
uint32_t nt_sk_gl_show(uint32_t id, uint32_t canvas, int32_t back, int32_t premultiplied) {
  Machine &m = machine();
  auto c = m.find(id);
  if (!c || c->lost) return 0;
  struct Shown { std::vector<uint8_t> pixels; int w = 0, h = 0; };
  auto s = std::make_shared<Shown>();
  const bool done = m.post([&m, c, s, back] {
    if (c->broken || !m.enter(*c)) return;
    Drawing &d = c->drawing;
    s->pixels.resize(size_t(d.w) * size_t(d.h) * 4);
    s->w = d.w;
    s->h = d.h;
    GLint alignment = 4;
    gl.GetIntegervRobustANGLE(GL_PACK_ALIGNMENT, 1, nullptr, &alignment);
    gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    const GLuint bound = c->bound;
    if (back) c->bound = 0;
    {
      std::optional<Reading> r;
      if (back) r.emplace(*c);
      gl_bind(d.plain[back ? d.back : 1 - d.back]);
      gl.ReadPixelsRobustANGLE(0, 0, d.w, d.h, GL_RGBA, GL_UNSIGNED_BYTE, GLsizei(s->pixels.size()), nullptr, nullptr, nullptr, s->pixels.data());
      r.reset();
      c->bound = bound;
      c->bind_again();
    }
    gl.PixelStorei(GL_PACK_ALIGNMENT, alignment);
  }, 0, true);
  if (!done || !s->w) return 0;
  return nt_sk_canvas_put(canvas, s->pixels.data(), uint32_t(s->w), uint32_t(s->h), premultiplied != 0, !back, !c->alpha);
}
}
