#pragma once
// Port: worker threads for loading (file reads, inflating, texture files), so a stage's data does
// not land on the game thread mid-race. Used where a platform turns background loads on
// (RetailAssetStore::background, PcSceneRenderer::background_loads; the Android cabinet).
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
namespace outrun::platform {
struct AssetJob {
    bool ready()const{return done_.load(std::memory_order_acquire);}
    void wait();
    void finish();
private:
    std::atomic<bool> done_{false};std::mutex m_;std::condition_variable cv_;
};
// Runs fn on a worker (in order of request, two at a time). fn must not throw and must touch only
// what it captured; the caller reads its results after ready() / wait().
std::shared_ptr<AssetJob> asset_job(std::function<void()> fn);
}
