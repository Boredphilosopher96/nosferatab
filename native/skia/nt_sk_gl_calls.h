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
  kOpImage = 45,
  kOpCompressed = 46,
  kOpStorage3 = 47,
  kOpReadInto = 48,
  kOpGetBufferData = 49,
  kOpInvalidate = 50,
  kOpClearBuffer = 51,
  kOpVaryings = 52,
  kOpGetMany = 53,
  kOpGetIndexed = 54,
  kOpGetSampler = 55,
  kOpGetQuery = 56,
  kOpGetVertexWhole = 57,
  kOpGetFormat = 58,
  kOpGetBlock = 59,
  kOpGetNamed = 60,
  kOpGetIndices = 61,
  kCallClear = 72,
  kCallColorMask = 76,
  kCallColorMaskiOES = 165,
  kCallDepthMask = 82,
  kCallStencilMask = 101,
  kCallStencilMaskSeparate = 102,
  kCallScissor = 98,
  kCallCopyTexImage2D = 78,
  kCallCopyTexSubImage2D = 79,
  kCallCopyTexSubImage3D = 127,
  kCallDrawArrays = 86,
  kCallDrawElements = 87,
  kCallBlitFramebuffer = 124,
  kCallDrawArraysInstanced = 136,
  kCallDrawElementsInstanced = 137,
  kCallDrawRangeElements = 138,
  kCallClearBufferfi = 139,
  kCallBeginQuery = 140,
  kCallEndQuery = 141,
  kCallDrawArraysInstancedANGLE = 153,
  kCallDrawElementsInstancedANGLE = 154,
  kOps = 167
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
  X(GenVertexArrays, PFNGLGENVERTEXARRAYSPROC) \
  X(DeleteVertexArrays, PFNGLDELETEVERTEXARRAYSPROC) \
  X(BindVertexArray, PFNGLBINDVERTEXARRAYPROC) \
  X(IsVertexArray, PFNGLISVERTEXARRAYPROC) \
  X(GenQueries, PFNGLGENQUERIESPROC) \
  X(DeleteQueries, PFNGLDELETEQUERIESPROC) \
  X(IsQuery, PFNGLISQUERYPROC) \
  X(GenSamplers, PFNGLGENSAMPLERSPROC) \
  X(DeleteSamplers, PFNGLDELETESAMPLERSPROC) \
  X(IsSampler, PFNGLISSAMPLERPROC) \
  X(GenTransformFeedbacks, PFNGLGENTRANSFORMFEEDBACKSPROC) \
  X(DeleteTransformFeedbacks, PFNGLDELETETRANSFORMFEEDBACKSPROC) \
  X(IsTransformFeedback, PFNGLISTRANSFORMFEEDBACKPROC) \
  X(DrawBuffers, PFNGLDRAWBUFFERSPROC) \
  X(BlitFramebuffer, PFNGLBLITFRAMEBUFFERPROC) \
  X(RenderbufferStorageMultisample, PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC) \
  X(TexStorage2D, PFNGLTEXSTORAGE2DPROC) \
  X(TexStorage3D, PFNGLTEXSTORAGE3DPROC) \
  X(TexImage3DRobustANGLE, PFNGLTEXIMAGE3DROBUSTANGLEPROC) \
  X(TexSubImage3DRobustANGLE, PFNGLTEXSUBIMAGE3DROBUSTANGLEPROC) \
  X(CompressedTexImage3D, PFNGLCOMPRESSEDTEXIMAGE3DPROC) \
  X(CompressedTexSubImage3D, PFNGLCOMPRESSEDTEXSUBIMAGE3DPROC) \
  X(ReadPixels, PFNGLREADPIXELSPROC) \
  X(MapBufferRange, PFNGLMAPBUFFERRANGEPROC) \
  X(UnmapBuffer, PFNGLUNMAPBUFFERPROC) \
  X(InvalidateFramebuffer, PFNGLINVALIDATEFRAMEBUFFERPROC) \
  X(InvalidateSubFramebuffer, PFNGLINVALIDATESUBFRAMEBUFFERPROC) \
  X(ClearBufferfv, PFNGLCLEARBUFFERFVPROC) \
  X(ClearBufferiv, PFNGLCLEARBUFFERIVPROC) \
  X(ClearBufferuiv, PFNGLCLEARBUFFERUIVPROC) \
  X(TransformFeedbackVaryings, PFNGLTRANSFORMFEEDBACKVARYINGSPROC) \
  X(GetTransformFeedbackVarying, PFNGLGETTRANSFORMFEEDBACKVARYINGPROC) \
  X(GetInteger64vRobustANGLE, PFNGLGETINTEGER64VROBUSTANGLEPROC) \
  X(GetInteger64i_vRobustANGLE, PFNGLGETINTEGER64I_VROBUSTANGLEPROC) \
  X(GetIntegeri_vRobustANGLE, PFNGLGETINTEGERI_VROBUSTANGLEPROC) \
  X(GetSamplerParameterfvRobustANGLE, PFNGLGETSAMPLERPARAMETERFVROBUSTANGLEPROC) \
  X(GetQueryObjectuivRobustANGLE, PFNGLGETQUERYOBJECTUIVROBUSTANGLEPROC) \
  X(GetVertexAttribIivRobustANGLE, PFNGLGETVERTEXATTRIBIIVROBUSTANGLEPROC) \
  X(GetVertexAttribIuivRobustANGLE, PFNGLGETVERTEXATTRIBIUIVROBUSTANGLEPROC) \
  X(GetInternalformativRobustANGLE, PFNGLGETINTERNALFORMATIVROBUSTANGLEPROC) \
  X(GetActiveUniformBlockivRobustANGLE, PFNGLGETACTIVEUNIFORMBLOCKIVROBUSTANGLEPROC) \
  X(GetActiveUniformBlockName, PFNGLGETACTIVEUNIFORMBLOCKNAMEPROC) \
  X(GetUniformBlockIndex, PFNGLGETUNIFORMBLOCKINDEXPROC) \
  X(GetFragDataLocation, PFNGLGETFRAGDATALOCATIONPROC) \
  X(GetUniformIndices, PFNGLGETUNIFORMINDICESPROC) \
  X(GetActiveUniformsiv, PFNGLGETACTIVEUNIFORMSIVPROC) \
  X(GetUniformuivRobustANGLE, PFNGLGETUNIFORMUIVROBUSTANGLEPROC) \
  X(Uniform1uiv, PFNGLUNIFORM1UIVPROC) \
  X(Uniform2uiv, PFNGLUNIFORM2UIVPROC) \
  X(Uniform3uiv, PFNGLUNIFORM3UIVPROC) \
  X(Uniform4uiv, PFNGLUNIFORM4UIVPROC) \
  X(UniformMatrix2x3fv, PFNGLUNIFORMMATRIX2X3FVPROC) \
  X(UniformMatrix3x2fv, PFNGLUNIFORMMATRIX3X2FVPROC) \
  X(UniformMatrix2x4fv, PFNGLUNIFORMMATRIX2X4FVPROC) \
  X(UniformMatrix4x2fv, PFNGLUNIFORMMATRIX4X2FVPROC) \
  X(UniformMatrix3x4fv, PFNGLUNIFORMMATRIX3X4FVPROC) \
  X(UniformMatrix4x3fv, PFNGLUNIFORMMATRIX4X3FVPROC) \
  X(ColorMaskiOES, PFNGLCOLORMASKIOESPROC) \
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
  X(CopyBufferSubData, PFNGLCOPYBUFFERSUBDATAPROC) \
  X(FramebufferTextureLayer, PFNGLFRAMEBUFFERTEXTURELAYERPROC) \
  X(ReadBuffer, PFNGLREADBUFFERPROC) \
  X(CopyTexSubImage3D, PFNGLCOPYTEXSUBIMAGE3DPROC) \
  X(Uniform1ui, PFNGLUNIFORM1UIPROC) \
  X(Uniform2ui, PFNGLUNIFORM2UIPROC) \
  X(Uniform3ui, PFNGLUNIFORM3UIPROC) \
  X(Uniform4ui, PFNGLUNIFORM4UIPROC) \
  X(VertexAttribI4i, PFNGLVERTEXATTRIBI4IPROC) \
  X(VertexAttribI4ui, PFNGLVERTEXATTRIBI4UIPROC) \
  X(VertexAttribIPointer, PFNGLVERTEXATTRIBIPOINTERPROC) \
  X(VertexAttribDivisor, PFNGLVERTEXATTRIBDIVISORPROC) \
  X(DrawArraysInstanced, PFNGLDRAWARRAYSINSTANCEDPROC) \
  X(DrawElementsInstanced, PFNGLDRAWELEMENTSINSTANCEDPROC) \
  X(DrawRangeElements, PFNGLDRAWRANGEELEMENTSPROC) \
  X(ClearBufferfi, PFNGLCLEARBUFFERFIPROC) \
  X(BeginQuery, PFNGLBEGINQUERYPROC) \
  X(EndQuery, PFNGLENDQUERYPROC) \
  X(BindSampler, PFNGLBINDSAMPLERPROC) \
  X(SamplerParameteri, PFNGLSAMPLERPARAMETERIPROC) \
  X(SamplerParameterf, PFNGLSAMPLERPARAMETERFPROC) \
  X(BindTransformFeedback, PFNGLBINDTRANSFORMFEEDBACKPROC) \
  X(BeginTransformFeedback, PFNGLBEGINTRANSFORMFEEDBACKPROC) \
  X(EndTransformFeedback, PFNGLENDTRANSFORMFEEDBACKPROC) \
  X(PauseTransformFeedback, PFNGLPAUSETRANSFORMFEEDBACKPROC) \
  X(ResumeTransformFeedback, PFNGLRESUMETRANSFORMFEEDBACKPROC) \
  X(BindBufferBase, PFNGLBINDBUFFERBASEPROC) \
  X(BindBufferRange, PFNGLBINDBUFFERRANGEPROC) \
  X(UniformBlockBinding, PFNGLUNIFORMBLOCKBINDINGPROC) \
  X(DrawArraysInstancedANGLE, PFNGLDRAWARRAYSINSTANCEDANGLEPROC) \
  X(DrawElementsInstancedANGLE, PFNGLDRAWELEMENTSINSTANCEDANGLEPROC) \
  X(VertexAttribDivisorANGLE, PFNGLVERTEXATTRIBDIVISORANGLEPROC) \
  X(ClipControlEXT, PFNGLCLIPCONTROLEXTPROC) \
  X(PolygonOffsetClampEXT, PFNGLPOLYGONOFFSETCLAMPEXTPROC) \
  X(PolygonModeANGLE, PFNGLPOLYGONMODEANGLEPROC) \
  X(EnableiOES, PFNGLENABLEIOESPROC) \
  X(DisableiOES, PFNGLDISABLEIOESPROC) \
  X(BlendEquationiOES, PFNGLBLENDEQUATIONIOESPROC) \
  X(BlendEquationSeparateiOES, PFNGLBLENDEQUATIONSEPARATEIOESPROC) \
  X(BlendFunciOES, PFNGLBLENDFUNCIOESPROC) \
  X(BlendFuncSeparateiOES, PFNGLBLENDFUNCSEPARATEIOESPROC) \
  X(FramebufferTextureMultiviewOVR, PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC) \

