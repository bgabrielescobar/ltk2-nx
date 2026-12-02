// dkgl programs: precompiled shader pack, reflection, uniform emulation.
#include "dkgl_context.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace dkgl {
DkDevice device();

namespace {
const char* pack_directory() {
    static const char* dir = [] { const char* e = std::getenv("DKGL_SHADER_DIR"); return e ? e : "sdmc:/switch/lostkingdoms2/deko3d"; }();
    return dir;
}
const char* missing_directory() {
    static const char* dir = [] { const char* e = std::getenv("DKGL_MISSING_DIR"); return e ? e : "sdmc:/switch/lostkingdoms2/deko3d-missing"; }();
    return dir;
}
Heap& code_heap() {
    static Heap h(DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, 8u << 20);
    return h;
}
std::unordered_map<std::string, std::unique_ptr<LoadedShader>> loaded; // "<stage>-<hash>"

bool read_file(const std::string& path, std::string& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::rewind(f);
    out.resize(size_t(size > 0 ? size : 0));
    const bool ok = size <= 0 || std::fread(out.data(), size_t(size), 1, f) == 1;
    std::fclose(f);
    return ok;
}

// <pack directory>/shaders.pak (scripts/deko3d_shaders.py): read once; entries by file name.
struct Pak {
    bool loaded = false;
    std::string data;
    std::unordered_map<std::string, std::pair<uint32_t, uint32_t>> entries;
};
Pak& pak() {
    static Pak p;
    if (p.loaded) return p;
    p.loaded = true;
    if (!read_file(std::string(pack_directory()) + "/shaders.pak", p.data) || p.data.size() < 12 || p.data.compare(0, 8, "DKGLPAK1")) {
        p.data.clear();
        return p;
    }
    uint32_t count;
    std::memcpy(&count, p.data.data() + 8, 4);
    size_t at = 12;
    for (uint32_t i = 0; i < count && at + 2 <= p.data.size(); ++i) {
        uint16_t len;
        std::memcpy(&len, p.data.data() + at, 2);
        at += 2;
        if (at + len + 8 > p.data.size()) break;
        std::string name = p.data.substr(at, len);
        at += len;
        uint32_t offset, size;
        std::memcpy(&offset, p.data.data() + at, 4);
        std::memcpy(&size, p.data.data() + at + 4, 4);
        at += 8;
        if (size_t(offset) + size <= p.data.size()) p.entries[name] = {offset, size};
    }
    log("dkgl: shaders.pak with %zu files\n", p.entries.size());
    return p;
}
bool read_shader_file(const std::string& name, std::string& out) {
    Pak& p = pak();
    auto it = p.entries.find(name);
    if (it != p.entries.end()) { out = p.data.substr(it->second.first, it->second.second); return true; }
    return read_file(std::string(pack_directory()) + "/" + name, out);
}

void parse_reflection(LoadedShader& s, const std::string& text) {
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        char kind[8] = {}, a[128] = {}, b[64] = {};
        unsigned x = 0, y = 0, z = 0;
        if (std::sscanf(line.c_str(), "%7s", kind) != 1) continue;
        if (!std::strcmp(kind, "block") && std::sscanf(line.c_str(), "block %u %u", &x, &y) == 2) { s.block_binding = int(x); s.block_size = y; }
        else if (!std::strcmp(kind, "u") && std::sscanf(line.c_str(), "u %127s %u %63s %u %u", a, &x, b, &y, &z) == 5)
            s.uniforms.push_back({a, b, x, y, z});
        else if (!std::strcmp(kind, "s") && std::sscanf(line.c_str(), "s %127s %u", a, &x) == 2) s.samplers.push_back({a, int(x)});
        else if (!std::strcmp(kind, "a") && std::sscanf(line.c_str(), "a %u %63s", &x, b) == 2) s.attributes.push_back({int(x), b});
        else if (!std::strcmp(kind, "B") && std::sscanf(line.c_str(), "B %127s %u", a, &x) == 2) s.blocks.push_back({a, int(x)});
    }
}

void save_missing(const std::string& key, const std::string& source) {
    mkdir(missing_directory(), 0777);
    const std::string path = std::string(missing_directory()) + "/" + key + ".glsl";
    if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(source.data(), 1, source.size(), f); std::fclose(f); }
}

