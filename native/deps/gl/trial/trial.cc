// Draws every scene of scenes.txt as page.html does in Chromium.
//   trial SCENES OUT    writes 128x128 RGBA pixels for each scene, without and with antialiasing
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>
#define GL_GLEXT_PROTOTYPES
#include <GLES2/gl2ext.h>
#include <GLES2/gl2ext_angle.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#define EACH(X) \
  X(eglGetError) X(eglTerminate) X(eglInitialize) X(eglChooseConfig) X(eglCreateContext) X(eglMakeCurrent) X(glGenTextures) X(glBindTexture) X(glTexImage2D) \
  X(glTexParameteri) X(glGenerateMipmap) X(glGenFramebuffers) X(glBindFramebuffer) X(glFramebufferTexture2D) X(glGenRenderbuffers) \
  X(glBindRenderbuffer) X(glFramebufferRenderbuffer) X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glGetShaderiv) \
  X(glGetShaderInfoLog) X(glCreateProgram) X(glAttachShader) X(glBindAttribLocation) X(glLinkProgram) X(glUseProgram) X(glGenBuffers) \
  X(glBindBuffer) X(glBufferData) X(glEnableVertexAttribArray) X(glVertexAttribPointer) X(glViewport) X(glClearColor) X(glClear) \
  X(glDrawArrays) X(glEnable) X(glDisable) X(glBlendFunc) X(glReadPixels) X(glGetError) X(glCheckFramebufferStatus) X(glGetString) X(glLineWidth) X(glDeleteShader) X(glDeleteProgram) X(glFinish)
#define DECLARE(name) decltype(&::name) name;
struct { EACH(DECLARE) PFNEGLGETPLATFORMDISPLAYEXTPROC eglGetPlatformDisplayEXT; PFNGLREQUESTEXTENSIONANGLEPROC glRequestExtensionANGLE;
  PFNGLRENDERBUFFERSTORAGEMULTISAMPLEANGLEPROC glRenderbufferStorageMultisampleANGLE; PFNGLBLITFRAMEBUFFERANGLEPROC glBlitFramebufferANGLE; } gl;

extern "C" void (*nt_angle_find(const char *))();
constexpr int kSize = 128;
// Chromium's choice (DrawingBuffer::CreateImageInfo). Samples of another order are averaged by other code, with
// other rounding.
#ifdef __APPLE__
constexpr GLenum kPicture = GL_BGRA_EXT;
#else
constexpr GLenum kPicture = GL_RGBA;
#endif
[[noreturn]] void fail(const char *what) {
  std::fprintf(stderr, "trial: %s (EGL %x)\n", what, gl.eglGetError ? gl.eglGetError() : 0);
  std::exit(1);
}
GLuint shader(GLenum kind, const std::string &text) {
  GLuint s = gl.glCreateShader(kind);
  const char *p = text.c_str();
  gl.glShaderSource(s, 1, &p, nullptr);
  gl.glCompileShader(s);
  GLint ok = 0;
  gl.glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char why[500]; gl.glGetShaderInfoLog(s, sizeof why, nullptr, why); fail(why); }
  return s;
}

