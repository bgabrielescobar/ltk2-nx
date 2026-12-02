// Native Switch frontend for Lost Kingdoms II (GR2E52 rev0).
// Game instructions are statically translated C, not a PPC interpreter.
#include <switch.h>
#include <SDL.h>
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include "gcrt/gcrt.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/runtime.hpp"
#include "../full-runtime/renderer_adapter.hpp"
#include "../full-runtime/extra_options.hpp"
#include "../full-runtime/frontend_clock.hpp"
#include "../full-runtime/save_import.hpp"
#include "../full-runtime/log_archive.hpp"
#include "ui/extra_overlay.hpp"
#include "drawable_extent.hpp"
#include "cpu_clock.hpp"
#include "system_load.hpp"
#include "pc_sampler.hpp"
#include "../full-runtime/game_cheats.hpp"
#include "../full-runtime/audio_ring.hpp"
#include <set>
#include <vector>
#include <cmath>
#include <string>
#include "../full-runtime/program_pool.hpp"
#include "fs/fs_compat.h"
#include <starlet/gx/gles/renderer.hpp>
#include <algorithm>
#include <atomic>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>

extern "C" void fb_gx_stop(void);
extern "C" void fb_gx_efb_frame_end(void);
extern "C" void fb_gx_efb_stats(unsigned long long* out);
extern "C" unsigned long long fb_gx_range_bias_count(unsigned* last6);
extern "C" unsigned long long fb_gx_cylindrical_count();
extern "C" void fb_gx_shared_program_stats(unsigned long long* out);
extern "C" void fb_gx_texture_stats(std::uint64_t* out);
extern "C" void fb_thp_stats(unsigned long long* out);
extern "C" void fb_efb_resolve_stats(unsigned long long* out);
extern "C" volatile std::uint8_t fb_native_hle_enabled;
extern "C" std::uint64_t fb_native_hle_calls[11];
// 0.8.21: shader builder threads run on cores 1-2 (GX and GL threads), below their priority,
// never on core 0 with the guest; overrides the weak no-op in program_pool.cpp.
extern "C" void fb_builder_thread_start(unsigned) {
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, (1u << 1) | (1u << 2));
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3b);
}

static fb::PcSampler pc_sampler;
static fb::GameCheats game_cheats;
static bool profiling_enabled = false;
extern "C" void fb_sampler_register_thread(unsigned slot) { pc_sampler.register_current(slot); }
// Exit needs + and - held together this long, so a quick overlap in menus does not close the port.
static constexpr uint64_t kExitHoldNs = 1500000000ull;
static bool exit_shortcut_held(u64 buttons, uint64_t now_ns) {
    static uint64_t since = 0;
    if ((buttons & (HidNpadButton_Plus | HidNpadButton_Minus)) != (HidNpadButton_Plus | HidNpadButton_Minus)) { since = 0; return false; }
    if (!since) since = now_ns ? now_ns : 1;
    return now_ns - since >= kExitHoldNs;
}

// The package ships its shader list as programs-base.list; programs.list belongs to the
// console and keeps the programs recorded in earlier sessions. Base lines it lacks are appended.
struct ProgramListMerge { std::size_t base = 0, user = 0, appended = 0; int error = 0; };
static std::vector<std::string> read_list_lines(const char* path, bool& ends_with_newline) {
    std::vector<std::string> lines;
    ends_with_newline = true;
    FILE* f = std::fopen(path, "r");
    if (!f) return lines;
    std::string line;
    char buffer[1024];
    while (std::fgets(buffer, sizeof buffer, f)) {
        line += buffer;
        if (line.back() != '\n') continue;
        lines.push_back(line);
        line.clear();
    }
    if (!line.empty()) { ends_with_newline = false; } // cut short by an earlier exit: never joined
    std::fclose(f);
    return lines;
}
static ProgramListMerge merge_program_lists(const char* base_path, const char* user_path) {
    ProgramListMerge r;
    bool base_nl = true, user_nl = true;
    const auto base = read_list_lines(base_path, base_nl);
    const auto user = read_list_lines(user_path, user_nl);
    std::set<std::string> known;
    for (const auto& l : user) if (l[0] != '#') { known.insert(l); ++r.user; }
    std::vector<const std::string*> missing;
    for (const auto& l : base) {
        if (l[0] == '#') continue;
        ++r.base;
        if (known.insert(l).second) missing.push_back(&l);
    }
    if (missing.empty()) return r;
    FILE* f = std::fopen(user_path, "a");
    if (!f) { r.error = errno ? errno : 1; return r; }
    bool has_header = false;
    for (const auto& l : user) has_header |= l == "# starlet program list 1\n" || l == "# galaxy program list 1\n";
    if (!user_nl) std::fputc('\n', f);
    if (!has_header) std::fputs("# starlet program list 1\n", f);
    for (const auto* l : missing) if (std::fputs(l->c_str(), f) >= 0) ++r.appended;
    if (std::fclose(f) != 0) r.error = errno ? errno : 1;
    return r;
}

namespace sg = starlet::gx;
using SwitchRenderer = fb::NativeRenderer;
static EGLDisplay display = EGL_NO_DISPLAY;
static EGLSurface surface = EGL_NO_SURFACE;
static EGLContext context = EGL_NO_CONTEXT;
static EGLConfig window_config;
static int output_width=1280,output_height=720;
static PadState pads[4];
#define pad (pads[0])
static SDL_AudioDeviceID audio_device;
static SDL_AudioStream* audio_stream;
// 0.8.15: the device pulls from this ring (fades on underrun, waits for a 60 ms cushion).
static fb::AudioRing audio_ring;
static void audio_callback(void*, Uint8* stream, int bytes) {
    audio_ring.render(reinterpret_cast<int16_t*>(stream), unsigned(bytes) / 4);
}
static unsigned stream_rate;
static int saved_stdout = -1, saved_stderr = -1;
static uint64_t audio_call_us = 0, drain_call_us = 0;
static std::atomic<uint64_t> present_call_us{0}, swap_call_us{0}, limiter_sleep_us{0};
static std::atomic<uint64_t> presented_frames{0};
static std::atomic<int> pending_presents{0};
static fb::CpuClock cpu_clock;
// 0.8.24: CPU per core, GPU and RAM for the overlay (Extra > Video) and SYS_LOAD log lines.
static fb::SystemLoad system_load;
// 0.8.26: anisotropic filtering level for the renderer's mipmapped samplers (prepare_gx.py).
extern "C" int fb_gx_anisotropy;
static int max_anisotropy = 1;
static void apply_anisotropy() {
    const int want = int(fb::extra_options().anisotropy);
    __atomic_store_n(&fb_gx_anisotropy, std::max(1, std::min(want, max_anisotropy)), __ATOMIC_RELAXED);
}
static char load_text[2][96];
static std::atomic<int> load_text_index{-1};
// Optional GPU request (Extra > Video > Reloj GPU): 768 MHz is the system's docked rate, so it
// only changes portable play, and only when the system lists it. Restored and verified on exit.
static fb::CpuClock gpu_clock(PcvModuleId_GPU, PcvModule_GPU);
static constexpr u32 kGpuBoostHz = 768000000u;
static void apply_gpu_boost() {
    const bool want = access("sdmc:/switch/lostkingdoms2/normal-clock.flag", F_OK) != 0;
    if (want && gpu_clock.state() == fb::CpuClock::State::off) {
        const auto state = gpu_clock.open(kGpuBoostHz);
        gcrt::log("GPU_CLOCK request=768MHz state=%s before=%uMHz now=%uMHz (normal-clock.flag disables)\n", fb::CpuClock::name(state),
            unsigned(gpu_clock.original() / 1000000), unsigned(gpu_clock.current() / 1000000));
        if (state != fb::CpuClock::State::applied && state != fb::CpuClock::State::failed) gpu_clock.close();
    } else if (!want && gpu_clock.state() != fb::CpuClock::State::off) {
        const auto r = gpu_clock.close();
        if (r.attempted) gcrt::log("GPU_CLOCK restore expected=%uMHz observed=%uMHz verified=%d\n",
            unsigned(r.expected / 1000000), unsigned(r.observed / 1000000), r.verified);
    }
}
static fb::ExtraMenu extra_menu;
static std::mutex extra_menu_mutex;
static fb::ExtraOverlay* extra_overlay = nullptr;
static SwitchRenderer* active_renderer = nullptr;
static bool gl_worker_wanted = false;
static bool gl_worker_running = false;
static bool gx_threaded = false;
static std::thread::id main_thread_id;

extern "C" void fb_gx_attach_renderer(void) {
    if (active_renderer) active_renderer->gpu.adopt_thread();
}
struct RumblePort {
    HidVibrationDeviceHandle handles[2]{};
    s32 count = 0;
    HidNpadIdType id = HidNpadIdType_No1;
    HidNpadStyleTag style = HidNpadStyleTag_NpadFullKey;
    bool initialized = false;
    bool active = false;
};
static RumblePort rumble_ports[4];

