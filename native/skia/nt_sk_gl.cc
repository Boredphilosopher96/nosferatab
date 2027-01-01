// WebGL contexts, after Blink's WebGLRenderingContextBase and DrawingBuffer. ANGLE makes the calls and
// SwiftShader draws. Both do nothing before the first context, not even at the start of the program.
//
// A page's calls arrive as words: an operation, the number of words after these two, and the words. This is the
// only way in, and nothing in it is a pointer, so what reads them can move to a process of its own. A list that
// this file can't read ends the context: only our own JavaScript writes them, so somebody tampered with it.
// Everything runs on one thread, because a context of ANGLE belongs to one, and scripts go on meanwhile.
#include "nt_sk_gl.h"

#include <pthread.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES2/gl2ext_angle.h>
#include <GLES3/gl3.h>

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

// From native/deps/gl. Finds the functions of EGL and OpenGL, and two of its own for the limit on memory.
extern "C" void (*nt_angle_find(const char *name))();

namespace {

// ---- limits

constexpr size_t kMostContexts = 64;                 // in the process. A page has a lower limit of its own
constexpr size_t kMostWaiting = size_t(256) << 20;   // bytes of calls that the thread didn't get to yet
constexpr size_t kMostNames = size_t(1) << 22;       // objects of one context
constexpr size_t kMostShader = size_t(4) << 20;      // bytes of one shader
constexpr uint32_t kMostSide = 1 << 14;              // more is an error everywhere in ANGLE, and takes no memory
constexpr size_t kMostAnswer = size_t(1) << 30;
constexpr int64_t kMostHeld = int64_t(2) << 30;      // bytes of the library's memory. A context that goes past it is lost
constexpr int64_t kSpare = int64_t(24) << 20;         // may stay for later pages when the last context closes. Machine code comes on top, about three times that
constexpr int64_t kWall = int64_t(3) << 30;          // and here the thread that asks for more never gets an answer
constexpr auto kPatience = std::chrono::seconds(30);  // for one call. The first that asks for pixels waits for the code of all shaders
constexpr auto kLongest = std::chrono::seconds(60);   // for one list of calls. A page can compile a hundred large shaders in one
constexpr auto kLate = std::chrono::seconds(50);      // for one list too. This stops between two calls, and costs only the context
constexpr uint32_t kMostWork = 4096;                  // see Context::pause
constexpr auto kNextFrame = std::chrono::milliseconds(25);  // see Machine::nobody_sees
constexpr size_t kMostHeldBack = size_t(32) << 20;    // bytes of calls. With more the thread doesn't wait for the next frame
std::atomic<uint64_t> steps{0};                       // calls that the thread has finished

namespace unseen { class Watch; }
struct Context;
void gl_bind(GLuint framebuffer);
PFNGLDRAWBUFFERSPROC gl_draw_buffers(bool two);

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
  bool two = false;  // whether it is of WebGL 2, and so of OpenGL ES 3
  bool alpha, depth, stencil, smooth, keeps;
  Drawing drawing;
  std::vector<GLuint> names{0};
  std::vector<uint8_t> kinds{0};
  GLuint bound = 0, read = 0;  // the framebuffers that the page draws to and reads from, or 0. WebGL 1 has one for both
  bool wants_depth = false, wants_stencil = false;  // enable() of these, which do nothing without such a buffer
  bool needs_clear = false, dirty = false;
  bool draws_nothing = false;  // the page took the back picture off the list of what it draws on
  bool masks_apart = false;    // each of several pictures can have a color mask of its own
  bool reads_nothing = false;  // or off what it reads
  GLuint placed = 0;  // the program whose uniforms are in `places`, by location with their types, and how often it was linked then
  uint32_t placed_links = 0;
  std::unordered_map<GLint, GLenum> places;
  std::unique_ptr<unseen::Watch> watch;  // for those who hand over calls
  // For the call that runs now: its place in its list, and what is known about drawing from there up to `known_to`.
  uint32_t place = 0, known_to = 0;
  bool is_unseen = false, may_hold = false;
  Answer answer;
  bool broken = false;             // seen by the thread alone
  std::atomic<bool> lost{false};   // seen by everybody

  GLuint name(uint32_t kind, uint32_t id) {
    if (!id) return 0;
    if (id >= names.size() || kinds[id] != kind) { broken = true; return 0; }
    return names[id];
  }
  bool room(uint64_t bytes);
  bool room(uint32_t w, uint32_t h, uint32_t d, size_t pixel) { return w > kMostSide || h > kMostSide || d > kMostSide || room(uint64_t(w) * h * d * pixel); }
  uint32_t work = 0, bearable = 512;  // see `pause`
  void pause();
  // False when nobody can see what is drawn now. The call has to be made all the same, for the mistakes in it.
  bool before_draw();
  GLbitfield before_blit(GLbitfield mask);
  void read_buffer(GLenum mode);
  void clear(GLbitfield mask);
  GLuint back_name() const { return smooth ? drawing.many : drawing.plain[drawing.back]; }
  void bind_back() { gl_bind(back_name()); }
  void bind_again();
  void copy(GLuint from, GLuint to);
  void draw_buffers(GLsizei n, const GLenum *all) { (two ? gl_draw_buffers(true) : gl_draw_buffers(false))(n, all); }
  void resolve();
  void blank();
  bool make(int w, int h);
  void unmake();
  void present(bool gives);
  void run(const uint32_t *w, size_t n);
  bool by_hand(uint32_t op, const uint32_t *a, size_t n);
  bool by_hand2(uint32_t op, const uint32_t *a, size_t n);
  void apply_tests();
};
// Lets the calls in its life read what was drawn to the default framebuffer.
struct Reading {
  explicit Reading(Context &c);
  ~Reading();
  Context &c;
};
// Around a call that draws. What nobody can see is cut off, so that OpenGL looks at the call and draws nothing.
struct Drawn {
  explicit Drawn(Context &c);
  ~Drawn();
  bool seen, cuts = false;
  GLint box[4] = {};
};
#include "nt_sk_gl_calls.h"
#include "nt_sk_gl_unseen.h"
bool nobody_sees(Context &c, uint8_t back, bool front);
void gl_bind(GLuint framebuffer) { gl.BindFramebuffer(GL_FRAMEBUFFER, framebuffer); }
PFNGLDRAWBUFFERSPROC gl_draw_buffers(bool two) { return two ? gl.DrawBuffers : gl.DrawBuffersEXT; }
GLint state_of(GLenum name) {
  GLint v = 0;
  gl.GetIntegervRobustANGLE(name, 1, nullptr, &v);
  return v;
}

#define NT_EGL_FUNCTIONS(X) \
  X(GetPlatformDisplayEXT, PFNEGLGETPLATFORMDISPLAYEXTPROC) X(Initialize, PFNEGLINITIALIZEPROC) X(ChooseConfig, PFNEGLCHOOSECONFIGPROC) \
  X(CreateContext, PFNEGLCREATECONTEXTPROC) X(DestroyContext, PFNEGLDESTROYCONTEXTPROC) X(Terminate, PFNEGLTERMINATEPROC) X(MakeCurrent, PFNEGLMAKECURRENTPROC)
