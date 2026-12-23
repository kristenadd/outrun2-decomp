#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "platform_api.hpp"
#include "platform/retail_asset_store.hpp"
#include "platform/button_prompts.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <atomic>
#include <unistd.h>
#ifdef OR2_PS5_PAYLOAD
extern "C" {
// Open-source ABI from ps5-payload-dev/SDL, retained verbatim with license.
#include "../third_party/sdl-pad/SDL_ps5joystick.h"
}
#endif
namespace {
bool initialized=false,running=true;
#ifdef OR2_ANDROID
bool key_tapped[SDL_NUM_SCANCODES]{};   // keys that went down since the last pad sample
// The Arcade1Up Ridge Racer cabinet's controls, read from their devices (any app targeting API 25
// or lower may): /dev/umidokey3 gives brake, gas, wheel (bytes 0..2; pedals rest at 255 and fall
// when pressed, the wheel is 0 left .. 128 centre .. 255 right), /dev/umidokey the P1 buttons as a
// 16-bit little-endian word. A thread polls both every 4 ms. Absent on other devices.
struct Cabinet {
    int analog=-1,buttons=-1;std::thread thread;std::atomic<bool> stop{false};
    std::atomic<int> brake{255},gas{255},wheel{128},brake_floor{255},gas_floor{255};std::atomic<unsigned> held{0};
    static constexpr unsigned Start=0x0020u,ShiftUp=0x0040u,View=0x0080u,Live=0x0200u,ShiftDown=0x4000u;
    bool open(){
        analog=::open("/dev/umidokey3",O_RDONLY|O_CLOEXEC);if(analog<0)return false;
        buttons=::open("/dev/umidokey",O_RDONLY|O_CLOEXEC);
        thread=std::thread([this]{
            while(!stop.load(std::memory_order_relaxed)){
                std::uint8_t in[8]{};
                if(::read(analog,in,sizeof in)>=3){
                    brake=in[0];gas=in[1];wheel=in[2];
                    if(in[0]<brake_floor)brake_floor=in[0];if(in[1]<gas_floor)gas_floor=in[1];}
                if(buttons>=0&&::read(buttons,in,sizeof in)>=2)held=unsigned(in[0])|(unsigned(in[1])<<8);
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }});
        std::fprintf(stdout,"cabinet: wheel and pedals on /dev/umidokey3%s\n",buttons>=0?", buttons on /dev/umidokey":" (no buttons device)");
        return true;
    }
    void close(){stop=true;if(thread.joinable())thread.join();if(analog>=0)::close(analog);if(buttons>=0)::close(buttons);analog=buttons=-1;}
    // 0..255 of a pedal's travel: a few units of rest ignored; full at the lowest reading seen
    // (they do not all reach 0), or after 60 units before it has been floored.
    static std::uint8_t pedal(int raw,int floor){
        constexpr int dead=6;const int travel=255-raw;if(travel<=dead)return 0;
        const int full=std::max(255-floor,60);return std::uint8_t(std::min(255,(travel-dead)*255/std::max(1,full-dead)));}
} cabinet;
bool cabinet_on=false;
unsigned game_mode=0;
bool pedal_select=false,pedal_back=false;   // the pedals as menu buttons (hysteresis)
std::chrono::steady_clock::time_point quit_held_since{};
#endif
std::string retail_root;
unsigned input_frame=0;
#ifdef OR2_PS5_PAYLOAD
int pad_handle=-1;bool pad_owned=false;
#else
SDL_GameController* controller=nullptr;
#endif
const char* env(const char* name){const auto* p=std::getenv(name);return p&&*p?p:nullptr;}
u64 parse_buttons(const std::string& text){
    const struct {const char* name;u64 bit;} buttons[]{
        {"A",Button_A},{"B",Button_B},{"X",Button_X},{"Y",Button_Y},
        {"L",Button_L},{"R",Button_R},{"ZL",Button_ZL},{"ZR",Button_ZR},
        {"PLUS",Button_Plus},{"MINUS",Button_Minus},{"LS",Button_StickL},{"RS",Button_StickR},
        {"LEFT",Button_Left},{"RIGHT",Button_Right},{"UP",Button_Up},{"DOWN",Button_Down}};
    u64 value=0;std::size_t p=0;
    while(p<text.size()){auto e=text.find('+',p);if(e==std::string::npos)e=text.size();const auto name=text.substr(p,e-p);
        for(auto b:buttons)if(name==b.name)value|=b.bit;p=e+1;}
    return value;
}
#ifdef OR2_PS5_HOST_TEST
u64 script_buttons(const char* name,unsigned frame){
    const auto* value=env(name);if(!value)return 0;const std::string text(value);std::size_t p=0;u64 bits=0;
    while(p<text.size()){auto e=text.find(',',p);if(e==std::string::npos)e=text.size();auto item=text.substr(p,e-p);auto c=item.find(':');
        if(c!=std::string::npos){auto range=item.substr(0,c);auto dash=range.find('-');const auto a=std::strtoul(range.c_str(),nullptr,10);
            const auto b=dash==std::string::npos?a:std::strtoul(range.c_str()+dash+1,nullptr,10);
            if(frame>=a&&frame<=b)bits|=parse_buttons(item.substr(c+1));}p=e+1;}
    return bits;
}
#endif
void read_pad(outrun::ps5::PadSample& sample){
    using namespace outrun::ps5;
    sample=PadSample{};
#ifdef OR2_PS5_PAYLOAD
    if(pad_handle<0){
        int users[4]{-1,-1,-1,-1};
        if(sceUserServiceGetLoginUserIdList(users)!=0)return;
        for(int user:users)if(user!=-1){
            pad_handle=scePadOpen(user,PS5_PAD_PORT_TYPE_STANDARD,0,nullptr);
            if(pad_handle>=0){pad_owned=true;break;}
            if(std::uint32_t(pad_handle)==PS5_PAD_ERROR_ALREADY_OPENED){
                pad_handle=scePadGetHandle(user,PS5_PAD_PORT_TYPE_STANDARD,0);pad_owned=false;
                if(pad_handle>=0)break;
            }
        }
    }
    if(pad_handle<0)return;
    PS5_PadData data{};
    if(scePadReadState(pad_handle,&data)!=0||!data.connected){
        if(pad_owned)scePadClose(pad_handle);pad_handle=-1;pad_owned=false;return;
    }
    sample.connected=true;
    sample.left_x=data.leftStick.x;sample.left_y=data.leftStick.y;
    sample.right_x=data.rightStick.x;sample.right_y=data.rightStick.y;
    sample.l2=data.analogButtons.l2;sample.r2=data.analogButtons.r2;
    const struct {std::uint32_t raw,logical;} mapping[]{
        {PS5_PAD_BUTTON_CROSS,Cross},{PS5_PAD_BUTTON_CIRCLE,Circle},{PS5_PAD_BUTTON_SQUARE,Square},{PS5_PAD_BUTTON_TRIANGLE,Triangle},
        {PS5_PAD_BUTTON_OPTIONS,Options},{PS5_PAD_BUTTON_L1,L1},{PS5_PAD_BUTTON_R1,R1},{PS5_PAD_BUTTON_L2,L2},{PS5_PAD_BUTTON_R2,R2},
        {PS5_PAD_BUTTON_UP,Up},{PS5_PAD_BUTTON_DOWN,Down},{PS5_PAD_BUTTON_LEFT,Left},{PS5_PAD_BUTTON_RIGHT,Right},
        {PS5_PAD_BUTTON_L3,StickL},{PS5_PAD_BUTTON_R3,StickR},{PS5_PAD_BUTTON_TOUCH_PAD,Share}};
    for(auto m:mapping)if(data.buttons&m.raw)sample.buttons|=m.logical;
#else
    if(controller&&!SDL_GameControllerGetAttached(controller)){SDL_GameControllerClose(controller);controller=nullptr;}
    if(!controller)for(int i=0;i<SDL_NumJoysticks();++i)if(SDL_IsGameController(i)){controller=SDL_GameControllerOpen(i);if(controller)break;}
    if(controller){
        sample.connected=true;
        auto axis=[&](SDL_GameControllerAxis a){const int v=SDL_GameControllerGetAxis(controller,a);
            return std::uint8_t(v<0?128+v*128/32768:128+v*127/32767);};
        sample.left_x=axis(SDL_CONTROLLER_AXIS_LEFTX);sample.left_y=axis(SDL_CONTROLLER_AXIS_LEFTY);
        sample.right_x=axis(SDL_CONTROLLER_AXIS_RIGHTX);sample.right_y=axis(SDL_CONTROLLER_AXIS_RIGHTY);
        sample.l2=std::uint8_t(std::max(0,int(SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_TRIGGERLEFT)))*255/32767);
        sample.r2=std::uint8_t(std::max(0,int(SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_TRIGGERRIGHT)))*255/32767);
        const struct {SDL_GameControllerButton raw;std::uint32_t logical;} mapping[]{
            {SDL_CONTROLLER_BUTTON_A,Cross},{SDL_CONTROLLER_BUTTON_B,Circle},{SDL_CONTROLLER_BUTTON_X,Square},{SDL_CONTROLLER_BUTTON_Y,Triangle},
            {SDL_CONTROLLER_BUTTON_START,Options},{SDL_CONTROLLER_BUTTON_BACK,Share},{SDL_CONTROLLER_BUTTON_LEFTSHOULDER,L1},{SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,R1},
            {SDL_CONTROLLER_BUTTON_DPAD_LEFT,Left},{SDL_CONTROLLER_BUTTON_DPAD_RIGHT,Right},{SDL_CONTROLLER_BUTTON_DPAD_UP,Up},{SDL_CONTROLLER_BUTTON_DPAD_DOWN,Down},
            {SDL_CONTROLLER_BUTTON_LEFTSTICK,StickL},{SDL_CONTROLLER_BUTTON_RIGHTSTICK,StickR}};
        for(auto m:mapping)if(SDL_GameControllerGetButton(controller,m.raw))sample.buttons|=m.logical;
        if(sample.l2>127)sample.buttons|=L2;if(sample.r2>127)sample.buttons|=R2;
    }
