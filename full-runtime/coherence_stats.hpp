#pragma once
#include <cstdint>
namespace fb {
struct CoherenceStats {std::uint64_t cpu_reads=0,cpu_writes=0,access_us=0;};
CoherenceStats coherence_stats();
}