static void apply_rumble(unsigned chan, int active) {
    if (chan >= 4) return;
    const bool want = active != 0 && fb::extra_options().rumble && !extra_menu.open();
    auto& rp = rumble_ports[chan];
    if (!padIsConnected(&pads[chan])) { rp.active = false; return; }
    const bool handheld = (chan == 0) && padIsHandheld(&pads[0]);
    const HidNpadIdType id = handheld ? HidNpadIdType_Handheld : static_cast<HidNpadIdType>(HidNpadIdType_No1 + chan);
    const u32 styles = padGetStyleSet(&pads[chan]);
    HidNpadStyleTag style = HidNpadStyleTag_NpadFullKey;
    s32 count = 1;
    if (handheld) { style = HidNpadStyleTag_NpadHandheld; count = 2; }
    else if (styles & HidNpadStyleTag_NpadJoyDual) { style = HidNpadStyleTag_NpadJoyDual; count = 2; }
    else if (styles & HidNpadStyleTag_NpadFullKey) { style = HidNpadStyleTag_NpadFullKey; count = 1; }
    else if (styles & HidNpadStyleTag_NpadJoyLeft) { style = HidNpadStyleTag_NpadJoyLeft; count = 1; }
    else if (styles & HidNpadStyleTag_NpadJoyRight) { style = HidNpadStyleTag_NpadJoyRight; count = 1; }
    if (!rp.initialized || rp.id != id || rp.style != style) {
        rp.initialized = R_SUCCEEDED(hidInitializeVibrationDevices(rp.handles, count, id, style));
        rp.count = rp.initialized ? count : 0;
        rp.id = id;
        rp.style = style;
        rp.active = false;
    }
    if (!rp.initialized || rp.active == want) return;
    HidVibrationValue val{};
    val.amp_low = want ? 0.45f : 0.0f;
    val.freq_low = 160.0f;
    val.amp_high = want ? 0.30f : 0.0f;
    val.freq_high = 320.0f;
    for (s32 i = 0; i < rp.count; ++i) hidSendVibrationValue(rp.handles[i], &val);
    rp.active = want;
}
static void stop_all_rumble() {
    for (unsigned c = 0; c < 4; ++c) apply_rumble(c, 0);
}
static void start_gl_worker() {
    if (!gl_worker_wanted || gl_worker_running || !active_renderer || display == EGL_NO_DISPLAY) return;
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT))
        throw std::runtime_error("Cannot release Switch EGL context");
    gcrt::gx_call([] {
        active_renderer->gpu.start_submission(
            [] {},
            [] { pc_sampler.register_current(2); if (!eglBindAPI(EGL_OPENGL_ES_API) || !eglMakeCurrent(display, surface, surface, context)) throw std::runtime_error("Cannot bind Switch EGL context on GL worker"); },
            [] { eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); });
    });
    gl_worker_running = true;
}
static void stop_gl_worker() {
    if (!gl_worker_running || !active_renderer) return;
    gcrt::gx_call([] { active_renderer->gpu.stop_submission(); });
    gl_worker_running = false;
    if (display != EGL_NO_DISPLAY && surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT) {
        eglBindAPI(EGL_OPENGL_ES_API);
        eglMakeCurrent(display, surface, surface, context);
    }
}
static std::atomic<float> visible_fps{0.0f};
static bool config_save_error=false;
static bool suppress_game_input=false;
static bool restart_requested=false;
static std::string nro_path="sdmc:/switch/lostkingdoms2/lostkingdoms2-switch.nro";
static uint64_t last_retrace_field=0;
static std::vector<fb::SaveCandidate> import_candidates;
static std::string pending_import;
static std::jmp_buf exit_env;
static volatile bool exit_env_ready = false;
static volatile int exit_status = 0;
static std::string exit_message_buf;
static std::string exit_reason_buf;
static constexpr const char* app_dir="sdmc:/switch/lostkingdoms2";
static constexpr const char* settings_path="sdmc:/switch/lostkingdoms2/extra.ini";
static bool graphics_resize(unsigned height);

static void sync_runtime_log() {
    std::fflush(nullptr);
    fsync(fileno(stdout));
}
// The 0.8.5 console profile still had ~6.6% of guest samples in fsFileWrite: the 2 s report's
// fflush ran on the guest thread. A low-priority thread now writes the buffered log; the guest
// only appends to the 64 KiB buffer. Exit paths still flush synchronously (sync_runtime_log).
static Thread log_flush_thread;
static std::atomic<bool> log_flush_wanted{false}, log_flush_running{false};
static void log_flush_main(void*) {
    while (log_flush_running.load(std::memory_order_acquire)) {
        svcSleepThread(50000000ull);
        if (log_flush_wanted.exchange(false, std::memory_order_acq_rel)) {
            std::fflush(stdout);
            std::fflush(stderr);
        }
    }
}
static void start_log_flush_thread() {
    log_flush_running.store(true, std::memory_order_release);
    if (R_FAILED(threadCreate(&log_flush_thread, log_flush_main, nullptr, nullptr, 0x4000, 0x3b, -2)) ||
        R_FAILED(threadStart(&log_flush_thread))) {
        log_flush_running.store(false);
        return;
    }
}
static void stop_log_flush_thread() {
    if (!log_flush_running.exchange(false)) return;
    threadWaitForExit(&log_flush_thread);
    threadClose(&log_flush_thread);
}
static void request_log_flush() {
    if (log_flush_running.load(std::memory_order_acquire)) log_flush_wanted.store(true, std::memory_order_release);
    else std::fflush(stdout);
}

static uint64_t real_ns(){timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return uint64_t(t.tv_sec)*1000000000ull+t.tv_nsec;}
static unsigned menu_buttons(){
    const auto down=padGetButtonsDown(&pad);unsigned bits=0;
    if(down&HidNpadButton_Up)bits|=fb::extra_up;
    if(down&HidNpadButton_Down)bits|=fb::extra_down;
    if(down&HidNpadButton_Left)bits|=fb::extra_left;
    if(down&HidNpadButton_Right)bits|=fb::extra_right;
    if(down&HidNpadButton_A)bits|=fb::extra_accept;
    if(down&HidNpadButton_B)bits|=fb::extra_back;
    if(down&HidNpadButton_Minus)bits|=fb::extra_toggle;
    return bits;
}
static void save_menu_options(){
    const bool applied=graphics_resize(fb::extra_options().output_height);
    config_save_error=!fb::save_extra_options(settings_path)||!applied;
    if(config_save_error)gcrt::log("Extra settings: save/commit failed\n");
    const auto& o=fb::extra_options();
    gcrt::log("EXTRA fps_visible=%d limit=%u quality=%u output=%dx%d saved=%d\n",o.show_fps,o.fps_limit,o.quality,output_width,output_height,!config_save_error);
}

// Always runs on runtime_main's 4 MiB libnx thread stack (never on a guest fiber stack).
static void perform_shutdown() {
    exit_env_ready = false;
    stop_log_flush_thread();
    fb_si_rumble_callback = nullptr;
    stop_all_rumble();
    int status = exit_status;
    std::string final_message = exit_message_buf;
    const std::string reason = exit_reason_buf.empty() ? "unknown" : exit_reason_buf;
    const bool had_import = !pending_import.empty();
    if (active_renderer) {
        gcrt::gx_drain();
        stop_gl_worker();
        fb_gx_stop();
        active_renderer->gpu.adopt_thread();
    } else {
        fb_gx_stop();
    }
    gcrt::memory_cards_flush();
    gcrt::log("EXIT_STAGE card_flush=returned\n");
    gcrt::log("NATIVE_HLE enabled=%u mtx_concat=%llu mtx_inv=%llu sin=%llu cos=%llu memmove=%llu memset=%llu mtx_id=%llu mtx_vec=%llu mtx_vec_sr=%llu vec_norm=%llu vec_mag=%llu\n",
        unsigned(fb_native_hle_enabled),
        (unsigned long long)fb_native_hle_calls[0], (unsigned long long)fb_native_hle_calls[1],
        (unsigned long long)fb_native_hle_calls[2], (unsigned long long)fb_native_hle_calls[3],
        (unsigned long long)fb_native_hle_calls[4], (unsigned long long)fb_native_hle_calls[5],
        (unsigned long long)fb_native_hle_calls[6], (unsigned long long)fb_native_hle_calls[7],
        (unsigned long long)fb_native_hle_calls[8], (unsigned long long)fb_native_hle_calls[9],
        (unsigned long long)fb_native_hle_calls[10]);
    {
        unsigned long long dc[3] = {};
        fb_disc_cache_stats(dc);
        gcrt::log("DISC_CACHE hits=%llu misses=%llu read_KiB=%.0f\n", dc[0], dc[1], double(dc[2]) / 1024.0);
    }
    if (profiling_enabled) {
        pc_sampler.stop();
        pc_sampler.report([](const char* f, auto... a) { gcrt::log(f, a...); }, 25, false);
        mkdir("sdmc:/switch/lostkingdoms2/logs", 0777);
        const bool dumped = pc_sampler.dump("sdmc:/switch/lostkingdoms2/logs/profile-pcs.txt");
        fb_switch_commit_folder("sdmc:/switch/lostkingdoms2/logs");
        gcrt::log("PROF_DUMP path=sdmc:/switch/lostkingdoms2/logs/profile-pcs.txt ok=%d\n", dumped);
    }
    sync_runtime_log();
    gcrt::events_stop();
    if (gpu_clock.state() != fb::CpuClock::State::off) {
        const auto r = gpu_clock.close();
        if (r.attempted) gcrt::log("GPU_CLOCK restore expected=%uMHz observed=%uMHz verified=%d\n",
            unsigned(r.expected / 1000000), unsigned(r.observed / 1000000), r.verified);
    }
    system_load.stop();
    const auto restored_clock=cpu_clock.close();
    if(restored_clock.attempted)gcrt::log("CPU_CLOCK restore expected=%uMHz observed=%uMHz verified=%d\n",
        unsigned(restored_clock.expected/1000000),unsigned(restored_clock.observed/1000000),restored_clock.verified);
    if(!restored_clock.verified){status=1;final_message+="\nCPU clock restoration could not be verified. See runtime.log.";}
    if(had_import){
        const auto result=fb::import_save(pending_import,"sdmc:/switch/lostkingdoms2/saves/USA/Card A","sdmc:/switch/lostkingdoms2/saves/backups",fb_switch_commit_folder);
        final_message=result.message;
        if(!result.backup.empty())final_message+="\nBackup: "+result.backup;
        if(!result.durable)status=1;
        gcrt::log("SAVE_IMPORT installed=%d durable=%d source=%s backup=%s\n",result.installed,result.durable,pending_import.c_str(),result.backup.c_str());
    }
    if (audio_device) {
        SDL_PauseAudioDevice(audio_device, 1);
        SDL_ClearQueuedAudio(audio_device);
        SDL_CloseAudioDevice(audio_device);
        audio_device = 0;
    }
    if (audio_stream) { SDL_FreeAudioStream(audio_stream); audio_stream = nullptr; }
    SDL_Quit();
    if (display != EGL_NO_DISPLAY) {
        if (context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE) {
            glFinish();
            delete extra_overlay;
            extra_overlay = nullptr;
            delete active_renderer;
            active_renderer = nullptr;
            glFinish();
        }
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface != EGL_NO_SURFACE) { eglDestroySurface(display, surface); surface = EGL_NO_SURFACE; }
        if (context != EGL_NO_CONTEXT) { eglDestroyContext(display, context); context = EGL_NO_CONTEXT; }
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        nwindowReleaseBuffers(nwindowGetDefault());
        nwindowSetDimensions(nwindowGetDefault(), 1280, 720);
    }
    if (status != 0) restart_requested = false;
    gcrt::log("EXIT_RESULT status=%d reason=%s message=%s\n",status,reason.c_str(),final_message.c_str());
    sync_runtime_log();
    fb_switch_commit_folder(app_dir);
    if (restart_requested) return;
    if (status != 0 || had_import) {
        consoleInit(nullptr);
        if (saved_stdout >= 0) dup2(saved_stdout, fileno(stdout));
        if (saved_stderr >= 0) dup2(saved_stderr, fileno(stderr));
        std::printf("Lost Kingdoms II Switch Port\n\n%s\n\nLog: sdmc:/switch/lostkingdoms2/runtime.log\n\nPress + to exit.\n", final_message.c_str());
        while (appletMainLoop()) {
            padUpdate(&pad);
            if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
            consoleUpdate(nullptr);
        }
        consoleExit(nullptr);
    }
}

