#!/usr/bin/env python3
"""Writes the repetitive part of WebGL 1 and 2 from Khronos's interface files:

  engine/script/webgl_calls.blood   JavaScript that checks the arguments of each call and writes it down
  native/skia/nt_sk_gl_calls.h      C++ that reads such calls and makes them

Run from the repository root with a checkout of github.com/KhronosGroup/WebGL at
2b9666b8a8d14939e0f3133b6b1e74f0e41b8d4b as the argument. What a call needs beyond the types of its arguments
is written by hand: engine/script/webgl_js.blood has `checks.NAME` for some, and all of those in BY_HAND.
"""
import pathlib, re, sys

KHRONOS = pathlib.Path(sys.argv[1])

# In the order in which Chromium lists them, with the names of their prototypes there.
EXTENSIONS = """ANGLE_instanced_arrays:ANGLEInstancedArrays EXT_blend_minmax:EXTBlendMinMax EXT_clip_control:EXTClipControl
EXT_color_buffer_half_float:EXTColorBufferHalfFloat EXT_depth_clamp:EXTDepthClamp EXT_float_blend:EXTFloatBlend EXT_frag_depth:EXTFragDepth
EXT_polygon_offset_clamp:EXTPolygonOffsetClamp EXT_shader_texture_lod:EXTShaderTextureLOD EXT_texture_compression_bptc:EXTTextureCompressionBPTC
EXT_texture_compression_rgtc:EXTTextureCompressionRGTC EXT_texture_filter_anisotropic:EXTTextureFilterAnisotropic
EXT_texture_mirror_clamp_to_edge:EXTTextureMirrorClampToEdge EXT_sRGB:EXTsRGB OES_element_index_uint:OESElementIndexUint
OES_fbo_render_mipmap:OESFboRenderMipmap OES_standard_derivatives:OESStandardDerivatives OES_texture_float:OESTextureFloat
OES_texture_float_linear:OESTextureFloatLinear OES_texture_half_float:OESTextureHalfFloat OES_texture_half_float_linear:OESTextureHalfFloatLinear
OES_vertex_array_object:OESVertexArrayObject WEBGL_color_buffer_float:WebGLColorBufferFloat WEBGL_compressed_texture_astc:WebGLCompressedTextureASTC
WEBGL_compressed_texture_etc:WebGLCompressedTextureETC WEBGL_compressed_texture_etc1:WebGLCompressedTextureETC1
WEBGL_compressed_texture_s3tc:WebGLCompressedTextureS3TC WEBGL_compressed_texture_s3tc_srgb:WebGLCompressedTextureS3TCsRGB
WEBGL_debug_renderer_info:WebGLDebugRendererInfo WEBGL_debug_shaders:WebGLDebugShaders WEBGL_depth_texture:WebGLDepthTexture
WEBGL_draw_buffers:WebGLDrawBuffers WEBGL_lose_context:WebGLLoseContext WEBGL_multi_draw:WebGLMultiDraw WEBGL_polygon_mode:WebGLPolygonMode""".split()

# Those of WebGL 2. WEBGL_shader_pixel_local_storage, a draft, isn't there yet.
EXTENSIONS_2 = """EXT_clip_control:EXTClipControl EXT_color_buffer_float:EXTColorBufferFloat EXT_color_buffer_half_float:EXTColorBufferHalfFloat
EXT_conservative_depth:EXTConservativeDepth EXT_depth_clamp:EXTDepthClamp EXT_float_blend:EXTFloatBlend EXT_polygon_offset_clamp:EXTPolygonOffsetClamp
EXT_texture_compression_bptc:EXTTextureCompressionBPTC EXT_texture_compression_rgtc:EXTTextureCompressionRGTC
EXT_texture_filter_anisotropic:EXTTextureFilterAnisotropic EXT_texture_mirror_clamp_to_edge:EXTTextureMirrorClampToEdge
NV_shader_noperspective_interpolation:NVShaderNoperspectiveInterpolation OES_draw_buffers_indexed:OESDrawBuffersIndexed
OES_sample_variables:OESSampleVariables OES_shader_multisample_interpolation:OESShaderMultisampleInterpolation
OES_texture_float_linear:OESTextureFloatLinear OVR_multiview2:OVRMultiview2 WEBGL_clip_cull_distance:WebGLClipCullDistance
WEBGL_compressed_texture_astc:WebGLCompressedTextureASTC WEBGL_compressed_texture_etc:WebGLCompressedTextureETC
WEBGL_compressed_texture_etc1:WebGLCompressedTextureETC1 WEBGL_compressed_texture_s3tc:WebGLCompressedTextureS3TC
WEBGL_compressed_texture_s3tc_srgb:WebGLCompressedTextureS3TCsRGB WEBGL_debug_renderer_info:WebGLDebugRendererInfo
WEBGL_debug_shaders:WebGLDebugShaders WEBGL_lose_context:WebGLLoseContext WEBGL_multi_draw:WebGLMultiDraw WEBGL_polygon_mode:WebGLPolygonMode
WEBGL_stencil_texturing:WebGLStencilTexturing""".split()

