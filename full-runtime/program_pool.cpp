// See program_pool.hpp. The planning mirrors Starlet's GlesProgramBuilder::plan so a
// listed program yields the same sources the renderer asks for; a mismatch only misses.
#include "program_pool.hpp"
#include "starlet/gx/direct.hpp"
#include "starlet/gx/gles/program_cache.hpp"
#include "starlet/gx/gles/program_list.hpp"
#include <GLES3/gl32.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

extern "C" int fb_uber_active;
namespace {
// FB_UBER_LINK_LIMIT_MS overrides the 1500 ms limit of one ubershader link.
double uber_link_limit_ms() {
    static const double limit = [] { const char* e = std::getenv("FB_UBER_LINK_LIMIT_MS"); return e ? std::atof(e) : 1500.0; }();
    return limit;
}
struct Entry { std::string vertex, fragment; unsigned program; bool async = false; int link = 0, blocks = 0; };
std::mutex pool_mutex;
std::unordered_multimap<std::uint64_t, Entry> pool;
std::uint64_t hits = 0, async_built = 0, async_invalid = 0;
std::uint64_t key(const std::string& v, const std::string& f) {
    std::uint64_t h = 14695981039346656037ull;
    for (const auto* text : {&v, &f}) {
        for (unsigned char c : *text) { h ^= c; h *= 1099511628211ull; }
        h ^= 0xff; h *= 1099511628211ull;
    }
    return h;
}
bool contains(std::uint64_t k, const std::string& v, const std::string& f) {
    auto [a, b] = pool.equal_range(k);
    for (; a != b; ++a) if (a->second.vertex == v && a->second.fragment == f) return true;
    return false;
}
} // namespace

unsigned fb_program_pool_take(const std::string& vertex, const std::string& fragment) {
    std::lock_guard<std::mutex> lock(pool_mutex);
    if (pool.empty()) return 0;
    auto [a, b] = pool.equal_range(key(vertex, fragment));
    for (; a != b; ++a) {
        if (a->second.vertex != vertex || a->second.fragment != fragment) continue;
        const Entry entry = a->second;
        pool.erase(a);
        if (entry.async) {
            // 0.8.22: the 0.8.21 console log had programs from builder threads that the GL thread
            // could not use (no GXTransform block), and their draws were skipped for good. Check
            // the program in this context; an unusable one is dropped and the caller links its own.
            GLint link = 0, blocks = 0;
            const bool named = glIsProgram(entry.program);
            if (named) { glGetProgramiv(entry.program, GL_LINK_STATUS, &link); glGetProgramiv(entry.program, GL_ACTIVE_UNIFORM_BLOCKS, &blocks); }
            const GLenum error = glGetError();
            if (!named || !link || blocks <= 0 || glGetUniformBlockIndex(entry.program, "GXTransform") == GL_INVALID_INDEX) {
                if (++async_invalid <= 8)
                    std::fprintf(stderr, "SHADER_ASYNC_INVALID program=%u is_program=%d link=%d blocks=%d error=0x%x builder_link=%d builder_blocks=%d\n",
                        entry.program, int(named), int(link), int(blocks), unsigned(error), entry.link, entry.blocks);
                return 0;
            }
        }
        ++hits;
        return entry.program;
    }
    return 0;
}

// 0.8.21 asynchronous shaders. Starlet's GlesProgramBuilder compiles programs on threads with
// their own EGL contexts that share objects with the renderer's, but it hands them over through
// program binaries, which Switch Mesa lacks. With FB_ASYNC_SHADERS=1 its workers put the linked
// program object itself into this pool (contexts in one share group see the same program names);
// the GL thread takes it like a prewarmed one. Draws of a program still compiling are skipped
// for those frames (unready= in PERF) instead of stalling the frame for the compile.
bool fb_async_programs() {
    static const bool on = [] { const char* e = std::getenv("FB_ASYNC_SHADERS"); return e && !std::strcmp(e, "1"); }();
    return on;
}
bool fb_program_pool_has(const std::string& vertex, const std::string& fragment) {
    std::lock_guard<std::mutex> lock(pool_mutex);
    return !pool.empty() && contains(key(vertex, fragment), vertex, fragment);
}
// Builder thread, its context current: the program is linked and glFinish'ed.
void fb_program_pool_put(const std::string& vertex, const std::string& fragment, unsigned program) {
    std::lock_guard<std::mutex> lock(pool_mutex);
    const auto k = key(vertex, fragment);
    if (contains(k, vertex, fragment)) { glDeleteProgram(program); return; }
    Entry entry{vertex, fragment, program, true};
    glGetProgramiv(program, GL_LINK_STATUS, &entry.link);
    glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &entry.blocks);
    pool.emplace(k, std::move(entry));
    ++async_built;
}
// Each builder thread calls this first; the Switch frontend moves it off the guest core.
extern "C" __attribute__((weak)) void fb_builder_thread_start(unsigned) {}

