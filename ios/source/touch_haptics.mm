// Touch play's haptics (iPhone; iPads have no Taptic Engine, so nothing there):
// the game's vibration (pc_vibration.hpp) as one looping continuous Core Haptics
// event whose intensity / sharpness follow the two motors, and a light tick when a
// touch control is pressed.
#include "touch_controls.hpp"
#import <Foundation/Foundation.h>
#import <CoreHaptics/CoreHaptics.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
namespace outrun::ios::touch {
namespace {
CHHapticEngine* engine=nil;
id<CHHapticAdvancedPatternPlayer> rumble=nil;
CHHapticPattern* tick=nil;
bool supported=false,checked=false,running=false,playing=false;
float sent_intensity=-1.0f,sent_sharpness=-2.0f;
bool trace(){static const bool on=[]{const char* v=std::getenv("OR2_TRACE");return v&&*v&&*v!='0';}();return on;}
void drop(){rumble=nil;running=false;playing=false;sent_intensity=-1.0f;sent_sharpness=-2.0f;}
bool ready(){
    if(!checked){
        checked=true;
        supported=CHHapticEngine.capabilitiesForHardware.supportsHaptics;
        if(trace())std::fprintf(stderr,"[touch] haptics %s\n",supported?"supported":"not supported (no Taptic Engine)");
    }
    if(!supported)return false;
    NSError* error=nil;
    if(!engine){
        engine=[[CHHapticEngine alloc] initAndReturnError:&error];
        if(!engine){if(trace())std::fprintf(stderr,"[touch] haptic engine: %s\n",error.localizedDescription.UTF8String);supported=false;return false;}
        engine.playsHapticsOnly=YES;
        engine.autoShutdownEnabled=NO;
        // The system stops the engine in the background and may reset it: start again on the next use.
        engine.stoppedHandler=^(CHHapticEngineStoppedReason r){tlog("[touch] haptic engine stopped (reason %ld)\n",(long)r);drop();};
        engine.resetHandler=^{tlog("[touch] haptic engine reset\n");drop();};
        CHHapticEvent* e=[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticTransient parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:0.45f],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.6f]] relativeTime:0];
        tick=[[CHHapticPattern alloc] initWithEvents:@[e] parameters:@[] error:&error];
    }
    if(!running){
        const auto t0=std::chrono::steady_clock::now();
        const bool ok=[engine startAndReturnError:&error];
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
        tlog("[touch] haptic engine start %s in %.1f ms\n",ok?"ok":"failed",ms);
        if(!ok){if(trace())std::fprintf(stderr,"[touch] haptic start: %s\n",error.localizedDescription.UTF8String);return false;}
        running=true;
    }
    if(!rumble){
        CHHapticEvent* e=[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1.0f],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.5f]] relativeTime:0 duration:1.0];
        CHHapticPattern* p=[[CHHapticPattern alloc] initWithEvents:@[e] parameters:@[] error:&error];
        rumble=p?[engine createAdvancedPlayerWithPattern:p error:&error]:nil;
        if(!rumble){if(trace())std::fprintf(stderr,"[touch] haptic player: %s\n",error.localizedDescription.UTF8String);return false;}
        rumble.loopEnabled=YES;rumble.loopEnd=1.0;
    }
    return true;
}
}

void haptics_rumble(float heavy,float light){
    heavy=std::clamp(heavy,0.0f,1.0f);light=std::clamp(light,0.0f,1.0f);
    const float intensity=std::max(heavy,light);
    if(intensity<0.02f){
        if(playing&&rumble){[rumble stopAtTime:CHHapticTimeImmediate error:nil];playing=false;}
        return;
    }
    if(!ready())return;
    // Heavy motor (impacts): dull; light motor (road): crisper.
    const float sharpness=heavy>=light?-0.3f:0.1f;
    NSError* error=nil;
    if(std::fabs(intensity-sent_intensity)>0.01f||sharpness!=sent_sharpness||!playing){
        [rumble sendParameters:@[
            [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:intensity relativeTime:0],
            [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticSharpnessControl value:sharpness relativeTime:0]]
            atTime:CHHapticTimeImmediate error:&error];
        sent_intensity=intensity;sent_sharpness=sharpness;
    }
    if(!playing){
        if([rumble startAtTime:CHHapticTimeImmediate error:&error])playing=true;
        else{if(trace())std::fprintf(stderr,"[touch] haptic rumble: %s\n",error.localizedDescription.UTF8String);drop();}
    }
}

void haptics_tick(){
    if(!ready()||!tick)return;
    NSError* error=nil;
    id<CHHapticPatternPlayer> p=[engine createPlayerWithPattern:tick error:&error];
    [p startAtTime:CHHapticTimeImmediate error:&error];
}
}
