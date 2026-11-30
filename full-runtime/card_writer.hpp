// SPDX-License-Identifier: MIT
#pragma once
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
namespace fb {
// One active snapshot and the latest queued snapshot, as in the upstream card.
// The thread is owned and joined: Switch libnx has no thread-detach syscall.
class CardWriter {
public:
    using Snapshot=std::vector<std::uint8_t>;
    using Store=std::function<bool(const Snapshot&)>;
    using Report=std::function<void(const char*)>;
    explicit CardWriter(Store store,Report report={}):store_(std::move(store)),report_(std::move(report)){}
    ~CardWriter(){finish();}
    CardWriter(const CardWriter&)=delete;
    CardWriter& operator=(const CardWriter&)=delete;
    bool submit(const Snapshot& image){
        std::lock_guard<std::mutex> lock(mutex_);
        queued_image_=image;queued_=true;
        if(!thread_.joinable()){
            stopping_=false;failed_=false;
            try {thread_=std::thread([this]{run();});}
            catch(const std::system_error& e){failed_=true;report(e.what());return false;}
            report("start mode=joinable");
        }
        wake_.notify_one();return true;
    }
    // Called by the owning guest thread. Drain queued work, then release the
    // native thread. A later submit may start another owned thread.
    bool finish(){
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;wake_.notify_one();}
        if(thread_.joinable()){thread_.join();report("joined");}
        std::lock_guard<std::mutex> lock(mutex_);
        queued_=false;queued_image_.clear();return !failed_;
    }
private:
    void report(const char* text){if(report_)report_(text);}
    void run(){
        std::unique_lock<std::mutex> lock(mutex_);
        for(;;){
            wake_.wait(lock,[this]{return stopping_||queued_;});
            if(!queued_)return;
            auto snapshot=std::move(queued_image_);queued_=false;
            lock.unlock();
            bool good=false;
            try {good=store_(snapshot);}
            catch(const std::exception& e){report(e.what());}
            catch(...){report("store threw an unknown exception");}
            lock.lock();
            if(!good){failed_=true;report("store failed; final snapshot requires retry");}
        }
    }
    Store store_;Report report_;
    std::mutex mutex_;std::condition_variable wake_;
    Snapshot queued_image_;bool queued_=false,stopping_=false,failed_=false;
    std::thread thread_;
};
}