namespace fb {
std::uint64_t program_pool_async_built() { std::lock_guard<std::mutex> lock(pool_mutex); return async_built; }
std::uint64_t program_pool_async_invalid() { std::lock_guard<std::mutex> lock(pool_mutex); return async_invalid; }
std::size_t program_pool_size() { std::lock_guard<std::mutex> lock(pool_mutex); return pool.size(); }
std::uint64_t program_pool_hits() { std::lock_guard<std::mutex> lock(pool_mutex); return hits; }

ProgramPrewarm prewarm_program_list(const std::string& path, double budget_ms, std::size_t max_programs) {
    namespace sg = starlet::gx;
    using clock = std::chrono::steady_clock;
    ProgramPrewarm result;
    const auto start = clock::now();
    auto elapsed = [&] { return std::chrono::duration<double, std::milli>(clock::now() - start).count(); };
    sg::GlesProgramCache disabled{std::string()}; // Never stores; link_program compiles.
    std::set<std::vector<std::uint32_t>> seen;
    for (auto words : sg::read_program_list(path)) {
        if (!seen.insert(words).second) continue;
        ++result.listed;
        if (result.built >= max_programs || elapsed() >= budget_ms) { ++result.skipped_budget; continue; }
        std::uint32_t options = 0;
        if (words.size() == 103 && words[101] == sg::batched_program_word && words[102] && !(words[102] & ~sg::batched_options_mask)) {
            options = words.back();
            words.pop_back();
        }
        const bool batched = words.size() == 102 && words.back() == sg::batched_program_word;
        const bool instanced = words.size() == 102 && words.back() == sg::instanced_program_word;
        if (batched || instanced) words.pop_back();
        // The recorded words carry the fetch mode of the device that drew them.
        const auto fetch = static_cast<sg::FramebufferFetch>((words.empty() ? 0u : words[0] >> 16) & 0xfu);
        try {
            sg::State state;
            sg::VertexLayout layout;
            std::uint8_t latched = 0;
            sg::DirectProgramResult planned;
            if (!sg::direct_program_state(words, state, layout, &latched) ||
                !(planned = sg::plan_direct_program(state, layout, fetch, sg::DirectShading::fast, batched,
                                                    batched ? 0 : latched, instanced, options))) {
                ++result.unusable;
                continue;
            }
            const auto& p = *planned.program;
            const auto k = key(p.vertex, p.fragment);
            {
                // Since 0.8.13 programs with equal sources share one GL program (shared_programs.inc),
                // so one pooled copy per distinct source is enough.
                std::lock_guard<std::mutex> lock(pool_mutex);
                if (contains(k, p.vertex, p.fragment)) { ++result.duplicates; continue; }
            }
            const bool uber = p.fragment.find("// fb ubershader") != std::string::npos;
            const double link_start = elapsed();
            const unsigned program = sg::link_program(p.vertex, p.fragment, disabled);
            if (uber) {
                glFinish();
                const double link_ms = elapsed() - link_start;
                ++result.uber_built;
                result.uber_max_ms = std::max(result.uber_max_ms, link_ms);
                // A driver this slow would stall play far longer than the shaders it replaces:
                // later programs plan specialised sources (fb_uber_active, see uber_shader.inc).
                if (link_ms > uber_link_limit_ms()) { fb_uber_active = 0; result.uber_disabled = true; }
            }
            std::lock_guard<std::mutex> lock(pool_mutex);
            pool.emplace(k, Entry{p.vertex, p.fragment, program});
            ++result.built;
        } catch (const std::exception&) {
            ++result.failed;
        }
    }
    // Complete the driver's work before the renderer's first frame uses the programs.
    glFinish();
    result.ms = elapsed();
    return result;
}
} // namespace fb
