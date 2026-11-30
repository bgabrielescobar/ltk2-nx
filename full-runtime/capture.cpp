// Native reference: original recompiled CPU -> GX decoder -> GLES -> captured EFB.
// Fail on rejected draws; never substitute a pre-rendered game image.
#include "program_pool.hpp"
#include "gcrt/gcrt.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/input.hpp"
#include "gcrt/runtime.hpp"
#include "renderer_adapter.hpp"
#include "game_cheats.hpp"
#include <starlet/gx/gles/renderer.hpp>
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace sg = starlet::gx;
static std::atomic<unsigned> copies{0}, draws{0}, pictures{0};
static std::atomic<std::uint64_t> audio_frames{0}, audio_nonzero_samples{0};
static std::atomic<unsigned> audio_rate{0};
static std::atomic<bool> stop_requested{false};
static std::string destination;
static std::function<void()> stop_graphics;
static std::function<void()> restore_egl;
class CaptureRenderer;
static CaptureRenderer* active_renderer = nullptr;
extern "C" void fb_gx_stop(void);
extern "C" void fb_gx_efb_frame_end(void);
extern "C" void fb_gx_efb_stats(unsigned long long* out);
extern "C" void fb_gx_shared_program_stats(unsigned long long* out);
extern "C" void fb_gx_texture_stats(std::uint64_t* out);
extern "C" void fb_efb_debug_dump(const char* path);

static void finish_capture() {
    gcrt::gx_drain();
    gcrt::memory_cards_flush();
    if(stop_graphics) gcrt::gx_call(stop_graphics);
    fb_gx_stop();
    if (restore_egl) restore_egl();
    fb::stop_shader_stage_cache();
    gcrt::events_stop();
    if (std::getenv("FB_PROFILE")) gcrt::sampler_report(35);
    { unsigned long long efb[6] = {}; fb_gx_efb_stats(efb);
      std::printf("EFB_PEEKS deferred_hits=%llu live=%llu snapshot_requests=%llu refused=%llu handler_live=%llu reached=%llu\n",
          efb[0], efb[1], efb[2], efb[3], efb[4], efb[5]);
      const auto& sync = gcrt::gx_sync_stats();
      std::printf("GX_SYNC snapshot_tokens=%llu snapshot_peeks=%llu waited_peeks=%llu late_tokens=%llu forced_tokens=%llu\n",
          (unsigned long long)sync.snapshot_tokens, (unsigned long long)sync.snapshot_peeks, (unsigned long long)sync.waited_peeks,
          (unsigned long long)sync.late_tokens, (unsigned long long)sync.forced_tokens); }
    std::printf("CAPTURE_END pictures=%u draws=%u copies=%u fibers=%llu audio_frames=%llu audio_nonzero_samples=%llu audio_rate=%u\n",
        pictures.load(), draws.load(), copies.load(), static_cast<unsigned long long>(gcrt::fiber_count()),
        static_cast<unsigned long long>(audio_frames.load()), static_cast<unsigned long long>(audio_nonzero_samples.load()), audio_rate.load());
    std::fflush(nullptr);
    std::_Exit(pictures ? 0 : 3);
}

static void ppm(const std::vector<std::uint8_t>& bytes, unsigned index) {
    const auto path = destination + "/frame-" + std::to_string(index) + ".ppm";
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) gcrt::fatal("cannot create capture %s", path.c_str());
    std::fprintf(f, "P6\n640 480\n255\n");
    // GLES EFB storage is bottom-to-top; portable image files are top-to-bottom.
    for (int y = 479; y >= 0; --y)
        for (unsigned x = 0; x < 640; ++x) std::fwrite(bytes.data() + (y * 640 + x) * 4, 1, 3, f);
    std::fclose(f);
    std::printf("CAPTURE %s draws=%u copies=%u\n", path.c_str(), draws.load(), copies.load());
}

