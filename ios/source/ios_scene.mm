// iOS 27 SDK: applications must use the UIScene life cycle (Info.plist
// UIApplicationSceneManifest), which SDL2 predates. SDL creates its UIWindows
// with initWithFrame: (no scene), and such windows are never shown: each one
// is moved into the application's window scene when SDL shows it. SDL's
// background / foreground events need nothing here: SDL follows the
// UIApplication notifications, which iOS still posts in the scene life cycle.
#include "ios_screens.hpp"
#include <SDL.h>
#include <SDL_syswm.h>
#import <UIKit/UIKit.h>
#include <objc/runtime.h>
#include <cstdlib>
#include <cstring>
namespace outrun::ios {
namespace {
UIWindowScene* window_scene(){
    for(UIScene* scene in UIApplication.sharedApplication.connectedScenes)
        if([scene isKindOfClass:[UIWindowScene class]])return (UIWindowScene*)scene;
    return nil;
}
// SDL defers the system gestures on every edge of a full-screen window. On an iPhone
// with a Dynamic Island (iOS 27) a deferred touch could make iOS hold every later touch
// (a swipe from the island's edge into the joystick, or taps on the face buttons near
// the home bar): the game got them in one burst seconds later, or when the app went
// inactive, so the touch controls froze (user, iPhone, 2026-12-01). Deferring only the
// top and bottom edges still froze; deferring none fixed it (user-tested). So no edge is
// deferred: a single swipe reaches Control Center / home. OR2_IOS_DEFER_EDGES=all|topbottom
// brings deferral back (testing).
UIRectEdge deferred_edges(id,SEL){
    static const UIRectEdge edges=[]()->UIRectEdge{
        const char* v=std::getenv("OR2_IOS_DEFER_EDGES");
        if(v&&!std::strcmp(v,"all"))return UIRectEdgeAll;
        if(v&&!std::strcmp(v,"topbottom"))return UIRectEdge(UIRectEdgeTop|UIRectEdgeBottom);
        return UIRectEdgeNone;
    }();
    return edges;
}
void set_deferred_edges(UIWindow* ui){
    UIViewController* vc=ui.rootViewController;
    if(!vc)return;
    const SEL sel=@selector(preferredScreenEdgesDeferringSystemGestures);
    const Method m=class_getInstanceMethod([vc class],sel);
    if(!m)return;
    if(!class_addMethod([vc class],sel,(IMP)deferred_edges,method_getTypeEncoding(m)))
        method_setImplementation(m,(IMP)deferred_edges);
    [vc setNeedsUpdateOfScreenEdgesDeferringSystemGestures];
}
}
bool wait_for_scene(){
    // The scene connects while the run loop turns after launch (SDL may start
    // the game first): up to 5 seconds.
    for(int i=0;i<500&&!window_scene();++i)CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.01,false);
    return window_scene()!=nil;
}
void attach_window(SDL_Window* window){
    if(!window)return;
    SDL_SysWMinfo info;SDL_VERSION(&info.version);
    if(!SDL_GetWindowWMInfo(window,&info)||info.subsystem!=SDL_SYSWM_UIKIT)return;
    UIWindow* ui=info.info.uikit.window;
    UIWindowScene* scene=window_scene();
    if(ui)set_deferred_edges(ui);
    if(!ui||!scene||ui.windowScene==scene)return;
    ui.windowScene=scene;
    if(!ui.hidden)[ui makeKeyAndVisible];
}
}
