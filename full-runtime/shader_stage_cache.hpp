#pragma once

#include <GLES3/gl32.h>
#include <algorithm>
#include <functional>
#include <list>
#include <string>

namespace fb {

// Opt-in, owned by one GL thread and context. Programs attach stages only
// while linking, then detach them so evicted stages can be freed immediately.
class ShaderStageCache {
public:
    struct Stats { unsigned hits = 0, misses = 0, evictions = 0; };
    using Compile = GLuint (*)(GLenum, const std::string&);

    explicit ShaderStageCache(std::size_t capacity) : capacity_(std::max<std::size_t>(2, capacity)) {}
    ShaderStageCache(const ShaderStageCache&) = delete;
    ShaderStageCache& operator=(const ShaderStageCache&) = delete;

    GLuint acquire(GLenum kind, const std::string& source, Compile compile) {
        const auto hash = std::hash<std::string>{}(source);
        const auto found = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& entry) {
            return entry.kind == kind && entry.hash == hash && entry.source == source;
        });
        if (found != entries_.end()) {
            ++stats.hits;
            entries_.splice(entries_.begin(), entries_, found);
            return entries_.front().shader;
        }
        ++stats.misses;
        // Allocate host storage before compiling. Retain both stages of the
        // current link even when the cache is at its minimum size.
        entries_.push_front({kind, hash, source, 0});
        try {
            entries_.front().shader = compile(kind, source);
        } catch (...) {
            entries_.pop_front();
            throw;
        }
        if (entries_.size() > capacity_) {
            glDeleteShader(entries_.back().shader);
            entries_.pop_back();
            ++stats.evictions;
        }
        return entries_.front().shader;
    }

    void clear() {
        for (const auto& entry : entries_) glDeleteShader(entry.shader);
        entries_.clear();
    }

    Stats stats;

private:
    struct Entry { GLenum kind; std::size_t hash; std::string source; GLuint shader; };
    const std::size_t capacity_;
    std::list<Entry> entries_;
};

} // namespace fb