unsigned components(const std::string& type) {
    if (type.size() >= 4 && type.compare(type.size() - 4, 4, "vec2") == 0) return 2;
    if (type.size() >= 4 && type.compare(type.size() - 4, 4, "vec3") == 0) return 3;
    if (type.size() >= 4 && type.compare(type.size() - 4, 4, "vec4") == 0) return 4;
    return 1;
}
} // namespace

uint64_t fnv1a64(const std::string& s) {
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

LoadedShader* load_shader(GLenum type, const std::string& source, std::string& error) {
    char key[64];
    std::snprintf(key, sizeof key, "%s-%016llx", type == GL_VERTEX_SHADER ? "vert" : "frag", static_cast<unsigned long long>(fnv1a64(source)));
    auto it = loaded.find(key);
    if (it != loaded.end()) return it->second.get();
    std::string code, reflection;
    if (!read_shader_file(std::string(key) + ".dksh", code) || !read_shader_file(std::string(key) + ".refl", reflection)) {
        save_missing(key, source);
        error = std::string("dkgl: missing precompiled shader ") + key + " (source saved to deko3d-missing/)";
        return nullptr;
    }
    auto s = std::make_unique<LoadedShader>();
    s->code = code_heap().alloc(uint32_t(code.size()), DK_SHADER_CODE_ALIGNMENT);
    if (!s->code) { error = "dkgl: out of code memory"; return nullptr; }
    std::memcpy(s->code.cpu, code.data(), code.size());
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, s->code.block, s->code.offset);
    dkShaderInitialize(&s->shader, &maker);
    if (!dkShaderIsValid(&s->shader)) { error = std::string("dkgl: invalid shader module ") + key; return nullptr; }
    parse_reflection(*s, reflection);
    auto* result = s.get();
    loaded.emplace(key, std::move(s));
    return result;
}

Program* program(GLuint n) { auto it = ctx().programs.find(n); return it == ctx().programs.end() ? nullptr : it->second.get(); }
void destroy_loaded_shaders() {
    loaded.clear();
    code_heap().destroy_all();
}

} // namespace dkgl

using namespace dkgl;

