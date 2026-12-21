// SDLActivity calls SDL_main (C linkage) in libmain.so: the PS5 title's main,
// compiled as or2_android_main (android/CMakeLists.txt).
int or2_android_main(int argc,char** argv);
extern "C" __attribute__((visibility("default"))) int SDL_main(int argc,char** argv){return or2_android_main(argc,argv);}