static void finish(int status, const char* message,const char* reason) __attribute__((noreturn));
static void finish(int status, const char* message,const char* reason) {
    gcrt::log("EXIT_REQUEST status=%d reason=%s field=%llu held=%016llx menu=%u message=%s\n",
        status,reason,(unsigned long long)last_retrace_field,(unsigned long long)padGetButtons(&pad),unsigned(extra_menu.screen()),message);
    sync_runtime_log();
    exit_status = status;
    exit_message_buf = message ? message : "";
    exit_reason_buf = reason ? reason : "unknown";
    if (exit_env_ready && std::this_thread::get_id() == main_thread_id) std::longjmp(exit_env, 1);
    if (std::this_thread::get_id() != main_thread_id) std::_Exit(status);
    perform_shutdown();
    std::exit(status);
}
extern "C" void fb_switch_fatal(void) { finish(1, "Runtime stopped. See runtime.log for the exact error.","runtime-fatal"); }
void fb_ax_switch_failure() { fb_switch_fatal(); }

static bool graphics_extent(int requested_width,int requested_height){
    EGLint egl_width=0,egl_height=0;u32 native_width=0,native_height=0;
    const bool egl_ok=eglQuerySurface(display,surface,EGL_WIDTH,&egl_width)&&eglQuerySurface(display,surface,EGL_HEIGHT,&egl_height);
    const bool native_ok=R_SUCCEEDED(nwindowGetDimensions(nwindowGetDefault(),&native_width,&native_height));
    const auto extent=fb::resolve_drawable_extent(requested_width,requested_height,egl_ok,egl_width,egl_height,native_ok,int(native_width),int(native_height));
    gcrt::log("OUTPUT requested=%dx%d EGL=%dx%d egl_ok=%d NWindow=%ux%u native_ok=%d valid=%d\n",requested_width,requested_height,egl_width,egl_height,egl_ok,native_width,native_height,native_ok,extent.width>0);
    if(!extent.width)return false;
    output_width=extent.width;output_height=extent.height;
    gcrt::log("OUTPUT actual=%dx%d source=%s (presentation; original game detail)\n",output_width,output_height,extent.from_native_window?"NWindow":"EGL+NWindow");
    return true;
}

static bool graphics_init() {
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_ES_API)) return false;
    const EGLint attributes[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE};
    EGLint count = 0;
    if (!eglChooseConfig(display, attributes, &window_config, 1, &count) || count != 1) return false;
    output_height=int(fb::extra_options().output_height);output_width=output_height*16/9;
    if(R_FAILED(nwindowSetDimensions(nwindowGetDefault(),output_width,output_height)))return false;
    surface = eglCreateWindowSurface(display, window_config, nwindowGetDefault(), nullptr);
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
    context = eglCreateContext(display, window_config, EGL_NO_CONTEXT, version);
    if(surface==EGL_NO_SURFACE||context==EGL_NO_CONTEXT||!eglMakeCurrent(display, surface, surface, context))return false;
    return graphics_extent(output_width,output_height);
}

static bool graphics_resize(unsigned height){
    if(height==unsigned(output_height))return true;
    if(height!=720&&height!=1080)return false;
    const bool was_worker = gl_worker_running;
    stop_gl_worker();
    const int old_width=output_width,old_height=output_height,w=int(height)*16/9,h=int(height);
    glFinish();
    if(!eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT)){fb::extra_options().output_height=unsigned(old_height);if(was_worker)start_gl_worker();return false;}
    if(!eglDestroySurface(display,surface)){eglMakeCurrent(display,surface,surface,context);fb::extra_options().output_height=unsigned(old_height);if(was_worker)start_gl_worker();return false;}
    surface=EGL_NO_SURFACE;
    nwindowReleaseBuffers(nwindowGetDefault());
    if(R_SUCCEEDED(nwindowSetDimensions(nwindowGetDefault(),w,h))){
        surface=eglCreateWindowSurface(display,window_config,nwindowGetDefault(),nullptr);
        if(surface!=EGL_NO_SURFACE&&eglMakeCurrent(display,surface,surface,context)){
            if(graphics_extent(w,h)){if(was_worker)start_gl_worker();return true;}
        }
    }
    gcrt::log("OUTPUT resize rejected: requested=%dx%d EGL=%04x; restoring=%dx%d\n",w,h,eglGetError(),old_width,old_height);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    if(surface!=EGL_NO_SURFACE)eglDestroySurface(display,surface);
    nwindowReleaseBuffers(nwindowGetDefault());
    if(R_FAILED(nwindowSetDimensions(nwindowGetDefault(),old_width,old_height)))gcrt::fatal("Cannot restore window dimensions");
    surface=eglCreateWindowSurface(display,window_config,nwindowGetDefault(),nullptr);
    if(surface==EGL_NO_SURFACE||!eglMakeCurrent(display,surface,surface,context))gcrt::fatal("Cannot restore EGL surface");
    if(!graphics_extent(old_width,old_height))gcrt::fatal("Cannot verify restored window dimensions");
    fb::extra_options().output_height=unsigned(old_height);
    if(was_worker)start_gl_worker();
    return false;
}

static gcrt::PadState controller(int port) {
    gcrt::PadState result;
    if (port < 0 || port >= 4) return result;
    PadState& p = pads[port];
    result.connected = padIsConnected(&p);
    if (!result.connected) return result;
    if (extra_menu.open()) return result;
    if (port == 0 && suppress_game_input) { if (padGetButtons(&p)) return result; suppress_game_input = false; }
    const u64 buttons = padGetButtons(&p);
    const struct { u64 nx; unsigned gc; } mapping[] = {
        {HidNpadButton_Left, 0}, {HidNpadButton_Right, 1}, {HidNpadButton_Down, 2}, {HidNpadButton_Up, 3},
        {HidNpadButton_ZL | HidNpadButton_ZR, 4}, {HidNpadButton_R, 5}, {HidNpadButton_L, 6},
        {HidNpadButton_A, 8}, {HidNpadButton_B, 9}, {HidNpadButton_X, 10}, {HidNpadButton_Y, 11}, {HidNpadButton_Plus, 12}};
    for (const auto& entry : mapping) if (buttons & entry.nx) result.buttons |= 1u << entry.gc;
    const auto left = padGetStickPos(&p, 0), right = padGetStickPos(&p, 1);
    auto axis = [](s32 value) { return static_cast<uint8_t>(std::clamp((int(value) + 32768) >> 8, 0, 255)); };
    result.stick_x = axis(left.x); result.stick_y = axis(left.y);
    const auto& eo = fb::extra_options();
    result.cstick_x = eo.invert_cam_x ? uint8_t(255 - axis(right.x)) : axis(right.x);
    result.cstick_y = eo.invert_cam_y ? uint8_t(255 - axis(right.y)) : axis(right.y);
    result.trigger_l = (buttons & HidNpadButton_L) ? 255 : 0;
    result.trigger_r = (buttons & HidNpadButton_R) ? 255 : 0;
    return result;
}

