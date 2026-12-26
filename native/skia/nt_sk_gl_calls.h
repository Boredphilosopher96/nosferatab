// Made by tools/gen-webgl.py from Khronos's interface files. Do not edit.
#pragma once

enum Op : uint32_t {
  kOpCreate = 1,
  kOpRemove = 2,
  kOpShaderSource = 3,
  kOpBindAttribLocation = 4,
  kOpBufferData = 5,
  kOpBufferSubData = 6,
  kOpTexImage = 7,
  kOpTexSubImage = 8,
  kOpCompressedImage = 9,
  kOpCompressedSubImage = 10,
  kOpCapability = 11,
  kOpBindFramebuffer = 12,
  kOpBindVertexArray = 13,
  kOpVector = 14,
  kOpMatrix = 15,
  kOpDrawBuffers = 16,
  kOpMultiDraw = 17,
  kOpReadPixels = 18,
  kOpExtension = 19,
  kOpResize = 20,
  kOpStorage = 21,
  kOpIsEnabled = 22,
  kOpIs = 23,
  kOpGetInteger = 24,
  kOpGetFloat = 25,
  kOpGetString = 26,
  kOpGetProgram = 27,
  kOpGetShader = 28,
  kOpGetLog = 29,
  kOpGetSource = 30,
  kOpGetActive = 31,
  kOpGetAttribLocation = 32,
  kOpGetUniformLocation = 33,
  kOpGetUniform = 34,
  kOpGetBuffer = 35,
  kOpGetAttachment = 36,
  kOpGetRenderbuffer = 37,
  kOpGetTexture = 38,
  kOpGetVertex = 39,
  kOpGetVertexOffset = 40,
  kOpGetPrecision = 41,
  kOpCheckFramebuffer = 42,
  kOpGetError = 43,
  kOpRenderbufferStorage = 44,
  kOps = 112
};

