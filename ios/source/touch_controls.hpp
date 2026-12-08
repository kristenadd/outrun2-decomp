#pragma once
// iPhone / iPad touch controls (port-only; not on visionOS). Shown while no
// game controller is connected. The touches are read from SDL's finger state
// each pad sample and added to the pad (PadSample), so the game sees an
// ordinary DualSense-layout pad:
//  - race (modes 13 START, the countdown, and 16): steering arrows, gas and
//    brake pedals, gear down / up, change view and pause, opaque during the
//    countdown and fading to translucent once the race clock runs (GO);
//  - everywhere else (menus, pause menu, endings): a joystick (left) works as
//    the D-pad (held: repeats), the face buttons sit in a diamond (right:
//    Triangle top, Circle right, Square left, Cross bottom); elsewhere on the
//    screen a swipe is a D-pad press and a tap is Cross.
// OR2_IOS_TOUCH=0 turns them off (the controller is required again);
// OR2_IOS_TOUCH=2 shows them even with a controller (testing: the simulator
// always has a virtual one).
#include "input/dual_sense.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>
struct SDL_Renderer;
namespace outrun::ios::touch {
// Touch play is available (iPhone / iPad, not turned off).
bool enabled();
// The platform's controller state: the controls show only without one.
void set_controller_connected(bool connected);
bool active();
// Once per game tick: the mode (mode_state.current) and the race clock
// (race manager 7D39DC, frames since GO; 0 during the countdown).
void set_game_state(std::uint32_t mode,std::uint32_t race_frames);
// START (mode 13) shows its loading picture before the countdown: no controls then.
void set_loading(bool visible);
// Adds the touches to the pad sample (one call per pad sample).
void sample(outrun::ps5::PadSample& pad);
// Draws the controls over the finished frame, in the renderer's output
// pixels (call with no logical size set), just before it is presented.
void draw(SDL_Renderer* renderer);
// Haptics while the touch controls are active (touch_haptics.mm; iPhone only,
// iPads have no Taptic Engine): the game's two vibration motors 0..1, sent every
// game tick, and a light tick for a pressed touch control.
void haptics_rumble(float heavy,float light);
void haptics_tick();
// Touch diagnostics line (printf format, ends with \n): stderr under OR2_TRACE, and always
// Library/Caches/touch.log in the app's container.
void tlog(const char* fmt,...) __attribute__((format(printf,1,2)));
// Touches from UIKit (touch_input.mm): every touch event of the app's windows, in
// order, each touch with its own serial from Began to Ended / Cancelled; x, y are
// fractions of the window (0..1). input_install swizzles -[UIWindow sendEvent:] once.
enum class TouchPhase : std::uint8_t {Began,Moved,Ended,Cancelled};
struct TouchEvent {std::uint64_t serial{};TouchPhase phase{};float x{},y{};};
void input_install();
bool input_installed();
void input_drain(std::vector<TouchEvent>& out);
std::size_t input_live();
// Each pad sample (stall_watch.mm): a watcher logs the game thread's stack when samples stop.
void stall_watch_sample();
// The window's safe area as fractions of the screen (touch_safe_area.mm).
struct Insets {float left{},right{},top{},bottom{};};
Insets safe_area();
}
