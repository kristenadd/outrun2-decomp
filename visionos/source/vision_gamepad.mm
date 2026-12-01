// visionOS game controller (vision_gamepad.hpp) on GameController.
#include "vision_gamepad.hpp"
#include "vision_bridge.h"
#import <GameController/GameController.h>
#import <CoreHaptics/CoreHaptics.h>
#import <objc/runtime.h>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace outrun::vision {
namespace {
using namespace ps5;
std::atomic<bool> g_focused{true};
std::mutex g_mutex;
GCController* g_controller;   // the controller read (main thread picks it, under g_mutex)
std::string g_names;          // the connected extended gamepads (under g_mutex)
const bool g_trace=std::getenv("OR2_TRACE")!=nullptr;
std::atomic<std::uint64_t> g_changes{0};   // diagnostics: value-change callbacks the system delivered

// The system's current controller, else the last connected one with an extended gamepad.
void pick(){
    GCController* chosen=GCController.current.extendedGamepad?GCController.current:nil;
    std::string names;
    for(GCController* c in GCController.controllers)if(c.extendedGamepad){
        if(!chosen)chosen=c;
        const char* n=c.vendorName.UTF8String;names+=std::string(names.empty()?"":", ")+(n?n:"?");
    }
    // Diagnostics: count the system's value changes on every gamepad (frozen input shows as none).
    if(g_trace)for(GCController* c in GCController.controllers)if(c.extendedGamepad)
        c.extendedGamepad.valueChangedHandler=^(GCExtendedGamepad*,GCControllerElement*){g_changes.fetch_add(1,std::memory_order_relaxed);};
    std::lock_guard lock(g_mutex);g_names=names;
    if(chosen!=g_controller&&g_trace)std::fprintf(stderr,"[pad] controller: %s\n",chosen?chosen.vendorName.UTF8String?:"?":"none");
    g_controller=chosen;
}
// Notifications are posted on the main thread; the first read installs them there.
void watch(){
    static std::once_flag once;
    std::call_once(once,[]{
        dispatch_async(dispatch_get_main_queue(),^{
            auto* center=NSNotificationCenter.defaultCenter;
            for(NSNotificationName name in @[GCControllerDidConnectNotification,GCControllerDidDisconnectNotification,
                                             GCControllerDidBecomeCurrentNotification,GCControllerDidStopBeingCurrentNotification])
                [center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*){pick();}];
            pick();
        });
    });
}
std::uint8_t axis(float v){   // -1 .. 1 to 0 .. 255, 128 centred (as the SDL mapping)
    if(!(v==v))return 128;
    v=v<-1.f?-1.f:v>1.f?1.f:v;
    return std::uint8_t(v<0?128.f+v*128.f:128.f+v*127.f);
}
std::uint8_t trigger(float v){if(!(v==v)||v<=0)return 0;return std::uint8_t(v>=1?255:v*255.f);}
int sdl_type_of(GCController* c){
    // SDL_GameControllerType: 2 Xbox One, 4 PS4, 7 PS5, 5 Switch Pro.
    GCExtendedGamepad* g=c.extendedGamepad;
    if([g isKindOfClass:GCDualSenseGamepad.class])return 7;
    if([g isKindOfClass:GCDualShockGamepad.class])return 4;
    if([g isKindOfClass:GCXboxGamepad.class])return 2;
    NSString* category=c.productCategory.lowercaseString;
    if([category containsString:@"switch"]||[category containsString:@"joy-con"])return 5;
    return 2;
}
}