class CaptureRenderer final : public fb::NativeRenderer {
public:
    void draw(const sg::State& state, const sg::Draw& draw, sg::MemoryReader& memory) override {
        fb::NativeRenderer::draw(state, draw, memory);
        ++draws;
    }
    void display_copy(const sg::DisplayCopy& plan, std::uint32_t xfb) override {
        const unsigned index = ++copies;
        static const unsigned interval = [] { const char* v=std::getenv("FB_CAPTURE_EVERY"); return v ? std::max(1, std::atoi(v)) : 120; }();
        if (draws && (pictures == 0 || index % interval == 0)) {
            auto bytes = gpu.readback();
            bool nonuniform = false;
            for (std::size_t i = 4; i < bytes.size(); i += 4)
                if (bytes[i] != bytes[0] || bytes[i + 1] != bytes[1] || bytes[i + 2] != bytes[2]) { nonuniform = true; break; }
            if (nonuniform) {
                ppm(bytes, index); ++pictures;
                // 0.8.27: with FB_EFB_SCALE > 1, the scaled frame as well (frame-N-hi.ppm).
                if (std::getenv("FB_EFB_SCALE")) fb_efb_debug_dump((destination + "/frame-" + std::to_string(index) + "-hi.ppm").c_str());
            }
        }
        fb::NativeRenderer::display_copy(plan,xfb);
        if (index % 120 == 0) {
            const auto stats = gpu.stats();
            const auto cache=stats.direct.program_cache;
            std::printf("POOL_METRICS copy=%u hits=%llu left=%zu\n",index,(unsigned long long)fb::program_pool_hits(),fb::program_pool_size());
            std::printf("CACHE_METRICS hits=%llu misses=%llu stored=%llu rejected=%llu failures=%llu\n",(unsigned long long)cache.hits,(unsigned long long)cache.misses,(unsigned long long)cache.stored,(unsigned long long)cache.rejected,(unsigned long long)cache.store_failures);
            std::printf("RENDER_METRICS copy=%u logical_draws=%llu submissions=%llu texture_validations=%llu hash_bytes=%llu batched=%llu program_link_us=%llu dropped=%llu unready=%llu\n",
                index, (unsigned long long)stats.direct.draws, (unsigned long long)stats.direct.submissions,
                (unsigned long long)stats.direct.texture_validations, (unsigned long long)stats.direct.texture_hash_bytes,
                (unsigned long long)stats.direct.batched_draws, (unsigned long long)stats.direct.program_link_us,
                (unsigned long long)stats.direct.dropped_draws, (unsigned long long)stats.direct.unready_draws);
            {unsigned long long sp[4]={};fb_gx_shared_program_stats(sp);
             std::printf("SHARED_PROGRAMS copy=%u linked=%llu shared=%llu handoffs=%llu live=%llu\n",index,sp[0],sp[1],sp[2],sp[3]);}
            {std::uint64_t t[66]={};fb_gx_texture_stats(t);std::uint64_t n=0,us=0,src=0,rgba=0;
             for(int i=0;i<16;++i){n+=t[i];us+=t[16+i];src+=t[32+i];rgba+=t[48+i];}
             std::printf("TEX_PERF copy=%u decodes=%llu decode_ms=%.1f source_KiB=%.0f rgba_KiB=%.0f uploads=%llu upload_ms=%.1f i4=%llu/%.1f i8=%llu/%.1f ia4=%llu/%.1f ia8=%llu/%.1f rgb565=%llu/%.1f rgb5a3=%llu/%.1f rgba8=%llu/%.1f ci4=%llu/%.1f ci8=%llu/%.1f cmpr=%llu/%.1f\n",
                 index,(unsigned long long)n,us/1000.0,src/1024.0,rgba/1024.0,(unsigned long long)t[64],t[65]/1000.0,
                 (unsigned long long)t[0],t[16]/1000.0,(unsigned long long)t[1],t[17]/1000.0,(unsigned long long)t[2],t[18]/1000.0,(unsigned long long)t[3],t[19]/1000.0,
                 (unsigned long long)t[4],t[20]/1000.0,(unsigned long long)t[5],t[21]/1000.0,(unsigned long long)t[6],t[22]/1000.0,
                 (unsigned long long)t[8],t[24]/1000.0,(unsigned long long)t[9],t[25]/1000.0,(unsigned long long)t[14],t[30]/1000.0);}
            const auto work=timing();
            std::printf("PRIMITIVE_WORK copy=%u commands=%llu groups=%llu vertices=%llu\n",index,
                (unsigned long long)work.primitive_commands,(unsigned long long)work.draw_groups,(unsigned long long)work.vertices);
            std::printf("GPU_WORK copy=%u vertex_fog=%llu segments=%llu uniform_bytes=%llu texture_uploads=%llu crops=%llu conversions=%llu late_depth=%llu\n",index,
                (unsigned long long)stats.direct.vertex_fog_draws,(unsigned long long)stats.direct.segments,
                (unsigned long long)stats.direct.uniform_bytes,(unsigned long long)stats.direct.texture_uploads,
                (unsigned long long)stats.direct.resident_crops,(unsigned long long)stats.format_conversions,
                (unsigned long long)stats.late_depth_snapshots);
            const auto coherent=fb::coherence_stats();
            std::printf("COPY_METRICS copy=%u texture_api_us=%llu resident_copies=%llu resident_hits=%llu materialized=%llu cpu_reads=%llu cpu_writes=%llu coherence_us=%llu\n",
                index,(unsigned long long)work.texture_copy_us,(unsigned long long)stats.direct.resident_copies,
                (unsigned long long)stats.direct.resident_hits,(unsigned long long)stats.direct.materialized,
                (unsigned long long)coherent.cpu_reads,(unsigned long long)coherent.cpu_writes,(unsigned long long)coherent.access_us);
            std::printf("GEOM_METRICS copy=%u hits=%llu misses=%llu validated_bytes=%llu geometries=%zu programs=%zu dirty_events=%llu\n",
                index,(unsigned long long)stats.direct.geometry_hits,(unsigned long long)stats.direct.geometry_misses,
                (unsigned long long)stats.direct.geometry_validated_bytes,stats.direct.geometries,stats.direct.programs,
                (unsigned long long)gcrt::ram_tracking_faults());
        }
        // This headless capture has no VI presentation/swap. Advance the direct
        // renderer's frame lifetime explicitly so per-frame validation matches
        // the console frontend instead of caching for the entire process.
        gpu.end_frame();
    }
    void texture_copy(const sg::TextureCopy& plan, std::uint32_t at) override {
        fb::NativeRenderer::texture_copy(plan,at);
    }
    std::uint32_t peek(bool depth, int x, int y) override { return depth ? gpu.peek_depth(x, y) : gpu.peek_color(x, y); }
};