// Dynamic rate control (0.8.11). The 0.8.10 console log showed SDL's queue draining steadily
// even at 30 FPS (110 ms -> 0 every 10-20 s): the guest's AX output arrives ~0.5-1 % slower
// than the 48 kHz device consumes it, so a fixed resampler always ran dry. This linear
// resampler steers the queue toward kTargetMs by stretching or squeezing up to 2 % (a pitch
// change far below audibility); the cushion below remains only for long stalls.
static double drc_position = 0;           // read position in input frames; -1 is drc_previous
static int16_t drc_previous[2] = {0, 0};  // last input frame of the previous block
static double drc_adjust = 0;             // last correction applied, for the AUDIO log line
static void audio(const int16_t* samples, size_t frames, unsigned rate) {
    fb::AccumulateTime time(audio_call_us);
    if (!frames || !rate) return;
    if (rate != stream_rate) { stream_rate = rate; drc_position = 0; drc_previous[0] = drc_previous[1] = 0; }
    constexpr double kTargetMs = 60;
    const double queued_ms = audio_ring.fill() / 48.0;
    // Up to 2 % normally; a backlog after a stall (over 150 ms) drains at up to 6 % instead of
    // building latency (the old queue was cleared above 250 ms, an audible cut).
    const double max_adjust = queued_ms > 150 ? 0.06 : 0.02;
    drc_adjust = std::clamp((kTargetMs - queued_ms) / kTargetMs, -1.0, 1.0) * max_adjust;
    const double step = double(rate) / 48000.0 * (1.0 - drc_adjust);   // input frames per output frame
    static std::vector<int16_t> out;
    out.clear();
    out.reserve(size_t(double(frames) / step + 4) * 2);
    const auto at = [&](long i, int channel) -> double { return i < 0 ? drc_previous[channel] : samples[size_t(i) * 2 + channel]; };
    double p = drc_position;
    const double last = double(frames) - 1;
    while (p < last) {
        const long i = long(std::floor(p));
        const double f = p - double(i);
        for (int c = 0; c < 2; ++c) out.push_back(int16_t(std::lround(at(i, c) * (1 - f) + at(i + 1, c) * f)));
        p += step;
    }
    drc_position = p - double(frames);
    drc_previous[0] = samples[(frames - 1) * 2]; drc_previous[1] = samples[(frames - 1) * 2 + 1];
    if (!out.empty()) audio_ring.push(out.data(), unsigned(out.size() / 2));
}

static void run_guest_boot(SwitchRenderer* renderer, bool strict_textures, bool synchronous_copies);

