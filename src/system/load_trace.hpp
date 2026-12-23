#pragma once
// What a slow frame spent its time on (OR2_TRACE): the game thread's file reads, inflating, model
// banks, textures, sprite sheets, sounds, and waits for the render thread. game_host prints and
// clears the list with its "[trace] frame N took X ms" line. Off (one test per scope) without
// OR2_TRACE; scopes on other threads are ignored.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <ctime>
#if defined(__ANDROID__) || defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif
namespace outrun::system {
struct LoadTrace {
    struct Item { const char* kind;std::string name;double ms;unsigned depth; };
    bool on{std::getenv("OR2_TRACE")!=nullptr};
    std::thread::id game{};unsigned depth{};
    std::vector<Item> items;
    static LoadTrace& get(){static LoadTrace t;return t;}
    bool here()const{return on&&std::this_thread::get_id()==game;}
    // The frame's simulation ticks (native_runtime), for the same line; ordinary frames' mean.
    unsigned ticks{1},next_ticks{1};double sum_ms{},sum_draw{},sum_ticks{};unsigned frames{};
    double total(const char* kind)const{double t=0;for(const auto& i:items)if(std::string(i.kind)==kind)t+=i.ms;return t;}
    // Since frame(): this thread's own CPU time (far below the frame's: it was waiting or not
    // scheduled) and the process's page faults that had to read storage.
    double cpu_at{};long faults_at{};
    static double cpu_now(){
#if defined(CLOCK_THREAD_CPUTIME_ID) && !defined(_WIN32)
        timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return double(t.tv_sec)*1e3+double(t.tv_nsec)*1e-6;
#else
        return 0;
#endif
    }
    static long faults_now(){
#if defined(__ANDROID__) || defined(__APPLE__) || defined(__linux__)
        rusage r{};getrusage(RUSAGE_SELF,&r);return long(r.ru_majflt);
#else
        return 0;
#endif
    }
    double cpu_ms()const{return cpu_now()-cpu_at;}
    long major_faults()const{return faults_now()-faults_at;}
    void frame(){game=std::this_thread::get_id();items.clear();cpu_at=cpu_now();faults_at=faults_now();}
    void print(std::FILE* f,double at_least=2.0)const{
        for(const auto& i:items)if(i.ms>=at_least)
            std::fprintf(f,"[slow]   %*s%-10s %7.1f ms  %s\n",int(i.depth*2),"",i.kind,i.ms,i.name.c_str());
    }
};
struct LoadScope {
    std::size_t at{~std::size_t(0)};std::chrono::steady_clock::time_point t0;
    LoadScope(const char* kind,const std::string& name){
        auto& t=LoadTrace::get();if(!t.here()||t.items.size()>=4000)return;
        at=t.items.size();t.items.push_back({kind,name,0.0,t.depth++});t0=std::chrono::steady_clock::now();}
    LoadScope(const char* kind):LoadScope(kind,LoadTrace::get().here()?std::string():std::string()){}
    ~LoadScope(){
        if(at==~std::size_t(0))return;
        auto& t=LoadTrace::get();if(t.depth)--t.depth;
        if(at<t.items.size())t.items[at].ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();}
    LoadScope(const LoadScope&)=delete;LoadScope& operator=(const LoadScope&)=delete;
};
}