extern "C" {
GLuint glCreateShader(GLenum type) {
    const GLuint n = ctx().new_name();
    auto s = std::make_unique<ShaderObject>();
    s->type = type;
    ctx().shaders[n] = std::move(s);
    return n;
}
void glShaderSource(GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* lengths) {
    auto it = ctx().shaders.find(shader);
    if (it == ctx().shaders.end()) return;
    std::string source;
    for (GLsizei i = 0; i < count; ++i)
        source.append(strings[i], lengths && lengths[i] >= 0 ? size_t(lengths[i]) : std::strlen(strings[i]));
    it->second->source = std::move(source);
}
void glCompileShader(GLuint) {}
void glDeleteShader(GLuint shader) { ctx().shaders.erase(shader); }
void glGetShaderiv(GLuint, GLenum p, GLint* out) {
    if (!out) return;
    *out = p == GL_COMPILE_STATUS ? GL_TRUE : 0;
}
void glGetShaderInfoLog(GLuint, GLsizei size, GLsizei* length, GLchar* log) {
    if (length) *length = 0;
    if (log && size > 0) log[0] = 0;
}

GLuint glCreateProgram() {
    const GLuint n = ctx().new_name();
    ctx().programs[n] = std::make_unique<Program>();
    return n;
}
void glDeleteProgram(GLuint p) {
    if (ctx().current_program == p) ctx().current_program = 0;
    ctx().programs.erase(p);
}
GLboolean glIsProgram(GLuint p) { return program(p) != nullptr; }
void glAttachShader(GLuint p, GLuint s) { if (Program* pr = program(p)) pr->shaders.push_back(s); }
void glDetachShader(GLuint p, GLuint s) {
    if (Program* pr = program(p)) pr->shaders.erase(std::remove(pr->shaders.begin(), pr->shaders.end(), s), pr->shaders.end());
}
void glProgramParameteri(GLuint, GLenum, GLint) {}
void glGetProgramBinary(GLuint, GLsizei, GLsizei* length, GLenum*, void*) { if (length) *length = 0; }
void glProgramBinary(GLuint p, GLenum, const void*, GLsizei) { if (Program* pr = program(p)) pr->linked = false; }

void glLinkProgram(GLuint p) {
    Program* pr = program(p);
    if (!pr) return;
    pr->linked = false;
    pr->log.clear();
    pr->vertex = pr->fragment = nullptr;
    for (GLuint s : pr->shaders) {
        auto it = ctx().shaders.find(s);
        if (it == ctx().shaders.end()) continue;
        std::string error;
        LoadedShader* l = load_shader(it->second->type, it->second->source, error);
        if (!l) { pr->log += error + "\n"; continue; }
        (it->second->type == GL_VERTEX_SHADER ? pr->vertex : pr->fragment) = l;
    }
    if (!pr->vertex || !pr->fragment) {
        if (pr->log.empty()) pr->log = "dkgl: program needs a vertex and a fragment shader\n";
        log("%s", pr->log.c_str());
        return;
    }
    // Uniform table: loose uniforms of both stages (same name -> both written), then samplers.
    pr->uniforms.clear();
    for (int stage = 0; stage < 2; ++stage) {
        const LoadedShader* s = stage ? pr->fragment : pr->vertex;
        for (const auto& u : s->uniforms) {
            int existing = -1;
            for (unsigned i = 0; i < pr->uniforms.size(); ++i) if (pr->uniforms[i].name == u.name && pr->uniforms[i].stage != 2) existing = int(i);
            UniformInfo info;
            info.name = u.name; info.stage = stage; info.offset = u.offset; info.count = u.count; info.stride = u.stride; info.type = u.type;
            pr->uniforms.push_back(info);
            if (existing >= 0) { pr->uniforms[existing].other = int(pr->uniforms.size() - 1); pr->uniforms.back().other = -2; }
        }
    }
    for (int stage = 0; stage < 2; ++stage)
        for (const auto& [name, binding] : (stage ? pr->fragment : pr->vertex)->samplers) {
            UniformInfo info;
            info.name = name; info.stage = 2; info.binding = binding; info.type = "sampler";
            pr->uniforms.push_back(info);
        }
    pr->vertex_data.assign(pr->vertex->block_size, 0);
    pr->fragment_data.assign(pr->fragment->block_size, 0);
    pr->vertex_dirty = pr->fragment_dirty = true;
    pr->sampler_unit.fill(0);
    pr->blocks.clear();
    for (const auto* s : {pr->vertex, pr->fragment})
        for (const auto& b : s->blocks) {
            bool seen = false;
            for (const auto& e : pr->blocks) seen = seen || e.first == b.first;
            if (!seen) pr->blocks.push_back(b);
        }
    pr->linked = true;
}
void glGetProgramiv(GLuint p, GLenum q, GLint* out) {
    Program* pr = program(p);
    if (!out) return;
    if (!pr) { *out = 0; return; }
    switch (q) {
    case GL_LINK_STATUS: *out = pr->linked; break;
    case GL_INFO_LOG_LENGTH: *out = GLint(pr->log.size() + 1); break;
    case GL_ACTIVE_UNIFORM_BLOCKS: *out = GLint(pr->blocks.size()); break;
    case GL_PROGRAM_BINARY_LENGTH: *out = 0; break;
    default: *out = 0;
    }
}
void glGetProgramInfoLog(GLuint p, GLsizei size, GLsizei* length, GLchar* log) {
    Program* pr = program(p);
    const std::string text = pr ? pr->log : std::string();
    const GLsizei n = size > 0 ? GLsizei(std::min<size_t>(text.size(), size_t(size - 1))) : 0;
    if (log && size > 0) { std::memcpy(log, text.data(), size_t(n)); log[n] = 0; }
    if (length) *length = n;
}
GLuint glGetUniformBlockIndex(GLuint p, const GLchar* name) {
    Program* pr = program(p);
    if (!pr) return GL_INVALID_INDEX;
    for (unsigned i = 0; i < pr->blocks.size(); ++i) if (pr->blocks[i].first == name) return i;
    return GL_INVALID_INDEX;
}
void glUniformBlockBinding(GLuint p, GLuint index, GLuint binding) {
    Program* pr = program(p);
    if (pr && index < pr->blocks.size() && pr->blocks[index].second != int(binding))
        log("dkgl: block %s is bound to %d in the shader, %u requested (ignored)\n", pr->blocks[index].first.c_str(), pr->blocks[index].second, binding);
}
void glGetActiveUniformBlockiv(GLuint p, GLuint index, GLenum q, GLint* out) {
    Program* pr = program(p);
    if (!out) return;
    *out = 0;
    if (pr && index < pr->blocks.size() && q == GL_UNIFORM_BLOCK_BINDING) *out = pr->blocks[index].second;
}

// Location = (uniform index << 8) | array element. Unknown names are -1 (the GL convention).
GLint glGetUniformLocation(GLuint p, const GLchar* name) {
    Program* pr = program(p);
    if (!pr || !pr->linked || !name) return -1;
    std::string base = name;
    unsigned element = 0;
    const auto bracket = base.find('[');
    if (bracket != std::string::npos) { element = unsigned(std::atoi(base.c_str() + bracket + 1)); base.resize(bracket); }
    for (unsigned i = 0; i < pr->uniforms.size(); ++i) {
        const auto& u = pr->uniforms[i];
        if (u.name != base || u.other == -2) continue;
        if (element >= u.count && u.stage != 2) return -1;
        return GLint((i << 8) | element);
    }
    return -1;
}
void glUseProgram(GLuint p) { ctx().current_program = p; }
} // extern "C"

