// The Switch adapter has no POSIX signal sampler. These are diagnostics only;
// no guest services or hardware commands are replaced here.
#include "gcrt/sampler.hpp"
#include "gcrt/runtime.hpp"
uint32_t gc_watch_lo = 0, gc_watch_hi = 0;
namespace gcrt {
void sampler_start(unsigned) { log("Sampling unavailable on Switch\n"); }
void sampler_start_thread(pthread_t, unsigned) { log("Sampling unavailable on Switch\n"); }
void sampler_report(unsigned) {}
void sampler_reset() {}
void sampler_add_functions(const gc_func_entry*, unsigned) {}
void sampler_dump(const std::string&) {}
void install_fault_handler() {}
void log_guest_stack(const char* why) { log("%s (native stack sampler unavailable)\n", why); }
void watch_dma(const char*, uint32_t, uint32_t) {}
}
extern "C" void gc_watch_hit(uint32_t at, uint32_t size, uint64_t value) {
    gcrt::log("watch %08x + %u = %llx\n", at, size, static_cast<unsigned long long>(value));
}
