#include "card_writer.hpp"
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <sys/wait.h>
#include <unistd.h>
static unsigned detach_calls=0;
extern "C" void __wrap__ZNSt6thread6detachEv(std::thread*){
    ++detach_calls;
    std::fprintf(stderr,"REPRO unsupported detach errno=%d\n",ENOSYS);std::fflush(stderr);
    throw std::system_error(ENOSYS,std::generic_category());
}
int main(){
    // The exact old temporary-thread/detach expression terminates when the SDK
    // contract returns ENOSYS. Isolate the expected failure in a child process.
    const auto child=fork();assert(child>=0);
    if(!child){std::set_terminate([]{std::_Exit(86);});std::thread([]{}).detach();std::_Exit(1);}
    int status=0;assert(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==86);
    std::mutex mutex;std::condition_variable release;bool proceed=false;
    std::promise<void> started;std::vector<unsigned> seen;
    fb::CardWriter writer([&](const auto& image){
        std::unique_lock<std::mutex> lock(mutex);
        seen.push_back(image.at(0));
        if(image.at(0)==1){started.set_value();release.wait(lock,[&]{return proceed;});}
        return true;
    });
    assert(writer.finish());
    assert(writer.submit({1}));started.get_future().wait();
    assert(writer.submit({2}));assert(writer.submit({3}));
    {std::lock_guard<std::mutex> lock(mutex);proceed=true;}release.notify_one();
    assert(writer.finish());assert((seen==std::vector<unsigned>{1,3}));
    assert(writer.submit({4}));assert(writer.finish());assert(seen.back()==4);
    fb::CardWriter rejected([](const auto&){return false;});
    assert(rejected.submit({5}));assert(!rejected.finish());
    fb::CardWriter throwing([](const auto&)->bool{throw std::runtime_error("write exception");});
    assert(throwing.submit({6}));assert(!throwing.finish());
    std::atomic<bool> drained=false;
    {fb::CardWriter scoped([&](const auto&){drained=true;return true;});assert(scoped.submit({7}));}
    assert(drained&&detach_calls==0);
    std::puts("PASS card writer: old ENOSYS detach terminates; owned queue coalesces, drains, joins, restarts and contains store failures; zero detach calls");
}