bool gamepad_read(ps5::PadSample& p,int& sdl_type){
    watch();
    GCController* c;{std::lock_guard lock(g_mutex);c=g_controller;}
    sdl_type=-1;
    GCExtendedGamepad* g=c.extendedGamepad;
    if(!g)return false;
    sdl_type=sdl_type_of(c);
    // Not the focused scene: visionOS sends the presses (and releases) elsewhere,
    // the values here stay frozen. Everything reads released meanwhile.
    if(!g_focused)return true;
    p.left_x=axis(g.leftThumbstick.xAxis.value);p.left_y=axis(-g.leftThumbstick.yAxis.value);   // SDL: y down
    p.right_x=axis(g.rightThumbstick.xAxis.value);p.right_y=axis(-g.rightThumbstick.yAxis.value);
    p.l2=trigger(g.leftTrigger.value);p.r2=trigger(g.rightTrigger.value);
    const struct {GCControllerButtonInput* b;std::uint32_t bit;const char* name;} buttons[]{
        {g.buttonA,Cross,"A"},{g.buttonB,Circle,"B"},{g.buttonX,Square,"X"},{g.buttonY,Triangle,"Y"},
        {g.buttonMenu,Options,"menu"},{g.buttonOptions,Share,"options"},{g.leftShoulder,L1,"L1"},{g.rightShoulder,R1,"R1"},
        {g.dpad.left,Left,"left"},{g.dpad.right,Right,"right"},{g.dpad.up,Up,"up"},{g.dpad.down,Down,"down"},
        {g.leftThumbstickButton,StickL,"L3"},{g.rightThumbstickButton,StickR,"R3"}};
    for(const auto& b:buttons)if(b.b&&b.b.isPressed)p.buttons|=b.bit;
    if(g_trace){   // every 2 s: what is read, what the system calls current, its deliveries
        static auto last_report=std::chrono::steady_clock::now();static std::uint64_t last_changes=0;
        const auto now=std::chrono::steady_clock::now();
        if(now-last_report>=std::chrono::seconds(2)){
            last_report=now;const auto changes=g_changes.load();
            std::fprintf(stderr,"[pad] state: read=%p current=%p controllers=%lu changes+%llu buttons=%x lt=%u rt=%u lx=%u focused=%d\n",
                (__bridge void*)c,(__bridge void*)GCController.current,(unsigned long)GCController.controllers.count,(unsigned long long)(changes-last_changes),
                p.buttons,p.l2,p.r2,p.left_x,int(g_focused.load()));
            last_changes=changes;
        }
    }
    if(g_trace){   // device diagnostics: newly pressed buttons
        static std::uint32_t last=0;const std::uint32_t now=p.buttons;
        for(const auto& b:buttons)if((now&~last)&b.bit)std::fprintf(stderr,"[pad] %s pressed\n",b.name);
        last=now;
    }
    return true;
}
namespace {
// One engine per haptic locality. visionOS can't make an advanced (looping) player on a
// controller's engine ("Couldn't communicate with a helper application", Cocoa 4097, from
// the game thread and the main thread alike; the engine then fails to start with Core
// Haptics -4810), so the motor plays plain players of short continuous bursts: 120 ms at
// the motor's strength every 100 ms (6 ticks), overlapping into a steady rumble.
struct Motor {
    CHHapticEngine* engine=nil;
    float sharpness=0.5f;
    unsigned ticks=0;
    bool started=false,failed=false,logged=false;   // failed: gamepad_rumble rebuilds the engine
    void release(){
        @try{if(engine)[engine stopWithCompletionHandler:nil];}@catch(NSException*){}
        engine=nil;started=false;failed=false;ticks=0;
    }
    bool open(GCController* c,GCHapticsLocality locality,float s){
        engine=[c.haptics createEngineWithLocality:locality];
        if(!engine)return false;
        // The headset once handed back a freed engine (built without ARC: unrecognized
        // selector, the game aborted). Use it only if it answers everything played here.
        for(SEL sel:{@selector(startAndReturnError:),@selector(createPlayerWithPattern:error:),@selector(stopWithCompletionHandler:),
                     @selector(setStoppedHandler:),@selector(setResetHandler:),@selector(setPlaysHapticsOnly:)})
            if(![engine respondsToSelector:sel]){
                if(g_trace)std::fprintf(stderr,"[pad] haptics engine %s lacks %s: no rumble\n",locality.UTF8String,sel_getName(sel));
                engine=nil;return false;
            }
        engine.playsHapticsOnly=YES;
        Motor* self_=this;
        engine.stoppedHandler=^(CHHapticEngineStoppedReason){self_->started=false;};
        engine.resetHandler=^{self_->started=false;};
        sharpness=s;
        return true;
    }
    // Any Objective-C exception switches this motor off for good (logged), never the game.
    void set(float v){
        if(!engine)return;
        @try{play(std::clamp(v,0.0f,1.0f));}
        @catch(NSException* ex){
            if(g_trace)std::fprintf(stderr,"[pad] haptics failed (%s: %s): no rumble\n",ex.name.UTF8String,ex.reason.UTF8String?:"");
            engine=nil;
        }
    }
    void play(float v){
        if(v<0.02f){ticks=0;return;}
        if(ticks++%6u)return;
        NSError* error=nil;
        auto fail=[&](const char* what){
            if(g_trace)std::fprintf(stderr,"[pad] haptics %s: %s (%s %ld)\n",what,error.localizedDescription.UTF8String,error.domain.UTF8String,(long)error.code);
            failed=true;started=false;
        };
        if(!started){if(![engine startAndReturnError:&error])return fail("start");started=true;}
        CHHapticEvent* e=[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:v],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:sharpness]] relativeTime:0 duration:0.12];
        CHHapticPattern* pattern=[[CHHapticPattern alloc] initWithEvents:@[e] parameters:@[] error:&error];
        id<CHHapticPatternPlayer> p=pattern?[engine createPlayerWithPattern:pattern error:&error]:nil;
        if(!p)return fail("player");
        if(![p startAtTime:CHHapticTimeImmediate error:&error])return fail("play");
        if(g_trace&&!logged){logged=true;std::fprintf(stderr,"[pad] haptics playing\n");}
    }
};
GCController* g_rumble_controller=nil;
Motor g_heavy,g_light;   // g_light unused (nil engine) when the controller has one locality
bool g_split=false;
}
void gamepad_rumble(float heavy,float light){
    GCController* c;{std::lock_guard lock(g_mutex);c=g_controller;}
    // Testing (OR2_RUMBLE_TEST=1): a 1 s pulse every 3 s, heavy then light, in or out of a race.
    static const bool test=[]{const char* v=std::getenv("OR2_RUMBLE_TEST");return v&&*v&&*v!='0';}();
    static unsigned ticks=0;++ticks;
    if(test){const unsigned t=ticks%360u;heavy=t<60u?0.6f:0.0f;light=t>=180u&&t<240u?0.6f:0.0f;}
    // A failed engine (the haptic server didn't answer) is rebuilt 2 s later, 5 times at most.
    static unsigned rebuilds=0,rebuild_at=0;
    if((g_heavy.failed||g_light.failed)&&rebuilds<5u&&!rebuild_at){rebuild_at=ticks+120u;g_heavy.release();g_light.release();}
    if(rebuild_at&&ticks>=rebuild_at){rebuild_at=0;++rebuilds;g_rumble_controller=nil;if(g_trace)std::fprintf(stderr,"[pad] haptics: rebuilding the engines (%u)\n",rebuilds);}
    if(rebuild_at)return;
    if(c!=g_rumble_controller){
        g_heavy.release();g_light.release();g_rumble_controller=c;g_split=false;
        if(c&&c.haptics){
            NSSet<GCHapticsLocality>* where=c.haptics.supportedLocalities;
            if(g_trace){std::string all;for(GCHapticsLocality l in where)all+=std::string(all.empty()?"":", ")+l.UTF8String;std::fprintf(stderr,"[pad] haptics localities: %s\n",all.c_str());}
            static const bool single=[]{const char* v=std::getenv("OR2_RUMBLE_SINGLE");return v&&*v&&*v!='0';}();
            g_split=!single&&[where containsObject:GCHapticsLocalityLeftHandle]&&[where containsObject:GCHapticsLocalityRightHandle];
            bool ok=false;
            @try{
                ok=g_split?g_heavy.open(c,GCHapticsLocalityLeftHandle,0.2f)&&g_light.open(c,GCHapticsLocalityRightHandle,0.7f)
                          :g_heavy.open(c,GCHapticsLocalityDefault,0.4f);
            }@catch(NSException* ex){
                if(g_trace)std::fprintf(stderr,"[pad] haptics failed (%s: %s)\n",ex.name.UTF8String,ex.reason.UTF8String?:"");
            }
            if(!ok){g_heavy.release();g_light.release();}
            if(g_trace)std::fprintf(stderr,"[pad] haptics: %s\n",!ok?"no engine":g_split?"left / right handles":"one motor");
        }else if(c&&g_trace)std::fprintf(stderr,"[pad] haptics: the controller has none\n");
    }
    if(!g_focused)heavy=light=0.0f;
    if(g_split){g_heavy.set(heavy);g_light.set(light);}
    else g_heavy.set(std::max(heavy,light));
}
std::string gamepad_names(){watch();std::lock_guard lock(g_mutex);return g_names;}
}

extern "C" void or2_vision_gamepad_reclaim(void){
    outrun::vision::watch();outrun::vision::pick();   // main thread (the tap)
}
extern "C" void or2_vision_set_focused(bool focused){
    if(outrun::vision::g_focused.exchange(focused)!=focused&&outrun::vision::g_trace)
        std::fprintf(stderr,"[pad] input %s\n",focused?"focused":"not focused: all released");
}