# Operations whose words are written and read by hand.
OPERATIONS = """create remove shaderSource bindAttribLocation bufferData bufferSubData texImage texSubImage compressedImage compressedSubImage
capability bindFramebuffer bindVertexArray vector matrix drawBuffers multiDraw readPixels extension resize storage isEnabled is getInteger getFloat getString
getProgram getShader getLog getSource getActive getAttribLocation getUniformLocation getUniform getBuffer getAttachment getRenderbuffer getTexture getVertex
getVertexOffset getPrecision checkFramebuffer getError renderbufferStorage
image compressed storage3 readInto getBufferData invalidate clearBuffer varyings getMany getIndexed getSampler getQuery getVertexWhole getFormat getBlock
getNamed getIndices""".split()
# Methods that webgl_js.blood has whole.
BY_HAND = set("""getContextAttributes isContextLost getSupportedExtensions getExtension drawingBufferStorage bindFramebuffer enable disable isEnabled
shaderSource bindAttribLocation pixelStorei flush finish renderbufferStorage
vertexAttrib1fv vertexAttrib2fv vertexAttrib3fv vertexAttrib4fv
bindVertexArray renderbufferStorageMultisample texStorage2D texStorage3D texImage3D texSubImage3D compressedTexImage3D
compressedTexSubImage3D waitSync""".split())
KINDS = {"WebGLBuffer": 1, "WebGLFramebuffer": 2, "WebGLRenderbuffer": 3, "WebGLTexture": 4, "WebGLProgram": 5, "WebGLShader": 6, "WebGLVertexArrayObject": 7, "WebGLQuery": 8, "WebGLSampler": 9, "WebGLTransformFeedback": 10}
# Where OpenGL ES says it otherwise.
NAMES = {"clearDepth": "ClearDepthf", "depthRange": "DepthRangef", "polygonModeWEBGL": "PolygonModeANGLE"}
DRAWS = {"drawArrays", "drawElements", "drawArraysInstanced", "drawElementsInstanced", "drawRangeElements", "clearBufferfi", "blitFramebuffer", "drawArraysInstancedANGLE", "drawElementsInstancedANGLE"}
# Those that nt_sk_gl_unseen.h looks at.
WATCHED = """clear colorMask colorMaskiOES depthMask stencilMask stencilMaskSeparate scissor copyTexImage2D copyTexSubImage2D copyTexSubImage3D
drawArrays drawElements blitFramebuffer drawArraysInstanced drawElementsInstanced drawRangeElements clearBufferfi beginQuery endQuery
drawArraysInstancedANGLE drawElementsInstancedANGLE""".split()
READS = {"copyTexImage2D", "copyTexSubImage2D", "copyTexSubImage3D"}
# What the C++ calls apart from these.
FUNCTIONS = """GenTextures DeleteTextures GenBuffers DeleteBuffers GenFramebuffers DeleteFramebuffers GenRenderbuffers DeleteRenderbuffers CreateProgram DeleteProgram
CreateShader DeleteShader GenVertexArraysOES DeleteVertexArraysOES BindVertexArrayOES ShaderSource BindAttribLocation BufferData BufferSubData Enable Disable IsEnabled
BindFramebuffer Uniform1fv Uniform2fv Uniform3fv Uniform4fv Uniform1iv Uniform2iv Uniform3iv Uniform4iv UniformMatrix2fv UniformMatrix3fv UniformMatrix4fv
DrawBuffersEXT RequestExtensionANGLE TexImage2DRobustANGLE TexSubImage2DRobustANGLE CompressedTexImage2D CompressedTexSubImage2D
ReadPixelsRobustANGLE GetIntegervRobustANGLE GetFloatvRobustANGLE GetString GetProgramivRobustANGLE GetShaderivRobustANGLE GetProgramInfoLog GetShaderInfoLog
GetTranslatedShaderSourceANGLE GetActiveAttrib GetActiveUniform GetAttribLocation GetUniformLocation GetUniformfvRobustANGLE GetUniformivRobustANGLE
GetBufferParameterivRobustANGLE GetFramebufferAttachmentParameterivRobustANGLE GetRenderbufferParameterivRobustANGLE GetTexParameterfvRobustANGLE
GetVertexAttribfvRobustANGLE GetVertexAttribivRobustANGLE GetVertexAttribPointerv GetShaderPrecisionFormat CheckFramebufferStatus GetError
IsBuffer IsFramebuffer IsRenderbuffer IsTexture IsProgram IsShader IsVertexArrayOES MultiDrawArraysANGLE MultiDrawElementsANGLE
MultiDrawArraysInstancedANGLE MultiDrawElementsInstancedANGLE BlitFramebufferANGLE RenderbufferStorageMultisampleANGLE TexStorage2DEXT FramebufferTexture2D
FramebufferRenderbuffer Clear ClearColor ClearDepthf ClearStencil ColorMask DepthMask StencilMaskSeparate Viewport Scissor BindTexture BindRenderbuffer
RenderbufferStorage PixelStorei Finish Flush CopyTexSubImage2D GenVertexArrays DeleteVertexArrays
BindVertexArray IsVertexArray GenQueries DeleteQueries IsQuery GenSamplers DeleteSamplers IsSampler GenTransformFeedbacks DeleteTransformFeedbacks IsTransformFeedback
DrawBuffers BlitFramebuffer RenderbufferStorageMultisample TexStorage2D TexStorage3D TexImage3DRobustANGLE TexSubImage3DRobustANGLE CompressedTexImage3D
CompressedTexSubImage3D ReadPixels MapBufferRange UnmapBuffer InvalidateFramebuffer InvalidateSubFramebuffer ClearBufferfv ClearBufferiv ClearBufferuiv
TransformFeedbackVaryings GetTransformFeedbackVarying GetInteger64vRobustANGLE GetInteger64i_vRobustANGLE GetIntegeri_vRobustANGLE GetSamplerParameterfvRobustANGLE
GetQueryObjectuivRobustANGLE GetVertexAttribIivRobustANGLE GetVertexAttribIuivRobustANGLE GetInternalformativRobustANGLE GetActiveUniformBlockivRobustANGLE
GetActiveUniformBlockName GetUniformBlockIndex GetFragDataLocation GetUniformIndices GetActiveUniformsiv GetUniformuivRobustANGLE Uniform1uiv Uniform2uiv
Uniform3uiv Uniform4uiv UniformMatrix2x3fv UniformMatrix3x2fv UniformMatrix2x4fv UniformMatrix4x2fv UniformMatrix3x4fv UniformMatrix4x3fv ColorMaskiOES""".split()