#define NT_GL_FUNCTIONS(X) \
  X(GenTextures, PFNGLGENTEXTURESPROC) \
  X(DeleteTextures, PFNGLDELETETEXTURESPROC) \
  X(GenBuffers, PFNGLGENBUFFERSPROC) \
  X(DeleteBuffers, PFNGLDELETEBUFFERSPROC) \
  X(GenFramebuffers, PFNGLGENFRAMEBUFFERSPROC) \
  X(DeleteFramebuffers, PFNGLDELETEFRAMEBUFFERSPROC) \
  X(GenRenderbuffers, PFNGLGENRENDERBUFFERSPROC) \
  X(DeleteRenderbuffers, PFNGLDELETERENDERBUFFERSPROC) \
  X(CreateProgram, PFNGLCREATEPROGRAMPROC) \
  X(DeleteProgram, PFNGLDELETEPROGRAMPROC) \
  X(CreateShader, PFNGLCREATESHADERPROC) \
  X(DeleteShader, PFNGLDELETESHADERPROC) \
  X(GenVertexArraysOES, PFNGLGENVERTEXARRAYSOESPROC) \
  X(DeleteVertexArraysOES, PFNGLDELETEVERTEXARRAYSOESPROC) \
  X(BindVertexArrayOES, PFNGLBINDVERTEXARRAYOESPROC) \
  X(ShaderSource, PFNGLSHADERSOURCEPROC) \
  X(BindAttribLocation, PFNGLBINDATTRIBLOCATIONPROC) \
  X(BufferData, PFNGLBUFFERDATAPROC) \
  X(BufferSubData, PFNGLBUFFERSUBDATAPROC) \
  X(Enable, PFNGLENABLEPROC) \
  X(Disable, PFNGLDISABLEPROC) \
  X(IsEnabled, PFNGLISENABLEDPROC) \
  X(BindFramebuffer, PFNGLBINDFRAMEBUFFERPROC) \
  X(Uniform1fv, PFNGLUNIFORM1FVPROC) \
  X(Uniform2fv, PFNGLUNIFORM2FVPROC) \
  X(Uniform3fv, PFNGLUNIFORM3FVPROC) \
  X(Uniform4fv, PFNGLUNIFORM4FVPROC) \
  X(Uniform1iv, PFNGLUNIFORM1IVPROC) \
  X(Uniform2iv, PFNGLUNIFORM2IVPROC) \
  X(Uniform3iv, PFNGLUNIFORM3IVPROC) \
  X(Uniform4iv, PFNGLUNIFORM4IVPROC) \
  X(UniformMatrix2fv, PFNGLUNIFORMMATRIX2FVPROC) \
  X(UniformMatrix3fv, PFNGLUNIFORMMATRIX3FVPROC) \
  X(UniformMatrix4fv, PFNGLUNIFORMMATRIX4FVPROC) \
  X(DrawBuffersEXT, PFNGLDRAWBUFFERSEXTPROC) \
  X(RequestExtensionANGLE, PFNGLREQUESTEXTENSIONANGLEPROC) \
  X(TexImage2DRobustANGLE, PFNGLTEXIMAGE2DROBUSTANGLEPROC) \
  X(TexSubImage2DRobustANGLE, PFNGLTEXSUBIMAGE2DROBUSTANGLEPROC) \
  X(CompressedTexImage2D, PFNGLCOMPRESSEDTEXIMAGE2DPROC) \
  X(CompressedTexSubImage2D, PFNGLCOMPRESSEDTEXSUBIMAGE2DPROC) \
  X(ReadPixelsRobustANGLE, PFNGLREADPIXELSROBUSTANGLEPROC) \
  X(GetIntegervRobustANGLE, PFNGLGETINTEGERVROBUSTANGLEPROC) \
  X(GetFloatvRobustANGLE, PFNGLGETFLOATVROBUSTANGLEPROC) \
  X(GetString, PFNGLGETSTRINGPROC) \
  X(GetProgramivRobustANGLE, PFNGLGETPROGRAMIVROBUSTANGLEPROC) \
  X(GetShaderivRobustANGLE, PFNGLGETSHADERIVROBUSTANGLEPROC) \
  X(GetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC) \
  X(GetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC) \
  X(GetTranslatedShaderSourceANGLE, PFNGLGETTRANSLATEDSHADERSOURCEANGLEPROC) \
  X(GetActiveAttrib, PFNGLGETACTIVEATTRIBPROC) \
  X(GetActiveUniform, PFNGLGETACTIVEUNIFORMPROC) \
  X(GetAttribLocation, PFNGLGETATTRIBLOCATIONPROC) \
  X(GetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC) \
  X(GetUniformfvRobustANGLE, PFNGLGETUNIFORMFVROBUSTANGLEPROC) \
  X(GetUniformivRobustANGLE, PFNGLGETUNIFORMIVROBUSTANGLEPROC) \
  X(GetBufferParameterivRobustANGLE, PFNGLGETBUFFERPARAMETERIVROBUSTANGLEPROC) \
  X(GetFramebufferAttachmentParameterivRobustANGLE, PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVROBUSTANGLEPROC) \
  X(GetRenderbufferParameterivRobustANGLE, PFNGLGETRENDERBUFFERPARAMETERIVROBUSTANGLEPROC) \
  X(GetTexParameterfvRobustANGLE, PFNGLGETTEXPARAMETERFVROBUSTANGLEPROC) \
  X(GetVertexAttribfvRobustANGLE, PFNGLGETVERTEXATTRIBFVROBUSTANGLEPROC) \
  X(GetVertexAttribivRobustANGLE, PFNGLGETVERTEXATTRIBIVROBUSTANGLEPROC) \
  X(GetVertexAttribPointerv, PFNGLGETVERTEXATTRIBPOINTERVPROC) \
  X(GetShaderPrecisionFormat, PFNGLGETSHADERPRECISIONFORMATPROC) \
  X(CheckFramebufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC) \
  X(GetError, PFNGLGETERRORPROC) \
  X(IsBuffer, PFNGLISBUFFERPROC) \
  X(IsFramebuffer, PFNGLISFRAMEBUFFERPROC) \
  X(IsRenderbuffer, PFNGLISRENDERBUFFERPROC) \
  X(IsTexture, PFNGLISTEXTUREPROC) \
  X(IsProgram, PFNGLISPROGRAMPROC) \
  X(IsShader, PFNGLISSHADERPROC) \
  X(IsVertexArrayOES, PFNGLISVERTEXARRAYOESPROC) \
  X(MultiDrawArraysANGLE, PFNGLMULTIDRAWARRAYSANGLEPROC) \
  X(MultiDrawElementsANGLE, PFNGLMULTIDRAWELEMENTSANGLEPROC) \
  X(MultiDrawArraysInstancedANGLE, PFNGLMULTIDRAWARRAYSINSTANCEDANGLEPROC) \
  X(MultiDrawElementsInstancedANGLE, PFNGLMULTIDRAWELEMENTSINSTANCEDANGLEPROC) \
  X(BlitFramebufferANGLE, PFNGLBLITFRAMEBUFFERANGLEPROC) \
  X(RenderbufferStorageMultisampleANGLE, PFNGLRENDERBUFFERSTORAGEMULTISAMPLEANGLEPROC) \
  X(TexStorage2DEXT, PFNGLTEXSTORAGE2DEXTPROC) \
  X(FramebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC) \
  X(FramebufferRenderbuffer, PFNGLFRAMEBUFFERRENDERBUFFERPROC) \
  X(Clear, PFNGLCLEARPROC) \
  X(ClearColor, PFNGLCLEARCOLORPROC) \
  X(ClearDepthf, PFNGLCLEARDEPTHFPROC) \
  X(ClearStencil, PFNGLCLEARSTENCILPROC) \
  X(ColorMask, PFNGLCOLORMASKPROC) \
  X(DepthMask, PFNGLDEPTHMASKPROC) \
  X(StencilMaskSeparate, PFNGLSTENCILMASKSEPARATEPROC) \
  X(Viewport, PFNGLVIEWPORTPROC) \
  X(Scissor, PFNGLSCISSORPROC) \
  X(BindTexture, PFNGLBINDTEXTUREPROC) \
  X(BindRenderbuffer, PFNGLBINDRENDERBUFFERPROC) \
  X(RenderbufferStorage, PFNGLRENDERBUFFERSTORAGEPROC) \
  X(PixelStorei, PFNGLPIXELSTOREIPROC) \
  X(Finish, PFNGLFINISHPROC) \
  X(Flush, PFNGLFLUSHPROC) \
  X(CopyTexSubImage2D, PFNGLCOPYTEXSUBIMAGE2DPROC) \
  X(ActiveTexture, PFNGLACTIVETEXTUREPROC) \
  X(AttachShader, PFNGLATTACHSHADERPROC) \
  X(BindBuffer, PFNGLBINDBUFFERPROC) \
  X(BlendColor, PFNGLBLENDCOLORPROC) \
  X(BlendEquation, PFNGLBLENDEQUATIONPROC) \
  X(BlendEquationSeparate, PFNGLBLENDEQUATIONSEPARATEPROC) \
  X(BlendFunc, PFNGLBLENDFUNCPROC) \
  X(BlendFuncSeparate, PFNGLBLENDFUNCSEPARATEPROC) \
  X(CompileShader, PFNGLCOMPILESHADERPROC) \
  X(CopyTexImage2D, PFNGLCOPYTEXIMAGE2DPROC) \
  X(CullFace, PFNGLCULLFACEPROC) \
  X(DepthFunc, PFNGLDEPTHFUNCPROC) \
  X(DepthRangef, PFNGLDEPTHRANGEFPROC) \
  X(DetachShader, PFNGLDETACHSHADERPROC) \
  X(DisableVertexAttribArray, PFNGLDISABLEVERTEXATTRIBARRAYPROC) \
  X(DrawArrays, PFNGLDRAWARRAYSPROC) \
  X(DrawElements, PFNGLDRAWELEMENTSPROC) \
  X(EnableVertexAttribArray, PFNGLENABLEVERTEXATTRIBARRAYPROC) \
  X(FrontFace, PFNGLFRONTFACEPROC) \
  X(GenerateMipmap, PFNGLGENERATEMIPMAPPROC) \
  X(Hint, PFNGLHINTPROC) \
  X(LineWidth, PFNGLLINEWIDTHPROC) \
  X(LinkProgram, PFNGLLINKPROGRAMPROC) \
  X(PolygonOffset, PFNGLPOLYGONOFFSETPROC) \
  X(SampleCoverage, PFNGLSAMPLECOVERAGEPROC) \
  X(StencilFunc, PFNGLSTENCILFUNCPROC) \
  X(StencilFuncSeparate, PFNGLSTENCILFUNCSEPARATEPROC) \
  X(StencilMask, PFNGLSTENCILMASKPROC) \
  X(StencilOp, PFNGLSTENCILOPPROC) \
  X(StencilOpSeparate, PFNGLSTENCILOPSEPARATEPROC) \
  X(TexParameterf, PFNGLTEXPARAMETERFPROC) \
  X(TexParameteri, PFNGLTEXPARAMETERIPROC) \
  X(Uniform1f, PFNGLUNIFORM1FPROC) \
  X(Uniform2f, PFNGLUNIFORM2FPROC) \
  X(Uniform3f, PFNGLUNIFORM3FPROC) \
  X(Uniform4f, PFNGLUNIFORM4FPROC) \
  X(Uniform1i, PFNGLUNIFORM1IPROC) \
  X(Uniform2i, PFNGLUNIFORM2IPROC) \
  X(Uniform3i, PFNGLUNIFORM3IPROC) \
  X(Uniform4i, PFNGLUNIFORM4IPROC) \
  X(UseProgram, PFNGLUSEPROGRAMPROC) \
  X(ValidateProgram, PFNGLVALIDATEPROGRAMPROC) \
  X(VertexAttrib1f, PFNGLVERTEXATTRIB1FPROC) \
  X(VertexAttrib2f, PFNGLVERTEXATTRIB2FPROC) \
  X(VertexAttrib3f, PFNGLVERTEXATTRIB3FPROC) \
  X(VertexAttrib4f, PFNGLVERTEXATTRIB4FPROC) \
  X(VertexAttribPointer, PFNGLVERTEXATTRIBPOINTERPROC) \
  X(DrawArraysInstancedANGLE, PFNGLDRAWARRAYSINSTANCEDANGLEPROC) \
  X(DrawElementsInstancedANGLE, PFNGLDRAWELEMENTSINSTANCEDANGLEPROC) \
  X(VertexAttribDivisorANGLE, PFNGLVERTEXATTRIBDIVISORANGLEPROC) \
  X(ClipControlEXT, PFNGLCLIPCONTROLEXTPROC) \
  X(PolygonOffsetClampEXT, PFNGLPOLYGONOFFSETCLAMPEXTPROC) \
  X(PolygonModeANGLE, PFNGLPOLYGONMODEANGLEPROC) \