int main(int, char **argv) {
  auto start = std::chrono::steady_clock::now();
#define FIND(name) gl.name = reinterpret_cast<decltype(gl.name)>(nt_angle_find(#name)); if (!gl.name) fail(#name);
  EACH(FIND) FIND(eglGetPlatformDisplayEXT) FIND(glRequestExtensionANGLE) FIND(glRenderbufferStorageMultisampleANGLE) FIND(glBlitFramebufferANGLE)
  EGLint kind[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_SWIFTSHADER_ANGLE, EGL_NONE};
  EGLDisplay display = gl.eglGetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, nullptr, kind);
  if (!gl.eglInitialize(display, nullptr, nullptr)) fail("no display");
  EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE}, n = 0;
  EGLConfig config;
  gl.eglChooseConfig(display, want, &config, 1, &n);
  std::vector<std::pair<std::string, std::string>> scenes;
  std::ifstream in(argv[1]);
  for (std::string line; std::getline(in, line);) {
    if (line.rfind("== ", 0) == 0) scenes.push_back({line.substr(3), ""}); else scenes.back().second += line + "\n";
  }
  std::ofstream out(argv[2], std::ios::binary);
  for (int smooth = 0; smooth < 2; smooth++) {
    EGLint how[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_CONTEXT_WEBGL_COMPATIBILITY_ANGLE, EGL_TRUE, EGL_ROBUST_RESOURCE_INITIALIZATION_ANGLE, EGL_TRUE, EGL_NONE};
    EGLContext context = gl.eglCreateContext(display, config, nullptr, how);
    if (!context || !gl.eglMakeCurrent(display, nullptr, nullptr, context)) fail("no context");
    if (!smooth) std::printf("%s\n", reinterpret_cast<const char *>(gl.glGetString(GL_RENDERER)));
    for (const char *e : {"GL_OES_standard_derivatives", "GL_ANGLE_framebuffer_multisample", "GL_ANGLE_framebuffer_blit", "GL_OES_rgb8_rgba8", "GL_EXT_texture_format_BGRA8888"}) gl.glRequestExtensionANGLE(e);
    GLuint picture, plain, many = 0, samples, texture, corners;
    gl.glGenTextures(1, &picture);
    gl.glBindTexture(GL_TEXTURE_2D, picture);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, kPicture, kSize, kSize, 0, kPicture, GL_UNSIGNED_BYTE, nullptr);
    gl.glGenFramebuffers(1, &plain);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, plain);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, picture, 0);
    if (smooth) {
      gl.glGenFramebuffers(1, &many);
      gl.glBindFramebuffer(GL_FRAMEBUFFER, many);
      gl.glGenRenderbuffers(1, &samples);
      gl.glBindRenderbuffer(GL_RENDERBUFFER, samples);
      gl.glRenderbufferStorageMultisampleANGLE(GL_RENDERBUFFER, 4, GL_RGBA8, kSize, kSize);
      gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, samples);
    }
    if (gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fail("no framebuffer");
    std::vector<uint8_t> dots;
    for (int i = 0; i < 16 * 16; i++) for (int k : {i * 37 % 256, i * 91 % 256, i * i % 256, 255 - i / 2}) dots.push_back(uint8_t(k));
    gl.glGenTextures(1, &texture);
    gl.glBindTexture(GL_TEXTURE_2D, texture);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, dots.data());
    gl.glGenerateMipmap(GL_TEXTURE_2D);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    const float points[] = {-.9f, -.8f, .85f, -.3f, -.1f, .9f, .1f, -.95f, .97f, .1f, .6f, .93f};
    gl.glGenBuffers(1, &corners);
    gl.glBindBuffer(GL_ARRAY_BUFFER, corners);
    gl.glBufferData(GL_ARRAY_BUFFER, sizeof points, points, GL_STATIC_DRAW);
    gl.glEnableVertexAttribArray(0);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    gl.glViewport(0, 0, kSize, kSize);
    gl.glEnable(GL_BLEND);
    gl.glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (auto &[name, body] : scenes) {
      GLuint program = gl.glCreateProgram();
      gl.glAttachShader(program, shader(GL_VERTEX_SHADER, "attribute vec2 a; varying vec2 v; void main() { v = a; gl_PointSize = 9.0; gl_Position = vec4(a, 0.0, 1.0); }"));
      gl.glAttachShader(program, shader(GL_FRAGMENT_SHADER, "#extension GL_OES_standard_derivatives : enable\nprecision mediump float; varying vec2 v; uniform sampler2D t; void main() {\n" + body + "}"));
      gl.glBindAttribLocation(program, 0, "a");
      gl.glLinkProgram(program);
      gl.glUseProgram(program);
      gl.glBindFramebuffer(GL_FRAMEBUFFER, smooth ? many : plain);
      gl.glClearColor(0.1f, 0.2f, 0.3f, 1);
      gl.glClear(GL_COLOR_BUFFER_BIT);
      gl.glDrawArrays(GL_TRIANGLES, 0, 6);
      gl.glDrawArrays(GL_LINE_LOOP, 0, 6);
      gl.glDrawArrays(GL_POINTS, 0, 6);
      if (smooth) {
        gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, many);
        gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, plain);
        gl.glBlitFramebufferANGLE(0, 0, kSize, kSize, 0, 0, kSize, kSize, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, plain);
      }
      std::vector<char> pixels(kSize * kSize * 4);
      gl.glReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
      if (GLenum e = gl.glGetError()) { std::fprintf(stderr, "%s: error %x\n", name.c_str(), e); return 1; }
      out.write(pixels.data(), std::streamsize(pixels.size()));
    }
  }
  std::printf("%zu scenes twice in %.0f ms\n", scenes.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
  // The count of memory that the browser's limit goes by must come back to where it was, or a page could move the
  // limit with many shaders. SwiftShader keeps the code of each different one until its device ends. A little may stay:
  // on macOS 15 it was 0.4 KB a shader at first. What this is for was 1.3 KB and 2 KB.
  auto held = reinterpret_cast<int64_t (*)()>(nt_angle_find("nt_angle_held")), count = reinterpret_cast<int64_t (*)()>(nt_angle_find("nt_angle_count"));
  int64_t before = 0;
  constexpr int kRounds = 6, kShaders = 400;
  for (int round = 0; round <= kRounds; round++) {
    const long sum = long(held() / 1024), full = long(count() / 1024);
    gl.eglMakeCurrent(display, nullptr, nullptr, nullptr);
    if (!gl.eglTerminate(display)) fail("the display doesn't end");
    const int64_t empty = count();
    std::printf("Memory: a sum of %ld KB, really %ld KB, %ld KB after the end\n", sum, full, long(empty / 1024));
    if (round == 1) before = empty;
    if (round == kRounds) {
      const long each = long(empty - before) / ((kRounds - 1) * kShaders);
      std::printf("That is %ld bytes a shader\n", each);
      if (std::labs(each) > 1024) fail("something stays, or isn't counted");
      break;
    }
    EGLint how[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_CONTEXT_WEBGL_COMPATIBILITY_ANGLE, EGL_TRUE, EGL_NONE};
    if (!gl.eglInitialize(display, nullptr, nullptr) || !gl.eglChooseConfig(display, want, &config, 1, &n)) fail("the display doesn't start again");
    EGLContext context = gl.eglCreateContext(display, config, nullptr, how);
    if (!context || !gl.eglMakeCurrent(display, nullptr, nullptr, context)) fail("no context after a new start");
    for (int i = 0; i < kShaders; i++) {
      GLuint program = gl.glCreateProgram(), parts[2] = {shader(GL_VERTEX_SHADER, "attribute vec2 a; void main() { gl_Position = vec4(a, 0.0, 1.0); }"),
        shader(GL_FRAGMENT_SHADER, "precision mediump float; uniform vec4 u; void main() { gl_FragColor = u * " + std::to_string(round * kShaders + i) + ".5; }")};
      for (GLuint s : parts) gl.glAttachShader(program, s), gl.glDeleteShader(s);
      gl.glLinkProgram(program);
      gl.glUseProgram(program);
      gl.glDrawArrays(GL_TRIANGLES, 0, 6);
      gl.glUseProgram(0);
      gl.glDeleteProgram(program);
      gl.glFinish();
    }
  }
}