def idl(path):
    text = path.read_text()
    if path.suffix == ".xml":
        text = "\n".join(re.findall(r"<idl[^>]*>(.*?)</idl>", text, re.S)).replace("&lt;", "<").replace("&gt;", ">")
    return re.sub(r"//.*|/\*.*?\*/", "", re.sub(r"/\*.*?\*/", "", text, flags=re.S))


def body(text, name):
    return re.search(r"interface (?:mixin )?%s\b[^{;]*\{(.*?)\n\};" % name, text, re.S).group(1)


def constants(text):
    return [(n, int(v, 0)) for n, v in re.findall(r"const\s+\w+\s+(\w+)\s*=\s*(\w+)\s*;", text)]


def methods(text):
    out = []
    for ret, name, args in re.findall(r"(?:\[[^\]]*\]\s*)?(undefined|\w+\??|sequence<\w+>\??|object\?)\s+(\w+)\s*\(([^;]*?)\)\s*;", text, re.S):
        split = [a.split() for a in args.split(",") if a.strip()]
        out.append((ret, name, [(" ".join(a[:-1]), a[-1]) for a in split]))
    return out


base = idl(KHRONOS / "specs/latest/1.0/webgl.idl")
core = methods(body(base, "WebGLRenderingContextBase"))
overloaded = {m[1] for m in methods(body(base, "WebGLRenderingContextOverloads"))}
second = idl(KHRONOS / "specs/latest/2.0/webgl2.idl")
core2 = methods(body(second, "WebGL2RenderingContextBase"))
overloaded2 = {m[1] for m in methods(body(second, "WebGL2RenderingContextOverloads"))}
extensions = []
for pair in dict.fromkeys(EXTENSIONS + EXTENSIONS_2):
    name, shown = pair.split(":")
    text = idl(KHRONOS / "extensions" / name / "extension.xml")
    # The last one is the extension itself.
    inside = re.findall(r"interface \w+[^{;]*\{(.*?)\}\s*;", text, re.S)[-1]
    extensions.append((name, shown, constants(inside), methods(inside)))

