// SDLActivity calls SDL_main (C linkage) in libmain.so: the PS5 title's main,
// compiled as or2_android_main (android/CMakeLists.txt).
int or2_android_main(int argc,char** argv);
#ifdef OR2_PGO_RECORD
// Instrumented build (android/tools/record-pgo.sh): the profile is written every 10 s, since the
// recording run is stopped from outside.
#include <chrono>
#include <thread>
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(const char*);
static void record_profile(){
    __llvm_profile_set_filename("/sdcard/Android/data/org.outrun.android/files/pgo.profraw");
    std::thread([]{for(;;){std::this_thread::sleep_for(std::chrono::seconds(10));__llvm_profile_write_file();}}).detach();
}
#else
static void record_profile(){}
#endif
extern "C" __attribute__((visibility("default"))) int SDL_main(int argc,char** argv){record_profile();return or2_android_main(argc,argv);}
