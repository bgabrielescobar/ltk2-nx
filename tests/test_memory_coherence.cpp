#include "memory_coherence.h"
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <vector>
struct Range {uint32_t start,size;};
struct Model {
    std::vector<Range> ranges;
    unsigned reads=0,writes=0;
    static int overlap(void* p,uint32_t a,size_t n) {
        auto& self=*static_cast<Model*>(p);
        for(auto r:self.ranges) if(a<uint64_t(r.start)+r.size && r.start<uint64_t(a)+n) return 1;
        return 0;
    }
    static void access(void* p,uint32_t a,size_t n,int write) {
        auto& self=*static_cast<Model*>(p);
        if(write)++self.writes; else ++self.reads;
        // Recursive low-level access cannot recursively materialize a copy.
        fb_memory_cpu_touch(a,n,write);
        std::vector<Range> keep;
        for(auto r:self.ranges) {
            if(a>=uint64_t(r.start)+r.size || r.start>=uint64_t(a)+n) {keep.push_back(r);continue;}
            // Reads materialize the entire reached copy; partial writes preserve
            // the resident bytes to either side.
            if(write) {
                if(a>r.start) keep.push_back({r.start,a-r.start});
                uint64_t end=uint64_t(a)+n, old_end=uint64_t(r.start)+r.size;
                if(end<old_end)keep.push_back({uint32_t(end),uint32_t(old_end-end)});
            }
        }
        self.ranges=std::move(keep);
    }
    void copy(uint32_t a,uint32_t n) {ranges.push_back({a,n});fb_memory_gpu_range(a,n);}
};
int main() {
    Model model;
    fb_memory_coherence_install(&model,Model::overlap,Model::access);
    fb_memory_cpu_touch(0x80001000,4,0); assert(model.reads==0);
    model.copy(0x1ffc,16);
    fb_memory_cpu_touch(0xc0001fff,4,0);
    assert(model.reads==1 && !fb_gpu_page_flags[1] && !fb_gpu_page_flags[2]);
    fb_memory_cpu_touch(0x00002000,4,0);assert(model.reads==1);
    model.copy(0x3000,8);model.copy(0x3100,8);
    fb_memory_cpu_touch(0x80003000,4,1);
    assert(model.writes==1 && fb_gpu_page_flags[3]);
    fb_memory_cpu_touch(0x80003004,4,0); assert(model.reads==2 && fb_gpu_page_flags[3]);
    fb_memory_cpu_touch(0xc0003100,8,0);assert(model.reads==3 && !fb_gpu_page_flags[3]);
    model.copy(0x5000,128);
    // Large DMA/HLE span must check middle pages, not just its endpoints.
    fb_memory_cpu_touch(0x4000,0x3000,0);assert(model.reads==4);
    model.copy(FB_MEM1_BYTES-4,4);
    fb_memory_cpu_touch(0xc17ffffc,4,0);assert(model.reads==5);
    try{fb_memory_gpu_range(FB_MEM1_BYTES-1,2);assert(false);}catch(const std::out_of_range&){}
    fb_memory_coherence_install(nullptr,nullptr,nullptr);
    for(auto flag:fb_gpu_page_flags)assert(flag==0);
    puts("PASS coherence: aliases, crossing pages, partial writes, multiple copies, large spans, recursion, exact end bounds");
}