NUMBERS = {"GLenum": "u", "GLuint": "u", "GLbitfield": "u", "GLint": "i", "GLsizei": "i", "GLfloat": "f", "GLclampf": "f", "GLboolean": "b", "GLintptr": "p", "GLsizeiptr": "p"}
# Calls whose offsets are pointers in OpenGL.
POINTERS = {"vertexAttribPointer", "vertexAttribIPointer", "drawElements", "drawElementsInstanced", "drawElementsInstancedANGLE", "drawRangeElements"}


def is_plain(m):
    """Only writes numbers and names down."""
    ret, name, args = m
    return ret == "undefined" and name not in BY_HAND and all(t in NUMBERS or t.rstrip("?") in KINDS or t == "WebGLUniformLocation?" for t, _ in args) \
        and not name.startswith("delete")


ops = {name: i + 1 for i, name in enumerate(OPERATIONS)}
by_hand = "".join(pathlib.Path(f"engine/script/{f}.blood").read_text() for f in ("webgl_js", "webgl2_js"))
js, cases, counts, functions = [], [], [], list(FUNCTIONS)


def add(m, where):
    ret, name, args = m
    assert is_plain(m), m
    ops[name] = number = len(ops) + 1
    names = [chr(ord("a") + i) for i in range(len(args))]
    line = [f"{name}({', '.join(names)}) {{", f"const s = {where}(this);"]
    if args:
        line.append(f"if (arguments.length < {len(args)}) few(s, '{name}', {len(args)}, arguments.length);")
    live, put, read = [], [], []
    for i, (t, said) in enumerate(args):
        v = names[i]
        kind = NUMBERS.get(t)
        if kind:
            line.append(f"{v} = {{}};".format({"u": f"{v} >>> 0", "i": f"{v} | 0", "f": f"+{v}", "b": f"!!{v}", "p": f"long({v})"}[kind]))
            put.append(f"s.{'f' if kind == 'f' else 'w'}[n{f' + {i}' if i else ''}] = {v};")
            if kind == "p":
                live.append(f"!fits(s, '{name}', '{said}', {v})")
            read.append({"u": f"a[{i}]", "i": f"integer(a[{i}])", "f": f"real(a[{i}])", "b": f"flag(a[{i}])", "p": f"at(a[{i}])" if name in POINTERS else f"GLintptr(a[{i}])"}[kind])
        elif t == "WebGLUniformLocation?":
            line.append(f"{v} = placeArg(s, {v}, '{name}', {i + 1});")
            live.append(f"!isHere(s, {v}, '{name}')")
            put.append(f"s.w[n] = {v}.at;")
            read.append(f"integer(a[{i}])")
        else:
            k, optional = KINDS[t.rstrip("?")], t.endswith("?")
            line.append(f"{v} = {'objectOrNull' if optional else 'objectArg'}(s, {v}, {k}, '{name}', {i + 1});")
            live.append(f"!{'isUsable' if optional else 'isAlive'}(s, {v}, '{name}')")
            put.append(f"s.w[n{f' + {i}' if i else ''}] = {f'{v} ? {v}.id : 0' if optional else f'{v}.id'};")
            read.append(f"c.name({k}, a[{i}])")
    if f"\n  {name}(s" in by_hand:
        live.append(f"!checks.{name}({', '.join(['s'] + names)})")
    line.append(f"if ({' || '.join(['s.lost'] + live)}) return;")
    line.append(f"const n = put(s, {number}, {len(args)});" if args else f"put(s, {number}, 0);")
    line += put
    gl = NAMES.get(name, name[0].upper() + name[1:])
    if gl not in functions:
        functions.append(gl)
    before = "c.before_draw(); " if name == "blitFramebuffer" else "if (Drawn d(c); true) " if name in DRAWS else ""
    call = f"gl.{gl}({', '.join(read)});"
    if name == "clear":
        call = "c.clear(a[0]);"
    if name in READS:
        call = f"if (Reading r(c); true) {call}"
    if name == "blitFramebuffer":
        call = call.replace("a[8]", "c.before_blit(a[8])")
    if name == "readBuffer":
        call = "c.read_buffer(a[0]);"
    if name == "copyTexImage2D":
        call = "if (!c.room(a[5], a[6], 1, 4)) return true; " + call
    cases.append(f"    case {number}: {before}{call} return true;  // {name}")
    counts.append((number, len(args)))
    return "    " + " ".join(line) + " },"


