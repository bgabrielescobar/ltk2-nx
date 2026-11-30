// Host capture only (linked with -Wl,--wrap=glCreateShader,--wrap=glShaderSource): with
// FB_DUMP_SHADERS=<dir>, every distinct shader source the renderer creates is written to
// <dir>/<stage>-<hash>.glsl. The deko3d layer (docs/DEKO3D.md) precompiles that set with uam.
#include <GLES3/gl31.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>

extern "C" GLuint __real_glCreateShader(GLenum type);
extern "C" void __real_glShaderSource(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length);

namespace {
std::mutex mutex;
std::unordered_map<GLuint, GLenum> stages;
std::set<std::uint64_t> written;
const char* directory() {
    static const char* dir = std::getenv("FB_DUMP_SHADERS");
    return dir;
}
}

extern "C" GLuint __wrap_glCreateShader(GLenum type) {
    const GLuint name = __real_glCreateShader(type);
    if (directory()) { std::lock_guard<std::mutex> lock(mutex); stages[name] = type; }
    return name;
}

extern "C" void __wrap_glShaderSource(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) {
    if (const char* dir = directory()) {
        std::string source;
        for (GLsizei i = 0; i < count; ++i)
            source.append(string[i], length && length[i] >= 0 ? std::size_t(length[i]) : std::char_traits<char>::length(string[i]));
        std::uint64_t h = 14695981039346656037ull;
        for (unsigned char c : source) { h ^= c; h *= 1099511628211ull; }
        std::lock_guard<std::mutex> lock(mutex);
        const auto stage = stages.count(shader) ? stages[shader] : 0;
        if (written.insert(h ^ stage).second) {
            const char* kind = stage == GL_VERTEX_SHADER ? "vert" : stage == GL_FRAGMENT_SHADER ? "frag" : stage == GL_COMPUTE_SHADER ? "comp" : "unknown";
            char path[1024];
            std::snprintf(path, sizeof path, "%s/%s-%016llx.glsl", dir, kind, static_cast<unsigned long long>(h));
            if (FILE* f = std::fopen(path, "wb")) { std::fwrite(source.data(), 1, source.size(), f); std::fclose(f); }
        }
    }
    __real_glShaderSource(shader, count, string, length);
}