namespace {
// Writes n elements of `components` 32-bit values (from a float or integer source) at a location.
template<class T> void set_uniform(GLint location, GLsizei n, unsigned components_in, const T* values) {
    Program* pr = program(ctx().current_program);
    if (!pr || location < 0) return;
    const unsigned index = unsigned(location) >> 8, element = unsigned(location) & 0xff;
    if (index >= pr->uniforms.size()) return;
    const UniformInfo& u = pr->uniforms[index];
    if (u.stage == 2) {
        // Sampler uniform: the texture unit its binding reads.
        if (u.binding >= 0 && u.binding < 32) pr->sampler_unit[u.binding] = int(values[0]);
        return;
    }
    auto write = [&](const UniformInfo& w) {
        auto& data = w.stage ? pr->fragment_data : pr->vertex_data;
        (w.stage ? pr->fragment_dirty : pr->vertex_dirty) = true;
        const bool integer = w.type[0] == 'i' || w.type[0] == 'u' || w.type[0] == 'b';
        for (GLsizei e = 0; e < n && element + unsigned(e) < w.count; ++e) {
            const uint32_t at = w.offset + (element + unsigned(e)) * w.stride;
            const unsigned count = std::min(components_in, components(w.type));
            for (unsigned c = 0; c < count; ++c) {
                if (at + c * 4 + 4 > data.size()) return;
                const T v = values[e * components_in + c];
                if (integer) { const int32_t i = int32_t(v); std::memcpy(&data[at + c * 4], &i, 4); }
                else { const float f = float(v); std::memcpy(&data[at + c * 4], &f, 4); }
            }
        }
    };
    write(u);
    if (u.other >= 0) write(pr->uniforms[u.other]);
}
} // namespace

extern "C" {
void glUniform1i(GLint l, GLint x) { set_uniform(l, 1, 1, &x); }
void glUniform2i(GLint l, GLint x, GLint y) { const GLint v[] = {x, y}; set_uniform(l, 1, 2, v); }
void glUniform3i(GLint l, GLint x, GLint y, GLint z) { const GLint v[] = {x, y, z}; set_uniform(l, 1, 3, v); }
void glUniform4i(GLint l, GLint x, GLint y, GLint z, GLint w) { const GLint v[] = {x, y, z, w}; set_uniform(l, 1, 4, v); }
void glUniform4iv(GLint l, GLsizei n, const GLint* v) { set_uniform(l, n, 4, v); }
void glUniform1ui(GLint l, GLuint x) { const GLint v = GLint(x); set_uniform(l, 1, 1, &v); }
void glUniform4ui(GLint l, GLuint x, GLuint y, GLuint z, GLuint w) { const int64_t v[] = {x, y, z, w}; set_uniform(l, 1, 4, v); }
void glUniform1f(GLint l, GLfloat x) { set_uniform(l, 1, 1, &x); }
void glUniform2f(GLint l, GLfloat x, GLfloat y) { const GLfloat v[] = {x, y}; set_uniform(l, 1, 2, v); }
void glUniform3f(GLint l, GLfloat x, GLfloat y, GLfloat z) { const GLfloat v[] = {x, y, z}; set_uniform(l, 1, 3, v); }
void glUniform4f(GLint l, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { const GLfloat v[] = {x, y, z, w}; set_uniform(l, 1, 4, v); }
void glUniform1fv(GLint l, GLsizei n, const GLfloat* v) { set_uniform(l, n, 1, v); }
void glUniform2fv(GLint l, GLsizei n, const GLfloat* v) { set_uniform(l, n, 2, v); }
void glUniform3fv(GLint l, GLsizei n, const GLfloat* v) { set_uniform(l, n, 3, v); }
void glUniform4fv(GLint l, GLsizei n, const GLfloat* v) { set_uniform(l, n, 4, v); }
} // extern "C"
