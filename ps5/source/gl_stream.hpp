#pragma once
// GL command stream (port, Android / GLES: OR2_GL_THREADED): the game thread runs the GL device
// and display as before, but their GL calls are recorded into a per-frame stream that a render
// thread, the one holding the GL context, replays. The game builds frame N+1 while the render
// thread submits frame N (Keisho's split on the Arcade1Up cabinet's four A53 cores).
//
// - Plain calls are recorded with their arguments; data they point at (texture, buffer and
//   sampler data, names to delete) is copied into the stream.
// - Object names come from pools the render thread fills (glGen* never waits per object).
// - Calls that answer (queries, shader compilation in gl_program) run on the render thread
//   synchronously, between its commands.
// - glGetError on the game thread answers GL_NO_ERROR: the render thread checks after each frame
//   and the next submit() throws what it found. glCheckFramebufferStatus answers COMPLETE there.
// - The uniform ring (persistently mapped, fenced) lives on the render thread: uniform_block().
// Without start() (or with OR2_GL_THREAD=0) every call runs at once on the calling thread.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#ifdef OR2_ANDROID
#include <SDL.h>
#endif
namespace outrun::ps5_runtime::or2gl {
bool threaded();          // a render thread is running
bool on_render_thread();
#ifdef OR2_ANDROID
// Hands the (released) context to a new render thread, which makes it current.
void start(SDL_Window* window,SDL_GLContext context);
// Recorded SDL_GL_SwapWindow; show_ns: when the frame should appear (steady_clock; 0: at once), by
// EGL_ANDROID_presentation_time where the driver has it.
void swap_window(SDL_Window* window,std::int64_t show_ns=0);
void set_swap_interval(int interval);    // SDL_GL_SetSwapInterval on the context's thread
#endif
// Stops the render thread after it has run everything recorded; the context is released.
void stop();
// End of a frame: waits for the render thread to finish the previous one, hands it this one.
// Throws a GL error the render thread met.
void submit();
// Runs fn on the render thread (at once when not threaded) and waits for it.
void sync(const std::function<void()>& fn);
// Uniform block at a binding: the render thread's persistent ring (or glBufferData).
void uniform_block(unsigned binding,const void* data,std::size_t bytes);
// The same with the caller writing the block in place (until the next GL call); null: not threaded.
std::uint8_t* uniform_block_reserve(unsigned binding,std::size_t bytes);
void uniform_frame_begin();void uniform_frame_end();
}