static void runtime_main(void*) {
    main_thread_id = std::this_thread::get_id();
    mkdir(app_dir, 0777);
    saved_stdout = dup(fileno(stdout));
    saved_stderr = dup(fileno(stderr));
    {
        const auto archive=fb::archive_runtime_log("sdmc:/switch/lostkingdoms2/runtime.log",
            "sdmc:/switch/lostkingdoms2/logs",real_ns(),fb_switch_commit_folder);
        if (!std::freopen("sdmc:/switch/lostkingdoms2/runtime.log", archive.error?"a":"w", stdout)) std::exit(1);
        dup2(fileno(stdout), fileno(stderr));
        // Full buffering for stdout AND stderr: unbuffered stderr caused ~150 synchronous SD IPC
        // writes per DKGL_PERF line on Core 2 (~115-143 ms freeze every 2 s). Flushed by background thread.
        static char log_buffer[64 * 1024];
        static char err_buffer[16 * 1024];
        setvbuf(stdout, log_buffer, _IOFBF, sizeof log_buffer);
        setvbuf(stderr, err_buffer, _IOFBF, sizeof err_buffer);
        if (access("sdmc:/switch/lostkingdoms2/unbuffered-dkgl-log.flag", F_OK) == 0) setenv("DKGL_SYNC_LOG", "1", 1);
        if (access("sdmc:/switch/lostkingdoms2/exact-depth-blit.flag", F_OK) == 0) setenv("FB_DEPTH_RESOLVE_BLIT", "1", 1);
        if (access("sdmc:/switch/lostkingdoms2/exact-efb-dirty.flag", F_OK) == 0) setenv("FB_EFB_EXACT_DIRTY", "1", 1);
        if (access("sdmc:/switch/lostkingdoms2/full-efb-resolve.flag", F_OK) == 0) setenv("FB_EFB_FULL_RESOLVE", "1", 1);
        if (access("sdmc:/switch/lostkingdoms2/no-disc-cache.flag", F_OK) == 0) setenv("FB_NO_DISC_CACHE", "1", 1);
        start_log_flush_thread();
        padConfigureInput(4, HidNpadStyleSet_NpadStandard);
        padInitializeDefault(&pads[0]);
        padInitialize(&pads[1], HidNpadIdType_No2);
        padInitialize(&pads[2], HidNpadIdType_No3);
        padInitialize(&pads[3], HidNpadIdType_No4);
        for (int i = 0; i < 4; ++i) padUpdate(&pads[i]);
        fb_si_rumble_callback = apply_rumble;
        fb_native_hle_enabled = access("sdmc:/switch/lostkingdoms2/no-native-hle.flag", F_OK) == 0 ? 0 : 1;
        const bool want_profiler = access("sdmc:/switch/lostkingdoms2/profile.flag", F_OK) == 0;
        gcrt::log("Lost Kingdoms II native port 0.8.45\n");
        gcrt::log("BUILD inline_guest_access=1 gx_wake_on_wait=1 pc_sampler=2 shader_list_merge=1 exit_hold_ms=1500 deferred_efb=1 log_buffered=1 cheats=1 range_bias=approximate audio_drc=2pct audio_ring=fade5ms_resume60ms_drain6pct gpu_boost_option=0 gpu_clock_auto=1 skip_rejected=1 cylindrical=approximate shared_programs=1 program_limit=4096 disc_patch=1 language_option=1 texture_stats=1 async_shaders=opt-in system_load=1 thp_native=1 anisotropy=1 ui=roboto efb_scale=option efb_snapshots=1 prewarm_duplicates=0 efb_margin=64x2 log_flush_thread=1 log_line_flush=0 profiler_requested=%d dkgl_log_buffered=1 depth_resolve_shader=1 menu_v2=1 fsr1_fixed=1 gpu_queue_fixed=2 auto_restart=1 ram_sbrk=1 dkgl_teardown=1 native_hle=%u dkgl_tl_check=1 efb_dirty_exact=1 controls_menu=1 psq_fast=1 wgp_inline=1 disc_cache_4m=1 native_hle_v2=1 frame_pacing=hw_swap2 log_flush_30s=1 efb_subrect_resolve=1 dkgl_vbo_cache=1\n", int(want_profiler), unsigned(fb_native_hle_enabled));
        gcrt::log("LOG_ARCHIVE previous=%s error=%d append=%d\n",archive.path.c_str(),archive.error,archive.error!=0);
    }
    const auto applet_type = appletGetAppletType();
    if (applet_type != AppletType_Application && applet_type != AppletType_SystemApplication)
        finish(1, "Launch hbmenu in application mode: hold R while opening a game, then start this port.","applet-mode");
    if (SDL_Init(SDL_INIT_AUDIO) != 0) finish(1, "Audio initialization failed. See runtime.log.","audio-init");
    SDL_AudioSpec requested{};
    requested.freq = 48000; requested.format = AUDIO_S16SYS; requested.channels = 2; requested.samples = 1024; requested.callback = audio_callback;
    audio_device = SDL_OpenAudioDevice(nullptr, 0, &requested, nullptr, 0);
    if (!audio_device) finish(1, "Cannot open audio output. See runtime.log.","audio-device");
    // Plays silence until the ring holds its first 60 ms cushion.
    SDL_PauseAudioDevice(audio_device, 0);
    if(fb_switch_recover_file(settings_path)!=0)finish(1,"Cannot recover previous Extra settings. See runtime.log.","settings-recovery");
    fb::load_extra_options(settings_path);
    fb::extra_options().quality = 3;
    fb::extra_options().gpu_frames = 2;
    fb::extra_options().fast_start = false;
    fb_present_quality = 3;
    extra_menu.capture_boot();
#ifndef FB_DKGL
    // 0.8.32: the Mesa build saves every shader source it creates (shader_dump.cpp) so the deko3d
    // build's precompiled pack covers everything this console draws (docs/DEKO3D.md).
    mkdir("sdmc:/switch/lostkingdoms2/shader-sources", 0777);
    setenv("FB_DUMP_SHADERS", "sdmc:/switch/lostkingdoms2/shader-sources", 1);
#endif
    // Language is fixed for the session: the disc overlay patches the FST before the game boots.
    if (fb::extra_options().spanish) unsetenv("GCRT_DISC_PATCH_OFF"); else setenv("GCRT_DISC_PATCH_OFF", "1", 1);
    gcrt::log("LANGUAGE %s (Extra > Idioma; applies on restart)\n", fb::extra_options().spanish ? "spanish-overlay" : "english-original");
    // 0.8.25: THP movie frames decode natively (thp_native.cpp); thp-guest.flag keeps the SDK code.
    setenv("FB_THP", access("sdmc:/switch/lostkingdoms2/thp-guest.flag", F_OK) == 0 ? "guest" : "native", 1);
    gcrt::log("THP_DECODER %s (thp-guest.flag selects the SDK code)\n", std::getenv("FB_THP"));
    mkdir("sdmc:/switch/lostkingdoms2/imports",0777);
    if (!graphics_init()) finish(1, "Cannot initialize GLES 3.1. See runtime.log.","graphics-init");
    extra_overlay=new fb::ExtraOverlay;
    GLint binary_formats=0;glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS,&binary_formats);
    if(access("sdmc:/switch/lostkingdoms2/no-shader-cache.flag",F_OK)!=0){
        const int created=mkdir("sdmc:/switch/lostkingdoms2/shader-cache",0777),directory_error=created?errno:0;
        const bool directory_ready=!created||directory_error==EEXIST;
        if(directory_ready)setenv("FB_SHADER_CACHE","sdmc:/switch/lostkingdoms2/shader-cache",1);
        else unsetenv("FB_SHADER_CACHE");
        gcrt::log("Shader cache: binary_formats=%d directory_ready=%d errno=%d binaries=%d program_list=%d\n",binary_formats,directory_ready,directory_error,binary_formats>0&&directory_ready,directory_ready);
    }
    gcrt::log("GL %s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    const bool strict_textures = access("sdmc:/switch/lostkingdoms2/strict-textures.flag", F_OK) == 0;
    setenv("FB_VERIFY_TEXTURES", strict_textures ? "1" : "0", 1);
    setenv("FB_VERTEX_FOG",access("sdmc:/switch/lostkingdoms2/pixel-fog.flag",F_OK)==0?"0":"1",1);
    const bool synchronous_copies = access("sdmc:/switch/lostkingdoms2/sync-copies.flag", F_OK) == 0;
    setenv("FB_RESIDENT_COPIES", synchronous_copies ? "0" : "1", 1);
    const bool ram_tracking = access("sdmc:/switch/lostkingdoms2/no-ram-tracking.flag", F_OK) != 0;
    setenv("FB_RAM_TRACKING", ram_tracking ? "1" : "0", 1);
    const bool exact_efb = access("sdmc:/switch/lostkingdoms2/exact-efb-peeks.flag", F_OK) == 0;
    setenv("FB_DEFERRED_EFB", exact_efb ? "0" : "1", 1);
    gcrt::log("EFB_ACCESS peeks=%s (exact-efb-peeks.flag keeps every peek a live GPU read)\n",
        exact_efb ? "live" : "deferred-one-frame");
    gcrt::log("PERF clock_us=%llu texture_strict=%d ram_tracking=%d\n", (unsigned long long)fb::performance_us(), strict_textures, ram_tracking);
    if(std::getenv("FB_SHADER_CACHE")){
        const auto merge=merge_program_lists("sdmc:/switch/lostkingdoms2/shader-cache/programs-base.list","sdmc:/switch/lostkingdoms2/shader-cache/programs.list");
        gcrt::log("SHADER_LIST base=%zu user_before=%zu appended=%zu error=%d\n",merge.base,merge.user,merge.appended,merge.error);
    }
    // 0.8.21 compiled shaders on builder threads in a second EGL context. The 0.8.22 console log
    // shows Switch Mesa does not share program objects between those contexts: a builder program
    // with 3 uniform blocks is a different program (0 blocks) under the same name on the GL thread,
    // so draws ran with wrong programs (crash in the intro movie, hang at the title). 0.8.23 links
    // synchronously again; async-shaders.flag keeps the experiment for other drivers only.
    const bool async_shaders=binary_formats<=0&&std::getenv("FB_SHADER_CACHE")&&access("sdmc:/switch/lostkingdoms2/async-shaders.flag",F_OK)==0;
    if(async_shaders){
        setenv("FB_ASYNC_SHADERS","1",1);
        if(access("sdmc:/switch/lostkingdoms2/no-shader-prewarm.flag",F_OK)!=0)setenv("FB_SHADER_LIST","sdmc:/switch/lostkingdoms2/shader-cache/programs.list",1);
    }else unsetenv("FB_ASYNC_SHADERS");
    // 0.8.27: internal resolution (Extra > Video > Resolucion interna), read when the EFB is allocated.
    {
        const unsigned scale = fb::extra_options().internal_scale;
        setenv("FB_EFB_SCALE", std::to_string(scale < 1 ? 1 : scale > 3 ? 3 : scale).c_str(), 1);
        gcrt::log("EFB_SCALE %ux (%ux%u internal; Extra > Video > Resolucion 3D, applies at start)\n",
            scale, 640 * scale, 480 * scale);
    }
    // 0.8.29: fragment ubershader (Extra > Video > Shaders), read when programs are planned:
    // a new TEV setup reuses the program linked for its vertex program instead of compiling.
    {
        const bool uber = access("sdmc:/switch/lostkingdoms2/ubershader.flag", F_OK) == 0;
        setenv("FB_UBERSHADER", uber ? "1" : "0", 1);
        gcrt::log("UBERSHADER %s (ubershader.flag experiment; GPU-bound on Switch, see kit)\n", uber ? "on" : "off");
    }
    auto* renderer = new SwitchRenderer;
    active_renderer = renderer;
    const unsigned queued_frames=access("sdmc:/switch/lostkingdoms2/two-frames.flag",F_OK)==0?2:fb::extra_options().gpu_frames;
    renderer->gpu.set_frames_in_flight(queued_frames);
    gcrt::log("GPU frames_in_flight=%u\n",queued_frames);
    if(async_shaders){
        const auto b=renderer->gpu.program_builder();
        gcrt::log("SHADER_ASYNC running=%d list=%d (async-shaders.flag experiment)\n",b.running,std::getenv("FB_SHADER_LIST")!=nullptr);
    }else if(binary_formats<=0&&std::getenv("FB_SHADER_CACHE")&&access("sdmc:/switch/lostkingdoms2/no-shader-prewarm.flag",F_OK)!=0){
        const auto warm=fb::prewarm_program_list("sdmc:/switch/lostkingdoms2/shader-cache/programs.list",25000.0,2048);
        gcrt::log("SHADER_PREWARM listed=%zu built=%zu unusable=%zu failed=%zu duplicates=%zu over_budget=%zu ms=%.0f\n",
            warm.listed,warm.built,warm.unusable,warm.failed,warm.duplicates,warm.skipped_budget,warm.ms);
        if(warm.uber_built||warm.uber_disabled)
            gcrt::log("UBERSHADER_PREWARM built=%zu max_link_ms=%.0f state=%s\n",warm.uber_built,warm.uber_max_ms,
                warm.uber_disabled?"disabled (link too slow; option reset to Normal)":"on");
        // A driver too slow for the ubershader would cost the same wait on every start: the option
        // goes back to Normal, so the next start prewarms the specialised shaders only.
        if(warm.uber_disabled&&fb::extra_options().ubershader){
            fb::extra_options().ubershader=false;
            fb::save_extra_options(settings_path);
        }
    }else gcrt::log("SHADER_PREWARM disabled binaries=%d\n",binary_formats>0);
    if(access("sdmc:/switch/lostkingdoms2/normal-clock.flag",F_OK)!=0){
        const auto state=cpu_clock.open(1785000000u);
        gcrt::log("CPU_CLOCK request=1785MHz state=%s before=%uMHz now=%uMHz (GPU/memory unchanged; normal-clock.flag disables)\n",
            fb::CpuClock::name(state),unsigned(cpu_clock.original()/1000000),unsigned(cpu_clock.current()/1000000));
    }else gcrt::log("CPU_CLOCK request=none (normal-clock.flag)\n");
    apply_gpu_boost();
    {
        const char* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        GLfloat max_level = 1.0f;
        if (extensions && std::strstr(extensions, "GL_EXT_texture_filter_anisotropic")) glGetFloatv(0x84FF /* GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT */, &max_level);
        max_anisotropy = int(max_level);
        apply_anisotropy();
        gcrt::log("ANISOTROPY max=%d selected=%u applied=%d\n", max_anisotropy, fb::extra_options().anisotropy, fb_gx_anisotropy);
    }
    system_load.start();
    const bool hw_frame_pacing = access("sdmc:/switch/lostkingdoms2/no-frame-pacing.flag", F_OK) != 0;
    gcrt::log("FRAME_PACING mode=%s (no-frame-pacing.flag disables)\n", hw_frame_pacing ? "hw_swap2" : "legacy_60hz");
    if (gpu_clock.state() == fb::CpuClock::State::off) gcrt::log("GPU_CLOCK request=none (normal-clock.flag)\n");
    renderer->gpu.set_swap([hw_frame_pacing] {
        static uint64_t next_swap_ns=0;
        static int active_swap_interval=-1;
        const auto now=real_ns();
        bool menu_is_open = false;
        {
            std::lock_guard<std::mutex> lock(extra_menu_mutex);
            menu_is_open = extra_menu.open();
            const int want_interval = (hw_frame_pacing && !menu_is_open) ? 2 : 1;
            if (want_interval != active_swap_interval) {
                eglSwapInterval(display, want_interval);
                active_swap_interval = want_interval;
            }
            if (!hw_frame_pacing || menu_is_open) {
                const auto interval=1000000000ull/(menu_is_open?60:fb::extra_options().fps_limit);
                if(next_swap_ns>now&&next_swap_ns-now<interval){
                    svcSleepThread(next_swap_ns-now);
                    if(!menu_is_open)limiter_sleep_us.fetch_add((next_swap_ns-now)/1000, std::memory_order_relaxed);
                }
                next_swap_ns=real_ns()+interval;
            } else {
                next_swap_ns = 0;
            }
            const int load_index=load_text_index.load(std::memory_order_acquire);
            extra_overlay->render(extra_menu,visible_fps.load(std::memory_order_relaxed),output_width,output_height,config_save_error,
                load_index>=0?load_text[load_index]:nullptr);
        }
        const auto swap_begin=fb::performance_us();
        if (!eglSwapBuffers(display, surface)) throw std::runtime_error("eglSwapBuffers failed");
        if(!menu_is_open)swap_call_us.fetch_add(fb::performance_us()-swap_begin, std::memory_order_relaxed);
    });
    gl_worker_wanted = access("sdmc:/switch/lostkingdoms2/no-gl-worker.flag", F_OK) != 0;
    if (gl_worker_wanted) start_gl_worker();
    gcrt::log("GL_SUBMISSION mode=%s queue_limit=32 draw_skipping=0 (no-gl-worker.flag disables)\n", gl_worker_running ? "worker" : "inline");
    gx_threaded = gl_worker_running && (access("sdmc:/switch/lostkingdoms2/no-gx-thread.flag", F_OK) != 0);
    gcrt::log("GX_THREAD mode=%s queue_kib=2048 feed_kib=2 (no-gx-thread.flag disables)\n", gx_threaded ? "worker" : "inline");
    // Anchor shutdown on runtime_main's real 4 MiB libnx thread stack so finish()
    // called from any guest fiber unwinds here before tearing down SDL/GL/EGL/NWindow.
    if (setjmp(exit_env) == 0) {
        exit_env_ready = true;
        run_guest_boot(renderer, strict_textures, synchronous_copies);
    }
    perform_shutdown();
}

