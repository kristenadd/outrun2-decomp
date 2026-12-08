// iPhone / iPad touch controls (touch_controls.hpp). Port-only.
//
// Positions are in "screen heights": y runs 0..1 down the screen and x 0..aspect,
// so the controls keep their size and shape on every screen. The art is drawn
// here from distance functions into textures at the size it is shown, once per
// screen size (no image files).
#include "touch_controls.hpp"
#include "driving/pc_vibration.hpp"   // g_vibration_strength
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <functional>
#include <vector>

namespace outrun::ios::touch {
namespace {
using namespace outrun::ps5;

enum Id : int {SteerL,SteerR,Gas,Brake,View,ShiftDown,ShiftUp,Pause,BCross,BCircle,BSquare,BTriangle,BR2,Stick,Knob,IdCount};
enum class Layout {None,Race,Menu};
enum class Target {None,Steer,Pedals,Button,Gesture,Stick};
struct Widget {float cx{},cy{},w{},h{};bool round{},shown{};};
struct Finger {
    std::uint64_t id{};                  // touch_input.mm's serial: one per touch, never reused
    float x0{},y0{},x{},y{},ax{},ay{};   // start, now, swipe anchor
    Uint32 t0{};Target target{Target::None};int button{-1};bool moved{},long_logged{};
};

// Tuning, in screen heights.
constexpr float TapSlop=0.035f;      // a tap moves less than this
constexpr Uint32 TapMs=400;          // and is shorter than this
constexpr float SwipeStep=0.08f;     // a swipe (and each repeat of a long drag)
constexpr float RaceAlphaCountdown=0.9f,RaceAlphaRacing=0.35f,MenuAlpha=0.45f;
constexpr unsigned FadeTicks=30;     // countdown -> racing opacity, after GO
// Menu joystick: a direction once the knob is this far out (of the base's radius), then
// repeats while held, like a held D-pad (first repeat after StickDelay samples).
constexpr float StickDeadzone=0.35f,StickTravel=0.55f;
constexpr unsigned StickDelay=24,StickRepeat=8,PressTicks=3;

struct State {
    bool controller{},loading{};
    std::uint32_t mode{},race_frames{};unsigned since_go{};
    float aspect{0};                 // screen width / height (0: not known yet)
    Insets insets;unsigned insets_age{~0u};
    Layout layout{Layout::None};
    std::array<Widget,IdCount> w{};
    float steer_split{},steer_right{},pedal_split{},pedal_left{},zone_top{};
    std::vector<Finger> fingers;
    std::array<bool,IdCount> pressed{};
    std::deque<std::uint32_t> queue;unsigned phase{};   // taps / swipes: 3 samples on, 2 off
    float knob_dx{},knob_dy{};                          // menu joystick knob, from the base's centre
    std::uint32_t stick_dir{};unsigned stick_ticks{};
    // Art, drawn for one renderer and screen height.
    std::array<SDL_Texture*,IdCount> tex{};SDL_Renderer* tex_renderer{};int tex_height{};
} s;

bool trace(){static const bool on=std::getenv("OR2_TRACE")!=nullptr;return on;}
// Touch diagnostics: on stderr under OR2_TRACE, and always to <home>/Library/Caches/touch.log
// (about 512 KB, the previous one kept as touch.old.log), so an intermittent problem met in
// ordinary play can be read afterwards (xcrun devicectl device copy from --domain-type
// appDataContainer). Each line starts with SDL's milliseconds since launch.
}
void tlog(const char* fmt,...){
    char line[512];
    va_list a;va_start(a,fmt);std::vsnprintf(line,sizeof line,fmt,a);va_end(a);
    if(trace())std::fputs(line,stderr);
    static std::mutex m;std::lock_guard lock(m);   // the haptic engine's handlers log from other threads
    static std::FILE* f=nullptr;static long size=0;static std::string path,old;
    if(path.empty()){const char* h=std::getenv("HOME");if(!h)return;path=std::string(h)+"/Library/Caches/touch.log";old=std::string(h)+"/Library/Caches/touch.old.log";}
    if(f&&size>512*1024){std::fclose(f);f=nullptr;std::rename(path.c_str(),old.c_str());}
    if(!f){f=std::fopen(path.c_str(),"a");if(!f)return;std::fseek(f,0,SEEK_END);size=std::ftell(f);
        size+=std::fprintf(f,"---- %u launch or reopen\n",unsigned(SDL_GetTicks()));}
    size+=std::fprintf(f,"%u %s",unsigned(SDL_GetTicks()),line);
    std::fflush(f);
}
namespace {

Layout layout_for(std::uint32_t mode){
    // START (13) is the 3-2-1 countdown (the car can rev); the race (16) starts at GO.
    if(mode==13u&&s.loading)return Layout::None;   // START's loading picture
    if(mode==13u||mode==16u)return Layout::Race;
    return Layout::Menu;
}

float screen_aspect(){
    if(s.aspect>0)return s.aspect;
    SDL_DisplayMode m{};
    if(SDL_GetCurrentDisplayMode(0,&m)==0&&m.w>0&&m.h>0)return float(std::max(m.w,m.h))/float(std::min(m.w,m.h));
    return 16.f/9.f;
}

void build_layout(){
    for(auto& w:s.w)w=Widget{};
    const float A=screen_aspect();
    if(s.insets_age>=120u){s.insets=safe_area();s.insets_age=0;}   // about every 2 s
    ++s.insets_age;
    const float left=s.insets.left*A+0.03f,right=A-s.insets.right*A-0.03f;
    const float top=s.insets.top+0.03f,bottom=1.f-s.insets.bottom-0.02f;
    auto put=[](Id id,float cx,float cy,float w,float h,bool round){s.w[id]={cx,cy,w,h,round,true};};
    if(s.layout==Layout::Race){
        put(SteerL,left+0.13f,0.64f,0.17f,0.25f,false);
        put(SteerR,left+0.40f,0.64f,0.17f,0.25f,false);
        put(View,left+0.07f,bottom-0.07f,0.11f,0.11f,true);
        put(Gas,right-0.08f,bottom-0.05f-0.19f,0.14f,0.38f,false);
        put(Brake,right-0.30f,bottom-0.05f-0.11f,0.22f,0.22f,false);
        put(ShiftDown,right-0.30f-0.065f,bottom-0.27f-0.09f,0.11f,0.11f,true);
        put(ShiftUp,right-0.30f+0.065f,bottom-0.27f-0.09f,0.11f,0.11f,true);
        put(Pause,right-0.06f,top+0.06f,0.10f,0.10f,true);
        s.steer_split=(s.w[SteerL].cx+s.w[SteerR].cx)*0.5f;
        s.steer_right=left+0.62f;
        s.pedal_split=right-0.17f;
        s.pedal_left=right-0.30f-0.17f;
        s.zone_top=0.30f;
    }else if(s.layout==Layout::Menu){
        // Joystick (left) for the D-pad; face buttons as a diamond (right), as on the pad.
        put(Stick,left+0.17f,bottom-0.17f,0.30f,0.30f,true);
        put(Knob,s.w[Stick].cx+s.knob_dx,s.w[Stick].cy+s.knob_dy,0.13f,0.13f,true);
        const float cx=right-0.17f,cy=bottom-0.17f,d=0.11f,size=0.105f;
        put(BTriangle,cx,cy-d,size,size,true);
        put(BCircle,cx+d,cy,size,size,true);
        put(BSquare,cx-d,cy,size,size,true);
        put(BCross,cx,cy+d,size,size,true);
        put(BR2,cx+0.07f,cy-d-0.14f,0.08f,0.08f,true);   // small, above the diamond, to its right (change class, original BGM, reverse)
    }
}

int hit_button(float x,float y){
    // Buttons only (the steering arrows and pedals are zones).
    for(int id:{View,ShiftDown,ShiftUp,Pause,BCross,BCircle,BSquare,BTriangle,BR2}){
        const auto& w=s.w[id];
        if(w.shown&&std::hypot(x-w.cx,y-w.cy)<=w.w*0.62f)return id;
    }
    return -1;
}

void classify(Finger& f){
    f.target=Target::None;f.button=-1;
    if(s.layout==Layout::None)return;
    if(const int b=hit_button(f.x,f.y);b>=0){f.target=Target::Button;f.button=b;return;}
    if(const auto& st=s.w[Stick];st.shown&&std::hypot(f.x-st.cx,f.y-st.cy)<=st.w*0.75f){f.target=Target::Stick;return;}
    if(s.layout==Layout::Race){
        if(f.y>=s.zone_top&&f.x<=s.steer_right)f.target=Target::Steer;
        else if(f.y>=s.zone_top&&f.x>=s.pedal_left)f.target=Target::Pedals;
    }else f.target=Target::Gesture;
}

void press(std::uint32_t bits){if(s.queue.size()<3u)s.queue.push_back(bits);}
// A light haptic tick (touch_haptics.mm), off with vibration=0.
void tick(){
    if(outrun::driving::g_vibration_strength<=0)return;
    const Uint64 t=SDL_GetPerformanceCounter();
    haptics_tick();
    const double ms=double(SDL_GetPerformanceCounter()-t)*1000.0/double(SDL_GetPerformanceFrequency());
    if(ms>8.0)tlog("[touch] haptic tick took %.1f ms\n",ms);
}
const char* target_name(const Finger& f){
    switch(f.target){case Target::Steer:return "steer";case Target::Pedals:return "pedals";case Target::Button:return "button";
        case Target::Gesture:return "gesture";case Target::Stick:return "stick";default:return "none";}
}

void gesture_move(Finger& f){
    if(std::hypot(f.x-f.x0,f.y-f.y0)>TapSlop)f.moved=true;
    const float dx=f.x-f.ax,dy=f.y-f.ay;
    if(std::max(std::fabs(dx),std::fabs(dy))<SwipeStep)return;
    const std::uint32_t dir=std::fabs(dx)>=std::fabs(dy)?(dx<0?Left:Right):(dy<0?Up:Down);
    press(dir);tick();f.ax=f.x;f.ay=f.y;
    tlog("[touch] swipe %s\n",dir==Left?"left":dir==Right?"right":dir==Up?"up":"down");
}

// ---- art ----------------------------------------------------------------
float clamp01(float v){return std::clamp(v,0.f,1.f);}
float seg(float px,float py,float ax,float ay,float bx,float by){
    const float pax=px-ax,pay=py-ay,bax=bx-ax,bay=by-ay;
    const float h=clamp01((pax*bax+pay*bay)/(bax*bax+bay*bay));
    return std::hypot(pax-bax*h,pay-bay*h);
}
float circle(float px,float py,float cx,float cy,float r){return std::hypot(px-cx,py-cy)-r;}
float box(float px,float py,float cx,float cy,float hx,float hy,float rad){
    const float qx=std::fabs(px-cx)-hx+rad,qy=std::fabs(py-cy)-hy+rad;
    return std::hypot(std::max(qx,0.f),std::max(qy,0.f))+std::min(std::max(qx,qy),0.f)-rad;
}
struct P {float x,y;};
float poly(float px,float py,std::initializer_list<P> pts){
    const std::vector<P> v(pts);const std::size_t n=v.size();
    float d=(px-v[0].x)*(px-v[0].x)+(py-v[0].y)*(py-v[0].y),sign=1;
    for(std::size_t i=0,j=n-1;i<n;j=i,++i){
        const float ex=v[j].x-v[i].x,ey=v[j].y-v[i].y,wx=px-v[i].x,wy=py-v[i].y;
        const float h=clamp01((wx*ex+wy*ey)/(ex*ex+ey*ey));
        const float bx=wx-ex*h,by=wy-ey*h;d=std::min(d,bx*bx+by*by);
        const bool c1=py>=v[i].y,c2=py<v[j].y,c3=ex*wy>ey*wx;
        if((c1&&c2&&c3)||(!c1&&!c2&&!c3))sign=-sign;
    }
    return sign*std::sqrt(d);
}
// An arc of radius r from angle a0 to a1 (degrees, y down: -90 is the top).
float arc(float px,float py,float cx,float cy,float r,float a0,float a1){
    const float ang=std::atan2(py-cy,px-cx)*57.29578f;
    if(ang>=a0&&ang<=a1)return std::fabs(std::hypot(px-cx,py-cy)-r);
    auto end=[&](float a){const float t=a/57.29578f;return std::hypot(px-cx-r*std::cos(t),py-cy-r*std::sin(t));};
    return std::min(end(a0),end(a1));
}
using Sdf=std::function<float(float,float)>;

// White glyph with a dark edge, over an optional dark fill: readable on the
// sky and on the road. Coordinates: y -1..1 over the height, x scaled alike.
SDL_Texture* render(SDL_Renderer* r,int tw,int th,const Sdf& fill,const Sdf& glyph){
    tw=std::max(tw,8);th=std::max(th,8);
    std::vector<std::uint8_t> px(std::size_t(tw)*th*4);
    const float a=float(tw)/float(th),pixel=2.f/float(th);
    auto cov=[&](float d){return clamp01(0.5f-d/pixel);};
    for(int y=0;y<th;++y)for(int x=0;x<tw;++x){
        const float fx=((x+0.5f)/tw*2.f-1.f)*a,fy=(y+0.5f)/th*2.f-1.f;
        const float g=glyph(fx,fy);
        const float cg=cov(g),cs=cov(g-0.07f)*0.55f,cf=fill?cov(fill(fx,fy))*0.38f:0.f;
        const float dark=cs+cf*(1.f-cs);
        const float alpha=cg+dark*(1.f-cg);
        const float white=alpha>0?cg/alpha:0.f;
        auto* o=&px[(std::size_t(y)*tw+x)*4];
        o[0]=o[1]=o[2]=std::uint8_t(white*255.f+0.5f);o[3]=std::uint8_t(alpha*255.f+0.5f);
    }
    SDL_Texture* t=SDL_CreateTexture(r,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STATIC,tw,th);
    if(!t)return nullptr;
    SDL_UpdateTexture(t,nullptr,px.data(),tw*4);
    SDL_SetTextureBlendMode(t,SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t,SDL_ScaleModeLinear);
    return t;
}

Sdf ring_with(Sdf symbol){
    return [symbol](float x,float y){return std::min(std::fabs(circle(x,y,0,0,0.86f))-0.04f,symbol(x,y));};
}
const Sdf disc=[](float x,float y){return circle(x,y,0,0,0.92f);};

SDL_Texture* make_art(SDL_Renderer* r,Id id,int tw,int th){
    auto chevron=[](float dir){return [dir](float x,float y){x*=dir;
        return std::min(seg(x,y,0.32f,-0.72f,-0.30f,0.f),seg(x,y,-0.30f,0.f,0.32f,0.72f))-0.15f;};};
    switch(id){
    case SteerL:return render(r,tw,th,nullptr,chevron(1.f));
    case SteerR:return render(r,tw,th,nullptr,chevron(-1.f));
    case Gas:return render(r,tw,th,[](float x,float y){return box(x,y,0,0,0.30f,0.92f,0.14f);},[](float x,float y){
        float d=std::fabs(box(x,y,0,0,0.27f,0.88f,0.12f))-0.035f;
        for(int i=0;i<7;++i){const float sy=-0.66f+0.22f*i;d=std::min(d,seg(x,y,-0.14f,sy,0.14f,sy)-0.05f);}
        return d;});
    case Brake:return render(r,tw,th,[](float x,float y){return box(x,y,0,0,0.90f,0.90f,0.18f);},[](float x,float y){
        float d=std::fabs(box(x,y,0,0,0.86f,0.86f,0.16f))-0.04f;
        for(int i=0;i<4;++i){const float sy=-0.48f+0.32f*i;d=std::min(d,seg(x,y,-0.55f,sy,0.55f,sy)-0.07f);}
        return d;});
    case View:return render(r,tw,th,disc,ring_with([](float x,float y){
        return std::min(box(x,y,-0.17f,0.f,0.30f,0.24f,0.06f),poly(x,y,{{0.08f,0.f},{0.45f,-0.24f},{0.45f,0.24f}}));}));
    case ShiftUp:return render(r,tw,th,disc,ring_with([](float x,float y){return poly(x,y,{{0.f,-0.40f},{0.40f,0.28f},{-0.40f,0.28f}});}));
    case ShiftDown:return render(r,tw,th,disc,ring_with([](float x,float y){return poly(x,y,{{-0.40f,-0.28f},{0.40f,-0.28f},{0.f,0.40f}});}));
    case Pause:return render(r,tw,th,disc,ring_with([](float x,float y){
        return std::min(box(x,y,-0.16f,0,0.08f,0.34f,0.03f),box(x,y,0.16f,0,0.08f,0.34f,0.03f));}));
    case BCross:return render(r,tw,th,disc,ring_with([](float x,float y){
        return std::min(seg(x,y,-0.34f,-0.34f,0.34f,0.34f),seg(x,y,-0.34f,0.34f,0.34f,-0.34f))-0.07f;}));
    case BCircle:return render(r,tw,th,disc,ring_with([](float x,float y){return std::fabs(circle(x,y,0,0,0.36f))-0.07f;}));
    case BSquare:return render(r,tw,th,disc,ring_with([](float x,float y){return std::fabs(box(x,y,0,0,0.32f,0.32f,0.04f))-0.065f;}));
    case BTriangle:return render(r,tw,th,disc,ring_with([](float x,float y){
        return std::fabs(poly(x,y,{{0.f,-0.40f},{0.42f,0.32f},{-0.42f,0.32f}}))-0.065f;}));
    case BR2:return render(r,tw,th,disc,ring_with([](float x,float y){
        float d=seg(x,y,-0.45f,-0.38f,-0.45f,0.38f);                       // R
        d=std::min(d,seg(x,y,-0.45f,-0.38f,-0.27f,-0.38f));
        d=std::min(d,arc(x,y,-0.27f,-0.19f,0.19f,-90.f,90.f));
        d=std::min(d,seg(x,y,-0.45f,0.f,-0.27f,0.f));
        d=std::min(d,seg(x,y,-0.32f,0.f,-0.08f,0.38f));
        d=std::min(d,arc(x,y,0.28f,-0.17f,0.19f,-180.f,40.f));            // 2
        d=std::min(d,seg(x,y,0.4256f,-0.0479f,0.08f,0.38f));
        d=std::min(d,seg(x,y,0.08f,0.38f,0.48f,0.38f));
        return d-0.05f;}));
    case Stick:return render(r,tw,th,[](float x,float y){return circle(x,y,0,0,0.95f);},[](float x,float y){
        float d=std::fabs(circle(x,y,0,0,0.90f))-0.025f;                 // rim, and an arrow each way
        d=std::min(d,poly(x,y,{{0.f,-0.80f},{0.13f,-0.64f},{-0.13f,-0.64f}}));
        d=std::min(d,poly(x,y,{{0.f,0.80f},{-0.13f,0.64f},{0.13f,0.64f}}));
        d=std::min(d,poly(x,y,{{-0.80f,0.f},{-0.64f,-0.13f},{-0.64f,0.13f}}));
        d=std::min(d,poly(x,y,{{0.80f,0.f},{0.64f,0.13f},{0.64f,-0.13f}}));
        return d;});
    case Knob:return render(r,tw,th,[](float x,float y){return circle(x,y,0,0,0.90f);},[](float x,float y){
        return std::fabs(circle(x,y,0,0,0.80f))-0.08f;});
    default:return nullptr;
    }
}

void release_art(){for(auto& t:s.tex){if(t)SDL_DestroyTexture(t);t=nullptr;}s.tex_renderer=nullptr;s.tex_height=0;}

void quad(SDL_Renderer* r,SDL_Texture* t,float cx,float cy,float w,float h,float alpha){
    SDL_Vertex v[4];const Uint8 a=Uint8(clamp01(alpha)*255.f+0.5f);
    const float x0=cx-w*0.5f,x1=cx+w*0.5f,y0=cy-h*0.5f,y1=cy+h*0.5f;
    v[0]={{x0,y0},{255,255,255,a},{0,0}};v[1]={{x1,y0},{255,255,255,a},{1,0}};
    v[2]={{x1,y1},{255,255,255,a},{1,1}};v[3]={{x0,y1},{255,255,255,a},{0,1}};
    const int idx[6]{0,1,2,2,3,0};
    SDL_RenderGeometry(r,t,v,4,idx,6);
}
}

bool enabled(){
    static const bool on=[]{const char* v=std::getenv("OR2_IOS_TOUCH");return !(v&&*v=='0');}();
    return on;
}
void set_controller_connected(bool connected){
    if(connected!=s.controller)tlog("[touch] controls %s\n",connected?"hidden (controller)":"shown (no controller)");
    s.controller=connected;
}
// OR2_IOS_TOUCH=2 (testing): shown even with a controller (the simulator always has one).
bool forced(){static const bool on=[]{const char* v=std::getenv("OR2_IOS_TOUCH");return v&&*v=='2';}();return on;}
bool active(){return enabled()&&(!s.controller||forced());}

void set_loading(bool visible){s.loading=visible;}
void set_game_state(std::uint32_t mode,std::uint32_t race_frames){
    if(mode!=s.mode)tlog("[touch] game mode %u -> %u\n",unsigned(s.mode),unsigned(mode));
    s.mode=mode;s.race_frames=race_frames;
    // The pause menu (mode 18) keeps the count, so the controls stay translucent after it.
    if(mode==13u)s.since_go=0;
    else if(mode==16u){if(race_frames==0u)s.since_go=0;else if(s.since_go<100000u)++s.since_go;}
}

void sample(PadSample& p){
    {   // A gap between samples: the game (or the whole app) didn't run.
        static Uint32 last=0;const Uint32 t=SDL_GetTicks();
        if(last&&t-last>250u)tlog("[touch] no pad sample for %u ms (mode %u, %zu fingers held)\n",unsigned(t-last),unsigned(s.mode),s.fingers.size());
        last=t;
    }
    stall_watch_sample();
    if(!active()){   // drop what touches did meanwhile (a controller is in use)
        static std::vector<TouchEvent> dropped;if(input_installed())input_drain(dropped);
        s.fingers.clear();s.queue.clear();s.phase=0;s.pressed={};return;}
    const Layout layout=layout_for(s.mode);
    if(layout!=s.layout){
        tlog("[touch] layout %s (mode %u)\n",layout==Layout::Race?"race":layout==Layout::Menu?"menu":"none",unsigned(s.mode));
        s.layout=layout;
        for(auto& f:s.fingers){f.target=Target::None;f.button=-1;}   // held fingers do nothing until lifted
        s.queue.clear();s.phase=0;
    }
    build_layout();
    const float A=screen_aspect();
    const Uint32 now=SDL_GetTicks();
    input_install();
    static std::vector<TouchEvent> events;
    input_drain(events);
    for(const auto& e:events){
        const float x=e.x*A,y=e.y;
        auto it=std::find_if(s.fingers.begin(),s.fingers.end(),[&](const Finger& f){return f.id==e.serial;});
        if(e.phase==TouchPhase::Began){
            if(it!=s.fingers.end())continue;
            Finger f;f.id=e.serial;f.x0=f.x=f.ax=x;f.y0=f.y=f.ay=y;f.t0=now;
            classify(f);s.fingers.push_back(f);
            tlog("[touch] down #%llu %s %d at %.2f,%.2f (%zu held)\n",(unsigned long long)f.id,target_name(f),f.button,x,y,s.fingers.size());
        }else if(it==s.fingers.end())continue;
        else if(e.phase==TouchPhase::Moved){
            it->x=x;it->y=y;
            if(it->target==Target::Gesture)gesture_move(*it);
        }else{
            const bool ended=e.phase==TouchPhase::Ended;
            if(ended){it->x=x;it->y=y;if(it->target==Target::Gesture)gesture_move(*it);}
            tlog("[touch] %s #%llu %s after %u ms\n",ended?"up":"cancelled",(unsigned long long)it->id,target_name(*it),unsigned(now-it->t0));
            if(ended&&it->target==Target::Gesture&&!it->moved&&now-it->t0<TapMs){
                press(Cross);tick();
                tlog("[touch] tap\n");
            }
            s.fingers.erase(it);
        }
    }
    for(auto& f:s.fingers)if(!f.long_logged&&now-f.t0>5000u){f.long_logged=true;
        tlog("[touch] #%llu (%s) held 5 s at %.2f,%.2f\n",(unsigned long long)f.id,target_name(f),f.x,f.y);}
    {   // Diagnostics: SDL's own finger count against UIKit's, logged when they disagree for 1 s.
        int sdl=0;for(int d=0,nd=SDL_GetNumTouchDevices();d<nd;++d)sdl+=SDL_GetNumTouchFingers(SDL_GetTouchDevice(d));
        static Uint32 since=0;static bool logged=false;
        const std::size_t ui=input_live();
        if(std::size_t(sdl)!=ui){
            if(!since)since=now;
            if(!logged&&now-since>1000u){logged=true;tlog("[touch] SDL has %d fingers, UIKit %zu (1 s)\n",sdl,ui);}
        }else{if(logged)tlog("[touch] SDL and UIKit agree again (%zu fingers)\n",ui);since=0;logged=false;}
    }
    const auto before=s.pressed;
    s.pressed={};
    // Menu joystick: the first finger on it moves the knob.
    std::uint32_t dir=0;s.knob_dx=s.knob_dy=0;
    for(const auto& f:s.fingers)if(f.target==Target::Stick){
        const auto& st=s.w[Stick];const float r=st.w*0.5f;
        float dx=f.x-st.cx,dy=f.y-st.cy;const float len=std::hypot(dx,dy);
        if(len>=StickDeadzone*r)dir=std::fabs(dx)>=std::fabs(dy)?(dx<0?Left:Right):(dy<0?Up:Down);
        const float cap=StickTravel*r;if(len>cap){dx*=cap/len;dy*=cap/len;}
        s.knob_dx=dx;s.knob_dy=dy;s.pressed[Knob]=true;break;
    }
    if(dir!=s.stick_dir){
        if(dir)tlog("[touch] stick %s\n",dir==Left?"left":dir==Right?"right":dir==Up?"up":"down");
        s.stick_dir=dir;s.stick_ticks=0;
        if(dir)tick();
    }
    bool stick_on=false;
    if(dir){
        const unsigned t=s.stick_ticks++;
        stick_on=t<PressTicks||(t>=StickDelay&&(t-StickDelay)%StickRepeat<PressTicks);
    }
    for(const auto& f:s.fingers)switch(f.target){
        case Target::Steer:s.pressed[f.x<s.steer_split?SteerL:SteerR]=true;break;
        case Target::Pedals:s.pressed[f.x>=s.pedal_split?Gas:Brake]=true;break;
        case Target::Button:s.pressed[f.button]=true;break;
        default:break;
    }
    // A light tick for each control pressed (not the steering arrows or the pedals: held).
    for(int id:{View,ShiftDown,ShiftUp,Pause,BCross,BCircle,BSquare,BTriangle,BR2})if(s.pressed[id]&&!before[id])tick();
    auto& b=p.buttons;
    if(s.pressed[SteerL]!=s.pressed[SteerR]){
        if(s.pressed[SteerL]){b|=Left;p.left_x=0;}else{b|=Right;p.left_x=255;}
    }
    if(s.pressed[Gas])p.r2=255;
    if(s.pressed[Brake])p.l2=255;
    if(s.pressed[View])b|=Square;
    if(s.pressed[ShiftDown])b|=L1;
    if(s.pressed[ShiftUp])b|=R1;
    if(s.pressed[Pause])b|=Options;
    if(s.pressed[BCross])b|=Cross;
    if(s.pressed[BCircle])b|=Circle;
    if(s.pressed[BSquare])b|=Square;
    if(s.pressed[BTriangle])b|=Triangle;
    if(stick_on)b|=dir;
    if(s.pressed[BR2])p.r2=255;
    if(!s.queue.empty()){
        if(s.phase<3u)b|=s.queue.front();
        if(++s.phase>=5u){s.queue.pop_front();s.phase=0;}
    }
}

void draw(SDL_Renderer* r){
    // layout_for too: the loading picture can come up between pad samples.
    if(!r||!active()||s.layout==Layout::None||layout_for(s.mode)==Layout::None)return;
    int W=0,H=0;
    if(SDL_GetRendererOutputSize(r,&W,&H)<0||W<=0||H<=0)return;
    s.aspect=float(W)/float(H);
    build_layout();
    if(s.tex_renderer!=r||s.tex_height!=H){release_art();s.tex_renderer=r;s.tex_height=H;}
    float base=MenuAlpha;
    if(s.layout==Layout::Race){
        const float t=std::min(1.f,float(s.since_go)/float(FadeTicks));
        base=RaceAlphaCountdown+(RaceAlphaRacing-RaceAlphaCountdown)*t;
    }
    const float h=float(H);
    for(int id=0;id<IdCount;++id){
        const auto& w=s.w[id];
        if(!w.shown)continue;
        auto& t=s.tex[id];
        if(!t)t=make_art(r,Id(id),int(std::lround(w.w*h)),int(std::lround(w.h*h)));
        if(!t)continue;
        const bool down=s.pressed[id];
        const float scale=down?0.92f:1.f;
        quad(r,t,w.cx*h,w.cy*h,w.w*h*scale,w.h*h*scale,down?std::max(0.9f,base):base);
    }
}
}