struct {
#define NT_DECLARE(name, type) type name;
  NT_GL_FUNCTIONS(NT_DECLARE)
#undef NT_DECLARE
} gl;

// Makes one of the calls that only have numbers and names. False when there is no such call, or not with so many words.
bool plain_call(Context &c, uint32_t op, const uint32_t *a, size_t words) {
  static constexpr uint8_t kWords[] = {
      1, 2, 2, 2, 2, 4, 1, 2, 2, 4, 1, 4, 1, 1, 4, 1, 8, 8, 1, 1, 1, 2, 2, 1, 3, 4, 1, 4, 5, 1, 1, 2, 1, 1, 2, 2, 4, 3, 4, 1, 2, 3, 4, 3, 3, 2, 3, 4, 5, 2, 3, 4, 5, 1, 1, 2, 3, 4, 5, 6, 4, 5, 10, 5, 1, 9, 2, 3, 4, 5, 5, 5, 5, 2, 4, 5, 6, 4, 2, 1, 2, 3, 3, 2, 1, 0, 0, 0, 3, 5, 3, 4, 5, 2, 2, 3, 2, 2, 2, 2, 3, 3, 5, 5, 6};
  if (op < 62 || op >= kOps || kWords[op - 62] != words) return false;
  switch (op) {
    case 62: gl.ActiveTexture(a[0]); return true;  // activeTexture
    case 63: gl.AttachShader(c.name(5, a[0]), c.name(6, a[1])); return true;  // attachShader
    case 64: gl.BindBuffer(a[0], c.name(1, a[1])); return true;  // bindBuffer
    case 65: gl.BindRenderbuffer(a[0], c.name(3, a[1])); return true;  // bindRenderbuffer
    case 66: gl.BindTexture(a[0], c.name(4, a[1])); return true;  // bindTexture
    case 67: gl.BlendColor(real(a[0]), real(a[1]), real(a[2]), real(a[3])); return true;  // blendColor
    case 68: gl.BlendEquation(a[0]); return true;  // blendEquation
    case 69: gl.BlendEquationSeparate(a[0], a[1]); return true;  // blendEquationSeparate
    case 70: gl.BlendFunc(a[0], a[1]); return true;  // blendFunc
    case 71: gl.BlendFuncSeparate(a[0], a[1], a[2], a[3]); return true;  // blendFuncSeparate
    case 72: c.clear(a[0]); return true;  // clear
    case 73: gl.ClearColor(real(a[0]), real(a[1]), real(a[2]), real(a[3])); return true;  // clearColor
    case 74: gl.ClearDepthf(real(a[0])); return true;  // clearDepth
    case 75: gl.ClearStencil(integer(a[0])); return true;  // clearStencil
    case 76: gl.ColorMask(flag(a[0]), flag(a[1]), flag(a[2]), flag(a[3])); return true;  // colorMask
    case 77: gl.CompileShader(c.name(6, a[0])); return true;  // compileShader
    case 78: if (!c.room(a[5], a[6], 1, 4)) return true; if (Reading r(c); true) gl.CopyTexImage2D(a[0], integer(a[1]), a[2], integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), integer(a[7])); return true;  // copyTexImage2D
    case 79: if (Reading r(c); true) gl.CopyTexSubImage2D(a[0], integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), integer(a[7])); return true;  // copyTexSubImage2D
    case 80: gl.CullFace(a[0]); return true;  // cullFace
    case 81: gl.DepthFunc(a[0]); return true;  // depthFunc
    case 82: gl.DepthMask(flag(a[0])); return true;  // depthMask
    case 83: gl.DepthRangef(real(a[0]), real(a[1])); return true;  // depthRange
    case 84: gl.DetachShader(c.name(5, a[0]), c.name(6, a[1])); return true;  // detachShader
    case 85: gl.DisableVertexAttribArray(a[0]); return true;  // disableVertexAttribArray
    case 86: if (Drawn d(c); true) gl.DrawArrays(a[0], integer(a[1]), integer(a[2])); return true;  // drawArrays
    case 87: if (Drawn d(c); true) gl.DrawElements(a[0], integer(a[1]), a[2], at(a[3])); return true;  // drawElements
    case 88: gl.EnableVertexAttribArray(a[0]); return true;  // enableVertexAttribArray
    case 89: gl.FramebufferRenderbuffer(a[0], a[1], a[2], c.name(3, a[3])); return true;  // framebufferRenderbuffer
    case 90: gl.FramebufferTexture2D(a[0], a[1], a[2], c.name(4, a[3]), integer(a[4])); return true;  // framebufferTexture2D
    case 91: gl.FrontFace(a[0]); return true;  // frontFace
    case 92: gl.GenerateMipmap(a[0]); return true;  // generateMipmap
    case 93: gl.Hint(a[0], a[1]); return true;  // hint
    case 94: gl.LineWidth(real(a[0])); return true;  // lineWidth
    case 95: gl.LinkProgram(c.name(5, a[0])); return true;  // linkProgram
    case 96: gl.PolygonOffset(real(a[0]), real(a[1])); return true;  // polygonOffset
    case 97: gl.SampleCoverage(real(a[0]), flag(a[1])); return true;  // sampleCoverage
    case 98: gl.Scissor(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3])); return true;  // scissor
    case 99: gl.StencilFunc(a[0], integer(a[1]), a[2]); return true;  // stencilFunc
    case 100: gl.StencilFuncSeparate(a[0], a[1], integer(a[2]), a[3]); return true;  // stencilFuncSeparate
    case 101: gl.StencilMask(a[0]); return true;  // stencilMask
    case 102: gl.StencilMaskSeparate(a[0], a[1]); return true;  // stencilMaskSeparate
    case 103: gl.StencilOp(a[0], a[1], a[2]); return true;  // stencilOp
    case 104: gl.StencilOpSeparate(a[0], a[1], a[2], a[3]); return true;  // stencilOpSeparate
    case 105: gl.TexParameterf(a[0], a[1], real(a[2])); return true;  // texParameterf
    case 106: gl.TexParameteri(a[0], a[1], integer(a[2])); return true;  // texParameteri
    case 107: gl.Uniform1f(integer(a[0]), real(a[1])); return true;  // uniform1f
    case 108: gl.Uniform2f(integer(a[0]), real(a[1]), real(a[2])); return true;  // uniform2f
    case 109: gl.Uniform3f(integer(a[0]), real(a[1]), real(a[2]), real(a[3])); return true;  // uniform3f
    case 110: gl.Uniform4f(integer(a[0]), real(a[1]), real(a[2]), real(a[3]), real(a[4])); return true;  // uniform4f
    case 111: gl.Uniform1i(integer(a[0]), integer(a[1])); return true;  // uniform1i
    case 112: gl.Uniform2i(integer(a[0]), integer(a[1]), integer(a[2])); return true;  // uniform2i
    case 113: gl.Uniform3i(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3])); return true;  // uniform3i
    case 114: gl.Uniform4i(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4])); return true;  // uniform4i
    case 115: gl.UseProgram(c.name(5, a[0])); return true;  // useProgram
    case 116: gl.ValidateProgram(c.name(5, a[0])); return true;  // validateProgram
    case 117: gl.VertexAttrib1f(a[0], real(a[1])); return true;  // vertexAttrib1f
    case 118: gl.VertexAttrib2f(a[0], real(a[1]), real(a[2])); return true;  // vertexAttrib2f
    case 119: gl.VertexAttrib3f(a[0], real(a[1]), real(a[2]), real(a[3])); return true;  // vertexAttrib3f
    case 120: gl.VertexAttrib4f(a[0], real(a[1]), real(a[2]), real(a[3]), real(a[4])); return true;  // vertexAttrib4f
    case 121: gl.VertexAttribPointer(a[0], integer(a[1]), a[2], flag(a[3]), integer(a[4]), at(a[5])); return true;  // vertexAttribPointer
    case 122: gl.Viewport(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3])); return true;  // viewport
    case 123: gl.CopyBufferSubData(a[0], a[1], GLintptr(a[2]), GLintptr(a[3]), GLintptr(a[4])); return true;  // copyBufferSubData
    case 124: c.before_draw(); gl.BlitFramebuffer(integer(a[0]), integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), integer(a[7]), c.before_blit(a[8]), a[9]); return true;  // blitFramebuffer
    case 125: gl.FramebufferTextureLayer(a[0], a[1], c.name(4, a[2]), integer(a[3]), integer(a[4])); return true;  // framebufferTextureLayer
    case 126: c.read_buffer(a[0]); return true;  // readBuffer
    case 127: if (Reading r(c); true) gl.CopyTexSubImage3D(a[0], integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4]), integer(a[5]), integer(a[6]), integer(a[7]), integer(a[8])); return true;  // copyTexSubImage3D
    case 128: gl.Uniform1ui(integer(a[0]), a[1]); return true;  // uniform1ui
    case 129: gl.Uniform2ui(integer(a[0]), a[1], a[2]); return true;  // uniform2ui
    case 130: gl.Uniform3ui(integer(a[0]), a[1], a[2], a[3]); return true;  // uniform3ui
    case 131: gl.Uniform4ui(integer(a[0]), a[1], a[2], a[3], a[4]); return true;  // uniform4ui
    case 132: gl.VertexAttribI4i(a[0], integer(a[1]), integer(a[2]), integer(a[3]), integer(a[4])); return true;  // vertexAttribI4i
    case 133: gl.VertexAttribI4ui(a[0], a[1], a[2], a[3], a[4]); return true;  // vertexAttribI4ui
    case 134: gl.VertexAttribIPointer(a[0], integer(a[1]), a[2], integer(a[3]), at(a[4])); return true;  // vertexAttribIPointer
    case 135: gl.VertexAttribDivisor(a[0], a[1]); return true;  // vertexAttribDivisor
    case 136: if (Drawn d(c); true) gl.DrawArraysInstanced(a[0], integer(a[1]), integer(a[2]), integer(a[3])); return true;  // drawArraysInstanced
    case 137: if (Drawn d(c); true) gl.DrawElementsInstanced(a[0], integer(a[1]), a[2], at(a[3]), integer(a[4])); return true;  // drawElementsInstanced
    case 138: if (Drawn d(c); true) gl.DrawRangeElements(a[0], a[1], a[2], integer(a[3]), a[4], at(a[5])); return true;  // drawRangeElements
    case 139: if (Drawn d(c); true) gl.ClearBufferfi(a[0], integer(a[1]), real(a[2]), integer(a[3])); return true;  // clearBufferfi
    case 140: gl.BeginQuery(a[0], c.name(8, a[1])); return true;  // beginQuery
    case 141: gl.EndQuery(a[0]); return true;  // endQuery
    case 142: gl.BindSampler(a[0], c.name(9, a[1])); return true;  // bindSampler
    case 143: gl.SamplerParameteri(c.name(9, a[0]), a[1], integer(a[2])); return true;  // samplerParameteri
    case 144: gl.SamplerParameterf(c.name(9, a[0]), a[1], real(a[2])); return true;  // samplerParameterf
    case 145: gl.BindTransformFeedback(a[0], c.name(10, a[1])); return true;  // bindTransformFeedback
    case 146: gl.BeginTransformFeedback(a[0]); return true;  // beginTransformFeedback
    case 147: gl.EndTransformFeedback(); return true;  // endTransformFeedback
    case 148: gl.PauseTransformFeedback(); return true;  // pauseTransformFeedback
    case 149: gl.ResumeTransformFeedback(); return true;  // resumeTransformFeedback
    case 150: gl.BindBufferBase(a[0], a[1], c.name(1, a[2])); return true;  // bindBufferBase
    case 151: gl.BindBufferRange(a[0], a[1], c.name(1, a[2]), GLintptr(a[3]), GLintptr(a[4])); return true;  // bindBufferRange
    case 152: gl.UniformBlockBinding(c.name(5, a[0]), a[1], a[2]); return true;  // uniformBlockBinding
    case 153: if (Drawn d(c); true) gl.DrawArraysInstancedANGLE(a[0], integer(a[1]), integer(a[2]), integer(a[3])); return true;  // drawArraysInstancedANGLE
    case 154: if (Drawn d(c); true) gl.DrawElementsInstancedANGLE(a[0], integer(a[1]), a[2], at(a[3]), integer(a[4])); return true;  // drawElementsInstancedANGLE
    case 155: gl.VertexAttribDivisorANGLE(a[0], a[1]); return true;  // vertexAttribDivisorANGLE
    case 156: gl.ClipControlEXT(a[0], a[1]); return true;  // clipControlEXT
    case 157: gl.PolygonOffsetClampEXT(real(a[0]), real(a[1]), real(a[2])); return true;  // polygonOffsetClampEXT
    case 158: gl.PolygonModeANGLE(a[0], a[1]); return true;  // polygonModeWEBGL
    case 159: gl.EnableiOES(a[0], a[1]); return true;  // enableiOES
    case 160: gl.DisableiOES(a[0], a[1]); return true;  // disableiOES
    case 161: gl.BlendEquationiOES(a[0], a[1]); return true;  // blendEquationiOES
    case 162: gl.BlendEquationSeparateiOES(a[0], a[1], a[2]); return true;  // blendEquationSeparateiOES
    case 163: gl.BlendFunciOES(a[0], a[1], a[2]); return true;  // blendFunciOES
    case 164: gl.BlendFuncSeparateiOES(a[0], a[1], a[2], a[3], a[4]); return true;  // blendFuncSeparateiOES
    case 165: gl.ColorMaskiOES(a[0], flag(a[1]), flag(a[2]), flag(a[3]), flag(a[4])); return true;  // colorMaskiOES
    case 166: gl.FramebufferTextureMultiviewOVR(a[0], a[1], c.name(4, a[2]), integer(a[3]), integer(a[4]), integer(a[5])); return true;  // framebufferTextureMultiviewOVR
  }
  return false;
}

