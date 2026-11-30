// Shared host/Switch renderer adapter. Query real extension tokens before choosing
// the exact RGBA6 path; the compatibility path uses Starlet's existing fast shading.
#pragma once
#include "renderer_policy.hpp"
#include "performance.hpp"
#include "coherence_stats.hpp"
#ifndef FB_BOUNDED_MEMORY
#include "memory_coherence.h"
#endif
#include "gcrt/gx_starlet.hpp"
#include "gcrt/runtime.hpp"
#include "gcrt/sampler.hpp"
#include <starlet/gx/gles/renderer.hpp>
#include <GLES3/gl31.h>
#include <cstdlib>
extern "C" int fb_efb_scale;
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace fb {
// 0.8.12: a draw or copy the renderer rejects is skipped instead of closing the port.
// The first occurrence of each distinct reason is logged with the guest stack.
struct SkippedWork { std::atomic<unsigned long long> draws{0}, copies{0}; std::atomic<unsigned> reasons{0}; };
inline SkippedWork& skipped_work() { static SkippedWork s; return s; }
inline bool first_skip_reason(const char* what) {
    static std::mutex m; static std::vector<std::string> seen;
    std::lock_guard<std::mutex> lock(m);
    for (const auto& r : seen) if (r == what) return false;
    if (seen.size() >= 64) return false;
    seen.emplace_back(what); skipped_work().reasons.fetch_add(1); return true;
}
inline RendererCapabilities renderer_capabilities() {
    RendererCapabilities result;
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint n = 0; n < count; ++n)
        result.extension(reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, n)));
    return result;
}

