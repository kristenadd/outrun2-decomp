#pragma once
#define GL_GLEXT_PROTOTYPES 1
#ifdef OR2_GLES
// Android (the Arcade1Up cabinet's Mali-G52): OpenGL ES 3.2. The desktop-only calls
// (clip control, viewport arrays, frame queries) have GLES equivalents or are skipped
// under OR2_GLES; the GLSL 4.50 sources are rewritten for GLSL ES 3.20 by gl_program.
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>   // eglGetProcAddress (extension entry points)
#else
#include <GL/glcorearb.h>
#include <EGL/egl.h>
#endif
#include <string>
namespace outrun::ps5_runtime {
unsigned gl_program(const std::string& vertex,const std::string& fragment);
// GLSL 4.50 source as the context compiles it (GLES: #version 320 es with high precision).
std::string gl_source(const std::string& glsl);
// Compiled programs kept on disk (GLES program binaries): a program is compiled once, ever, and
// loaded from <dir>/<hash>.bin afterwards (a few ms instead of a compile). Empty: no cache.
void gl_set_program_cache(const std::string& dir);
// True when the cache already holds this program (or there is no cache): nothing to precompile.
bool gl_program_cached(const std::string& vertex,const std::string& fragment);
void gl_require(const char* operation);
}
// Android (OR2_GL_THREADED): GL calls go through the command stream (gl_stream.hpp).
#if defined(OR2_GL_THREADED)&&!defined(OR2GL_IMPL)
#include "gl_stream_redirect.hpp"
#endif
