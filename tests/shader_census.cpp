// Host tool: plans every program of a program list and reports how many distinct vertex and
// fragment sources it yields and which TEV features they use (ubershader coverage).
#include "starlet/gx/direct.hpp"
#include "starlet/gx/gles/program_list.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

using namespace starlet::gx;

extern "C" int fb_efb_scale; // fast_shader.cpp copy: EFB scale baked into fog coordinates

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: shader-census programs.list [dump]  (FB_EFB_SCALE=1..3)\n"); return 2; }
    if (const char* s = std::getenv("FB_EFB_SCALE")) fb_efb_scale = std::atoi(s);
    std::set<std::string> vertices, fragments, pairs;
    std::map<std::string, unsigned> features;
    unsigned planned = 0, rejected = 0, max_stages = 0;
    for (auto words : read_program_list(argv[1])) {
        std::uint32_t options = 0;
        if (words.size() == 103 && words[101] == batched_program_word && words[102] && !(words[102] & ~batched_options_mask)) {
            options = words.back(); words.pop_back();
        }
        const bool batched = words.size() == 102 && words.back() == batched_program_word;
        const bool instanced = words.size() == 102 && words.back() == instanced_program_word;
        if (batched || instanced) words.pop_back();
        State state; VertexLayout layout; std::uint8_t latched = 0;
        DirectProgramResult r;
        try {
            if (!direct_program_state(words, state, layout, &latched) ||
                !(r = plan_direct_program(state, layout, FramebufferFetch::none, DirectShading::fast, batched, batched ? 0 : latched,
                                          instanced, options))) { ++rejected; continue; }
        } catch (...) { ++rejected; continue; }
        ++planned;
        const auto& p = *r.program;
        vertices.insert(p.vertex); fragments.insert(p.fragment); pairs.insert(p.vertex + "\x01" + p.fragment);
        max_stages = std::max<unsigned>(max_stages, p.tev.stage_count);
        ++features["stages=" + std::to_string(p.tev.stage_count)];
        if (batched) ++features["batched"];
        if (instanced) ++features["instanced"];
        if (options & batched_zero_alpha) ++features["zero_alpha"];
        if (options & batched_vertex_fog) ++features["vertex_fog"];
        if (p.indirect.lookup_mask) ++features["indirect_lookup"];
        for (unsigned i = 0; i < p.tev.stage_count; ++i)
            if (p.indirect.stages[i].matrix || p.indirect.stages[i].wrap_s || p.indirect.stages[i].wrap_t || p.indirect.stages[i].bias) {
                ++features["indirect_stage"]; break;
            }
        if (p.z_texture.op) ++features["z_texture"];
        if (p.fog & 7) ++features["fog_type" + std::to_string(p.fog & 7) + ((p.fog & 16) ? "_range" : "")];
        if (p.constant_alpha) ++features["constant_alpha"];
        if (p.early_depth) ++features["early_depth"];
        if (p.affine) ++features["affine"];
        for (unsigned i = 0; i < p.tev.stage_count; ++i) {
            const auto& s = p.tev.stages[i];
            if (unsigned(s.color.operation) >= 8 || unsigned(s.alpha.operation) >= 8) { ++features["compare_op"]; break; }
        }
    }
    std::size_t vbytes = 0, fbytes = 0;
    for (auto& v : vertices) vbytes += v.size();
    for (auto& f : fragments) fbytes += f.size();
    std::printf("planned %u rejected %u\nunique programs %zu vertex %zu (avg %zu B) fragment %zu (avg %zu B)\nmax stages %u\n", planned,
                rejected, pairs.size(), vertices.size(), vertices.empty() ? 0 : vbytes / vertices.size(), fragments.size(),
                fragments.empty() ? 0 : fbytes / fragments.size(), max_stages);
    for (auto& [k, v] : features) std::printf("  %-22s %u\n", k.c_str(), v);
    if (argc > 2) {
        // Dumps every distinct fragment source for inspection.
        FILE* f = std::fopen(argv[2], "w");
        for (auto& s : vertices) std::fprintf(f, "//==== vertex\n%s", s.c_str());
        for (auto& s : fragments) std::fprintf(f, "//==== fragment\n%s", s.c_str());
        std::fclose(f);
    }
}