struct {
#define NT_DECLARE(name, type) type name;
  NT_EGL_FUNCTIONS(NT_DECLARE)
#undef NT_DECLARE
} egl;

// ---- the default framebuffer

void Context::bind_again() {
  const GLuint to = bound ? bound : back_name(), from = read ? read : back_name();
  gl_bind(to);
  if (from != to) gl.BindFramebuffer(GL_READ_FRAMEBUFFER, from);
}
// Turns something off that would get into our own drawing.
struct Without {
  GLenum what;
  bool was;
  explicit Without(GLenum what, bool exists = true) : what(what), was(exists && gl.IsEnabled(what)) { if (was) gl.Disable(what); }
  ~Without() { if (was) gl.Enable(what); }
};

// Memory. OpenGL says nothing about how much there is, and what a page asks for says little: deleted things stay while
// others use them, and ANGLE and SwiftShader keep a lot beside each. So the library counts its own (native/deps/gl/rest.cc).
int64_t (*library_held)() = nullptr, (*library_count)() = nullptr;  // the second is slower, and exact
// Whether this many bytes more would be fine. If not, the context is lost, as in Chromium when its GPU process runs out.
bool Context::room(uint64_t bytes) {
  const auto fits = [&] { return bytes <= uint64_t(kMostHeld) && library_held() + int64_t(bytes) <= kMostHeld; };
  if (fits()) return true;
  gl.Finish();  // lets go of what drawing still needed
  return fits() || !(broken = true);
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
  if (!room(uint64_t(w) * uint64_t(h) * 4 * (2 + (smooth ? 4 : 0) + (depth || stencil ? (smooth ? 4 : 1) : 0)))) return false;
  Drawing &d = drawing;
  d.w = w;
  d.h = h;
  const GLenum format = alpha ? GL_RGBA8_OES : GL_RGBX8_ANGLE;
  // Chromium's choice (DrawingBuffer::CreateImageInfo), which shows: SwiftShader averages samples of the same order
  // itself, and ANGLE others, and they round differently.
#ifdef __APPLE__
  const GLenum shown = alpha ? GL_BGRA8_EXT : format;  // Not BGRX without alpha: ANGLE can't draw on it here
#else
  const GLenum shown = format;
#endif
  const auto smooth_storage = two ? gl.RenderbufferStorageMultisample : gl.RenderbufferStorageMultisampleANGLE;
  gl.GenTextures(2, d.picture);
  gl.GenFramebuffers(2, d.plain);
  if (depth || stencil) {
    // Both together, as in Chromium. Where the page asked for one, the other's test stays off.
    gl.GenRenderbuffers(1, &d.deep);
    gl.BindRenderbuffer(GL_RENDERBUFFER, d.deep);
    if (smooth) smooth_storage(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8_OES, w, h);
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
    (two ? gl.TexStorage2D : gl.TexStorage2DEXT)(GL_TEXTURE_2D, 1, shown, w, h);
    gl_bind(d.plain[i]);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, d.picture[i], 0);
    if (!smooth) deepen();
    whole = whole && gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }
  if (smooth) {
    gl.GenFramebuffers(1, &d.many);
    gl.GenRenderbuffers(1, &d.samples);
    gl.BindRenderbuffer(GL_RENDERBUFFER, d.samples);
    smooth_storage(GL_RENDERBUFFER, 4, format, w, h);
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
  if (masks_apart) gl.GetIntegeri_vRobustANGLE(GL_COLOR_WRITEMASK, 0, 4, nullptr, mask);
  else gl.GetIntegervRobustANGLE(GL_COLOR_WRITEMASK, 4, nullptr, mask);
  const auto mask_color = [&](GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    if (masks_apart) gl.ColorMaskiOES(0, r, g, b, a);
    else gl.ColorMask(r, g, b, a);
  };
  gl.GetIntegervRobustANGLE(GL_DEPTH_WRITEMASK, 1, nullptr, &writes);
  gl.GetIntegervRobustANGLE(GL_STENCIL_WRITEMASK, 1, nullptr, &front);
  gl.GetIntegervRobustANGLE(GL_STENCIL_CLEAR_VALUE, 1, nullptr, &value);
  Without cuts(GL_SCISSOR_TEST), discards(GL_RASTERIZER_DISCARD, two);
  gl.ClearColor(0, 0, 0, 0);
  gl.ClearDepthf(1);
  gl.ClearStencil(0);
  mask_color(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  gl.DepthMask(GL_TRUE);
  gl.StencilMaskSeparate(GL_FRONT, ~0u);
  bind_back();
  const GLenum color_too = GL_COLOR_ATTACHMENT0, nothing = GL_NONE;
  if (draws_nothing) draw_buffers(1, &color_too);
  gl.Clear(GL_COLOR_BUFFER_BIT | (drawing.deep ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT : 0));
  if (draws_nothing) draw_buffers(1, &nothing);
  gl.ClearColor(color[0], color[1], color[2], color[3]);
  gl.ClearDepthf(deep);
  gl.ClearStencil(value);
  mask_color(flag(mask[0]), flag(mask[1]), flag(mask[2]), flag(mask[3]));
  gl.DepthMask(flag(writes));
  gl.StencilMaskSeparate(GL_FRONT, GLuint(front));
  bind_again();
  needs_clear = false;
}
// Drawing calls only hand their work on, and SwiftShader may have to compile for each. Whoever waited next, such as the
// close of the context, would wait for all of it at once, and the watch would take that for a call that never ends.
// So wait here from time to time, sooner where it takes long. A call counts 1, and a draw 1 more for each million pixels.
void Context::pause() {
  if (work < bearable) return;
  work = 0;
  const auto start = std::chrono::steady_clock::now();
  gl.Finish();
  const auto took = std::chrono::steady_clock::now() - start;
  if (took > std::chrono::milliseconds(500)) bearable = std::max(bearable / 4, 1u);
  else if (took < std::chrono::milliseconds(50)) bearable = std::min(bearable * 2, kMostWork);
}
bool Context::before_draw() {
  // A framebuffer of the page's own can be larger than the canvas. A draw reaches no further than the viewport.
  GLint view[4] = {0, 0, drawing.w, drawing.h};
  if (bound) gl.GetIntegervRobustANGLE(GL_VIEWPORT, 4, nullptr, view);
  work += uint32_t(uint64_t(view[2]) * uint64_t(view[3]) >> 20);
  if (bound) return true;
  dirty = true;
  if (nobody_sees(*this, uint8_t(unseen::kColor | (depth ? unseen::kDeep : 0) | (stencil ? unseen::kCut : 0)), false)) return false;
  if (needs_clear) blank();
  return true;
}
Drawn::Drawn(Context &c) : seen(c.before_draw()) {
  if (seen) return;
  gl.GetIntegervRobustANGLE(GL_SCISSOR_BOX, 4, nullptr, box);
  cuts = gl.IsEnabled(GL_SCISSOR_TEST);
  if (!cuts) gl.Enable(GL_SCISSOR_TEST);
  gl.Scissor(0, 0, 0, 0);
}
Drawn::~Drawn() {
  if (seen) return;
  gl.Scissor(box[0], box[1], box[2], box[3]);
  if (!cuts) gl.Disable(GL_SCISSOR_TEST);
}
void Context::clear(GLbitfield mask) {
  Drawn d(*this);
  gl.Clear(mask);
}
// What a copy between framebuffers takes along, once the page's own picture is ready for it.
GLbitfield Context::before_blit(GLbitfield mask) {
  if (needs_clear && !(bound && read)) blank();
  if (!bound) dirty = true;
  return !read && reads_nothing ? mask & ~GLbitfield(GL_COLOR_BUFFER_BIT) : mask;
}
// Ours is a framebuffer like any other, whose back is its first color.
void Context::read_buffer(GLenum mode) {
  if (read) gl.ReadBuffer(mode);
  else reads_nothing = mode == GL_NONE;
}
void Context::copy(GLuint from, GLuint to) {
  Without cuts(GL_SCISSOR_TEST);
  gl.BindFramebuffer(GL_READ_FRAMEBUFFER, from);
  gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
  (two ? gl.BlitFramebuffer : gl.BlitFramebufferANGLE)(0, 0, drawing.w, drawing.h, 0, 0, drawing.w, drawing.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}
// Brings the back picture up to date with the samples.
void Context::resolve() {
  copy(drawing.many, drawing.plain[drawing.back]);
  bind_again();
}
Reading::Reading(Context &c) : c(c) {
  if (c.read) return;
  if (c.needs_clear) c.blank();
  if (!c.smooth) return;
  c.resolve();
  gl.BindFramebuffer(c.two ? GL_READ_FRAMEBUFFER : GL_FRAMEBUFFER, c.drawing.plain[c.drawing.back]);
}
Reading::~Reading() { c.bind_again(); }
// What was drawn is what the page shows from now on. With `gives` it is gone from the context, even if that keeps its drawing.
void Context::present(bool gives) {
  if (gives) needs_clear = true;
  if (!dirty) return;
  dirty = false;
  if (nobody_sees(*this, 0, true)) {
    if (!keeps) needs_clear = true;
    return;
  }
  Drawing &d = drawing;
  if (smooth) {
    resolve();
  } else if (keeps) {
    copy(d.plain[d.back], d.plain[1 - d.back]);
  }
  if (smooth || !keeps) {
    // Each framebuffer has a list of its own.
    const GLenum color = GL_COLOR_ATTACHMENT0, nothing = GL_NONE;
    if (draws_nothing && !smooth) gl_bind(d.plain[d.back]), draw_buffers(1, &color);
    d.back = 1 - d.back;
    if (draws_nothing && !smooth) gl_bind(d.plain[d.back]), draw_buffers(1, &nothing);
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
    case GL_ALPHA: case GL_LUMINANCE: case GL_RED: case GL_RED_INTEGER: return 1;
    case GL_LUMINANCE_ALPHA: case GL_RG: case GL_RG_INTEGER: return 2;
    case GL_RGB: case GL_SRGB_EXT: case GL_RGB_INTEGER: return 3;
    case GL_RGBA: case GL_SRGB_ALPHA_EXT: case GL_RGBA_INTEGER: return 4;
    default: return 0;
  }
}
bool has_alpha(GLenum format) { return format == GL_LUMINANCE_ALPHA || channels_of(format) == 4; }
Layout layout_of(GLenum format, GLenum type) {
  const uint32_t n = channels_of(format);
  switch (type) {
    case GL_UNSIGNED_BYTE: return {n, n};
    case GL_FLOAT: return {n * 4, n};
    case GL_HALF_FLOAT_OES: case GL_HALF_FLOAT: return {n * 2, n};
    case GL_UNSIGNED_SHORT_5_6_5: return {n == 3 ? 2u : 0u, n};
    case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_5_5_5_1: return {n == 4 ? 2u : 0u, n};
    case GL_UNSIGNED_INT_2_10_10_10_REV: return {4, n};
    // These only turn upside down.
    case GL_BYTE: return {n, 0};
    case GL_SHORT: case GL_UNSIGNED_SHORT: return {format == GL_DEPTH_COMPONENT ? 2u : n * 2, 0};
    case GL_INT: case GL_UNSIGNED_INT: return {format == GL_DEPTH_COMPONENT ? 4u : n * 4, 0};
    case GL_UNSIGNED_INT_24_8_OES: case GL_UNSIGNED_INT_10F_11F_11F_REV: case GL_UNSIGNED_INT_5_9_9_9_REV: return {4, 0};
    case GL_FLOAT_32_UNSIGNED_INT_24_8_REV: return {8, 0};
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
    case GL_HALF_FLOAT_OES: case GL_HALF_FLOAT:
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
    case GL_UNSIGNED_INT_2_10_10_10_REV:
      for (; n--; p += 4) {
        uint32_t v;
        memcpy(&v, p, 4);
        const float a = float(v >> 30) / 3.0f;
        auto part = [&](int shift) { return uint32_t(float(v >> shift & 1023) / 1023.0f * a * 1023.0f) << shift; };
        v = (v & 3u << 30) | part(20) | part(10) | part(0);
        memcpy(p, &v, 4);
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
    if (type == GL_UNSIGNED_INT_2_10_10_10_REV) {
      auto part = [&](int i, float most) { return uint32_t(float(r[i]) / 255.0f * most); };
      const uint32_t v = part(3, 3) << 30 | part(2, 1023) << 20 | part(1, 1023) << 10 | part(0, 1023);
      memcpy(to, &v, 4);
      to += 4;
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
enum : uint32_t { kHasPixels = 1, kFlip = 2, kPremultiply = 4, kPlainPixels = 8, kFromBuffer = 16 };  // the fourth: tight R G B A bytes
struct Rows { uint32_t length = 0, skip_x = 0, skip_y = 0; };  // of the page's own picture, as WebGL 2 lets it say
struct Upload {
  const uint8_t *data = nullptr;
  size_t size = 0;
  bool tight = false;
  std::vector<uint8_t> made;
};
// A row of R G B A bytes for a format without alpha, which takes the colors times the alpha.
void pack_faint_row(const uint8_t *from, uint8_t *to, size_t n, GLenum format, GLenum type) {
  if (format == GL_ALPHA) { pack_row(from, to, n, format, type); return; }
  const bool real = type == GL_FLOAT || type == GL_HALF_FLOAT_OES || type == GL_HALF_FLOAT;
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
bool prepare(Upload &u, uint32_t how, int w, int h, GLenum format, GLenum type, uint32_t alignment, const uint8_t *bytes, size_t len, Rows given = {}) {
  if (!(how & kHasPixels)) return true;
  u.data = bytes;
  u.size = len;
  if (!(how & (kFlip | kPremultiply | kPlainPixels)) || w <= 0 || h <= 0) return true;
  const Layout one = layout_of(format, type);
  if (!one.bytes || alignment == 0 || alignment > 8) return true;  // OpenGL says what is wrong with it
  const size_t row = size_t(w) * one.bytes, columns = size_t(w), rows = size_t(h);
  if (how & kPlainPixels) given = {};
  const size_t line = (given.length ? size_t(given.length) : columns) * one.bytes;
  const size_t from = how & kPlainPixels ? columns * 4 : (line + alignment - 1) / alignment * alignment;
  if (row > kMostAnswer / rows || from > kMostAnswer / rows || given.skip_y > kMostAnswer / std::max(from, size_t(1))) return false;
  const size_t skipped = from * given.skip_y + size_t(given.skip_x) * one.bytes;
  if (len < skipped + from * (rows - 1) + (how & kPlainPixels ? from : row)) return false;
  bytes += skipped;
  if (how & kPlainPixels && !one.channels) return false;
  u.made.resize(row * rows);
  for (size_t y = 0; y < rows; y++) {
    const uint8_t *in = bytes + from * (how & kFlip ? rows - 1 - y : y);
    uint8_t *out = u.made.data() + row * y;
    if (how & kPlainPixels && how & kPremultiply && !has_alpha(format)) pack_faint_row(in, out, columns, format, type);
    else if (how & kPlainPixels) pack_row(in, out, columns, format, type);
    else memcpy(out, in, row);
    if (how & kPremultiply && one.channels && has_alpha(format)) premultiply_row(out, columns, type, one.channels);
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
// Settings of WebGL 2 for rows in memory, which our own rows don't follow.
template <size_t N> struct Tight {
  const GLenum (&names)[N];
  GLint before[N] = {};
  bool on;
  Tight(const GLenum (&names)[N], bool on) : names(names), on(on) { if (on) for (size_t i = 0; i < N; i++) before[i] = state_of(names[i]), gl.PixelStorei(names[i], 0); }
  ~Tight() { if (on) for (size_t i = 0; i < N; i++) gl.PixelStorei(names[i], before[i]); }
};
constexpr GLenum kUnpacking[] = {GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SKIP_ROWS, GL_UNPACK_IMAGE_HEIGHT, GL_UNPACK_SKIP_IMAGES};
constexpr GLenum kPacking[] = {GL_PACK_ROW_LENGTH, GL_PACK_SKIP_PIXELS, GL_PACK_SKIP_ROWS};
// Bytes of a pixel in a format with a size, for the limit on memory. The largest for one that isn't here.
size_t bytes_of(GLenum format) {
  switch (format) {
    case GL_R8: case GL_R8_SNORM: case GL_R8UI: case GL_R8I: case GL_STENCIL_INDEX8: return 1;
    case GL_RG8: case GL_RG8_SNORM: case GL_RG8UI: case GL_RG8I: case GL_R16F: case GL_R16UI: case GL_R16I: case GL_RGB565: case GL_RGBA4: case GL_RGB5_A1: case GL_DEPTH_COMPONENT16: return 2;
    case GL_RGBA16F: case GL_RGBA16UI: case GL_RGBA16I: case GL_RGB16F: case GL_RGB16UI: case GL_RGB16I: case GL_RG32F: case GL_RG32UI: case GL_RG32I: case GL_DEPTH32F_STENCIL8: return 8;
    case GL_RGBA32F: case GL_RGBA32UI: case GL_RGBA32I: case GL_RGB32F: case GL_RGB32UI: case GL_RGB32I: return 16;
    // Blocks of 16 pixels in 16 bytes at most.
    default: return format >= GL_COMPRESSED_R11_EAC && format <= GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC ? 1 : 4;
  }
}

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
    case 7: (c.two ? gl.GenVertexArrays : gl.GenVertexArraysOES)(1, &name); break;
    case 8: if (c.two) gl.GenQueries(1, &name); break;
    case 9: if (c.two) gl.GenSamplers(1, &name); break;
    case 10: if (c.two) gl.GenTransformFeedbacks(1, &name); break;
    default: c.broken = true; return;
  }
  c.names.push_back(name);
  c.kinds.push_back(uint8_t(kind));
}
void remove(Context &c, uint32_t kind, uint32_t id) {
  const GLuint name = c.name(kind, id);
  if (!name) return;
  switch (kind) {
    case 1: gl.DeleteBuffers(1, &name); break;
    case 2:
      gl.DeleteFramebuffers(1, &name);
      if (c.bound != name && c.read != name) break;
      if (c.bound == name) c.bound = 0;
      if (c.read == name) c.read = 0;
      c.bind_again();
      c.apply_tests();
      break;
    case 3: gl.DeleteRenderbuffers(1, &name); break;
    case 4: gl.DeleteTextures(1, &name); break;
    case 5: gl.DeleteProgram(name); c.placed = 0; break;
    case 6: gl.DeleteShader(name); break;
    case 7: (c.two ? gl.DeleteVertexArrays : gl.DeleteVertexArraysOES)(1, &name); break;
    case 8: gl.DeleteQueries(1, &name); break;
    case 9: gl.DeleteSamplers(1, &name); break;
    case 10: gl.DeleteTransformFeedbacks(1, &name); break;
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
    case GL_FLOAT_MAT2x3: case GL_FLOAT_MAT2x4: case GL_FLOAT_MAT3x2: case GL_FLOAT_MAT3x4: case GL_FLOAT_MAT4x2: case GL_FLOAT_MAT4x3:
      gl.GetUniformfvRobustANGLE(program, place, 64, &n, reinterpret_cast<GLfloat *>(v + 1));
      break;
    case GL_UNSIGNED_INT: case GL_UNSIGNED_INT_VEC2: case GL_UNSIGNED_INT_VEC3: case GL_UNSIGNED_INT_VEC4:
      gl.GetUniformuivRobustANGLE(program, place, 64, &n, v + 1);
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
      if (!room(a[3])) return true;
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
      if (!room(a[4], a[5], 1, std::max(layout_of(a[7], a[8]).bytes, 4u))) return true;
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
      if (!room(len)) return true;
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
      if (n != 2 || (a[0] != GL_FRAMEBUFFER && !two)) return false;
      if (a[0] != GL_READ_FRAMEBUFFER) bound = name(2, a[1]);
      if (a[0] != GL_DRAW_FRAMEBUFFER) read = name(2, a[1]);
      bind_again();
      apply_tests();
      return true;
    case kOpBindVertexArray: if (n != 1) return false; (two ? gl.BindVertexArray : gl.BindVertexArrayOES)(name(7, a[0])); return true;
    case kOpVector: {  // numbers of each, whether they are whole, or 2 when they also have no sign, place, values
      if (n < 4 || a[0] < 1 || a[0] > 4 || (n - 3) % a[0]) return false;
      const GLsizei count = GLsizei((n - 3) / a[0]);
      if (a[1] == 2) {
        if (!two) return false;
        const auto f = a[0] == 1 ? gl.Uniform1uiv : a[0] == 2 ? gl.Uniform2uiv : a[0] == 3 ? gl.Uniform3uiv : gl.Uniform4uiv;
        f(integer(a[2]), count, a + 3);
      } else if (a[1]) {
        const auto f = a[0] == 1 ? gl.Uniform1iv : a[0] == 2 ? gl.Uniform2iv : a[0] == 3 ? gl.Uniform3iv : gl.Uniform4iv;
        f(integer(a[2]), count, reinterpret_cast<const GLint *>(a + 3));
      } else {
        const auto f = a[0] == 1 ? gl.Uniform1fv : a[0] == 2 ? gl.Uniform2fv : a[0] == 3 ? gl.Uniform3fv : gl.Uniform4fv;
        f(integer(a[2]), count, reinterpret_cast<const GLfloat *>(a + 3));
      }
      return true;
    }
    case kOpMatrix: {  // columns, and rows above them where it isn't a square, whether to transpose, place, values
      if (n < 4) return false;
      const uint32_t columns = a[0] & 255, rows = a[0] >> 8 ? a[0] >> 8 : columns;
      if (columns < 2 || columns > 4 || rows < 2 || rows > 4 || (n - 3) % (columns * rows) || (rows != columns && !two)) return false;
      const PFNGLUNIFORMMATRIX2FVPROC all[3][3] = {{gl.UniformMatrix2fv, gl.UniformMatrix2x3fv, gl.UniformMatrix2x4fv},
                                                   {gl.UniformMatrix3x2fv, gl.UniformMatrix3fv, gl.UniformMatrix3x4fv},
                                                   {gl.UniformMatrix4x2fv, gl.UniformMatrix4x3fv, gl.UniformMatrix4fv}};
      all[columns - 2][rows - 2](integer(a[2]), GLsizei((n - 3) / (columns * rows)), flag(a[1]), reinterpret_cast<const GLfloat *>(a + 3));
      return true;
    }
    case kOpDrawBuffers: {
      std::vector<GLenum> all(a, a + n);
      // The default framebuffer is one of ours, where the back is the first color.
      if (!bound) for (GLenum &b : all) if (b == GL_BACK) b = GL_COLOR_ATTACHMENT0;
      draw_buffers(GLsizei(n), all.data());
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
      Drawn d(*this);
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
      if (std::none_of(std::begin(kExtensions), std::end(kExtensions), [&](const char *x) { return name == x; })) return false;
      const auto *all = reinterpret_cast<const char *>(gl.GetString(GL_REQUESTABLE_EXTENSIONS_ANGLE));
      // Asking for one that is on already is an error, which the page would see.
      if (all && (' ' + std::string(all) + ' ').find(' ' + name + ' ') != std::string::npos) gl.RequestExtensionANGLE(name.c_str());
      if (name == "GL_OES_draw_buffers_indexed") masks_apart = true;
      return true;
    }
    case kOpResize:
      if (n != 2 || a[0] < 1 || a[1] < 1 || a[0] > 1 << 14 || a[1] > 1 << 14) return false;
      if (!make(integer(a[0]), integer(a[1]))) broken = true;
      return true;
    case kOpRenderbufferStorage:  // target, format, width, height, and in WebGL 2 the samples
      if (n != (two ? 5 : 4)) return false;
      if (!room(a[2], a[3], two ? std::clamp(a[4], 1u, 16u) : 1, std::max(bytes_of(a[1]), size_t(4)))) return true;
      if (two && a[4]) gl.RenderbufferStorageMultisample(a[0], integer(a[4]), a[1], integer(a[2]), integer(a[3]));
      else gl.RenderbufferStorage(a[0], a[1], integer(a[2]), integer(a[3]));
      return true;
    case kOpIsEnabled: if (n != 1) return false; answer_number(*this, gl.IsEnabled(a[0])); return true;
    case kOpIs: {
      if (n != 2) return false;
      const GLuint v = name(a[0], a[1]);
      const PFNGLISBUFFERPROC all[] = {gl.IsBuffer, gl.IsFramebuffer, gl.IsRenderbuffer, gl.IsTexture, gl.IsProgram, gl.IsShader, two ? gl.IsVertexArray : gl.IsVertexArrayOES,
                                         gl.IsQuery, gl.IsSampler, gl.IsTransformFeedback};
      if (a[0] < 1 || a[0] > (two ? 10 : 7)) return false;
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
    case kOpGetActive: {  // which, program, index: "type size name", or the name alone for a block
      if (n != 3 || a[0] > (two ? 3 : 1)) return false;
      const GLuint program = name(5, a[1]);
      constexpr GLenum kMost[] = {GL_ACTIVE_ATTRIBUTE_MAX_LENGTH, GL_ACTIVE_UNIFORM_MAX_LENGTH, GL_TRANSFORM_FEEDBACK_VARYING_MAX_LENGTH, GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH};
      GLint most = 0, size = 0;
      gl.GetProgramivRobustANGLE(program, kMost[a[0]], 1, nullptr, &most);
      std::string text(size_t(std::max(most, 1)), 0);
      GLsizei got = 0;
      GLenum type = 0;
      if (a[0] == 3) {
        gl.GetActiveUniformBlockName(program, a[2], GLsizei(text.size()), &got, text.data());
        answer_text(*this, text.data(), size_t(got));
        return true;
      }
      if (a[0] == 2) gl.GetTransformFeedbackVarying(program, a[2], GLsizei(text.size()), &got, &size, &type, text.data());
      else (a[0] ? gl.GetActiveUniform : gl.GetActiveAttrib)(program, a[2], GLsizei(text.size()), &got, &size, &type, text.data());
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
    default: return two && by_hand2(op, a, n);
  }
}
// What only WebGL 2 has. A pointer means a place in a buffer while one is bound for pixels, and memory otherwise, so
// each checks which of them there is.
bool Context::by_hand2(uint32_t op, const uint32_t *a, size_t n) {
  size_t len = 0;
  const uint8_t *bytes;
  const auto takes_buffer = [] { return state_of(GL_PIXEL_UNPACK_BUFFER_BINDING) != 0; };
  switch (op) {
    // Whether it is a part, + 2 with depth, how, target, level, internal format, x, y, z, width, height, depth, format,
    // type, alignment, row length, columns and rows to skip, place in the buffer, bytes
    case kOpImage: {
      if (!(bytes = tail(a, n, 19, &len)) || a[0] > 3) return false;
      const bool is_part = a[0] & 1, is_deep = a[0] & 2, is_buffer = a[1] & kFromBuffer;
      if (is_buffer != takes_buffer()) return false;
      const GLenum format = a[11], type = a[12];
      Upload u;
      GLsizei size = GLsizei(len);
      if (is_buffer) {
        u.data = static_cast<const uint8_t *>(at(a[17]));
        size = 0;  // ANGLE looks at the buffer instead
      } else {
        // A stack of pictures is one that is higher.
        const uint64_t rows = uint64_t(a[9]) * (is_deep ? a[10] : 1);
        if (a[1] & (kFlip | kPremultiply | kPlainPixels) && (rows > 1 << 28 || (is_deep && a[10] != 1 && a[1] & kFlip))) return false;
        if (!prepare(u, a[1], integer(a[8]), int(std::min(rows, uint64_t(INT32_MAX))), format, type, a[13], bytes, len, {a[14], a[15], a[16]})) return false;
        size = GLsizei(u.size);
      }
      const size_t pixel = a[4] == GL_RGBA || a[4] == GL_RGB ? std::max(layout_of(format, type).bytes, 4u) : bytes_of(a[4]);
      if (!is_part && !room(a[8], a[9], a[10], pixel)) return true;
      Alignment tight(u.tight, a[13]);
      Tight rows(kUnpacking, u.tight);
      const GLint level = integer(a[3]), x = integer(a[5]), y = integer(a[6]), z = integer(a[7]);
      const GLsizei w = integer(a[8]), h = integer(a[9]), d = integer(a[10]);
      if (is_part && is_deep) gl.TexSubImage3DRobustANGLE(a[2], level, x, y, z, w, h, d, format, type, size, u.data);
      else if (is_part) gl.TexSubImage2DRobustANGLE(a[2], level, x, y, w, h, format, type, size, u.data);
      else if (is_deep) gl.TexImage3DRobustANGLE(a[2], level, integer(a[4]), w, h, d, 0, format, type, size, u.data);
      else gl.TexImage2DRobustANGLE(a[2], level, integer(a[4]), w, h, 0, format, type, size, u.data);
      return true;
    }
    // Whether it is a part, + 2 with depth, + 4 from a buffer, target, level, format, x, y, z, width, height, depth,
    // border, bytes in the buffer and their place, bytes
    case kOpCompressed: {
      if (!(bytes = tail(a, n, 14, &len)) || a[0] > 7) return false;
      const bool is_part = a[0] & 1, is_deep = a[0] & 2, is_buffer = a[0] & 4;
      if (is_buffer != takes_buffer()) return false;
      const void *data = is_buffer ? at(a[12]) : bytes;
      const GLsizei size = integer(is_buffer ? a[11] : uint32_t(len));
      const GLint level = integer(a[2]), x = integer(a[4]), y = integer(a[5]), z = integer(a[6]);
      const GLsizei w = integer(a[7]), h = integer(a[8]), d = integer(a[9]);
      if (!is_part && !room(uint32_t(size))) return true;
      if (is_part && is_deep) gl.CompressedTexSubImage3D(a[1], level, x, y, z, w, h, d, a[3], size, data);
      else if (is_part) gl.CompressedTexSubImage2D(a[1], level, x, y, w, h, a[3], size, data);
      else if (is_deep) gl.CompressedTexImage3D(a[1], level, a[3], w, h, d, integer(a[10]), size, data);
      else gl.CompressedTexImage2D(a[1], level, a[3], w, h, integer(a[10]), size, data);
      return true;
    }
    case kOpStorage3: {  // dimensions, target, levels, format, width, height, depth
      if (n != 7) return false;
      const bool is_deep = a[0] == 3;
      // A third more for the smaller levels, or twice as much where the depth stays.
      const uint32_t depth = is_deep ? a[6] : a[1] == GL_TEXTURE_CUBE_MAP ? 6 : 1;
      if (!room(a[4], a[5], depth, bytes_of(a[3]) + (a[2] > 1 ? (bytes_of(a[3]) + 2) / 3 : 0))) return true;
      if (is_deep) gl.TexStorage3D(a[1], integer(a[2]), a[3], integer(a[4]), integer(a[5]), integer(a[6]));
      else gl.TexStorage2D(a[1], integer(a[2]), a[3], integer(a[4]), integer(a[5]));
      return true;
    }
    case kOpReadInto: {  // x, y, width, height, format, type, place in the buffer
      if (n != 7 || !state_of(GL_PIXEL_PACK_BUFFER_BINDING)) return false;
      Reading r(*this);
      gl.ReadPixels(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3]), a[4], a[5], const_cast<void *>(at(a[6])));
      return true;
    }
    case kOpGetBufferData: {  // target, place, bytes
      if (n != 3 || a[2] > kMostAnswer) return false;
      answer.is_text = false;
      answer.bytes.assign(a[2], 0);
      if (const void *p = gl.MapBufferRange(a[0], GLintptr(a[1]), GLsizeiptr(a[2]), GL_MAP_READ_BIT)) {
        memcpy(answer.bytes.data(), p, a[2]);
        gl.UnmapBuffer(a[0]);
      }
      return true;
    }
    case kOpInvalidate: {  // target, whether an area follows, x, y, width, height, attachments
      if (n < 6) return false;
      const GLsizei count = GLsizei(n - 6);
      if (a[1]) gl.InvalidateSubFramebuffer(a[0], count, a + 6, integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]));
      else gl.InvalidateFramebuffer(a[0], count, a + 6);
      return true;
    }
    case kOpClearBuffer:  // 0 for floats, 1 for integers, 2 without a sign, buffer, index, four values
      if (n != 7 || a[0] > 2) return false;
      if (Drawn d(*this); a[0] == 0) gl.ClearBufferfv(a[1], integer(a[2]), reinterpret_cast<const GLfloat *>(a + 3));
      else if (a[0] == 1) gl.ClearBufferiv(a[1], integer(a[2]), reinterpret_cast<const GLint *>(a + 3));
      else gl.ClearBufferuiv(a[1], integer(a[2]), a + 3);
      return true;
    case kOpVaryings: case kOpGetIndices: {  // program, mode only for the first, number of names, names with zeros between them
      const size_t head = op == kOpVaryings ? 4 : 3;
      if (!(bytes = tail(a, n, head, &len))) return false;
      const size_t count = a[head - 2];
      std::string text = text_at(bytes, len);
      std::vector<const char *> names;
      for (size_t from = 0; names.size() < count;) {
        if (from > text.size()) return false;
        names.push_back(text.c_str() + from);
        from = std::min(text.find('\0', from), text.size()) + 1;
      }
      if (op == kOpVaryings) {
        gl.TransformFeedbackVaryings(name(5, a[0]), GLsizei(count), names.data(), a[1]);
        return true;
      }
      std::vector<GLuint> v(count, GL_INVALID_INDEX);
      gl.GetUniformIndices(name(5, a[0]), GLsizei(count), names.data(), v.data());
      answer_with(*this, v.data(), v.size());
      return true;
    }
    case kOpGetMany: {  // program, what, uniforms
      if (n < 2) return false;
      std::vector<GLint> v(n - 2);
      gl.GetActiveUniformsiv(name(5, a[0]), GLsizei(n - 2), a + 2, a[1], v.data());
      answer_with(*this, v.data(), v.size());
      return true;
    }
    case kOpGetIndexed: {  // what, index, 0 for a long number, 1 for up to four short ones, 2 for a long one without an index
      if (n != 3) return false;
      if (a[2] == 1) {
        GLint v[4] = {};
        GLsizei count = 0;
        gl.GetIntegeri_vRobustANGLE(a[0], a[1], 4, &count, v);
        answer_with(*this, v, size_t(std::clamp(count, 0, 4)));
        return true;
      }
      GLint64 v = 0;
      if (a[2]) gl.GetInteger64vRobustANGLE(a[0], 1, nullptr, &v);
      else gl.GetInteger64i_vRobustANGLE(a[0], a[1], 1, nullptr, &v);
      answer_with(*this, &v, 1);
      return true;
    }
    case kOpGetSampler: {
      if (n != 2) return false;
      GLfloat v = 0;
      gl.GetSamplerParameterfvRobustANGLE(name(9, a[0]), a[1], 1, nullptr, &v);
      answer_with(*this, &v, 1);
      return true;
    }
    case kOpGetQuery: {
      if (n != 2) return false;
      GLuint v = 0;
      gl.GetQueryObjectuivRobustANGLE(name(8, a[0]), a[1], 1, nullptr, &v);
      answer_number(*this, v);
      return true;
    }
    case kOpGetVertexWhole: {  // attribute, whether its numbers have no sign
      if (n != 2) return false;
      uint32_t v[4] = {};
      if (a[1] == 2) gl.GetVertexAttribIuivRobustANGLE(a[0], GL_CURRENT_VERTEX_ATTRIB, 4, nullptr, v);
      else gl.GetVertexAttribIivRobustANGLE(a[0], GL_CURRENT_VERTEX_ATTRIB, 4, nullptr, reinterpret_cast<GLint *>(v));
      answer_with(*this, v, 4);
      return true;
    }
    case kOpGetFormat: {  // the numbers of samples that a format can have
      if (n != 1) return false;
      GLint count = 0, v[16] = {};
      gl.GetInternalformativRobustANGLE(GL_RENDERBUFFER, a[0], GL_NUM_SAMPLE_COUNTS, 1, nullptr, &count);
      count = std::clamp(count, 0, 16);
      if (count) gl.GetInternalformativRobustANGLE(GL_RENDERBUFFER, a[0], GL_SAMPLES, count, nullptr, v);
      answer_with(*this, v, size_t(count));
      return true;
    }
    case kOpGetBlock: {  // program, block, what
      if (n != 3) return false;
      const GLuint program = name(5, a[0]);
      GLint count = 1;
      if (a[2] == GL_UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES) gl.GetActiveUniformBlockivRobustANGLE(program, a[1], GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS, 1, nullptr, &count);
      std::vector<GLint> v(size_t(std::clamp(count, 0, 1 << 20)));
      if (count > 0) gl.GetActiveUniformBlockivRobustANGLE(program, a[1], a[2], GLsizei(v.size()), nullptr, v.data());
      answer_with(*this, v.data(), v.size());
      return true;
    }
    case kOpGetNamed: {  // whether it is a block, program, name
      if (!(bytes = tail(a, n, 3, &len))) return false;
      const std::string text = text_at(bytes, len);
      answer_number(*this, a[0] ? gl.GetUniformBlockIndex(name(5, a[1]), text.c_str()) : uint32_t(gl.GetFragDataLocation(name(5, a[1]), text.c_str())));
      return true;
    }
    default: return false;
  }
}
void Context::run(const uint32_t *w, size_t n) {
  const auto start = std::chrono::steady_clock::now();
  for (size_t i = 0; i < n && !broken;) {
    if (n - i < 2 || w[i + 1] > n - i - 2) { broken = true; return; }
    const uint32_t op = w[i], words = w[i + 1];
    place = uint32_t(i);
    if (!plain_call(*this, op, w + i + 2, words) && !by_hand(op, w + i + 2, words)) broken = true;
    if (library_held() > kMostHeld) room(0);
    work++;
    pause();
    if (std::chrono::steady_clock::now() - start > kLate) broken = true;
    steps.store(steps.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);  // only this thread writes it
    i += 2 + size_t(words);
  }
}

// ---- the thread

struct Machine {
  std::mutex lock;
  std::condition_variable work, done;
  struct Job {
    std::function<void()> run;
    size_t bytes = 0;
    Context *of = nullptr;  // and what is in it for the picture of this one
    unseen::Events events;
  };
  std::deque<Job> jobs;
  const Job *running = nullptr;
  uint32_t askers = 0;  // who wait for the thread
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
  size_t open = 0;

  bool load();
  void drop(Context &c);
  void loop();
  void start();
  // False when WebGL is off, or went off because a job took too long. A page can write a shader that never
  // ends, and nothing can stop that thread, so then there is no WebGL until the program ends.
  bool post(std::function<void()> job, size_t bytes, bool wait, Context *of = nullptr, unseen::Events events = {});
  bool nobody_sees(Context &c, uint8_t back, bool front);
  void stop(const char *why);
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

bool Machine::load() {
  const auto find = nt_angle_find;
  if (!find("nt_angle_limit")) return false;  // native/deps/gl/none.cc
  const auto limit = reinterpret_cast<void (*)(int64_t, void (*)())>(find("nt_angle_limit"));
  library_held = reinterpret_cast<int64_t (*)()>(find("nt_angle_held"));
  library_count = reinterpret_cast<int64_t (*)()>(find("nt_angle_count"));
  limit(kWall, [] {
    machine().stop("a page's drawing took too much memory, so WebGL is off from now on");
    for (;;) pause();
  });
  bool whole = true;
#define NT_FIND(name, type) if (!(gl.name = reinterpret_cast<type>(find("gl" #name)))) { fprintf(stderr, "nosferatab: ANGLE has no gl%s\n", #name); whole = false; }
  NT_GL_FUNCTIONS(NT_FIND)
#undef NT_FIND
#define NT_FIND(name, type) whole = (egl.name = reinterpret_cast<type>(find("egl" #name))) && whole;
  NT_EGL_FUNCTIONS(NT_FIND)
#undef NT_FIND
  if (!whole) return false;
  const EGLint kind[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_SWIFTSHADER_ANGLE, EGL_NONE};
  display = egl.GetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, nullptr, kind);
  if (!display || !egl.Initialize(display, nullptr, nullptr)) return false;
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT | EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
  EGLint n = 0;
  return egl.ChooseConfig(display, want, &config, 1, &n) && n > 0;
}
// SwiftShader keeps the code of every shader it saw until its device ends, for the next page that has the same. Over
// many pages that could reach the limit, so the display starts anew from time to time. That takes about 5 ms.
void Machine::drop(Context &c) {
  current = nullptr;
  egl.MakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  egl.DestroyContext(display, c.egl);
  if (--open == 0 && library_count() > kSpare) {
    egl.Terminate(display);
    display = EGL_NO_DISPLAY;
  }
}
void Machine::loop() {
  std::unique_lock l(lock);
  for (;;) {
    work.wait(l, [&] { return !jobs.empty(); });
    Job job = std::move(jobs.front());
    jobs.pop_front();
    running = &job;
    if (job.of) job.of->known_to = 0;
    since = std::chrono::steady_clock::now();
    l.unlock();
    job.run();
    job.run = nullptr;
    l.lock();
    running = nullptr;
    waiting -= job.bytes;
    finished++;
    since = std::chrono::steady_clock::now();
    done.notify_all();
  }
}
// Whether drawing is gone before anyone can look: of the planes `back` in the picture that the call at `c.place` draws on, or
// of the picture that is shown from now on. A script in the middle of an animation sends its next frame soon, and
// waiting for that is cheaper than drawing. Nobody waits longer for it, because whoever asks ends the wait.
bool Machine::nobody_sees(Context &c, uint8_t back, bool front) {
  if (!front && c.place < c.known_to) return c.is_unseen;
  std::unique_lock l(lock);
  if (!running || running->of != &c) return false;
  unseen::Fate fate(back, front);
  unseen::Fate::Is is = unseen::Fate::kOpen;
  c.known_to = ~0u;
  if (!front) {
    for (const auto &e : running->events) {
      if (e.at <= c.place) continue;
      if (c.known_to == ~0u) c.known_to = e.at;
      if ((is = fate.after(e)) != unseen::Fate::kOpen) break;
    }
  }
  const auto until = std::chrono::steady_clock::now() + kNextFrame;
  bool others = false, late = false;
  for (size_t k = 0; is == unseen::Fate::kOpen;) {
    if (k == jobs.size()) {
      if (late || !c.may_hold || askers || others || waiting > kMostHeldBack || state != kOn) break;
      late = work.wait_until(l, until) == std::cv_status::timeout;
      if (late) c.may_hold = false;
      continue;
    }
    const Job &j = jobs[k++];
    if (j.of != &c) { others = true; continue; }
    for (const auto &e : j.events) if ((is = fate.after(e)) != unseen::Fate::kOpen) break;
  }
  if (is == unseen::Fate::kGone) c.may_hold = true;
  return c.is_unseen = is == unseen::Fate::kGone;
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
// There is no way to stop the threads that draw, so they are left alone. Whatever they hold stays until the program ends.
void Machine::stop(const char *why) {
  std::lock_guard l(lock);
  if (state == kOff) return;
  fprintf(stderr, "nosferatab: %s\n", why);
  state = kOff;
  for (auto &c : contexts) c.second->lost = true;
  done.notify_all();
}
bool Machine::post(std::function<void()> job, size_t bytes, bool wait, Context *of, unseen::Events events) {
  std::unique_lock l(lock);
  if (!allowed) return false;
  if (state == kNew) start();
  auto until = [&](auto ready) {
    if (state != kOn || ready()) return state == kOn;
    struct Asks {
      Machine &m;
      ~Asks() { m.askers--; }
    } asks{*this};
    askers++;
    work.notify_one();
    uint64_t seen = steps;
    auto moved = std::chrono::steady_clock::now();
    while (state == kOn && !ready()) {
      const bool is_late = done.wait_for(l, std::chrono::milliseconds(200)) == std::cv_status::timeout;
      const auto now = std::chrono::steady_clock::now();
      if (const uint64_t at = steps; at != seen) seen = at, moved = now;
      if (is_late && finished < given && now - since > (now - moved > kPatience ? kPatience : kLongest)) {
        l.unlock();
        stop("a page's drawing took too long, so WebGL is off from now on");
        l.lock();
      }
    }
    return state == kOn;
  };
  if (!until([&] { return waiting == 0 || waiting + bytes <= kMostWaiting; })) return false;
  if (finished == given) since = std::chrono::steady_clock::now();
  waiting += bytes;
  const uint64_t mine = ++given;
  jobs.push_back({std::move(job), bytes, of, std::move(events)});
  work.notify_one();
  return !wait || until([&] { return finished >= mine; });
}

bool nobody_sees(Context &c, uint8_t back, bool front) { return machine().nobody_sees(c, back, front); }

}  // namespace

extern "C" {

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
  c->two = attributes & 0x400;
  c->watch = std::make_unique<unseen::Watch>(int(w), int(h), c->keeps);
  {
    std::lock_guard l(m.lock);
    if (m.contexts.size() >= kMostContexts || m.state == Machine::kOff) return 0;
  }
  auto made = std::make_shared<bool>(false);
  const bool done = m.post([&m, c, w, h, made] {
    if (m.failed || (!m.display && (m.failed = !m.load()))) return;
    const EGLint how[] = {EGL_CONTEXT_MAJOR_VERSION, c->two ? 3 : 2, EGL_CONTEXT_WEBGL_COMPATIBILITY_ANGLE, EGL_TRUE, EGL_ROBUST_RESOURCE_INITIALIZATION_ANGLE, EGL_TRUE,
                          EGL_CONTEXT_CLIENT_ARRAYS_ENABLED_ANGLE, EGL_FALSE, EGL_CONTEXT_BIND_GENERATES_RESOURCE_CHROMIUM, EGL_FALSE, EGL_EXTENSIONS_ENABLED_ANGLE, EGL_FALSE, EGL_NONE};
    c->egl = egl.CreateContext(m.display, m.config, EGL_NO_CONTEXT, how);
    if (c->egl == EGL_NO_CONTEXT) return;
    m.open++;
    if (!m.enter(*c)) return m.drop(*c);
#ifdef __APPLE__
    gl.RequestExtensionANGLE("GL_EXT_texture_format_BGRA8888");
#endif
    if (!c->two) for (const char *e : {"GL_ANGLE_framebuffer_multisample", "GL_ANGLE_framebuffer_blit", "GL_OES_rgb8_rgba8", "GL_EXT_texture_storage"}) gl.RequestExtensionANGLE(e);
    *made = c->make(int(w), int(h)) && gl.GetError() == GL_NO_ERROR;
    if (!*made) {
      c->unmake();
      m.drop(*c);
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
    m.drop(*c);
  }, 0, false, c.get(), {{0, unseen::Event::kEnds, 0}});
}
int32_t nt_sk_gl_run(uint32_t id, const uint8_t *words, size_t len) {
  Machine &m = machine();
  auto c = m.find(id);
  if (!c || c->lost || len % 4) return 0;
  auto copy = std::make_shared<std::vector<uint32_t>>(len / 4);
  if (len) memcpy(copy->data(), words, len);
  unseen::Events events;
  c->watch->read(copy->data(), copy->size(), events);
  return m.post([&m, c, copy] {
    if (c->broken || !m.enter(*c)) { c->lost = true; return; }
    c->run(copy->data(), copy->size());
    if (c->broken) c->lost = true;
  }, len, false, c.get(), std::move(events)) && !c->lost;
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
  if (const size_t n = std::min(len, c->answer.bytes.size())) memcpy(out, c->answer.bytes.data(), n);
  c->answer = {};
}
void nt_sk_gl_present(uint32_t id, int32_t gives) {
  Machine &m = machine();
  auto c = m.find(id);
  if (!c || c->lost) return;
  unseen::Events events;
  c->watch->present(gives != 0, events);
  m.post([&m, c, gives] { if (!c->broken && m.enter(*c)) c->present(gives != 0); }, 0, false, c.get(), std::move(events));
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
    const GLint alignment = state_of(GL_PACK_ALIGNMENT), into = c->two ? state_of(GL_PIXEL_PACK_BUFFER_BINDING) : 0;
    gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    if (into) gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    Tight rows(kPacking, c->two);
    const GLuint bound = c->bound, read = c->read;
    if (back) c->bound = c->read = 0;
    {
      std::optional<Reading> r;
      if (back) r.emplace(*c);
      gl_bind(d.plain[back ? d.back : 1 - d.back]);
      gl.ReadPixelsRobustANGLE(0, 0, d.w, d.h, GL_RGBA, GL_UNSIGNED_BYTE, GLsizei(s->pixels.size()), nullptr, nullptr, nullptr, s->pixels.data());
      r.reset();
      c->bound = bound;
      c->read = read;
      c->bind_again();
    }
    if (into) gl.BindBuffer(GL_PIXEL_PACK_BUFFER, GLuint(into));
    gl.PixelStorei(GL_PACK_ALIGNMENT, alignment);
  }, 0, true, c.get(), {{0, back ? unseen::Event::kSees : unseen::Event::kShows, 0}});
  if (!done || !s->w) return 0;
  return nt_sk_canvas_put(canvas, s->pixels.data(), uint32_t(s->w), uint32_t(s->h), premultiplied != 0, !back, !c->alpha);
}
}
