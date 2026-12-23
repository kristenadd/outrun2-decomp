#include "platform/asset_worker.hpp"
#include "system/load_trace.hpp"
#include <deque>
#include <thread>
#include <utility>
#if defined(__ANDROID__) || defined(__linux__)
#include <sys/resource.h>
#endif
namespace outrun::platform {
void AssetJob::wait(){
    if(ready())return;
    const system::LoadScope timed("wait");
    std::unique_lock<std::mutex> l(m_);cv_.wait(l,[this]{return ready();});
}
void AssetJob::finish(){{std::lock_guard<std::mutex> l(m_);done_.store(true,std::memory_order_release);}cv_.notify_all();}
namespace {
struct Pool {
    std::mutex m;std::condition_variable cv;
    std::deque<std::pair<std::shared_ptr<AssetJob>,std::function<void()>>> jobs;
    Pool(){for(int k=0;k<2;++k)std::thread([this]{run();}).detach();}
    void run(){
#if defined(__ANDROID__) || defined(__linux__)
        setpriority(PRIO_PROCESS,0,5);   // behind the game, render and audio threads
#endif
        for(;;){
            std::pair<std::shared_ptr<AssetJob>,std::function<void()>> job;
            {std::unique_lock<std::mutex> l(m);cv.wait(l,[this]{return !jobs.empty();});job=std::move(jobs.front());jobs.pop_front();}
            job.second();job.first->finish();
        }
    }
};
}
std::shared_ptr<AssetJob> asset_job(std::function<void()> fn){
    static Pool* pool=new Pool;   // never destroyed: its threads run until the process ends
    auto job=std::make_shared<AssetJob>();
    {std::lock_guard<std::mutex> l(pool->m);pool->jobs.emplace_back(job,std::move(fn));}
    pool->cv.notify_one();
    return job;
}
}
