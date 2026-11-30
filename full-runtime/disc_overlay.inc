// Inserted into the private copy of runtime/src/di.cpp by portable.py (0.8.16).
// File overlay for translations and other data patches. Every disc read goes through
// disc_read, including the boot's FST read. For each FST file with a replacement under the
// overlay folder (<root>/files/<disc path>), the in-memory FST points that entry at a virtual
// offset beyond the 1.4 GB disc with the replacement's size; reads there come from the SD file.
// Nothing on the disc image changes, and removing the folder restores the original game.
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>
namespace gcrt {
namespace overlay {
struct File { std::string path; std::uint64_t virt = 0; std::uint32_t size = 0; };
struct State {
    bool ready = false;
    std::uint32_t fst_offset = 0, fst_size = 0;
    std::vector<std::uint8_t> fst;              // patched copy
    std::vector<File> files;
    std::mutex mutex;
    std::FILE* open_file = nullptr; std::size_t open_index = ~std::size_t{0};
};
inline State& state() { static State s; return s; }
inline std::uint32_t be32(const std::uint8_t* p) { return std::uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
inline void put_be32(std::uint8_t* p, std::uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
inline const char* root() {
    // Extra > Idioma = English: the frontend sets this before the disc opens (0.8.19).
    if (const char* off = std::getenv("GCRT_DISC_PATCH_OFF"); off && *off == '1') return nullptr;
    if (const char* r = std::getenv("GCRT_DISC_PATCH")) return r;
#ifdef __SWITCH__
    return "sdmc:/switch/lostkingdoms2/patch";
#else
    return nullptr;
#endif
}
constexpr std::uint64_t kVirtualBase = 0x60000000ull;   // past the 0x57058000-byte GameCube disc

// Called once with the real reader, after the disc is open.
template <class Real> void init(Real real) {
    auto& s = state();
    const char* base = root();
    if (!base) return;
    std::uint8_t header[0x430];
    if (!real(0, header, sizeof header)) return;
    s.fst_offset = be32(header + 0x424); s.fst_size = be32(header + 0x428);
    if (!s.fst_size || s.fst_size > (8u << 20)) return;
    s.fst.resize(s.fst_size);
    if (!real(s.fst_offset, s.fst.data(), s.fst_size)) { s.fst.clear(); return; }
    auto* e = s.fst.data();
    const std::uint32_t count = be32(e + 8);
    if (count * 12ull > s.fst_size) { s.fst.clear(); return; }
    const char* names = reinterpret_cast<const char*>(e + count * 12);
    // Walk the tree, keeping the directory path of each entry.
    std::vector<std::pair<std::uint32_t, std::string>> dirs{{count, ""}};   // (end index, path)
    std::uint64_t next = kVirtualBase;
    for (std::uint32_t i = 1; i < count; ++i) {
        while (dirs.size() > 1 && i >= dirs.back().first) dirs.pop_back();
        auto* x = e + i * 12;
        const std::string name = names + (be32(x) & 0xffffff);
        const std::string path = dirs.back().second + name;
        if (x[0] & 1) { dirs.push_back({be32(x + 8), path + "/"}); continue; }
        const std::string file = std::string(base) + "/files/" + path;
        std::FILE* f = std::fopen(file.c_str(), "rb");
        if (!f) continue;
        std::fseek(f, 0, SEEK_END); const long size = std::ftell(f); std::fclose(f);
        if (size <= 0) continue;
        s.files.push_back({file, next, std::uint32_t(size)});
        const std::uint32_t original = be32(x + 8);
        put_be32(x + 4, std::uint32_t(next)); put_be32(x + 8, std::uint32_t(size));
        log("DISC_PATCH %s bytes=%ld original=%u\n", path.c_str(), size, original);
        next = (next + std::uint64_t(size) + 0x7fff) & ~std::uint64_t(0x7fff);
    }
    s.ready = !s.files.empty();
    if (s.ready) log("DISC_PATCH files=%zu root=%s\n", s.files.size(), base);
}

// Serves the parts of [offset, offset+size) that the overlay owns; the rest from real().
template <class Real> bool read(std::uint64_t offset, std::uint8_t* out, std::size_t size, Real real) {
    auto& s = state();
    if (!s.ready) return real(offset, out, size);
    const std::uint64_t end = offset + size;
    if (offset >= kVirtualBase) {
        std::lock_guard<std::mutex> lock(s.mutex);
        for (std::size_t i = 0; i < s.files.size(); ++i) {
            const auto& f = s.files[i];
            if (offset < f.virt || end > f.virt + ((std::uint64_t(f.size) + 0x7fff) & ~std::uint64_t(0x7fff))) continue;
            std::memset(out, 0, size);
            if (s.open_index != i) {
                if (s.open_file) std::fclose(s.open_file);
                s.open_file = std::fopen(f.path.c_str(), "rb"); s.open_index = i;
            }
            if (!s.open_file) return false;
            const std::uint64_t at = offset - f.virt;
            const std::size_t n = at >= f.size ? 0 : std::size_t(std::min<std::uint64_t>(size, f.size - at));
            std::fseek(s.open_file, long(at), SEEK_SET);
            return std::fread(out, 1, n, s.open_file) == n;
        }
        return false;
    }
    if (!real(offset, out, size)) return false;
    // Overlay the patched FST where the request covers it.
    const std::uint64_t fs = s.fst_offset, fe = fs + s.fst.size();
    if (end > fs && offset < fe) {
        const std::uint64_t a = std::max(offset, fs), b = std::min(end, fe);
        std::memcpy(out + (a - offset), s.fst.data() + (a - fs), std::size_t(b - a));
    }
    return true;
}
} // namespace overlay
} // namespace gcrt