struct {
#define NT_DECLARE(name, type) type name;
  NT_GL_FUNCTIONS(NT_DECLARE)
#undef NT_DECLARE
} gl;

// Makes one of the calls that only have numbers and names. False when there is no such call, or not with so many words.
bool plain_call(Context &c, uint32_t op, const uint32_t *a, size_t words) {
  static constexpr uint8_t kWords[] = {
      1, 2, 2, 2, 2, 4, 1, 2, 2, 4, 1, 4, 1, 1, 4, 1, 8, 8, 1, 1, 1, 2, 2, 1, 3, 4, 1, 4, 5, 1, 1, 2, 1, 1, 2, 2, 4, 3, 4, 1, 2, 3, 4, 3, 3, 2, 3, 4, 5, 2, 3, 4, 5, 1, 1, 2, 3, 4, 5, 6, 4, 4, 5, 2, 2, 3, 2};
  if (op < 45 || op >= kOps || kWords[op - 45] != words) return false;
  switch (op) {
    case 45: gl.ActiveTexture(a[0]); return true;  // activeTexture
    case 46: gl.AttachShader(c.name(5, a[0]), c.name(6, a[1])); return true;  // attachShader
    case 47: gl.BindBuffer(a[0], c.name(1, a[1])); return true;  // bindBuffer
    case 48: gl.BindRenderbuffer(a[0], c.name(3, a[1])); return true;  // bindRenderbuffer
    case 49: gl.BindTexture(a[0], c.name(4, a[1])); return true;  // bindTexture
    case 50: gl.BlendColor(real(a[0]), real(a[1]), real(a[2]), real(a[3])); return true;  // blendColor
    case 51: gl.BlendEquation(a[0]); return true;  // blendEquation
    case 52: gl.BlendEquationSeparate(a[0], a[1]); return true;  // blendEquationSeparate
    case 53: gl.BlendFunc(a[0], a[1]); return true;  // blendFunc
    case 54: gl.BlendFuncSeparate(a[0], a[1], a[2], a[3]); return true;  // blendFuncSeparate
    case 55: c.clear(a[0]); return true;  // clear
    case 56: gl.ClearColor(real(a[0]), real(a[1]), real(a[2]), real(a[3])); return true;  // clearColor
    case 57: gl.ClearDepthf(real(a[0])); return true;  // clearDepth
    case 58: gl.ClearStencil(integer(a[0])); return true;  // clearStencil
    case 59: gl.ColorMask(flag(a[0]), flag(a[1]), flag(a[2]), flag(a[3])); return true;  // colorMask
    case 60: gl.CompileShader(c.name(6, a[0])); return true;  // compileShader
    case 61: c.hold_texture(a[0], a[1], a[5], a[6], 4); if (Reading r(c); true) gl.CopyTexImage2D(a[0], integer(a[1]), a[2], integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), integer(a[7])); return true;  // copyTexImage2D
    case 62: if (Reading r(c); true) gl.CopyTexSubImage2D(a[0], integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), integer(a[7])); return true;  // copyTexSubImage2D
    case 63: gl.CullFace(a[0]); return true;  // cullFace
    case 64: gl.DepthFunc(a[0]); return true;  // depthFunc
    case 65: gl.DepthMask(flag(a[0])); return true;  // depthMask
    case 66: gl.DepthRangef(real(a[0]), real(a[1])); return true;  // depthRange
    case 67: gl.DetachShader(c.name(5, a[0]), c.name(6, a[1])); return true;  // detachShader
    case 68: gl.DisableVertexAttribArray(a[0]); return true;  // disableVertexAttribArray
    case 69: c.before_draw(); gl.DrawArrays(a[0], integer(a[1]), integer(a[2])); return true;  // drawArrays
    case 70: c.before_draw(); gl.DrawElements(a[0], integer(a[1]), a[2], at(a[3])); return true;  // drawElements
    case 71: gl.EnableVertexAttribArray(a[0]); return true;  // enableVertexAttribArray
    case 72: gl.FramebufferRenderbuffer(a[0], a[1], a[2], c.name(3, a[3])); return true;  // framebufferRenderbuffer
    case 73: gl.FramebufferTexture2D(a[0], a[1], a[2], c.name(4, a[3]), integer(a[4])); return true;  // framebufferTexture2D
    case 74: gl.FrontFace(a[0]); return true;  // frontFace
    case 75: gl.GenerateMipmap(a[0]); return true;  // generateMipmap
    case 76: gl.Hint(a[0], a[1]); return true;  // hint
    case 77: gl.LineWidth(real(a[0])); return true;  // lineWidth
    case 78: gl.LinkProgram(c.name(5, a[0])); return true;  // linkProgram
    case 79: gl.PolygonOffset(real(a[0]), real(a[1])); return true;  // polygonOffset
    case 80: gl.SampleCoverage(real(a[0]), flag(a[1])); return true;  // sampleCoverage
    case 81: gl.Scissor(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3])); return true;  // scissor
    case 82: gl.StencilFunc(a[0], integer(a[1]), a[2]); return true;  // stencilFunc
    case 83: gl.StencilFuncSeparate(a[0], a[1], integer(a[2]), a[3]); return true;  // stencilFuncSeparate
    case 84: gl.StencilMask(a[0]); return true;  // stencilMask
    case 85: gl.StencilMaskSeparate(a[0], a[1]); return true;  // stencilMaskSeparate
    case 86: gl.StencilOp(a[0], a[1], a[2]); return true;  // stencilOp
    case 87: gl.StencilOpSeparate(a[0], a[1], a[2], a[3]); return true;  // stencilOpSeparate
    case 88: gl.TexParameterf(a[0], a[1], real(a[2])); return true;  // texParameterf
    case 89: gl.TexParameteri(a[0], a[1], integer(a[2])); return true;  // texParameteri
    case 90: gl.Uniform1f(integer(a[0]), real(a[1])); return true;  // uniform1f
    case 91: gl.Uniform2f(integer(a[0]), real(a[1]), real(a[2])); return true;  // uniform2f
    case 92: gl.Uniform3f(integer(a[0]), real(a[1]), real(a[2]), real(a[3])); return true;  // uniform3f
    case 93: gl.Uniform4f(integer(a[0]), real(a[1]), real(a[2]), real(a[3]), real(a[4])); return true;  // uniform4f
    case 94: gl.Uniform1i(integer(a[0]), integer(a[1])); return true;  // uniform1i
    case 95: gl.Uniform2i(integer(a[0]), integer(a[1]), integer(a[2])); return true;  // uniform2i
    case 96: gl.Uniform3i(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3])); return true;  // uniform3i
    case 97: gl.Uniform4i(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4])); return true;  // uniform4i
    case 98: gl.UseProgram(c.name(5, a[0])); return true;  // useProgram
    case 99: gl.ValidateProgram(c.name(5, a[0])); return true;  // validateProgram
    case 100: gl.VertexAttrib1f(a[0], real(a[1])); return true;  // vertexAttrib1f
    case 101: gl.VertexAttrib2f(a[0], real(a[1]), real(a[2])); return true;  // vertexAttrib2f
    case 102: gl.VertexAttrib3f(a[0], real(a[1]), real(a[2]), real(a[3])); return true;  // vertexAttrib3f
    case 103: gl.VertexAttrib4f(a[0], real(a[1]), real(a[2]), real(a[3]), real(a[4])); return true;  // vertexAttrib4f
    case 104: gl.VertexAttribPointer(a[0], integer(a[1]), a[2], flag(a[3]), integer(a[4]), at(a[5])); return true;  // vertexAttribPointer
    case 105: gl.Viewport(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3])); return true;  // viewport
    case 106: c.before_draw(); gl.DrawArraysInstancedANGLE(a[0], integer(a[1]), integer(a[2]), integer(a[3])); return true;  // drawArraysInstancedANGLE
    case 107: c.before_draw(); gl.DrawElementsInstancedANGLE(a[0], integer(a[1]), a[2], at(a[3]), integer(a[4])); return true;  // drawElementsInstancedANGLE
    case 108: gl.VertexAttribDivisorANGLE(a[0], a[1]); return true;  // vertexAttribDivisorANGLE
    case 109: gl.ClipControlEXT(a[0], a[1]); return true;  // clipControlEXT
    case 110: gl.PolygonOffsetClampEXT(real(a[0]), real(a[1]), real(a[2])); return true;  // polygonOffsetClampEXT
    case 111: gl.PolygonModeANGLE(a[0], a[1]); return true;  // polygonModeWEBGL
  }
  return false;
}
