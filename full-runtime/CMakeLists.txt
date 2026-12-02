cmake_minimum_required(VERSION 3.21)
project(lostkingdoms2_host C CXX ASM)
set(CMAKE_CXX_STANDARD 20)
get_filename_component(FB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(FB_PRIVATE "${FB_ROOT}/private/full-runtime")
option(FB_PORTABLE_MEMORY "Use the bounded memory/stacks adapter intended for Switch" ON)
set(GC_BUILD_RECOMPILER OFF CACHE BOOL "" FORCE)
set(GC_TESTS OFF CACHE BOOL "" FORCE)
set(GC_FRONTEND OFF CACHE BOOL "" FORCE)
set(STARLET_TESTS OFF CACHE BOOL "" FORCE)
set(STARLET_GLES ON CACHE BOOL "" FORCE)
add_subdirectory("${FB_ROOT}/research/gc-recomp" upstream EXCLUDE_FROM_ALL)

get_target_property(gx_sources starlet_gx SOURCES)
list(FILTER gx_sources EXCLUDE REGEX "(^|/)(texture_copy|texture|vertex|direct|draw|fast_shader)\\.cpp$")
set_property(TARGET starlet_gx PROPERTY SOURCES "${gx_sources}")
target_sources(starlet_gx PRIVATE "${FB_ROOT}/private/shared-gx/texture_copy.cpp" "${FB_ROOT}/private/shared-gx/texture.cpp" "${FB_ROOT}/private/shared-gx/vertex.cpp" "${FB_ROOT}/private/shared-gx/direct.cpp" "${FB_ROOT}/private/shared-gx/draw.cpp" "${FB_ROOT}/private/shared-gx/fast_shader.cpp")

get_target_property(gles_sources starlet_gx_gles_objects SOURCES)
list(FILTER gles_sources EXCLUDE REGEX "gles/(program_builder|renderer|program_cache|direct).cpp$")
set_property(TARGET starlet_gx_gles_objects PROPERTY SOURCES "${gles_sources}")
target_sources(starlet_gx_gles_objects PRIVATE "${FB_ROOT}/private/shared-gx/renderer.cpp" "${FB_ROOT}/private/shared-gx/program_cache.cpp" "${FB_ROOT}/private/shared-gx/gles_direct.cpp" "${FB_ROOT}/private/shared-gx/program_builder.cpp" program_pool.cpp)
target_include_directories(starlet_gx_gles_objects PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

get_target_property(runtime_sources gcrt SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "(fiber_aarch64.S|src/os.cpp|src/sampler.cpp|src/ucode.cpp)$")
if(FB_PORTABLE_MEMORY)
    list(FILTER runtime_sources EXCLUDE REGEX "src/(memory|cpu|natives|dsp|gx|gx_starlet|di|si|io).cpp$")
endif()
set_property(TARGET gcrt PROPERTY SOURCES "${runtime_sources}")
target_sources(gcrt PRIVATE ucode.cpp ax/ax.cpp ax/DolphinAX.cpp ax/DSPAccelerator.cpp)
target_sources(gcrt PRIVATE memory_coherence.cpp)
target_sources(gcrt PRIVATE extra_options.cpp frontend_clock.cpp diagnostics.cpp save_import.cpp file_replace.cpp thp_native.cpp fb_native_hle.cpp)
target_sources(gcrt PRIVATE rel_runtime.cpp)
target_include_directories(gcrt PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(gcrt PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ax")
target_compile_features(gcrt PRIVATE cxx_std_20)
target_compile_options(gcrt PRIVATE -fwrapv -fno-strict-aliasing -fno-omit-frame-pointer -ffp-contract=off)
target_include_directories(gcrt BEFORE PUBLIC "${FB_PRIVATE}/include")
if(FB_PORTABLE_MEMORY)
    set(portable "${FB_ROOT}/private/portable-runtime")
    target_compile_definitions(gcrt PUBLIC FB_BOUNDED_MEMORY=1)
    target_sources(gcrt PRIVATE "${portable}/os_portable.cpp" "${portable}/sampler_host.cpp" "${portable}/cpu_portable.cpp"
        "${portable}/natives_portable.cpp" "${portable}/dsp_portable.cpp" "${portable}/gx_portable.cpp" "${portable}/gx_starlet_portable.cpp" "${portable}/di_portable.cpp" "${portable}/si_portable.cpp" "${portable}/io_portable.cpp" memory_portable.cpp fiber_x86_64.S)
    target_include_directories(gcrt BEFORE PUBLIC "${portable}/include")
else()
    target_sources(gcrt PRIVATE "${FB_PRIVATE}/os_host.cpp" "${FB_PRIVATE}/sampler_host.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/fiber_x86_64.S")
endif()
target_include_directories(starlet_gx BEFORE PRIVATE "${FB_PRIVATE}/include")

file(GLOB game_sources CONFIGURE_DEPENDS "${FB_PRIVATE}/game/recomp_*.c")
add_library(lk2_game STATIC ${game_sources} "${FB_ROOT}/research/gc-recomp/runtime/src/linked_program.cpp")
target_include_directories(lk2_game PRIVATE "${FB_PRIVATE}/game")
target_compile_options(lk2_game PRIVATE -O2 -ffp-contract=off -fno-strict-aliasing -w -fno-omit-frame-pointer)
target_link_libraries(lk2_game PUBLIC gcrt)

add_executable(lostkingdoms2-headless "${FB_ROOT}/research/gc-recomp/tools/headless.cpp")
target_link_libraries(lostkingdoms2-headless PRIVATE lk2_game)

find_library(FB_EGL EGL REQUIRED)
find_library(FB_GLES GLESv2 REQUIRED)

add_executable(lostkingdoms2-capture capture.cpp shader_dump.cpp)
# FB_DUMP_SHADERS=<dir> writes every shader source (deko3d precompilation, docs/DEKO3D.md).
target_link_options(lostkingdoms2-capture PRIVATE -rdynamic -Wl,--wrap=glCreateShader -Wl,--wrap=glShaderSource)
target_link_libraries(lostkingdoms2-capture PRIVATE lk2_game starlet_gx_gles "${FB_EGL}")

add_executable(lostkingdoms2-storage-capture capture.cpp
    "${FB_ROOT}/private/switch-runtime/exi_switch.cpp"
    "${FB_ROOT}/private/switch-runtime/fs/card_switch.cpp"
    "${FB_ROOT}/private/switch-runtime/fs/format_switch.cpp"
    "${FB_ROOT}/switch-runtime/fs/fs_compat.cpp"
    "${FB_ROOT}/tests/no_replace_rename.cpp")
target_include_directories(lostkingdoms2-storage-capture PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/switch-runtime/fs")
target_compile_definitions(lostkingdoms2-storage-capture PRIVATE FB_STORAGE_CONTRACT_CAPTURE=1)
target_link_options(lostkingdoms2-storage-capture PRIVATE -Wl,--wrap=rename
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/lostkingdoms2-storage-capture.map")
target_link_libraries(lostkingdoms2-storage-capture PRIVATE lk2_game starlet_gx_gles "${FB_EGL}")

enable_testing()
add_executable(test-card-writer "${FB_ROOT}/tests/test_card_writer.cpp")
target_include_directories(test-card-writer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-card-writer PRIVATE -UNDEBUG)
target_link_options(test-card-writer PRIVATE -Wl,--wrap=_ZNSt6thread6detachEv)
target_link_libraries(test-card-writer PRIVATE pthread)
add_test(NAME card-writer COMMAND test-card-writer)

add_executable(test-log-archive "${FB_ROOT}/tests/test_log_archive.cpp" log_archive.cpp file_replace.cpp)
target_include_directories(test-log-archive PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-log-archive PRIVATE -UNDEBUG)
add_test(NAME log-archive COMMAND test-log-archive)

add_executable(test-cpu-clock "${FB_ROOT}/tests/test_cpu_clock.cpp")
target_include_directories(test-cpu-clock PRIVATE "${FB_ROOT}/tests/fakes")
target_compile_options(test-cpu-clock PRIVATE -UNDEBUG)
add_test(NAME cpu-clock-contract COMMAND test-cpu-clock)

add_executable(test-file-replace "${FB_ROOT}/tests/test_file_replace.cpp" "${FB_ROOT}/tests/no_replace_rename.cpp" "${FB_ROOT}/tests/fsync_fault.cpp" file_replace.cpp)
target_include_directories(test-file-replace PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-file-replace PRIVATE -UNDEBUG)
target_link_options(test-file-replace PRIVATE -Wl,--wrap=rename -Wl,--wrap=fsync)
add_test(NAME file-replace COMMAND test-file-replace)

add_executable(test-adapted-card "${FB_ROOT}/research/gc-recomp/third_party/starlet/tests/card/card_tests.cpp"
    "${FB_ROOT}/private/switch-runtime/fs/card_switch.cpp" "${FB_ROOT}/private/switch-runtime/fs/format_switch.cpp"
    "${FB_ROOT}/switch-runtime/fs/fs_compat.cpp" "${FB_ROOT}/tests/no_replace_rename.cpp" file_replace.cpp)
target_include_directories(test-adapted-card PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/switch-runtime/fs" "${FB_ROOT}/research/gc-recomp/third_party/starlet/include")
target_compile_options(test-adapted-card PRIVATE -UNDEBUG)
target_link_options(test-adapted-card PRIVATE -Wl,--wrap=rename)
add_test(NAME adapted-card-no-replace COMMAND test-adapted-card "${CMAKE_CURRENT_BINARY_DIR}/card_tests_work")

add_executable(test-merged-normal "${FB_ROOT}/tests/test_merged_normal.cpp")
target_compile_options(test-merged-normal PRIVATE -UNDEBUG)
target_link_libraries(test-merged-normal PRIVATE starlet_gx)
add_test(NAME merged-normal COMMAND test-merged-normal)

add_executable(test-drawable-extent "${FB_ROOT}/tests/test_drawable_extent.cpp")
target_include_directories(test-drawable-extent PRIVATE "${FB_ROOT}/switch-runtime")
target_compile_options(test-drawable-extent PRIVATE -UNDEBUG)
add_test(NAME drawable-extent COMMAND test-drawable-extent)

add_executable(test-primitive-merge "${FB_ROOT}/tests/test_primitive_merge.cpp")
target_include_directories(test-primitive-merge PRIVATE "${FB_ROOT}/research/gc-recomp/third_party/starlet/tests/gx")
target_compile_options(test-primitive-merge PRIVATE -UNDEBUG)
target_link_libraries(test-primitive-merge PRIVATE starlet_gx_gles "${FB_EGL}")
add_test(NAME primitive-merge COMMAND test-primitive-merge)
set_tests_properties(primitive-merge PROPERTIES ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1")

add_executable(test-texture-lod "${FB_ROOT}/tests/test_texture_lod.cpp")
target_include_directories(test-texture-lod PRIVATE "${FB_ROOT}/research/gc-recomp/third_party/starlet/tests/gx")
target_compile_options(test-texture-lod PRIVATE -UNDEBUG)
target_link_libraries(test-texture-lod PRIVATE starlet_gx_gles "${FB_EGL}")
add_test(NAME texture-lod COMMAND test-texture-lod)
set_tests_properties(texture-lod PROPERTIES ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1")

add_executable(test-renderer-policy "${FB_ROOT}/tests/test_renderer_policy.cpp")
target_include_directories(test-renderer-policy PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-renderer-policy PRIVATE -UNDEBUG -Wall -Wextra -Werror)
add_test(NAME renderer-policy COMMAND test-renderer-policy)

add_executable(test-memory-coherence "${FB_ROOT}/tests/test_memory_coherence.cpp" memory_coherence.cpp)
target_include_directories(test-memory-coherence PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-memory-coherence PRIVATE -UNDEBUG -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(test-memory-coherence PRIVATE -fsanitize=address,undefined)
add_test(NAME memory-coherence COMMAND test-memory-coherence)

add_executable(test-host-fiber "${FB_ROOT}/tests/test_host_fiber.c" fiber_x86_64.S)
target_compile_options(test-host-fiber PRIVATE -UNDEBUG -Wall -Wextra -Werror -O2 -fsanitize=undefined)
target_link_options(test-host-fiber PRIVATE -fsanitize=undefined)
add_test(NAME host-fiber COMMAND test-host-fiber)

add_executable(test-portable-memory "${FB_ROOT}/tests/test_portable_memory.cpp" memory_portable.cpp memory_coherence.cpp)
target_include_directories(test-portable-memory PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/private/portable-runtime/include" "${FB_ROOT}/private/full-runtime/include" "${FB_ROOT}/research/gc-recomp/runtime/include" "${FB_ROOT}/research/gc-recomp/third_party/starlet/include")
target_compile_definitions(test-portable-memory PRIVATE FB_BOUNDED_MEMORY=1)
target_compile_options(test-portable-memory PRIVATE -UNDEBUG)
add_test(NAME portable-memory COMMAND test-portable-memory)

add_executable(test-ram-tracking "${FB_ROOT}/tests/test_ram_tracking.cpp" memory_portable.cpp memory_coherence.cpp)
target_include_directories(test-ram-tracking PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/private/portable-runtime/include" "${FB_ROOT}/private/full-runtime/include" "${FB_ROOT}/research/gc-recomp/runtime/include" "${FB_ROOT}/research/gc-recomp/third_party/starlet/include")
target_compile_definitions(test-ram-tracking PRIVATE FB_BOUNDED_MEMORY=1)
target_compile_options(test-ram-tracking PRIVATE -UNDEBUG -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(test-ram-tracking PRIVATE -fsanitize=address,undefined)
add_test(NAME ram-tracking COMMAND test-ram-tracking)

add_executable(test-game-cheats "${FB_ROOT}/tests/test_game_cheats.cpp" extra_options.cpp memory_portable.cpp memory_coherence.cpp)
target_include_directories(test-game-cheats PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/private/portable-runtime/include" "${FB_ROOT}/private/full-runtime/include" "${FB_ROOT}/research/gc-recomp/runtime/include" "${FB_ROOT}/research/gc-recomp/third_party/starlet/include")
target_compile_definitions(test-game-cheats PRIVATE FB_BOUNDED_MEMORY=1)
target_compile_options(test-game-cheats PRIVATE -UNDEBUG -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(test-game-cheats PRIVATE -fsanitize=address,undefined)
add_test(NAME game-cheats COMMAND test-game-cheats)
add_executable(test-audio-ring "${FB_ROOT}/tests/test_audio_ring.cpp")
target_include_directories(test-audio-ring PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-audio-ring PRIVATE -UNDEBUG -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(test-audio-ring PRIVATE -fsanitize=address,undefined)
add_test(NAME audio-ring COMMAND test-audio-ring)
add_executable(test-thp-decoder "${FB_ROOT}/tests/test_thp_decoder.cpp")
target_compile_options(test-thp-decoder PRIVATE -UNDEBUG -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(test-thp-decoder PRIVATE -fsanitize=address,undefined)
add_test(NAME thp-decoder COMMAND test-thp-decoder)

add_executable(test-fsr1 "${FB_ROOT}/tests/test_fsr1.cpp" extra_options.cpp)
target_include_directories(test-fsr1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/research/gc-recomp/third_party/starlet/tests/gx")
target_compile_options(test-fsr1 PRIVATE -UNDEBUG)
target_link_libraries(test-fsr1 PRIVATE starlet_gx_gles "${FB_EGL}")
add_test(NAME fsr1 COMMAND test-fsr1)
set_tests_properties(fsr1 PROPERTIES ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1")

add_executable(test-extra-options "${FB_ROOT}/tests/test_extra_options.cpp" extra_options.cpp)
target_include_directories(test-extra-options PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(test-extra-options PRIVATE -UNDEBUG -Wall -Wextra -Werror)
add_test(NAME extra-options COMMAND test-extra-options)

add_executable(test-native-hle "${FB_ROOT}/tests/test_native_hle.cpp" fb_native_hle.cpp memory_portable.cpp memory_coherence.cpp)
target_include_directories(test-native-hle PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${FB_ROOT}/private/portable-runtime/include" "${FB_ROOT}/private/full-runtime/include" "${FB_ROOT}/research/gc-recomp/runtime/include" "${FB_ROOT}/research/gc-recomp/third_party/starlet/include")
target_compile_definitions(test-native-hle PRIVATE FB_BOUNDED_MEMORY=1)
target_compile_options(test-native-hle PRIVATE -UNDEBUG -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(test-native-hle PRIVATE -fsanitize=address,undefined)
add_test(NAME native-hle COMMAND test-native-hle)

# Host tool: distinct shader sources of a program list (ubershader coverage).
add_executable(shader-census "${FB_ROOT}/tests/shader_census.cpp")
target_link_libraries(shader-census PRIVATE starlet_gx_gles "${FB_EGL}")

# 0.8.29: the fragment ubershader against every listed program's specialised shader.
add_executable(test-ubershader "${FB_ROOT}/tests/test_ubershader.cpp")
target_compile_options(test-ubershader PRIVATE -UNDEBUG)
target_link_libraries(test-ubershader PRIVATE starlet_gx_gles "${FB_EGL}" "${FB_GLES}")
add_test(NAME ubershader COMMAND test-ubershader "${FB_ROOT}/private/shader-lists/console-0.8.24.list" "${FB_ROOT}/private/shader-lists/programs-base-0.8.28.list")
