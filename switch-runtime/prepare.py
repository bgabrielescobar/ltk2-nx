"""Prepare reviewed source adapters; original upstream checkout remains untouched."""
from pathlib import Path
import re
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "full-runtime"))
from portable import ROOT, PRIVATE, prepare, once

out = PRIVATE / "switch-runtime"
prepare(out, switch=True)
source = ROOT / "research/gc-recomp/third_party/starlet/src/gx/gles/program_builder.cpp"
text = source.read_text(encoding="utf-8")
from prepare_gx import adapt_program_builder
text = adapt_program_builder(text)  # 0.8.21 asynchronous shaders without binaries
text = once(text, "#include <dlfcn.h>", "#include <EGL/egl.h>")
start = text.index("        void* library = nullptr;")
end = text.index("        if (!load(current_display", start)
names = ("eglGetCurrentDisplay", "eglGetCurrentContext", "eglQueryContext", "eglChooseConfig", "eglCreateContext",
    "eglCreatePbufferSurface", "eglMakeCurrent", "eglDestroyContext", "eglDestroySurface", "eglQueryString")
loader = '''        auto load = [](auto& function, const char* name) {
            void (*symbol)() = nullptr;
'''
for name in names:
    loader += f'            if (!std::strcmp(name, "{name}")) symbol = reinterpret_cast<void(*)()>(&::{name});\n'
loader += '''            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(symbol);
            return function != nullptr;
        };
'''
text = text[:start] + loader + text[end:]
(out / "program_builder_switch.cpp").write_text(text, encoding="utf-8")
cpu = (out / "cpu_portable.cpp").read_text(encoding="utf-8")
cpu = once(cpu, "#include <atomic>", '#include <atomic>\nextern "C" void fb_switch_fatal(void) __attribute__((noreturn));')
cpu = once(cpu, "std::abort();", "fb_switch_fatal();")
# gcrt::log flushed stdout after every line: one SD write per line from the guest thread
# (~3.8% of its samples in the 0.8.6 console profile, defeating the 64 KiB log buffer).
# main.cpp flushes the buffer from a helper thread every 2 s and on every exit path.
cpu = once(cpu, "    std::vfprintf(stdout, format, args);\n    va_end(args);\n    std::fflush(stdout);\n}",
    "    std::vfprintf(stdout, format, args);\n    va_end(args);\n}")
# fatal writes to unbuffered stderr: flush the buffered log first so lines stay in order.
cpu = once(cpu, '    std::fprintf(stderr, "gcrt: fatal: ");', '    std::fflush(stdout);\n    std::fprintf(stderr, "gcrt: fatal: ");')
(out / "cpu_portable.cpp").write_text(cpu, encoding="utf-8")
print("Prepared Switch EGL static entry points and fatal-error screen")
stats_source = ROOT / "research/gc-recomp/third_party/starlet/src/gx/sync_stats.cpp"
stats = stats_source.read_text(encoding="utf-8")
stats = once(stats, 'bool on = [] { const char* v = std::getenv("STARLET_GX_SYNC_STATS"); return v && v[0] == \'1\'; }();',
    "bool on = false; // CPU-time profiler unavailable on Switch; no invented timing.")
stats = once(stats, '''    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (long long)t.tv_sec * 1000000000ll + t.tv_nsec;''', "    return 0; // profiler disabled above")
(out / "sync_stats_switch.cpp").write_text(stats, encoding="utf-8")
from prepare_card_writer import prepare as prepare_card_writer
prepare_card_writer()
