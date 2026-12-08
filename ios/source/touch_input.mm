// Touch input for the touch controls, straight from UIKit (touch_controls.hpp).
//
// The controls first read SDL's finger state once per pad sample. Two failures
// came from that (touch.log, 2026-12-01..08):
//  - iOS reuses UITouch objects, and SDL names a finger by the UITouch's address.
//    A thumb lifted and another pressed between two samples looked like one finger
//    that moved: the gas press kept the steering arrow it inherited (5 s held).
//  - Sessions where SDL reported no more fingers after the first presses while the
//    game kept running.
// So every touch event the app's windows receive (-[UIWindow sendEvent:], before
// any view or gesture recognizer) is queued here in order, each touch with its own
// serial number from its began phase to its end. A touch the event no longer
// carries, and every touch when the app resigns active, ends as cancelled.
#include "touch_controls.hpp"
#import <UIKit/UIKit.h>
#include <objc/runtime.h>
#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>
namespace outrun::ios::touch {
namespace {
std::mutex m;
std::vector<TouchEvent> queue;
std::unordered_map<const void*,std::uint64_t> live;   // UITouch -> serial, while it lasts
std::uint64_t next_serial=1;
bool installed=false;
IMP original_send=nullptr;

void push(std::uint64_t serial,TouchPhase phase,float x,float y){
    if(queue.size()<4096)queue.push_back(TouchEvent{serial,phase,x,y});
}
void cancel_all(const char* why){
    std::lock_guard lock(m);
    if(live.empty())return;
    tlog("[touch] %zu touches cancelled (%s)\n",live.size(),why);
    for(const auto& [touch,serial]:live)push(serial,TouchPhase::Cancelled,0,0);
    live.clear();
}
void take(UIEvent* event){
    if(event.type!=UIEventTypeTouches)return;
    NSSet<UITouch*>* all=event.allTouches;
    std::lock_guard lock(m);
    std::vector<const void*> present;present.reserve(all.count);
    for(UITouch* t in all){
        if(t.type==UITouchTypeIndirectPointer)continue;   // a mouse / trackpad pointer: not a finger
        const void* key=(__bridge const void*)t;
        UIWindow* w=t.window;
        const CGSize size=w?w.bounds.size:CGSizeZero;
        const CGPoint p=w?[t locationInView:w]:CGPointZero;
        const float x=size.width>0?float(p.x/size.width):0.f,y=size.height>0?float(p.y/size.height):0.f;
        const UITouchPhase phase=t.phase;
        auto it=live.find(key);
        if(phase==UITouchPhaseBegan){
            // A reused UITouch that never ended: end the old touch first.
            if(it!=live.end()){push(it->second,TouchPhase::Cancelled,x,y);live.erase(it);}
            const std::uint64_t serial=next_serial++;
            live.emplace(key,serial);push(serial,TouchPhase::Began,x,y);
            present.push_back(key);
        }else if(phase==UITouchPhaseEnded||phase==UITouchPhaseCancelled){
            if(it!=live.end()){push(it->second,phase==UITouchPhaseEnded?TouchPhase::Ended:TouchPhase::Cancelled,x,y);live.erase(it);}
        }else{
            if(it==live.end()){   // we missed its start (it began before the controls existed)
                const std::uint64_t serial=next_serial++;
                it=live.emplace(key,serial).first;push(serial,TouchPhase::Began,x,y);
            }else if(phase==UITouchPhaseMoved)push(it->second,TouchPhase::Moved,x,y);
            present.push_back(key);
        }
    }
    // Touches this event no longer carries are gone (an end we never saw).
    for(auto it=live.begin();it!=live.end();){
        if(std::find(present.begin(),present.end(),it->first)==present.end()){
            tlog("[touch] touch %llu vanished without an end\n",(unsigned long long)it->second);
            push(it->second,TouchPhase::Cancelled,0,0);it=live.erase(it);
        }else ++it;
    }
}
void send_event(UIWindow* self,SEL sel,UIEvent* event){
    take(event);
    reinterpret_cast<void(*)(UIWindow*,SEL,UIEvent*)>(original_send)(self,sel,event);
}
}

void input_install(){
    if(installed)return;
    installed=true;
    const Method method=class_getInstanceMethod([UIWindow class],@selector(sendEvent:));
    if(!method){tlog("[touch] UIWindow sendEvent: not found: touch input from SDL\n");installed=false;return;}
    original_send=method_setImplementation(method,(IMP)send_event);
    NSNotificationCenter* c=[NSNotificationCenter defaultCenter];
    [c addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){cancel_all("app resigned active");}];
    [c addObserverForName:UIApplicationDidEnterBackgroundNotification object:nil queue:nil usingBlock:^(NSNotification*){cancel_all("app in background");}];
    tlog("[touch] reading touches from UIKit\n");
}
bool input_installed(){return installed;}
void input_drain(std::vector<TouchEvent>& out){
    out.clear();
    std::lock_guard lock(m);
    out.swap(queue);
}
std::size_t input_live(){std::lock_guard lock(m);return live.size();}
}