class NativeRenderer : public gcrt::GxRenderer {
    const RendererCapabilities capabilities_;
    const bool compatibility_;
    const bool verify_textures_;
    const bool resident_copies_;
    RendererTiming timing_;
    static starlet::gx::GlesLimits limits(bool compatibility, bool verify_textures) {
        starlet::gx::GlesLimits value;
        // 0.8.27: internal resolution (efb_scale.inc); read before the renderer allocates the EFB.
        if (const char* scale = std::getenv("FB_EFB_SCALE")) { const int s = std::atoi(scale); fb_efb_scale = s < 1 ? 1 : s > 3 ? 3 : s; }
        value.efb.height = 480;
        value.direct.shading = compatibility ? starlet::gx::DirectShading::fast : starlet::gx::DirectShading::exact;
        // Starlet's default hashes texture contents once per frame. Strict mode
        // hashes every use and disables several batching paths. Page generation
        // remains 0; no promise of stable memory contents is invented.
        value.direct.verify_textures = verify_textures;
        // 0.8.21: FB_ASYNC_SHADERS=1 compiles new programs on builder threads (program_pool.cpp):
        // their draws are skipped until linked instead of stalling the frame; the GL thread never
        // links an unready program itself (unready_link_ms 0). The listed programs build there too.
        const char* async = std::getenv("FB_ASYNC_SHADERS");
        value.direct.background_programs = compatibility && async && !std::strcmp(async, "1");
        value.direct.unready_link_ms = 0;
        value.direct.builder_policy.newest_first = true;
        if (const char* list = std::getenv("FB_SHADER_LIST")) value.direct.program_lists = {list};
        // 0.8.14: Starlet keeps 256 direct programs and deletes the least recently used one. The
        // console had recorded 875 by then, so long sessions re-linked areas visited earlier.
        // Since 0.8.13 equal sources share one GL program, so the extra entries cost little.
        value.direct.programs = 4096;
        const char* fog=std::getenv("FB_VERTEX_FOG");
        value.direct.vertex_fog=compatibility&&(!fog||std::strcmp(fog,"0"));
        if(const char* cache=std::getenv("FB_SHADER_CACHE"))value.direct.program_cache=cache;
        value.direct.stamp_resident_copies = true;
        return value;
    }
public:
    starlet::gx::GlesRenderer gpu;
    NativeRenderer() : capabilities_(renderer_capabilities()),
        compatibility_(capabilities_.compatibility([] {
            const char* setting = std::getenv("FB_RENDERER_COMPAT");
            return setting && !std::strcmp(setting, "1");
        }())), verify_textures_(environment_enabled("FB_VERIFY_TEXTURES")),
#ifdef FB_BOUNDED_MEMORY
        resident_copies_(compatibility_ && environment_enabled("FB_RESIDENT_COPIES")),
#else
        resident_copies_(false),
#endif
        gpu(limits(compatibility_, verify_textures_)) {
        gcrt::log("Renderer: %s; fetch_ext=%d fetch_arm=%d fetch_noncoherent=%d\n",
            compatibility_ ? "compatibility-fast" : "exact", capabilities_.ext_coherent,
            capabilities_.arm_coherent, capabilities_.ext_noncoherent);
        if (compatibility_) gcrt::log("Renderer compatibility: RGBA6 color/blend precision is approximate; draws remain enabled.\n");
        gcrt::log("Texture validation: %s; program compilation synchronous; draw skipping disabled\n", verify_textures_ ? "every-use (strict)" : "per-frame (batched)");
        gcrt::log("Texture copies: %s\n", resident_copies_ ? "GPU resident with CPU/DMA coherence" : "synchronous RAM");
        gcrt::log("Fog optimization: %s; varying depth/range adjustment retain fragment fog\n",
            compatibility_&&(!std::getenv("FB_VERTEX_FOG")||std::strcmp(std::getenv("FB_VERTEX_FOG"),"0"))?"constant-depth vertex fog":"disabled");
        if (resident_copies_) fb_memory_coherence_install(this,
            [](void* owner,uint32_t physical,size_t bytes) -> int {
                auto* self=static_cast<NativeRenderer*>(owner);
                return self->gpu.resident_in(gcrt::phys(physical),bytes);
            }, [](void* owner,uint32_t physical,size_t bytes,int write) {
                auto* self=static_cast<NativeRenderer*>(owner);
                gcrt::gx_call([self, physical, bytes, write] {
                    if(write) {
                        // Scalar guest stores arrive a few bytes at a time. Materialize
                        // once before the first such store, rather than splitting the
                        // resident copy for every pixel/word in a CPU memset/memcpy.
                        self->gpu.before_dma_read(gcrt::phys(physical),bytes);
                        self->gpu.before_dma_write(gcrt::phys(physical),bytes);
                    }
                    else self->gpu.before_dma_read(gcrt::phys(physical),bytes);
                });
                if (bytes && gcrt::phys_ok(physical & 0x3fffffffu, static_cast<uint32_t>(bytes)))
                    gcrt::ram_will_write(physical & 0x3fffffffu, static_cast<uint32_t>(bytes));
            });
    }
    ~NativeRenderer() override { if(resident_copies_) fb_memory_coherence_install(nullptr,nullptr,nullptr); }
    RendererTiming timing() const { return timing_; }
    bool uses_compatibility() const {return compatibility_;}
    void draw(const starlet::gx::State& state, const starlet::gx::Draw& draw, starlet::gx::MemoryReader& memory) override {
        AccumulateTime time(timing_.draw_us);
        timing_.primitive_commands += draw.merged() ? draw.run_count : 1;
        ++timing_.draw_groups;
        timing_.vertices += draw.total_vertices();
        try {
            if (compatibility_) gpu.draw_direct(state, draw, memory, starlet::gx::TextureCmprModel::gx_candidate_v1);
            else gpu.draw(state, draw, memory, starlet::gx::TextureCmprModel::gx_candidate_v1);
        } catch (const std::exception& e) {
            skipped_work().draws.fetch_add(1, std::memory_order_relaxed);
            if (first_skip_reason(e.what())) {
                gcrt::log("GX_SKIPPED first draw reason=\"%s\"\n", e.what());
                for(unsigned map=0;map<8;++map){const unsigned base=(map<4?0x80:0xa0)+map%4;
                    gcrt::log("GX_TEXTURE map=%u mode0=%06x mode1=%06x image0=%06x address=%06x\n",map,state.bp(base),state.bp(base+4),state.bp(base+8),state.bp(base+20));}
                gcrt::log_guest_stack("renderer draw skipped");
            }
        }
    }
    void display_copy(const starlet::gx::DisplayCopy& plan, uint32_t at) override {
        AccumulateTime time(timing_.display_copy_us);
        const auto bytes = plan.stride * plan.height;
        if (bytes && gcrt::phys_ok(at & 0x3fffffffu, static_cast<uint32_t>(bytes)))
            gcrt::ram_will_write(at & 0x3fffffffu, static_cast<uint32_t>(bytes));
        gpu.copy_display(plan, gcrt::phys(at), gcrt::kRamSize - (at & 0x01ffffff));
    }
    void texture_copy(const starlet::gx::TextureCopy& plan, uint32_t at) override {
        AccumulateTime time(timing_.texture_copy_us);
        try {
            const auto bytes = starlet::gx::texture_copy_bytes(plan);
            if (bytes && gcrt::phys_ok(at & 0x3fffffffu, static_cast<uint32_t>(bytes)))
                gcrt::ram_will_write(at & 0x3fffffffu, static_cast<uint32_t>(bytes));
            if(resident_copies_) {
                gpu.copy_texture_resident(plan,gcrt::phys(at),gcrt::kRamSize-(at&0x01ffffff),at);
                fb_memory_gpu_range(at,bytes);
            } else gpu.copy_texture(plan, gcrt::phys(at), gcrt::kRamSize - (at & 0x01ffffff));
        } catch (const std::exception& e) {
            skipped_work().copies.fetch_add(1, std::memory_order_relaxed);
            if (first_skip_reason(e.what())) {
                gcrt::log("GX_SKIPPED first copy reason=\"%s\" dst=%08x format=%u rect=%d,%d,%d,%d stride=%zu luminance=%d strip=%d split=%d\n",e.what(),at,plan.format,plan.x,plan.y,plan.width,plan.height,plan.stride,plan.luminance,plan.strip,plan.split);
                gcrt::log_guest_stack("renderer texture copy skipped");
            }
        }
    }
    uint32_t peek(bool depth, int x, int y) override {
        AccumulateTime time(timing_.peek_us);
        return depth ? gpu.peek_depth(x, y) : gpu.peek_color(x, y);
    }
    // EFB snapshots, forwarded as the upstream gc-recomp frontend does. Until 0.8.4 this
    // adapter kept GxRenderer's defaults (snapshot_efb() == -1), so every token snapshot and
    // deferred peek was refused and each peek became a live GPU readback.
    int snapshot_efb() override { return gpu.snapshot_efb(); }
    int snapshot_efb(int x, int y, int width, int height) override {
        return gpu.snapshot_efb(starlet::gx::EfbRegion{x, y, width, height});
    }
    void release_snapshot(int index) override { gpu.release_snapshot(index); }
    bool snapshot_ready(int index) const override { return gpu.snapshot_ready(index); }
    bool peek_snapshot(int index, bool depth, int x, int y, uint32_t& value) const override {
        return depth ? gpu.peek_depth_snapshot(index, x, y, value) : gpu.peek_color_snapshot(index, x, y, value);
    }
    uint32_t peek_snapshot_wait(int index, bool depth, int x, int y) override {
        gpu.select_snapshot(index);
        try {
            const uint32_t value = peek(depth, x, y);
            gpu.select_snapshot(-1);
            return value;
        } catch (...) {
            gpu.select_snapshot(-1);
            throw;
        }
    }
    void wait_snapshot(int index) override { gpu.wait_snapshot(index); }
    bool resident_in(uint32_t physical,uint32_t bytes) const override {
        return resident_copies_ && gpu.resident_in(gcrt::phys(physical),bytes);
    }
    void before_dma(uint32_t physical,uint32_t bytes,bool write) override {
        if (bytes && gcrt::phys_ok(physical & 0x3fffffffu, bytes))
            gcrt::ram_will_write(physical & 0x3fffffffu, bytes);
        if(write) gpu.before_dma_write(gcrt::phys(physical),bytes);
        else gpu.before_dma_read(gcrt::phys(physical),bytes);
    }
};
}