static void run_guest_boot(SwitchRenderer* renderer, bool strict_textures, bool synchronous_copies) {
    gcrt::BootOptions options;
    options.disc = "sdmc:/switch/lostkingdoms2/game.rvz";
    options.saves = "sdmc:/switch/lostkingdoms2/saves";
    gcrt::log("Memory card folder: %s; flush on exit enabled\n", options.saves.c_str());
    options.program = gcrt::linked_program();
    gcrt::StarletOptions gx;
    gx.merge_primitives=renderer->uses_compatibility()&&!strict_textures&&access("sdmc:/switch/lostkingdoms2/separate-primitives.flag",F_OK)!=0;
    gcrt::log("GX_PRIMITIVES mode=%s normal_latch=run-aware draw_skipping=0\n",gx.merge_primitives?"merge":"separate");
    options.gx = gcrt::starlet_backend(renderer, gx);
    options.gx_thread = gx_threaded;
    options.pads = controller;
    options.audio = audio;
    options.retrace = [renderer,synchronous_copies](uint32_t xfb, uint64_t field) {
        last_retrace_field=field;
        fb_gx_efb_frame_end();
        game_cheats.apply();
        for (int i = 0; i < 4; ++i) padUpdate(&pads[i]);
        const u64 buttons = padGetButtons(&pad);
        const auto down=padGetButtonsDown(&pad);
        if(down&(HidNpadButton_ZL|HidNpadButton_ZR|HidNpadButton_Plus|HidNpadButton_Minus))
            gcrt::log("INPUT_EVENT field=%llu down=%016llx held=%016llx guest_z=%d menu=%u\n",
                (unsigned long long)field,(unsigned long long)down,(unsigned long long)buttons,
                (buttons&(HidNpadButton_ZL|HidNpadButton_ZR))!=0,unsigned(extra_menu.screen()));
        if (!appletMainLoop())finish(0,"Port closed.","applet-main-loop");
        if (exit_shortcut_held(buttons, real_ns()))
            finish(0, "Port closed.","exit-shortcut");
        const auto open_buttons=menu_buttons();
        if(open_buttons&fb::extra_toggle){gcrt::log("EXTRA_EVENT open field=%llu\n",(unsigned long long)field);gcrt::gx_drain();}
        { std::lock_guard<std::mutex> lock(extra_menu_mutex); extra_menu.input(open_buttons); }
        if(extra_menu.open()){
            stop_all_rumble();
            fb_pause_guest_clock(real_ns());audio_ring.request_clear(); // fades out, then waits for a new cushion
            fb_force_presentation=1;
            while(extra_menu.open()){
                if(!appletMainLoop())finish(0,"Port closed.","applet-main-loop-extra");
                padUpdate(&pad);
                const auto held=padGetButtons(&pad);
                if(exit_shortcut_held(held,real_ns()))finish(0,"Port closed.","exit-shortcut-extra");
                const auto before_screen=extra_menu.screen();
                bool changed = false;
                { std::lock_guard<std::mutex> lock(extra_menu_mutex); changed = extra_menu.input(menu_buttons()); }
                if(changed){
                    save_menu_options();
                    apply_gpu_boost();
                    apply_anisotropy();
                }
                if(extra_menu.screen()!=before_screen)gcrt::log("EXTRA_EVENT screen=%u selected=%u\n",unsigned(extra_menu.screen()),extra_menu.selected_import());
                if(before_screen==fb::ExtraScreen::imports&&extra_menu.screen()==fb::ExtraScreen::confirm_import)
                    gcrt::log("SAVE_IMPORT stage=selected name=%s\n",extra_menu.selected_import_name().c_str());
                const auto action=extra_menu.take_action();
                if(action==fb::ExtraAction::refresh_imports){
                    import_candidates=fb::list_save_imports("sdmc:/switch/lostkingdoms2/imports");
                    std::vector<std::string> names;for(const auto& candidate:import_candidates)names.push_back(candidate.label);
                    { std::lock_guard<std::mutex> lock(extra_menu_mutex); extra_menu.set_imports(std::move(names)); }
                    gcrt::log("SAVE_IMPORT stage=list candidates=%zu\n",import_candidates.size());
                }
                if(action==fb::ExtraAction::import_and_exit&&extra_menu.selected_import()<import_candidates.size()){
                    pending_import=import_candidates[extra_menu.selected_import()].path;
                    gcrt::log("SAVE_IMPORT stage=confirmed source=%s\n",pending_import.c_str());
                    finish(0,"Importing save.","import-request");
                }
                if(action==fb::ExtraAction::restart_app){
                    save_menu_options();
                    restart_requested=true;
                    gcrt::log("RESTART_REQUEST internal_scale=%u spanish=%d\n",
                        fb::extra_options().internal_scale,fb::extra_options().spanish);
                    finish(0,"Reiniciando para aplicar cambios...","settings-restart");
                }
                if(!extra_menu.open())break;
                int width,height;size_t stride;
                if(xfb&&gcrt::xfb_info(xfb,width,height,stride)){
                    sg::FramebufferView frozen{{gcrt::phys(xfb),(height-1)*stride+width*2},unsigned(width),unsigned(height),stride};
                    gcrt::gx_call([renderer, frozen] { renderer->gpu.present_framebuffer(frozen,output_width,output_height); });
                }else{
                    gcrt::gx_call([renderer] { renderer->gpu.present_framebuffer({},output_width,output_height,true); });
                    svcSleepThread(16666667);
                }
            }
            fb_force_presentation=0;fb_resume_guest_clock(real_ns());
            suppress_game_input=true;
            padUpdate(&pad);
        }
        if (xfb) {
            if (gx_threaded) {
                if (pending_presents.load(std::memory_order_acquire) < 2) {
                    pending_presents.fetch_add(1, std::memory_order_acq_rel);
                    const int out_w = output_width, out_h = output_height;
                    gcrt::gx_post([renderer, xfb, out_w, out_h] {
                        struct Release { ~Release() { pending_presents.fetch_sub(1, std::memory_order_release); } } rel;
                        int w, h; size_t stride;
                        if (gcrt::xfb_info(xfb, w, h, stride)) {
                            sg::FramebufferView view{{gcrt::phys(xfb), (h - 1) * stride + w * 2}, unsigned(w), unsigned(h), stride};
                            const auto p_begin = fb::performance_us();
                            const bool ok = renderer->gpu.present_framebuffer(view, out_w, out_h);
                            present_call_us.fetch_add(fb::performance_us() - p_begin, std::memory_order_relaxed);
                            if (ok) {
                                const uint64_t cur = presented_frames.fetch_add(1, std::memory_order_relaxed) + 1;
                                static uint64_t sample_ns = gcrt::now_ns(), sample_frames = cur;
                                const auto stamp = gcrt::now_ns();
                                if (stamp - sample_ns >= 500000000ull) {
                                    visible_fps.store(float(cur - sample_frames) * 1e9f / float(stamp - sample_ns), std::memory_order_relaxed);
                                    sample_ns = stamp; sample_frames = cur;
                                }
                            }
                        }
                    });
                }
            } else {
                int w, h; size_t stride;
                if (gcrt::xfb_info(xfb, w, h, stride)) {
                    { fb::AccumulateTime time(drain_call_us); gcrt::gx_drain(); }
                    sg::FramebufferView view{{gcrt::phys(xfb), (h - 1) * stride + w * 2}, unsigned(w), unsigned(h), stride};
                    const auto p_begin = fb::performance_us();
                    const bool ok = renderer->gpu.present_framebuffer(view, output_width, output_height);
                    present_call_us.fetch_add(fb::performance_us() - p_begin, std::memory_order_relaxed);
                    if (ok) {
                        const uint64_t cur = presented_frames.fetch_add(1, std::memory_order_relaxed) + 1;
                        static uint64_t sample_ns = gcrt::now_ns(), sample_frames = cur;
                        const auto stamp = gcrt::now_ns();
                        if (stamp - sample_ns >= 500000000ull) {
                            visible_fps.store(float(cur - sample_frames) * 1e9f / float(stamp - sample_ns), std::memory_order_relaxed);
                            sample_ns = stamp; sample_frames = cur;
                        }
                    }
                }
            }
        }
        static uint64_t last_us = gcrt::now_ns()/1000, last_present = 0, last_copy = 0;
        static uint64_t last_audio = audio_call_us, last_present_us = 0, last_swap_us = swap_call_us.load(std::memory_order_relaxed), last_drain_us = drain_call_us;
        static fb::RendererTiming last_timing{};
        static sg::GlesStats last_gles{};
        static fb::CoherenceStats last_coherence=fb::coherence_stats();
        static gcrt::IdleTime last_idle=gcrt::idle_time();
        static uint64_t last_limiter_us=limiter_sleep_us.load(std::memory_order_relaxed),last_pool_hits=fb::program_pool_hits();
        const uint64_t now_us = gcrt::now_ns()/1000;
        if (now_us - last_us >= 2000000) {
            static unsigned perf_reports = 0;
            if (profiling_enabled && ++perf_reports % 5 == 0) pc_sampler.report([](const char* f, auto... a) { gcrt::log(f, a...); }, 12, true);
            // Non-blocking diagnostic snapshot (0.8.36): calling gx_call() here drained Core 1
            // and Core 2 every 2 s, causing a 130-168 ms hitch every 2 seconds on Switch.
            const gcrt::GxStats stats = gcrt::gx_stats();
            const fb::RendererTiming timing = renderer->timing();
            const sg::GlesStats gles = renderer->gpu.stats();
            starlet::gx::GlesProgramBuilderStats builder{};
            if (std::getenv("FB_ASYNC_SHADERS")) {
                gcrt::gx_call([&] { builder = renderer->gpu.program_builder(); });
            }
            if (builder.running) {
                static std::size_t last_built = 0, last_requested = 0;
                if (builder.built != last_built || builder.requested != last_requested || builder.pending)
                    gcrt::log("SHADER_ASYNC list_built=%zu/%zu requested=%zu pending=%zu failed=%zu pooled=%llu invalid=%llu\n",
                        builder.built, builder.to_build, builder.requested, builder.pending, builder.failed,
                        (unsigned long long)fb::program_pool_async_built(), (unsigned long long)fb::program_pool_async_invalid());
                last_built = builder.built; last_requested = builder.requested;
            }
            const auto coherence=fb::coherence_stats();
            const uint64_t present_now = presented_frames.load(std::memory_order_relaxed);
            const uint64_t present_us_now = present_call_us.load(std::memory_order_relaxed);
            const uint64_t swap_now = swap_call_us.load(std::memory_order_relaxed);
            const uint64_t lim_now = limiter_sleep_us.load(std::memory_order_relaxed);
            const double seconds = double(now_us - last_us) / 1e6;
            gcrt::log("PERF seconds=%.3f presents_fps=%.2f copies_s=%.2f field=%llu xfb=%08x fibers=%llu draw_api_ms=%.1f display_api_ms=%.1f texture_api_ms=%.1f drain_ms=%.1f present_ms=%.1f swap_ms=%.1f audio_ms=%.1f hash_MiB=%.1f validations=%llu submissions=%llu batched=%llu link_ms=%.1f dropped=%llu unready=%llu\n",
                seconds, double(present_now-last_present)/seconds, double(stats.display_copies-last_copy)/seconds,
                (unsigned long long)field, xfb, (unsigned long long)gcrt::fiber_count(),
                double(timing.draw_us-last_timing.draw_us)/1000, double(timing.display_copy_us-last_timing.display_copy_us)/1000,
                double(timing.texture_copy_us-last_timing.texture_copy_us)/1000, double(drain_call_us-last_drain_us)/1000,
                double(present_us_now-last_present_us)/1000, double(swap_now-last_swap_us)/1000, double(audio_call_us-last_audio)/1000,
                double(gles.direct.texture_hash_bytes-last_gles.direct.texture_hash_bytes)/1048576,
                (unsigned long long)(gles.direct.texture_validations-last_gles.direct.texture_validations),
                (unsigned long long)(gles.direct.submissions-last_gles.direct.submissions),
                (unsigned long long)(gles.direct.batched_draws-last_gles.direct.batched_draws),
                double(gles.direct.program_link_us-last_gles.direct.program_link_us)/1000,
                (unsigned long long)(gles.direct.dropped_draws-last_gles.direct.dropped_draws),
                (unsigned long long)(gles.direct.unready_draws-last_gles.direct.unready_draws));
            {
                std::uint64_t used = 0, total = 0;
                fb::SystemLoad::memory(used, total);
                const int c0 = system_load.cpu(0), c1 = system_load.cpu(1), c2 = system_load.cpu(2), gpu = system_load.gpu();
                gcrt::log("SYS_LOAD cpu0=%d cpu1=%d cpu2=%d gpu=%d ram_MiB=%llu ram_total_MiB=%llu\n", c0, c1, c2, gpu,
                    (unsigned long long)(used >> 20), (unsigned long long)(total >> 20));
                const int next = load_text_index.load(std::memory_order_relaxed) == 0 ? 1 : 0;
                auto pct = [](int v, char* out) { if (v < 0) std::snprintf(out, 8, "--"); else std::snprintf(out, 8, "%d", v); };
                char a[8], b[8], c[8], g[8]; pct(c0, a); pct(c1, b); pct(c2, c); pct(gpu, g);
                std::snprintf(load_text[next], sizeof load_text[next], "CPU %s/%s/%s%%  GPU %s%%  RAM %.1f/%.1fG",
                    a, b, c, g, double(used) / 1073741824.0, double(total) / 1073741824.0);
                load_text_index.store(next, std::memory_order_release);
            }
            gcrt::log("GPU_WORK vertex_fog=%llu segments=%llu uniform_KiB=%.1f texture_uploads=%llu crops=%llu conversions=%llu late_depth=%llu\n",
                (unsigned long long)(gles.direct.vertex_fog_draws-last_gles.direct.vertex_fog_draws),
                (unsigned long long)(gles.direct.segments-last_gles.direct.segments),
                double(gles.direct.uniform_bytes-last_gles.direct.uniform_bytes)/1024,
                (unsigned long long)(gles.direct.texture_uploads-last_gles.direct.texture_uploads),
                (unsigned long long)(gles.direct.resident_crops-last_gles.direct.resident_crops),
                (unsigned long long)(gles.format_conversions-last_gles.format_conversions),
                (unsigned long long)(gles.late_depth_snapshots-last_gles.late_depth_snapshots));
            {
                const auto idle=gcrt::idle_time();
                const double idle_ms=double(idle.total_ns-last_idle.total_ns)/1e6,idle_gx_ms=double(idle.gx_busy_ns-last_idle.gx_busy_ns)/1e6;
                const double limiter_ms=double(lim_now-last_limiter_us)/1000;
                const double busy_ms=std::max(0.0,seconds*1000-idle_ms-limiter_ms);
                const bool clock_ok=cpu_clock.maintain();
                if (gpu_clock.state() != fb::CpuClock::State::off) gpu_clock.maintain();
                gcrt::log("CPU_PERF busy_ms=%.1f idle_ms=%.1f idle_gx_ms=%.1f limiter_ms=%.1f busy_pct=%.1f cpu_mhz=%u boost=%d reapplied=%u pool_hits=%llu pool_left=%zu\n",
                    busy_ms,idle_ms,idle_gx_ms,limiter_ms,busy_ms/(seconds*10),unsigned(cpu_clock.current()/1000000),clock_ok,cpu_clock.reapplied(),
                    (unsigned long long)(fb::program_pool_hits()-last_pool_hits),fb::program_pool_size());
                last_idle=idle;last_limiter_us=lim_now;last_pool_hits=fb::program_pool_hits();
            }
            gcrt::log("PRIMITIVE_PERF commands=%llu groups=%llu vertices=%llu\n",
                (unsigned long long)(timing.primitive_commands-last_timing.primitive_commands),
                (unsigned long long)(timing.draw_groups-last_timing.draw_groups),
                (unsigned long long)(timing.vertices-last_timing.vertices));
            last_us=now_us; last_present=present_now; last_copy=stats.display_copies;
            last_audio=audio_call_us; last_present_us=present_us_now; last_swap_us=swap_now; last_drain_us=drain_call_us;
            last_timing=timing; last_gles=gles;
            gcrt::log("COPY_PERF resident=%d reads=%llu writes=%llu coherence_ms=%.1f resident_hits=%llu materialized=%llu\n",
                !synchronous_copies,(unsigned long long)(coherence.cpu_reads-last_coherence.cpu_reads),
                (unsigned long long)(coherence.cpu_writes-last_coherence.cpu_writes),
                double(coherence.access_us-last_coherence.access_us)/1000,
                (unsigned long long)gles.direct.resident_hits,(unsigned long long)gles.direct.materialized);
            last_coherence=coherence;
            const auto cache=gles.direct.program_cache;
            gcrt::log("CACHE_PERF hits=%llu misses=%llu stored=%llu rejected=%llu failures=%llu\n",(unsigned long long)cache.hits,(unsigned long long)cache.misses,(unsigned long long)cache.stored,(unsigned long long)cache.rejected,(unsigned long long)cache.store_failures);
            static uint64_t last_geom_hits = 0, last_geom_misses = 0, last_geom_val = 0, last_dirty = 0;
            const uint64_t dirty_now = gcrt::ram_tracking_faults();
            gcrt::log("GEOM_PERF hits=%llu misses=%llu validated_MiB=%.2f geometries=%zu dirty=%llu\n",
                (unsigned long long)(gles.direct.geometry_hits - last_geom_hits),
                (unsigned long long)(gles.direct.geometry_misses - last_geom_misses),
                double(gles.direct.geometry_validated_bytes - last_geom_val) / 1048576.0,
                gles.direct.geometries,
                (unsigned long long)(dirty_now - last_dirty));
            last_geom_hits = gles.direct.geometry_hits; last_geom_misses = gles.direct.geometry_misses;
            last_geom_val = gles.direct.geometry_validated_bytes; last_dirty = dirty_now;
            {
                static unsigned long long last_efb[6] = {};
                unsigned long long efb[6] = {};
                fb_gx_efb_stats(efb);
                gcrt::log("EFB_PEEKS deferred_hits=%llu live=%llu snapshot_requests=%llu refused=%llu handler_live=%llu reached=%llu\n",
                    efb[0] - last_efb[0], efb[1] - last_efb[1], efb[2] - last_efb[2], efb[3] - last_efb[3],
                    efb[4] - last_efb[4], efb[5] - last_efb[5]);
                static gcrt::GxSyncStats last_sync{};
                const auto sync = gcrt::gx_sync_stats();
                gcrt::log("GX_SYNC snapshot_tokens=%llu snapshot_peeks=%llu waited_peeks=%llu late_tokens=%llu forced_tokens=%llu\n",
                    (unsigned long long)(sync.snapshot_tokens - last_sync.snapshot_tokens), (unsigned long long)(sync.snapshot_peeks - last_sync.snapshot_peeks),
                    (unsigned long long)(sync.waited_peeks - last_sync.waited_peeks), (unsigned long long)(sync.late_tokens - last_sync.late_tokens),
                    (unsigned long long)(sync.forced_tokens - last_sync.forced_tokens));
                last_sync = sync;
                for (int i = 0; i < 6; ++i) last_efb[i] = efb[i];
                if (fb::extra_options().internal_scale > 1) {
                    static unsigned long long last_res[4] = {};
                    unsigned long long res[4] = {};
                    fb_efb_resolve_stats(res);
                    if (res[0] != last_res[0] || res[1] != last_res[1] || res[2] != last_res[2] || res[3] != last_res[3])
                        gcrt::log("EFB_RESOLVES color=%llu depth=%llu skipped_marks=%llu subrect=%llu\n",
                            res[0] - last_res[0], res[1] - last_res[1], res[2] - last_res[2], res[3] - last_res[3]);
                    last_res[0] = res[0]; last_res[1] = res[1]; last_res[2] = res[2]; last_res[3] = res[3];
                }
            }
            {
                const auto& o = fb::extra_options();
                if (o.hp_mult != 1 || o.exp_mult != 1 || o.gold_mult != 1) {
                    const auto& c = game_cheats.stats();
                    gcrt::log("CHEATS hp_mult=%u exp_mult=%u gold_mult=%u hp_restores=%llu exp_added=%llu gold_added=%llu\n",
                        o.hp_mult, o.exp_mult, o.gold_mult, (unsigned long long)c.hp_restored,
                        (unsigned long long)c.exp_added, (unsigned long long)c.gold_added);
                }
            }
            {
                static uint64_t last_underruns = 0;
                static uint64_t last_dropped = 0;
                gcrt::log("AUDIO underruns=%llu dropped_frames=%llu queued_ms=%u playing=%d rate_adjust=%+.2f%%\n", (unsigned long long)(audio_ring.underruns() - last_underruns),
                    (unsigned long long)(audio_ring.dropped() - last_dropped), audio_ring.fill() / 48u, int(audio_ring.playing()), drc_adjust * 100);
                last_underruns = audio_ring.underruns(); last_dropped = audio_ring.dropped();
                static unsigned long long last_bias = 0;
                unsigned b[6] = {};
                const unsigned long long bias = fb_gx_range_bias_count(b);
                if (bias != last_bias)
                    gcrt::log("GX_RANGE_BIAS approximated_draws=%llu wrap_s=%u wrap_t=%u scale=%ux%u texture=%ux%u (bias taken as zero)\n",
                        bias - last_bias, b[0], b[1], b[2], b[3], b[4], b[5]);
                last_bias = bias;
                static unsigned long long last_draws = 0, last_copies = 0, last_cyl = 0;
                const unsigned long long sd = fb::skipped_work().draws.load(), sc = fb::skipped_work().copies.load(), cy = fb_gx_cylindrical_count();
                if (sd != last_draws || sc != last_copies || cy != last_cyl)
                    gcrt::log("GX_SKIPPED draws=%llu copies=%llu cylindrical_approximated=%llu reasons_total=%u\n",
                        sd - last_draws, sc - last_copies, cy - last_cyl, fb::skipped_work().reasons.load());
                last_draws = sd; last_copies = sc; last_cyl = cy;
                {
                    // THP movies: frames decoded natively / by the SDK code after a native failure.
                    static unsigned long long last_thp = 0;
                    unsigned long long thp[6] = {};
                    fb_thp_stats(thp);
                    if (thp[0] != last_thp)
                        gcrt::log("THP frames=%llu native=%llu fell_back=%llu\n", thp[0] - last_thp, thp[1], thp[2]);
                    last_thp = thp[0];
                }
                static unsigned long long last_sp[4] = {};
                unsigned long long sp[4] = {};
                fb_gx_shared_program_stats(sp);
                if (sp[0] != last_sp[0] || sp[1] != last_sp[1] || sp[2] != last_sp[2])
                    gcrt::log("SHARED_PROGRAMS linked=%llu shared=%llu handoffs=%llu live=%llu\n", sp[0] - last_sp[0], sp[1] - last_sp[1], sp[2] - last_sp[2], sp[3]);
                for (int i = 0; i < 4; ++i) last_sp[i] = sp[i];
                // New textures: CPU decode per GX format (GX thread) and GL upload (GL thread).
                static std::uint64_t last_tex[66] = {};
                std::uint64_t tex[66] = {};
                fb_gx_texture_stats(tex);
                if (tex[64] != last_tex[64]) {
                    static const char* names[16] = {"i4","i8","ia4","ia8","rgb565","rgb5a3","rgba8","f7","ci4","ci8","ci14","f11","f12","f13","cmpr","f15"};
                    char formats[512]; std::size_t at = 0; std::uint64_t count = 0, us = 0, source = 0, rgba = 0;
                    for (int i = 0; i < 16; ++i) {
                        const auto n = tex[i] - last_tex[i]; if (!n) continue;
                        const auto t = tex[16 + i] - last_tex[16 + i];
                        count += n; us += t; source += tex[32 + i] - last_tex[32 + i]; rgba += tex[48 + i] - last_tex[48 + i];
                        if (at < sizeof formats - 48) at += std::snprintf(formats + at, sizeof formats - at, " %s=%llu/%.1fms", names[i], (unsigned long long)n, double(t) / 1000);
                    }
                    formats[at] = 0;
                    gcrt::log("TEX_PERF decodes=%llu decode_ms=%.1f source_KiB=%.0f rgba_KiB=%.0f uploads=%llu upload_ms=%.1f%s\n",
                        (unsigned long long)count, double(us) / 1000, double(source) / 1024, double(rgba) / 1024,
                        (unsigned long long)(tex[64] - last_tex[64]), double(tex[65] - last_tex[65]) / 1000, formats);
                }
                for (int i = 0; i < 66; ++i) last_tex[i] = tex[i];
            }
            // Flush stdout every 30 s (15 reports, ~22 KiB < 64 KiB buffer) instead of every 2 s:
            // fflush(stdout) holds newlib's _flockfile(stdout) during ~20 ms SD fsFileWrite IPC,
            // which blocked Core 2's DKGL_PERF fwrite (causing 33.3 + 20.1 = 53.4 ms hitch every 2 s).
            static unsigned flush_tick = 0;
            static const bool flush_every_2s = access("sdmc:/switch/lostkingdoms2/flush-every-2s.flag", F_OK) == 0;
            if (flush_every_2s || (++flush_tick % 15u == 0u)) request_log_flush();
        }
    };
    std::string error;
    // Diagnostic only (pauses 3 threads 200 times/s): opt-in via profile.flag.
    profiling_enabled=access("sdmc:/switch/lostkingdoms2/profile.flag",F_OK)==0;
    if(profiling_enabled)
        gcrt::log("PROF_SAMPLER started=%d interval_us=5000 core=2 threads=guest,gx,gl (profile.flag enables)\n",pc_sampler.start(5000,2));
    else gcrt::log("PROF_SAMPLER disabled (create profile.flag to measure)\n");
    try { gcrt::boot(options, error); }
    catch (const std::exception& e) { gcrt::log("Rejected runtime/graphics operation: %s\n", e.what()); finish(1, "Unsupported operation. See runtime.log.","runtime-exception"); }
    gcrt::log("Boot returned: %s\n", error.c_str());
    finish(1, "Boot failed. See runtime.log (game.rvz must be in sdmc:/switch/lostkingdoms2/).","boot-returned");
}

int main(int argc, char** argv) {
    if (argc > 0 && argv && argv[0]) {
        std::string path(argv[0]);
        if (path.starts_with("/") && path.ends_with(".nro")) path = "sdmc:" + path;
        if (path.starts_with("sdmc:/") && path.ends_with(".nro") && path.find('"') == std::string::npos)
            nro_path = std::move(path);
    }
    Thread thread;
    Result rc = threadCreate(&thread, runtime_main, nullptr, nullptr, 4 * 1024 * 1024, 0x2c, -2);
    if (R_FAILED(rc)) return 1;
    rc = threadStart(&thread);
    if (R_FAILED(rc)) { threadClose(&thread); return 1; }
    threadWaitForExit(&thread);
    threadClose(&thread);
    if (restart_requested) {
        const std::string args = "\"" + nro_path + "\"";
        const Result next_rc = envSetNextLoad(nro_path.c_str(), args.c_str());
        gcrt::log("SETTINGS_RELAUNCH rc=%08x path=%s\n", next_rc, nro_path.c_str());
        std::fflush(nullptr);
        if (R_FAILED(next_rc)) return 1;
    }
    return 0;
}