#ifdef OR2_ANDROID
    if(cabinet_on){
        // The wheel steers, the pedals are analog, the buttons as a pad's. The same buttons also
        // arrive as key events (Enter, Back, D-pad...): only the D-pad keys are kept, for menus.
        using namespace outrun::ps5;
        sample=PadSample{};sample.connected=true;   // nothing from SDL's controllers (the button device may show up as one)
        outrun::platform::button_prompts_set_style(outrun::platform::ButtonPromptStyle::Cabinet);   // its own icons, PRESS START
        sample.left_x=std::uint8_t(cabinet.wheel.load());sample.left_y=128;sample.right_x=sample.right_y=128;
        sample.r2=Cabinet::pedal(cabinet.gas,cabinet.gas_floor);sample.l2=Cabinet::pedal(cabinet.brake,cabinet.brake_floor);
        // In the race (16) and its start (13) the pedals are analog. Elsewhere (menus, pause, results)
        // gas selects and brake goes back, pressed past 60% of their travel, released below 40%;
        // their analog values would read as ZR / ZL there (class, original BGM), so they go.
        if(game_mode!=16u&&game_mode!=13u){
            pedal_select=sample.r2>(pedal_select?102:153);pedal_back=sample.l2>(pedal_back?102:153);
            sample.r2=sample.l2=0;
            if(pedal_select)sample.buttons|=Cross;if(pedal_back)sample.buttons|=Circle;
        }else pedal_select=pedal_back=false;
        const unsigned b=cabinet.held.load();
        if(b&Cabinet::Start)sample.buttons|=Options;if(b&Cabinet::ShiftUp)sample.buttons|=R1;if(b&Cabinet::ShiftDown)sample.buttons|=L1;
        if(b&Cabinet::View)sample.buttons|=Square;if(b&Cabinet::Live)sample.buttons|=Triangle;   // LIVE is Y (license, OutRun2 ⇄ 2SP page); back is the brake
        if(sample.r2>127)sample.buttons|=R2;if(sample.l2>127)sample.buttons|=L2;
        const Uint8* state=SDL_GetKeyboardState(nullptr);
        auto key=[&](SDL_Scancode c){return state[c]||key_tapped[c];};
        if(key(SDL_SCANCODE_UP))sample.buttons|=Up;if(key(SDL_SCANCODE_DOWN))sample.buttons|=Down;
        // The wheel also sends LEFT / RIGHT keys (/dev/umidokey2) once turned a little. In the race they
        // are digital steering, which 453860 winds up to full lock over the wheel's own angle: menus only.
        const bool key_left=key(SDL_SCANCODE_LEFT),key_right=key(SDL_SCANCODE_RIGHT);
        if(game_mode!=16u&&game_mode!=13u){if(key_left)sample.buttons|=Left;if(key_right)sample.buttons|=Right;}
        std::fill(std::begin(key_tapped),std::end(key_tapped),false);
        {static const bool trace=std::getenv("OR2_TRACE")!=nullptr;static unsigned n=0;   // [cabinet] raw and mapped, every 120 samples
         if(trace&&++n%120u==0u)std::fprintf(stdout,"[cabinet] wheel %d gas %d (floor %d) brake %d (floor %d) buttons %04x keys %c%c -> steer %u accel %u brake %u%s\n",
            cabinet.wheel.load(),cabinet.gas.load(),cabinet.gas_floor.load(),cabinet.brake.load(),cabinet.brake_floor.load(),b,key_left?'L':'-',key_right?'R':'-',sample.left_x,sample.r2,sample.l2,
            (sample.buttons&(Left|Right))?" digital":"");}
        // START + LIVE held half a second: back to the cabinet's launcher.
        if((b&(Cabinet::Start|Cabinet::Live))==(Cabinet::Start|Cabinet::Live)){
            const auto now=std::chrono::steady_clock::now();
            if(quit_held_since==std::chrono::steady_clock::time_point{})quit_held_since=now;
            else if(now-quit_held_since>std::chrono::milliseconds(500)){std::fprintf(stdout,"cabinet: START + LIVE, quitting\n");running=false;}
            sample.buttons&=~(Options|Circle);   // neither reaches the game while both are held
        }else quit_held_since={};
        return;
    }
    // Keys (a USB keyboard, the Arcade1Up cabinet's buttons): Enter / cabinet START select (Cross),
    // Back / Esc go back (Circle), P = Options, the D-pad / arrows (the cabinet's shifter is up / down,
    // its wheel sends left / right when turned far), W / S accelerate / brake.
    {const Uint8* state=SDL_GetKeyboardState(nullptr);
     // A key pressed and released between two samples (a quick tap, adb's input keyevent) still counts once.
     auto k=[&](SDL_Scancode c){return state[c]||key_tapped[c];};
     const struct {SDL_Scancode key;std::uint32_t logical;} keys[]{
        {SDL_SCANCODE_RETURN,Cross},{SDL_SCANCODE_SPACE,Cross},{SDL_SCANCODE_ESCAPE,Circle},{SDL_SCANCODE_AC_BACK,Circle},
        {SDL_SCANCODE_BACKSPACE,Circle},{SDL_SCANCODE_P,Options},{SDL_SCANCODE_UP,Up},{SDL_SCANCODE_DOWN,Down},
        {SDL_SCANCODE_LEFT,Left},{SDL_SCANCODE_RIGHT,Right},{SDL_SCANCODE_W,R2},{SDL_SCANCODE_S,L2}};
     bool any=false;for(auto m:keys)if(k(m.key)){sample.buttons|=m.logical;any=true;}
     std::fill(std::begin(key_tapped),std::end(key_tapped),false);
     if(any||!sample.connected)sample.connected=true;
     if(sample.buttons&R2)sample.r2=255;if(sample.buttons&L2)sample.l2=255;
     if(!controller){sample.left_x=sample.left_y=sample.right_x=sample.right_y=128;
        if(sample.buttons&Left)sample.left_x=0;if(sample.buttons&Right)sample.left_x=255;}}
