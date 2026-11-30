// In-memory pool of linked GLES programs for drivers without program binaries
// (Switch Mesa reports GL_NUM_PROGRAM_BINARY_FORMATS=0). Programs listed by a
// previous run are linked before the game starts, on the GL thread, instead of
// stalling the first frame that draws with them. A pooled program is handed out
// only for byte-identical vertex/fragment sources; anything else links as before.
// Game-independent: reusable by any Starlet-based port.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace fb {
struct ProgramPrewarm {
    std::size_t listed = 0, built = 0, unusable = 0, failed = 0, skipped_budget = 0, duplicates = 0;
    double ms = 0;
};
// GL thread, before the renderer draws. Stops after budget_ms or max_programs.
ProgramPrewarm prewarm_program_list(const std::string& path, double budget_ms, std::size_t max_programs);
std::size_t program_pool_size();
std::uint64_t program_pool_hits();
// Keep both calls on the same thread with its EGL context current.
void start_shader_stage_cache();
void stop_shader_stage_cache();
} // namespace fb

// Called by the adapted starlet::gx::link_program: the pooled program (ownership
// moves to the caller) or 0.
unsigned fb_program_pool_take(const std::string& vertex, const std::string& fragment);