extern "C" void fb_gx_attach_renderer(void) {
    if (active_renderer) active_renderer->gpu.adopt_thread();
}

int main(int argc, char** argv) {
    if (argc != 4) { std::fprintf(stderr, "usage: capture DISC OUTPUT_DIRECTORY SECONDS\n"); return 2; }
    setvbuf(stdout, nullptr, _IOLBF, 0);
#ifdef FB_STORAGE_CONTRACT_CAPTURE
    std::puts("STORAGE_CONTRACT card=adapted writer=owned-joined rename=no-replace commit=host-directory-fsync hardware=host-only");
#endif
    destination = argv[2];
    std::filesystem::create_directories(destination);
    EGLDisplay display = eglGetPlatformDisplay(0x31dd /* EGL_PLATFORM_SURFACELESS_MESA */, EGL_DEFAULT_DISPLAY, nullptr);
    EGLint major, minor;
    if (!eglInitialize(display, &major, &minor)) { std::fprintf(stderr, "eglInitialize %x\n", eglGetError()); return 2; }
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE};
    EGLConfig config;
    EGLint count;
    if (!eglChooseConfig(display, attributes, &config, 1, &count) || count != 1) return 2;
    const EGLint context_attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
    const EGLint surface_attributes[] = {EGL_WIDTH, 640, EGL_HEIGHT, 480, EGL_NONE};
    auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
    auto surface = eglCreatePbufferSurface(display, config, surface_attributes);
    if (!eglMakeCurrent(display, surface, surface, context)) return 2;
    if (fb::environment_enabled("FB_SHADER_STAGE_CACHE")) fb::start_shader_stage_cache();
    std::printf("GL %s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    auto* renderer = new CaptureRenderer;  // alive until the bounded process exits
    active_renderer = renderer;
    if (const char* list = std::getenv("FB_PROGRAM_PREWARM")) {
        // Host check of the Switch pre-boot pool: run without FB_SHADER_CACHE so no binaries load.
        const auto warm = fb::prewarm_program_list(list, 1e9, 4096);
        std::printf("SHADER_PREWARM listed=%zu built=%zu unusable=%zu failed=%zu duplicates=%zu over_budget=%zu ms=%.0f\n",
            warm.listed, warm.built, warm.unusable, warm.failed, warm.duplicates, warm.skipped_budget, warm.ms);
    }
    const bool threaded=fb::environment_enabled("FB_GL_SUBMISSION");
    if(threaded){
        renderer->gpu.start_submission(
            [=]{if(!eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT))throw std::runtime_error("Cannot release capture EGL context");},
            [=]{if(!eglBindAPI(EGL_OPENGL_ES_API)||!eglMakeCurrent(display,surface,surface,context))throw std::runtime_error("Cannot bind capture EGL context on GL worker");},
            [=]{eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);});
        stop_graphics=[=]{renderer->gpu.stop_submission();};
        restore_egl=[=]{renderer->gpu.adopt_thread(); if(!eglMakeCurrent(display,surface,surface,context))throw std::runtime_error("Cannot restore capture EGL context");};
    }
    std::printf("GL_SUBMISSION mode=%s queue_limit=32 draw_skipping=0\n",threaded?"worker":"inline");
    const bool gx_threaded = threaded && fb::environment_enabled("FB_GX_THREAD");
    std::printf("GX_THREAD mode=%s queue_kib=2048 feed_kib=2\n", gx_threaded ? "worker" : "inline");
    gcrt::StarletOptions gx;
    gx.merge_primitives=renderer->uses_compatibility()&&fb::environment_enabled("FB_MERGE_PRIMITIVES");
    std::printf("GX_PRIMITIVES mode=%s draw_skipping=0\n",gx.merge_primitives?"merge":"separate");
    gcrt::BootOptions options;
    options.gx_thread = gx_threaded;
    options.disc = argv[1];
    if (const char* saves = std::getenv("GCRT_SAVES")) options.saves = saves;
    options.program = gcrt::linked_program();
    gcrt::sampler_add_functions(options.program.functions,options.program.count);
    if (std::getenv("FB_PROFILE")) gcrt::sampler_start(500);
    options.gx = gcrt::starlet_backend(renderer, gx);
    static gcrt::InputScript script;
    if (const char* text = std::getenv("GCRT_INPUT")) {
        std::string error;
        if (!script.parse(text, error)) { std::fprintf(stderr, "input: %s\n", error.c_str()); return 2; }
    }
    static const auto boot_ns = gcrt::now_ns();
    options.pads = [](int port) {
        gcrt::PadState pad;
        pad.connected = port == 0;
        if (port == 0) {
            const auto elapsed = gcrt::now_ns() - boot_ns;
            if (const char* path = std::getenv("GCRT_INPUT_FILE")) {
                static std::uint64_t last_poll = 0;
                static std::string previous;
                static gcrt::InputScript live;
                static bool manual = false;
                if (elapsed - last_poll >= 50000000) {
                    last_poll = elapsed;
                    manual = std::filesystem::exists(std::string(path) + ".manual");
                    std::ifstream stream(path);
                    std::string text;
                    if (stream && std::getline(stream, text)) {
                        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
                        const auto first = text.find_first_not_of(" \t");
                        if (first != std::string::npos) text.erase(0, first);
                        if (text.empty()) text = "-";
                    }
                    if (stream && text != previous) {
                        std::string error;
                        gcrt::InputScript replacement;
                        if (!replacement.parse("0:" + text, error)) gcrt::fatal("live input: %s", error.c_str());
                        live = std::move(replacement);
                        previous = text;
                        std::printf("LIVE_INPUT seconds=%.3f buttons=%s\n", elapsed/1e9, text.c_str());
                    }
                }
                if (!manual) script.apply(elapsed / 1e9, pad);
                live.apply(0, pad);
            } else script.apply(elapsed / 1e9, pad);
        }
        return pad;
    };
    options.retrace = [](std::uint32_t, std::uint64_t field) {
        fb_gx_efb_frame_end(); // no-op unless FB_DEFERRED_EFB=1 with a GX thread
        // Host check of the Trucos screen (FB_CHEATS=hp,exp,gold, e.g. 0,2,3): same code as Switch.
        static fb::GameCheats cheats;
        static const bool cheats_on = [] {
            const char* v = std::getenv("FB_CHEATS"); unsigned h = 1, e = 1, g = 1;
            if (!v || std::sscanf(v, "%u,%u,%u", &h, &e, &g) != 3) return false;
            auto& o = fb::extra_options(); o.hp_mult = h; o.exp_mult = e; o.gold_mult = g; return true;
        }();
        if (cheats_on) {
            cheats.apply();
            if (field % 600 == 0) std::printf("CHEATS field=%llu hp_restores=%llu exp_added=%llu gold_added=%llu\n", (unsigned long long)field,
                (unsigned long long)cheats.stats().hp_restored, (unsigned long long)cheats.stats().exp_added, (unsigned long long)cheats.stats().gold_added);
        }
        // Diagnostic (FB_WATCH=hexaddr): dump 32 guest bytes once a second, e.g. the HP block.
        if (const char* watch = std::getenv("FB_WATCH"); watch && field % 60 == 0) {
            const std::uint32_t at = std::uint32_t(std::strtoul(watch, nullptr, 16));
            if (gcrt::phys_ok(at & 0x3fffffffu, 32)) {
                const auto* b = static_cast<const std::uint8_t*>(gcrt::phys(at & 0x3fffffffu));
                std::printf("WATCH field=%llu %08x:", (unsigned long long)field, at);
                for (int i = 0; i < 32; i += 2) std::printf(" %04x", unsigned(b[i]) << 8 | b[i + 1]);
                std::printf("\n");
            }
        }
        if (const char* stop = std::getenv("GCRT_STOP_FILE")) {
            static auto checked = std::chrono::steady_clock::now();
            const auto now=std::chrono::steady_clock::now();
            if(now-checked>=std::chrono::milliseconds(100)) {
                checked=now;
                if(std::filesystem::exists(stop)) stop_requested=true;
            }
        }
        if (stop_requested.load()) finish_capture();
    };
    options.audio = [](const std::int16_t* samples, std::size_t frames, unsigned rate) {
        std::uint64_t nonzero = 0;
        for (std::size_t i = 0; i < frames * 2; ++i) nonzero += samples[i] != 0;
        audio_frames += frames;
        audio_nonzero_samples += nonzero;
        audio_rate = rate;
    };
    if (const char* v = std::getenv("GCRT_VERBOSE")) gcrt::verbosity = std::atoi(v);
    const double seconds = std::atof(argv[3]);
    std::thread([seconds] {
        std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<long>(seconds * 1000)));
        stop_requested = true; // Clean stop/flush on the guest thread at the next retrace.
    }).detach();
    std::string error;
    try { gcrt::boot(options, error); }
    catch (const std::exception& e) { std::fprintf(stderr, "CAPTURE_REJECTED: %s\n", e.what()); std::fflush(nullptr); std::_Exit(4); }
    std::fprintf(stderr, "boot returned: %s\n", error.c_str());
    return 1;
}