// The only extensions of ANGLE that WebGL asks for.
constexpr const char *kExtensions[] = {
  "GL_ANGLE_clip_cull_distance",
  "GL_ANGLE_compressed_texture_etc",
  "GL_ANGLE_depth_texture",
  "GL_ANGLE_instanced_arrays",
  "GL_ANGLE_multi_draw",
  "GL_ANGLE_polygon_mode",
  "GL_ANGLE_stencil_texturing",
  "GL_ANGLE_texture_compression_dxt3",
  "GL_ANGLE_texture_compression_dxt5",
  "GL_ANGLE_translated_shader_source",
  "GL_CHROMIUM_color_buffer_float_rgb",
  "GL_CHROMIUM_color_buffer_float_rgba",
  "GL_EXT_blend_minmax",
  "GL_EXT_clip_control",
  "GL_EXT_color_buffer_float",
  "GL_EXT_color_buffer_half_float",
  "GL_EXT_conservative_depth",
  "GL_EXT_depth_clamp",
  "GL_EXT_draw_buffers",
  "GL_EXT_float_blend",
  "GL_EXT_frag_depth",
  "GL_EXT_polygon_offset_clamp",
  "GL_EXT_sRGB",
  "GL_EXT_shader_texture_lod",
  "GL_EXT_texture_compression_bptc",
  "GL_EXT_texture_compression_dxt1",
  "GL_EXT_texture_compression_rgtc",
  "GL_EXT_texture_compression_s3tc_srgb",
  "GL_EXT_texture_filter_anisotropic",
  "GL_EXT_texture_mirror_clamp_to_edge",
  "GL_KHR_texture_compression_astc_ldr",
  "GL_NV_shader_noperspective_interpolation",
  "GL_OES_compressed_ETC1_RGB8_texture",
  "GL_OES_draw_buffers_indexed",
  "GL_OES_element_index_uint",
  "GL_OES_fbo_render_mipmap",
  "GL_OES_sample_variables",
  "GL_OES_shader_multisample_interpolation",
  "GL_OES_standard_derivatives",
  "GL_OES_texture_float",
  "GL_OES_texture_float_linear",
  "GL_OES_texture_half_float",
  "GL_OES_texture_half_float_linear",
  "GL_OES_vertex_array_object",
  "GL_OVR_multiview2",
};
