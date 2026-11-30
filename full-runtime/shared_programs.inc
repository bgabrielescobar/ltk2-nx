// Inserted into the private copy of src/gx/gles/direct.cpp by prepare_gx.py (0.8.13).
// Direct programs are keyed by their GX words, but most words that differ plan identical GLSL:
// 785 of the 862 programs recorded on the console repeat an earlier one's sources. Each used to
// be linked again (350-1200 ms of link per 2 s on entering a new area). Programs with equal
// sources now share one GL program. Each Program keeps its own cached uniform values, so when a
// GL program changes hands its new user forgets its cache and uploads every uniform again.
namespace fb_shared_programs {
struct Shared {
    std::string vertex, fragment;
    GLuint name = 0;
    unsigned refs = 0;
    const void* owner = nullptr;
};
struct Registry {
    std::unordered_multimap<std::uint64_t, Shared*> by_source;
    std::unordered_map<GLuint, Shared*> by_name;
    std::uint64_t shared_links = 0, own_links = 0, handoffs = 0;
};
inline Registry& registry() { static Registry r; return r; }
inline std::uint64_t source_hash(const std::string& v, const std::string& f) {
    std::uint64_t h = 14695981039346656037ull;
    for (const auto* text : {&v, &f}) {
        for (unsigned char c : *text) { h ^= c; h *= 1099511628211ull; }
        h ^= 0xff; h *= 1099511628211ull;
    }
    return h;
}
// GL thread: an existing GL program with these sources, now with one more user; 0 if none.
inline GLuint acquire(const std::string& v, const std::string& f) {
    // FB_SHARED_PROGRAMS=0 links every program separately (A/B check of identical frames).
    static const bool enabled = [] { const char* e = std::getenv("FB_SHARED_PROGRAMS"); return !e || std::strcmp(e, "0"); }();
    if (!enabled) return 0;
    auto& r = registry();
    auto [a, b] = r.by_source.equal_range(source_hash(v, f));
    for (; a != b; ++a) {
        Shared* s = a->second;
        if (s->vertex == v && s->fragment == f) { ++s->refs; ++r.shared_links; return s->name; }
    }
    return 0;
}
// GL thread: whether a linked GL program with these sources exists (0.8.21: such a program is
// ready, so its draws need no background build).
inline bool known(const std::string& v, const std::string& f) {
    auto& r = registry();
    auto [a, b] = r.by_source.equal_range(source_hash(v, f));
    for (; a != b; ++a) if (a->second->vertex == v && a->second->fragment == f) return true;
    return false;
}
// GL thread: a program just linked for these sources.
inline void publish(const std::string& v, const std::string& f, GLuint name) {
    auto& r = registry();
    auto* s = new Shared{v, f, name, 1, nullptr};
    r.by_source.emplace(source_hash(v, f), s);
    r.by_name[name] = s;
    ++r.own_links;
}
// GL thread: the user binds name; true when another user changed its uniforms since.
inline bool take_ownership(GLuint name, const void* user) {
    auto& r = registry();
    const auto it = r.by_name.find(name);
    if (it == r.by_name.end() || it->second->owner == user) return false;
    const bool handoff = it->second->owner != nullptr;
    it->second->owner = user;
    if (handoff) ++r.handoffs;
    return handoff;
}
// GL thread: one user is gone; the GL program is deleted with its last user.
inline void release(GLuint name, const void* user) {
    auto& r = registry();
    const auto it = r.by_name.find(name);
    if (it == r.by_name.end()) { glDeleteProgram(name); return; }
    Shared* s = it->second;
    if (s->owner == user) s->owner = nullptr;
    if (--s->refs) return;
    auto [a, b] = r.by_source.equal_range(source_hash(s->vertex, s->fragment));
    for (; a != b; ++a) if (a->second == s) { r.by_source.erase(a); break; }
    r.by_name.erase(it);
    glDeleteProgram(name);
    delete s;
}
} // namespace fb_shared_programs
extern "C" void fb_gx_shared_program_stats(unsigned long long* out) {
    auto& r = fb_shared_programs::registry();
    out[0] = r.own_links; out[1] = r.shared_links; out[2] = r.handoffs; out[3] = r.by_name.size();
}