for m in core:
    if is_plain(m) and m[1] not in overloaded:
        js.append(add(m, "of"))
js2 = [add(m, "of") for m in core2 if is_plain(m) and m[1] not in overloaded2]
made = {}
for name, shown, consts, all_methods in extensions:
    made[name] = [add(m, "ofExtension") for m in all_methods if is_plain(m) and m[1] not in {"loseContext", "restoreContext"}]

out = ["/// Made by tools/gen-webgl.py from Khronos's interface files. Do not edit.", "namespace nt.script", "",
       "/// `[NAME, value, ...]` for each constant of the context, then the calls that only write their arguments down,",
       "/// and the extensions: name, prototype, constants and such calls.",
       'const WEBGL_CALLS: str = r#"']
out.append("  const constants = " + repr(" ".join(f"{n}={v:x}" for n, v in constants(body(base, "WebGLRenderingContextBase")))) + ";")
out.append("  const op = { " + ", ".join(f"{n}: {ops[n]}" for n in OPERATIONS) + " };")
out.append("  const plainCalls = {")
out += js
out.append("  };")
out.append("  const constants2 = " + repr(" ".join(f"{n}={v:x}" for n, v in constants(body(second, "WebGL2RenderingContextBase")))) + ";")
out.append("  const plainCalls2 = {")
out += js2
out.append("  };")
for which, names in (("extensionNames", EXTENSIONS), ("extensionNames2", EXTENSIONS_2)):
    out.append(f"  const {which} = '{' '.join(n.split(':')[0] for n in names)}'.split(' ');")
out.append("  const extensionTable = {")
for name, shown, consts, all_methods in extensions:
    out.append(f"    {name}: ['{shown}', '{' '.join(f'{n}={v:x}' for n, v in consts)}', {{")
    out += ["  " + x for x in made[name]]
    out.append("    }],")
out.append("  };")
out.append('"#')
pathlib.Path("engine/script/webgl_calls.blood").write_text("\n".join(out) + "\n")

h = ["// Made by tools/gen-webgl.py from Khronos's interface files. Do not edit.", "#pragma once", "", "enum Op : uint32_t {"]
h += [f"  kOp{n[0].upper() + n[1:]} = {ops[n]}," for n in OPERATIONS]
h += [f"  kCall{NAMES.get(n, n[0].upper() + n[1:])} = {ops[n]}," for n in WATCHED]
h += [f"  kOps = {len(ops) + 1}", "};", ""]
h.append("#define NT_GL_FUNCTIONS(X) \\")
h += [f"  X({f}, PFNGL{f.upper()}PROC) \\" for f in functions]
h += ["", "struct {", "#define NT_DECLARE(name, type) type name;", "  NT_GL_FUNCTIONS(NT_DECLARE)", "#undef NT_DECLARE", "} gl;", "", "// Makes one of the calls that only have numbers and names. False when there is no such call, or not with so many words.",
      "bool plain_call(Context &c, uint32_t op, const uint32_t *a, size_t words) {", "  static constexpr uint8_t kWords[] = {"]
h.append("      " + ", ".join(str(n) for _, n in counts) + "};")
first = counts[0][0]
h += [f"  if (op < {first} || op >= kOps || kWords[op - {first}] != words) return false;", "  switch (op) {"] + cases + ["  }", "  return false;", "}"]
# A page that gets at the calls could else switch on what ANGLE has beyond WebGL.
special = dict(re.findall(r"(\w+): \[([^\]]*)\]", re.search(r"const angleNames = \{(.*?)\n  \};", pathlib.Path("engine/script/webgl_js.blood").read_text(), re.S)[1]))
allowed = sorted({x for e in extensions for x in (re.findall(r"'(\w+)'", special[e[0]]) if e[0] in special else [f"GL_{e[0]}"])})
h += ["", "// The only extensions of ANGLE that WebGL asks for.", "constexpr const char *kExtensions[] = {", *(f'  "{x}",' for x in allowed), "};"]
pathlib.Path("native/skia/nt_sk_gl_calls.h").write_text("\n".join(h) + "\n")
rest = [m[1] for m in core + core2 if not is_plain(m)] + sorted(overloaded | overloaded2) + [m[1] for e in extensions for m in e[3] if not is_plain(m)]
missing = [n for n in rest if f"    {n}(" not in by_hand]
if missing:
    print("not in webgl_js.blood:", *missing)
