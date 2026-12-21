#pragma once
// Included by gl_api.hpp in OR2_GL_THREADED builds (not in gl_stream.cpp, OR2GL_IMPL): every GL
// function the device and display use goes through its gl_stream wrapper (recorded, or run at
// once on the render thread / when not threaded). See gl_stream.hpp.
#include "gl_stream.hpp"
namespace outrun::ps5_runtime::or2gl::w {
#define OR2GL_W(ret,name,params) ret name params;
#include "gl_stream_functions.inc"
#undef OR2GL_W
}
#define OR2GL_W(ret,name,params) // the macros below
#define glActiveTexture outrun::ps5_runtime::or2gl::w::ActiveTexture
#define glAttachShader outrun::ps5_runtime::or2gl::w::AttachShader
#define glBindBuffer outrun::ps5_runtime::or2gl::w::BindBuffer
#define glBindBufferBase outrun::ps5_runtime::or2gl::w::BindBufferBase
#define glBindBufferRange outrun::ps5_runtime::or2gl::w::BindBufferRange
#define glBindFramebuffer outrun::ps5_runtime::or2gl::w::BindFramebuffer
#define glBindRenderbuffer outrun::ps5_runtime::or2gl::w::BindRenderbuffer
#define glBindSampler outrun::ps5_runtime::or2gl::w::BindSampler
#define glBindTexture outrun::ps5_runtime::or2gl::w::BindTexture
#define glBindVertexArray outrun::ps5_runtime::or2gl::w::BindVertexArray
#define glBlendEquation outrun::ps5_runtime::or2gl::w::BlendEquation
#define glBlendEquationSeparate outrun::ps5_runtime::or2gl::w::BlendEquationSeparate
#define glBlendFuncSeparate outrun::ps5_runtime::or2gl::w::BlendFuncSeparate
#define glBlitFramebuffer outrun::ps5_runtime::or2gl::w::BlitFramebuffer
#define glBufferData outrun::ps5_runtime::or2gl::w::BufferData
#define glCheckFramebufferStatus outrun::ps5_runtime::or2gl::w::CheckFramebufferStatus
#define glClear outrun::ps5_runtime::or2gl::w::Clear
#define glClearColor outrun::ps5_runtime::or2gl::w::ClearColor
#define glClearDepthf outrun::ps5_runtime::or2gl::w::ClearDepthf
#define glClearStencil outrun::ps5_runtime::or2gl::w::ClearStencil
#define glColorMask outrun::ps5_runtime::or2gl::w::ColorMask
#define glCompileShader outrun::ps5_runtime::or2gl::w::CompileShader
#define glCompressedTexImage2D outrun::ps5_runtime::or2gl::w::CompressedTexImage2D
#define glCopyImageSubData outrun::ps5_runtime::or2gl::w::CopyImageSubData
#define glCreateProgram outrun::ps5_runtime::or2gl::w::CreateProgram
#define glCreateShader outrun::ps5_runtime::or2gl::w::CreateShader
#define glCullFace outrun::ps5_runtime::or2gl::w::CullFace
#define glDeleteBuffers outrun::ps5_runtime::or2gl::w::DeleteBuffers
#define glDeleteFramebuffers outrun::ps5_runtime::or2gl::w::DeleteFramebuffers
#define glDeleteProgram outrun::ps5_runtime::or2gl::w::DeleteProgram
#define glDeleteQueries outrun::ps5_runtime::or2gl::w::DeleteQueries
#define glDeleteRenderbuffers outrun::ps5_runtime::or2gl::w::DeleteRenderbuffers
#define glDeleteSamplers outrun::ps5_runtime::or2gl::w::DeleteSamplers
#define glDeleteShader outrun::ps5_runtime::or2gl::w::DeleteShader
#define glDeleteTextures outrun::ps5_runtime::or2gl::w::DeleteTextures
#define glDeleteVertexArrays outrun::ps5_runtime::or2gl::w::DeleteVertexArrays
#define glDepthFunc outrun::ps5_runtime::or2gl::w::DepthFunc
#define glDepthMask outrun::ps5_runtime::or2gl::w::DepthMask
#define glDepthRangef outrun::ps5_runtime::or2gl::w::DepthRangef
#define glDisable outrun::ps5_runtime::or2gl::w::Disable
#define glDisableVertexAttribArray outrun::ps5_runtime::or2gl::w::DisableVertexAttribArray
#define glDrawArrays outrun::ps5_runtime::or2gl::w::DrawArrays
#define glDrawElements outrun::ps5_runtime::or2gl::w::DrawElements
#define glDrawElementsBaseVertex outrun::ps5_runtime::or2gl::w::DrawElementsBaseVertex
#define glEnable outrun::ps5_runtime::or2gl::w::Enable
#define glEnableVertexAttribArray outrun::ps5_runtime::or2gl::w::EnableVertexAttribArray
#define glFramebufferRenderbuffer outrun::ps5_runtime::or2gl::w::FramebufferRenderbuffer
#define glFramebufferTexture2D outrun::ps5_runtime::or2gl::w::FramebufferTexture2D
#define glFrontFace outrun::ps5_runtime::or2gl::w::FrontFace
#define glGenBuffers outrun::ps5_runtime::or2gl::w::GenBuffers
#define glGenFramebuffers outrun::ps5_runtime::or2gl::w::GenFramebuffers
#define glGenQueries outrun::ps5_runtime::or2gl::w::GenQueries
#define glGenRenderbuffers outrun::ps5_runtime::or2gl::w::GenRenderbuffers
#define glGenSamplers outrun::ps5_runtime::or2gl::w::GenSamplers
#define glGenTextures outrun::ps5_runtime::or2gl::w::GenTextures
#define glGenVertexArrays outrun::ps5_runtime::or2gl::w::GenVertexArrays
#define glGetError outrun::ps5_runtime::or2gl::w::GetError
#define glGetIntegerv outrun::ps5_runtime::or2gl::w::GetIntegerv
#define glGetProgramInfoLog outrun::ps5_runtime::or2gl::w::GetProgramInfoLog
#define glGetProgramiv outrun::ps5_runtime::or2gl::w::GetProgramiv
#define glGetRenderbufferParameteriv outrun::ps5_runtime::or2gl::w::GetRenderbufferParameteriv
#define glGetShaderInfoLog outrun::ps5_runtime::or2gl::w::GetShaderInfoLog
#define glGetShaderiv outrun::ps5_runtime::or2gl::w::GetShaderiv
#define glGetString outrun::ps5_runtime::or2gl::w::GetString
#define glGetStringi outrun::ps5_runtime::or2gl::w::GetStringi
#define glLinkProgram outrun::ps5_runtime::or2gl::w::LinkProgram
#define glPixelStorei outrun::ps5_runtime::or2gl::w::PixelStorei
#define glPolygonOffset outrun::ps5_runtime::or2gl::w::PolygonOffset
#define glRenderbufferStorage outrun::ps5_runtime::or2gl::w::RenderbufferStorage
#define glRenderbufferStorageMultisample outrun::ps5_runtime::or2gl::w::RenderbufferStorageMultisample
#define glSamplerParameterf outrun::ps5_runtime::or2gl::w::SamplerParameterf
#define glSamplerParameterfv outrun::ps5_runtime::or2gl::w::SamplerParameterfv
#define glSamplerParameteri outrun::ps5_runtime::or2gl::w::SamplerParameteri
#define glScissor outrun::ps5_runtime::or2gl::w::Scissor
#define glShaderSource outrun::ps5_runtime::or2gl::w::ShaderSource
#define glStencilFunc outrun::ps5_runtime::or2gl::w::StencilFunc
#define glStencilMask outrun::ps5_runtime::or2gl::w::StencilMask
#define glStencilOp outrun::ps5_runtime::or2gl::w::StencilOp
#define glTexImage2D outrun::ps5_runtime::or2gl::w::TexImage2D
#define glTexParameteri outrun::ps5_runtime::or2gl::w::TexParameteri
#define glTexSubImage2D outrun::ps5_runtime::or2gl::w::TexSubImage2D
#define glUseProgram outrun::ps5_runtime::or2gl::w::UseProgram
#define glVertexAttrib4f outrun::ps5_runtime::or2gl::w::VertexAttrib4f
#define glVertexAttribPointer outrun::ps5_runtime::or2gl::w::VertexAttribPointer
#define glViewport outrun::ps5_runtime::or2gl::w::Viewport
#undef OR2GL_W