#endif
#ifdef OR2_PS5_HOST_TEST
    if(env("OR2_HOST_SCRIPT")||env("OR2_HOST_HOLD")||env("OR2_HOST_FRAMES")){
        sample.connected=true;sample.buttons|=std::uint32_t(script_buttons("OR2_HOST_SCRIPT",input_frame)|script_buttons("OR2_HOST_HOLD",input_frame));
        if(const auto* last=env("OR2_HOST_FRAMES"))if(input_frame>=std::strtoul(last,nullptr,10))sample.buttons|=Options|L1|R1;
        if(sample.buttons&R2)sample.r2=255;if(sample.buttons&L2)sample.l2=255;
    }
#endif
#endif
}
}
bool application_initialize(std::string& error){
    SDL_SetMainReady();
    auto flags=Uint32(SDL_INIT_AUDIO|SDL_INIT_EVENTS);
#if (!defined(OR2_PS5_OPENGL) && !defined(OR2_PS5_VULKAN)) || defined(OR2_ANDROID)   // Android: SDL's window holds the GLES context
    flags|=SDL_INIT_VIDEO;
#endif
#ifndef OR2_PS5_PAYLOAD
    flags|=SDL_INIT_GAMECONTROLLER;
#endif
    if(SDL_Init(flags)<0){error=SDL_GetError();return false;}
    initialized=true;running=true;
#ifdef OR2_ANDROID
    cabinet_on=cabinet.open();   // the Arcade1Up cabinet's wheel / pedals / buttons, when present
#endif
#ifdef OR2_PS5_PAYLOAD
    // SDL video/audio may already own UserService; a login query below is the
    // readiness check, not an assumed successful initialization return value.
    const int users_rc=sceUserServiceInitialize(nullptr);const int pad_rc=scePadInit();
    std::fprintf(stdout,"PS5 input init: UserService=%08x Pad=%08x\n",unsigned(users_rc),unsigned(pad_rc));
#endif
    return true;
}
void application_shutdown(){
#ifdef OR2_ANDROID
    if(cabinet_on){cabinet.close();cabinet_on=false;}
#endif
#ifdef OR2_PS5_PAYLOAD
    if(pad_owned&&pad_handle>=0)scePadClose(pad_handle);pad_handle=-1;pad_owned=false;
#else
    if(controller)SDL_GameControllerClose(controller);controller=nullptr;
#endif
    if(initialized)SDL_Quit();initialized=false;running=false;
}
bool application_running(){return running;}
void application_set_game_mode(unsigned mode){
#ifdef OR2_ANDROID
    game_mode=mode;
#else
    (void)mode;
#endif
}
void platform_sleep_ns(s64 ns){if(ns>0)std::this_thread::sleep_for(std::chrono::nanoseconds(ns));else std::this_thread::yield();}
#ifdef OR2_ANDROID
namespace {
// The app's own folders on every storage volume (no permission needed for these):
// /storage/emulated/0/Android/data/<package>/files, then the same on SD cards.
std::vector<std::string> android_app_folders(){
    std::vector<std::string> out;
    const char* external=SDL_AndroidGetExternalStoragePath();
    if(!external)return out;
    out.push_back(external);
    const std::string e=external,mark="/Android/data/";
    const auto at=e.find(mark);
    std::error_code ec;
    if(at!=std::string::npos)for(const auto& v:std::filesystem::directory_iterator("/storage",ec)){
        const auto candidate=v.path().string()+e.substr(at);
        if(candidate!=e&&std::filesystem::is_directory(candidate,ec))out.push_back(candidate);
    }
    return out;
}
}
#endif
std::string application_home(int argc,char** argv){
    std::string home=env("OR2_PS5_HOME")?env("OR2_PS5_HOME"):
#ifdef OR2_PS5_PAYLOAD
        "/data/OutRunPS5";
#elif defined(OR2_ANDROID)
        [&]{const auto f=android_app_folders();return f.empty()?std::string("/sdcard/OutRun2006-user"):f.front();}();
#else
        "./OutRunPS5-user";
#endif
    if(env("OR2_GAME_ROOT"))retail_root=env("OR2_GAME_ROOT");
    bool explicit_home=env("OR2_PS5_HOME")!=nullptr;
    for(int i=1;i<argc;++i){const std::string a=argv[i]?argv[i]:"";
        if(a.rfind("--home=",0)==0){home=a.substr(7);explicit_home=true;}
        if(a.rfind("--data=",0)==0)retail_root=a.substr(7);}
    std::error_code ec;std::filesystem::create_directories(home+"/SaveGame",ec);
#ifdef OR2_PS5_NATIVE_TITLE
    if(ec&&!explicit_home){
        home="/download0/OutRunPS5";ec.clear();std::filesystem::create_directories(home+"/SaveGame",ec);
        std::fprintf(stdout,"PS5 native home fallback: %s\n",home.c_str());
    }
#else
    (void)explicit_home;
#endif
    if(ec)throw std::runtime_error("cannot create PS5 application home: "+ec.message());
    if(retail_root.empty()){std::ifstream file(home+"/retail-root.txt");std::getline(file,retail_root);if(!retail_root.empty()&&retail_root.back()=='\r')retail_root.pop_back();}
    // The dedicated folder of the title (copied with it, or sent by FTP next to
    // an installed package), then older places.
#ifdef OR2_ANDROID
    // stdout / stderr into the home (Android drops them): <home>/outrun.log.
    // One file descriptor for both (two FILEs on one file overwrote each other's lines).
    if(std::freopen((home+"/outrun.log").c_str(),"w",stdout))dup2(fileno(stdout),fileno(stderr));
    std::setvbuf(stdout,nullptr,_IOLBF,0);std::setvbuf(stderr,nullptr,_IONBF,0);
    std::printf("cabinet controls: %s\n",cabinet_on?(cabinet.buttons>=0?"wheel, pedals and buttons":"wheel and pedals (no buttons device)"):"not found (keyboard / controller)");
    // Diagnostics: <home>/env.txt, one NAME=value per line (OR2_TRACE=1, ...), as environment variables.
    {std::ifstream envs(home+"/env.txt");std::string line;
     while(std::getline(envs,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();const auto eq=line.find('=');
        if(eq!=std::string::npos&&eq>0&&line[0]!='#'){setenv(line.substr(0,eq).c_str(),line.substr(eq+1).c_str(),1);std::printf("env: %s\n",line.c_str());}}}
    // The game folder: "game" in the app's folder on any volume (an SD card's first), or /sdcard/OutRun2006.
    if(retail_root.empty()){auto folders=android_app_folders();std::reverse(folders.begin(),folders.end());
        for(const auto& f:folders)if(outrun::platform::retail_asset_store_is_game_root(f+"/game")){retail_root=f+"/game";break;}}
    if(retail_root.empty()&&outrun::platform::retail_asset_store_is_game_root("/sdcard/OutRun2006"))retail_root="/sdcard/OutRun2006";
#endif
    if(retail_root.empty())for(const char* path:{"/app0/assets/game","/data/homebrew/PPSA99106/assets/game","/app0/OutRun2006","/mnt/usb0/OutRun2006","/mnt/usb1/OutRun2006","/data/OutRun2006","/download0/OutRun2006","./OutRun2006"})
        if(outrun::platform::retail_asset_store_is_game_root(path)){retail_root=path;break;}
    return home;
}
std::string application_retail_root(){return retail_root;}
// Payload stdout is the loader's real log channel; no libnx console exists.
void consoleInit(void*){std::setvbuf(stdout,nullptr,_IOLBF,0);}void consoleUpdate(void*){std::fflush(stdout);}void consoleExit(void*){std::fflush(stdout);}
void padConfigureInput(int,u64){}void padInitializeDefault(PadState* p){*p=PadState{};}
void padUpdate(PadState* p){
    SDL_Event event;while(SDL_PollEvent(&event)){if(event.type==SDL_QUIT)running=false;
#ifdef OR2_ANDROID
        if(event.type==SDL_KEYDOWN&&event.key.keysym.scancode<SDL_NUM_SCANCODES)key_tapped[event.key.keysym.scancode]=true;
#endif
    }
    ++input_frame;read_pad(p->sample);
    const auto held=p->sample.connected?p->sample.buttons:0u;p->down=held&~p->previous;p->up=p->previous&~held;p->previous=held;
}
bool padIsConnected(const PadState* p){return p->sample.connected;}
u64 padGetButtons(const PadState* p){return p->sample.buttons;}u64 padGetButtonsDown(const PadState* p){return p->down;}u64 padGetButtonsUp(const PadState* p){return p->up;}
HidAnalogStickState padGetStickPos(const PadState* p,unsigned stick){
    const auto x=stick?p->sample.right_x:p->sample.left_x,y=stick?p->sample.right_y:p->sample.left_y;
    return {(int(x)-128)*256,-(int(y)-128)*256};
}
