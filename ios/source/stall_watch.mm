// Stall watch (touch diagnostics, touch.log): when the game thread stops taking pad
// samples for a second, a watcher thread logs where that thread is (its call stack,
// as image + offset; symbolise the app's frames with atos on the build's binary),
// again at 5 s and every 30 s while it lasts. Also logs audio session interruptions
// and the app's active state changes, which came with the stalls (2026-12-01).
#include "touch_controls.hpp"
#include "ios_screens.hpp"
#include <pthread.h>
#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>
#import <UIKit/UIKit.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mach/mach.h>
#include <thread>
namespace outrun::ios::touch {
namespace {
std::atomic<std::int64_t> last_sample_ms{0};
std::atomic<std::uint32_t> game_thread{0};
std::int64_t now_ms(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
constexpr std::uintptr_t kAddrMask=0x0000000FFFFFFFFFull;   // strips pointer authentication bits

// Reads one word of this process's memory without faulting on a bad frame pointer.
bool read_word(std::uintptr_t at,std::uintptr_t& out){
    vm_size_t got=0;
    return vm_read_overwrite(mach_task_self(),at,sizeof(out),reinterpret_cast<vm_address_t>(&out),&got)==KERN_SUCCESS&&got==sizeof(out);
}
// The thread's return addresses. No allocation while it is suspended (it may hold the malloc lock).
int capture(thread_act_t t,std::uintptr_t* pcs,int max){
    if(thread_suspend(t)!=KERN_SUCCESS)return 0;
    int n=0;
#if defined(__arm64__)
    arm_thread_state64_t st{};mach_msg_type_number_t count=ARM_THREAD_STATE64_COUNT;
    if(thread_get_state(t,ARM_THREAD_STATE64,reinterpret_cast<thread_state_t>(&st),&count)==KERN_SUCCESS){
        pcs[n++]=std::uintptr_t(arm_thread_state64_get_pc(st))&kAddrMask;
        if(n<max)pcs[n++]=std::uintptr_t(arm_thread_state64_get_lr(st))&kAddrMask;
        std::uintptr_t fp=std::uintptr_t(arm_thread_state64_get_fp(st));
        while(fp&&!(fp&7u)&&n<max){
            std::uintptr_t next=0,ret=0;
            if(!read_word(fp,next)||!read_word(fp+8,ret))break;
            ret&=kAddrMask;if(!ret)break;
            pcs[n++]=ret;
            if(next<=fp)break;
            fp=next;
        }
    }
#endif
    thread_resume(t);
    return n;
}
void log_stack(const char* why,std::int64_t stalled){
    const thread_act_t t=game_thread.load();
    if(!t)return;
    std::uintptr_t pcs[64];const int n=capture(t,pcs,64);
    tlog("[stall] game thread %s: no pad sample for %lld ms, %d frames\n",why,(long long)stalled,n);
    for(int i=0;i<n;++i){
        Dl_info info{};
        if(dladdr(reinterpret_cast<void*>(pcs[i]),&info)&&info.dli_fname){
            const char* name=std::strrchr(info.dli_fname,'/');name=name?name+1:info.dli_fname;
            tlog("[stall]   %2d %s+0x%lx %s\n",i,name,(unsigned long)(pcs[i]-std::uintptr_t(info.dli_fbase)),info.dli_sname?info.dli_sname:"?");
        }else tlog("[stall]   %2d 0x%lx\n",i,(unsigned long)pcs[i]);
    }
}
void watch(){
    std::int64_t logged_at=0;   // stall length when last logged (0: none this stall)
    for(;;){
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const std::int64_t last=last_sample_ms.load();
        if(!last)continue;
        const std::int64_t stalled=now_ms()-last;
        if(stalled<1000||outrun::ios::in_background()){logged_at=0;continue;}
        if(!logged_at||(logged_at<5000&&stalled>=5000)||stalled-logged_at>=30000){
            log_stack(logged_at?"still stalled":"stalled",stalled);
            logged_at=stalled;
        }
    }
}
void observe(){
    NSNotificationCenter* c=[NSNotificationCenter defaultCenter];
    [c addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:nil usingBlock:^(NSNotification* n){
        const NSUInteger type=[n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
        NSNumber* reason=n.userInfo[AVAudioSessionInterruptionReasonKey];
        tlog("[stall] audio session interruption %s (reason %ld)\n",type==AVAudioSessionInterruptionTypeBegan?"began":"ended",reason?(long)reason.integerValue:-1L);
    }];
    [c addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:nil usingBlock:^(NSNotification* n){
        tlog("[stall] audio route change (reason %ld)\n",(long)[n.userInfo[AVAudioSessionRouteChangeReasonKey] integerValue]);
    }];
    [c addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:nil usingBlock:^(NSNotification*){
        tlog("[stall] audio media services reset\n");
    }];
    [c addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){tlog("[stall] app resign active (notification)\n");}];
    [c addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){tlog("[stall] app became active (notification)\n");}];
    [c addObserverForName:UIApplicationDidReceiveMemoryWarningNotification object:nil queue:nil usingBlock:^(NSNotification*){tlog("[stall] memory warning\n");}];
}
}

void stall_watch_sample(){
    if(!game_thread.load()){
        game_thread.store(mach_thread_self());
        Dl_info info{};dladdr(reinterpret_cast<void*>(&stall_watch_sample),&info);
        tlog("[stall] watching the game thread (%s, app image at 0x%lx)\n",
            pthread_main_np()?"main thread":"not the main thread",(unsigned long)std::uintptr_t(info.dli_fbase));
        dispatch_async(dispatch_get_main_queue(),^{observe();});
        std::thread(watch).detach();
    }
    last_sample_ms.store(now_ms());
}
}
