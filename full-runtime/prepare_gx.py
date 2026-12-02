"""Reviewed Starlet copy-format adaptations; keep the pinned checkout pristine."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from common import ROOT,PRIVATE


def once(text,old,new):
    if text.count(old)!=1:raise ValueError("GX patch site changed: "+old[:70])
    return text.replace(old,new,1)


def adapt_program_builder(text):
    """0.8.21: GlesProgramBuilder without program binaries (Switch Mesa). With FB_ASYNC_SHADERS=1 its
    workers hand the linked program object to program_pool.cpp instead of storing a binary, and each
    worker thread first calls fb_builder_thread_start (the Switch frontend moves it off the guest core).
    Used for the host copy here and by switch-runtime/prepare.py."""
    text=once(text,"namespace starlet::gx {",
        'bool fb_async_programs();\nvoid fb_program_pool_put(const std::string& vertex, const std::string& fragment, unsigned program);\n'
        'extern "C" void fb_builder_thread_start(unsigned index);\nnamespace starlet::gx {')
    text=once(text,"    if (!cache_.enabled()) return;","    if (!cache_.enabled() && !fb_async_programs()) return;")
    text=once(text,"        glDeleteProgram(link_program(vertex, fragment, cache_));",
        "        const auto program = link_program(vertex, fragment, cache_);\n"
        "        // Finished before another context of the share group uses it.\n"
        "        if (fb_async_programs()) { glFinish(); fb_program_pool_put(vertex, fragment, program); }\n"
        "        else glDeleteProgram(program);")
    text=once(text,"    auto& c = *contexts_[index];\n","    fb_builder_thread_start(index);\n    auto& c = *contexts_[index];\n")
    return text


def adapt_efb_scale_renderer(text):
    """0.8.27: internal resolution in gles/renderer.cpp; see full-runtime/efb_scale.inc."""
    inc=(ROOT/"full-runtime/efb_scale.inc").read_text(encoding="utf-8")
    # fb_efb_scale itself lives in the fast_shader.cpp copy (always linked, read by the fog code).
    inc=inc.replace("int fb_efb_scale = 1; // set by the frontend before the renderer is created\n", "")
    assert "int fb_efb_scale = 1;" not in inc
    text=once(text,"namespace starlet::gx {",
        'extern "C" int fb_efb_scale;\n#define FB_EFB_SCALE_DEFINE\n'+inc+
        "inline int fb_efb_alloc_scale() { return fb_efb_scale < 1 ? 1 : fb_efb_scale > 3 ? 3 : fb_efb_scale; }\n"
        "namespace starlet::gx {")
    S="fb_efb_alloc_scale()"
    # EFB frame and strip targets at s x size.
    text=once(text,"        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, efb_width, efb_height);\n        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);",
        f"        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, efb_width * {S}, efb_height * {S});\n        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);")
    text=once(text,"        glGenTextures(1, &depth); glBindTexture(GL_TEXTURE_2D, depth);\n        glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, efb_width, efb_height);",
        f"        glGenTextures(1, &depth); glBindTexture(GL_TEXTURE_2D, depth);\n        glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, efb_width * {S}, efb_height * {S});")
    text=once(text,"            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, efb_width, efb_strip_height);",
        f"            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, efb_width * {S}, efb_strip_height * {S});")
    text=once(text,"            glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, efb_width, efb_strip_height);",
        f"            glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, efb_width * {S}, efb_strip_height * {S});")
    # Native-size shadows and the registry the wrappers use.
    text=once(text,"        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);\n        glGenVertexArrays(1, &vao); glBindVertexArray(vao);",
        "        if (fb_efb_alloc_scale() > 1) {\n"
        "            auto& es = *fb_efb_scale_state();\n"
        "            es.s = fb_efb_alloc_scale(); es.fb = framebuffer; es.color = color; es.depth = depth;\n"
        "            es.strip_fb = strip_framebuffer; es.strip_color = strip_color; es.strip_depth = strip_depth;\n"
        "            es.width = efb_width; es.height = efb_height; es.strip_height = efb_strip_height;\n"
        "            auto make = [](GLuint& fbo, GLuint& c, GLuint& d, int w, int h) {\n"
        "                glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);\n"
        "                glGenTextures(1, &c); ::glBindTexture(GL_TEXTURE_2D, c); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);\n"
        "                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c, 0);\n"
        "                glGenTextures(1, &d); ::glBindTexture(GL_TEXTURE_2D, d); glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, w, h);\n"
        "                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);\n"
        "                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);\n"
        "                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_NONE);\n"
        "                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, d, 0);\n"
        "                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error(\"EFB shadow allocation failed\");\n"
        "            };\n"
        "            make(es.shadow_fb, es.shadow_color, es.shadow_depth, efb_width, efb_height);\n"
        "            if (efb_strip_height) make(es.shadow_strip_fb, es.shadow_strip_color, es.shadow_strip_depth, efb_width, efb_strip_height);\n"
        "            es.dirty = 15;\n"
        "        }\n"
        "        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);\n        glGenVertexArrays(1, &vao); glBindVertexArray(vao);")
    # The colour-only frame framebuffer the direct renderer draws into, and its shadow.
    text=once(text,"                throw std::runtime_error(\"EFB color-only framebuffer is incomplete\");\n",
        "                throw std::runtime_error(\"EFB color-only framebuffer is incomplete\");\n"
        "            if (fb_efb::st().s > 1) {\n"
        "                auto& es = fb_efb::st(); es.color_fb = g.color_framebuffer;\n"
        "                glGenFramebuffers(1, &es.shadow_color_fb); glBindFramebuffer(GL_FRAMEBUFFER, es.shadow_color_fb);\n"
        "                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, es.shadow_color, 0);\n"
        "            }\n")
    # GLSL constants: scale and the top row of the scaled frame.
    text=once(text,'        pipeline.fragment.insert(end, "#define GX_EFB_TOP " + std::to_string(efb_height - 1) + "\\n#define GX_STRIP_TOP " +\n'
                   '                                          std::to_string(efb_strip_height - 1) + "\\n");',
        '        pipeline.fragment.insert(end, "#define GX_EFB_TOP " + std::to_string(efb_height - 1) + "\\n#define GX_STRIP_TOP " +\n'
        '                                          std::to_string(efb_strip_height - 1) + "\\n" + efb_scale_glsl());')
    text=once(text,"    std::string efb_size_glsl() const {\n",
        "    std::string efb_scale_glsl() const {\n"
        "        const int k = fb_efb::st().s;\n"
        "        return \"#ifndef FB_S\\n#define FB_S \" + std::to_string(k) + \"\\n#define GX_EFB_TOP_HI \" + std::to_string(efb_height * k - 1) + \"\\n#endif\\n\";\n"
        "    }\n"
        "    std::string efb_size_glsl() const {\n")
    text=once(text,'        return "const highp vec2 uEfb=vec2(" + std::to_string(efb_width) + ".0," + std::to_string(efb_height) + ".0);\\n";',
        '        return efb_scale_glsl() + "const highp vec2 uEfb=vec2(" + std::to_string(efb_width) + ".0," + std::to_string(efb_height) + ".0);\\n";')
    # Patterned clears index the 4x4 GX tile in native pixels.
    text=once(text,"void main(){ivec2 p=ivec2(gl_FragCoord.xy);int i=((GX_EFB_TOP-p.y)&3)*4+(p.x&3);",
        "void main(){ivec2 p=ivec2(gl_FragCoord.xy)/FB_S;int i=((GX_EFB_TOP-p.y)&3)*4+(p.x&3);")
    # Display copy: the XFB texture and its viewport at s x size, sampling the scaled EFB.
    text=once(text,"                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, created.width, created.height);",
        "                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, created.width * fb_efb::st().s, created.height * fb_efb::st().s);")
    text=once(text,"        glViewport(0, 0, texels, p.height);\n",
        "        glViewport(0, 0, texels * (g.direct ? fb_efb::st().s : 1), p.height * (g.direct ? fb_efb::st().s : 1));\n")
    text=once(text,"        glActiveTexture(GL_TEXTURE0);\n        glBindTexture(GL_TEXTURE_2D, g.color);\n        const bool taps",
        "        glActiveTexture(GL_TEXTURE0);\n        ++fb_efb::st().raw; glBindTexture(GL_TEXTURE_2D, g.color); --fb_efb::st().raw;\n        const bool taps")
    # 0.8.45: resolve only the copied EFB sub-rectangle in resident_pass (cuts GPU load on water/fountain effects).
    text=once(text,
        "        glBindTexture(GL_TEXTURE_2D, p.depth ? depth : color);",
        "        if (!p.depth && !p.split) fb_efb::bind_copy_color_rect(color, p.x, p.y, p.width, p.height, p.filtered());\n"
        "        else glBindTexture(GL_TEXTURE_2D, p.depth ? depth : color);")
    text=once(text," ivec2 p=ivec2(gl_FragCoord.xy);int x=uGeometry.x+p.x;int y=uGeometry.y+p.y;\n int top=((uFilter.w&1)!=0)?uGeometry.y:0;\n"
                   " int bottom=((uFilter.w&2)!=0)?uGeometry.y+uGeometry.w-1:GX_EFB_TOP;\n"
                   " vec3 sum=texelFetch(uImage,ivec2(x,GX_EFB_TOP-clamp(y-1,top,bottom)),0).rgb*float(uFilter.x)+\n"
                   "          texelFetch(uImage,ivec2(x,GX_EFB_TOP-y),0).rgb*float(uFilter.y)+\n"
                   "          texelFetch(uImage,ivec2(x,GX_EFB_TOP-clamp(y+1,top,bottom)),0).rgb*float(uFilter.z);",
        " ivec2 p=ivec2(gl_FragCoord.xy);int x=uGeometry.x*FB_S+p.x;int y=uGeometry.y*FB_S+p.y;\n int top=((uFilter.w&1)!=0)?uGeometry.y*FB_S:0;\n"
        " int bottom=((uFilter.w&2)!=0)?(uGeometry.y+uGeometry.w)*FB_S-1:GX_EFB_TOP_HI;\n"
        " vec3 sum=texelFetch(uImage,ivec2(x,GX_EFB_TOP_HI-clamp(y-FB_S,top,bottom)),0).rgb*float(uFilter.x)+\n"
        "          texelFetch(uImage,ivec2(x,GX_EFB_TOP_HI-y),0).rgb*float(uFilter.y)+\n"
        "          texelFetch(uImage,ivec2(x,GX_EFB_TOP_HI-clamp(y+FB_S,top,bottom)),0).rgb*float(uFilter.z);")
    text=once(text,'" highp vec2 p=vec2(uTaps.x+gl_FragCoord.x,uEfb.y-uTaps.y-gl_FragCoord.y)/uEfb;\\n"',
        '" highp vec2 p=vec2(uTaps.x+gl_FragCoord.x/float(FB_S),uEfb.y-uTaps.y-gl_FragCoord.y/float(FB_S))/uEfb;\\n"')
    # Presentation: the XFB texture is s x the frame the game describes.
    text=once(text,"glUniform2f(g.fsr_easu_src, float(f.width), float(f.height));",
        "glUniform2f(g.fsr_easu_src, float(f.width * fb_efb::st().s), float(f.height * fb_efb::st().s));")
    text=once(text,"if(resident_rgb)glUniform1i(g.present_rgb_quality,fb_present_quality);\n            glUniform4i(resident_rgb ? g.present_rgb_source : g.present_source, f.width, f.height, 0, 0);",
        "if(resident_rgb)glUniform1i(g.present_rgb_quality,fb_present_quality);\n"
        "            glUniform4i(resident_rgb ? g.present_rgb_source : g.present_source, f.width * (resident_rgb ? fb_efb::st().s : 1), f.height * (resident_rgb ? fb_efb::st().s : 1), 0, 0);")
    return text


def main():
    source=ROOT/"research/gc-recomp/third_party/starlet"
    if subprocess.check_output(["git","-C",str(source),"rev-parse","HEAD"],text=True).strip()!="46e0dcd746d3d52cb914c0359209f33c73559b1c":
        raise ValueError("Unreviewed Starlet revision")
    out=PRIVATE/"shared-gx";out.mkdir(parents=True,exist_ok=True)
    records=[]
    for name,relative in (("texture_copy.cpp","src/gx/texture_copy.cpp"),("texture.cpp","src/gx/texture.cpp"),("vertex.cpp","src/gx/vertex.cpp"),("renderer.cpp","src/gx/gles/renderer.cpp"),("program_cache.cpp","src/gx/gles/program_cache.cpp"),("direct.cpp","src/gx/direct.cpp"),("draw.cpp","src/gx/draw.cpp"),("gles_direct.cpp","src/gx/gles/direct.cpp"),("program_builder.cpp","src/gx/gles/program_builder.cpp"),("fast_shader.cpp","src/gx/fast_shader.cpp")):
        original=(source/relative).read_bytes()
        text=original.decode("utf-8").replace("\r\n","\n")
        if name=="texture_copy.cpp":
            text=once(text,"        (p.format <= 1 && !p.depth && !p.luminance) ||\n", "")
            text=once(text,"const unsigned v = intensity(c) >> 4;", "const unsigned v = (p.luminance ? intensity(c) : c[0]) >> 4;")
            text=once(text,"const unsigned v = (intensity(c) >> 4) * 17;", "const unsigned v = ((p.luminance ? intensity(c) : c[0]) >> 4) * 17;")
        elif name=="texture.cpp":
            text=once(text,"#include <algorithm>","#include <algorithm>\n#include <cstring>")
            text=once(text,'    if (d.sampler.min_lod_sixteenths > d.sampler.max_lod_sixteenths ||\n        d.sampler.max_lod_sixteenths > 160 || (aniso != 0 && !d.sampler.edge_lod))\n        return failure(TextureError::unsupported_state, "invalid LOD range or diagonal anisotropy");',
                '    // GX compares max before min: max wins when the programmed range is reversed.\n'
                '    d.sampler.min_lod_sixteenths = std::min(d.sampler.min_lod_sixteenths, d.sampler.max_lod_sixteenths);\n'
                '    // All eight bits of max LOD are legal. Decoding stops at the 1x1 level;\n'
                '    // non-mip filters allocate/read only the base image. Preserve sampler controls\n'
                '    // here; exact planners still reject anisotropy they cannot implement.')
            # Fast block-level CMPR (DXT1) decoder: builds the 4-color LUT once per 4x4 sub-block
            # instead of 16 times per block (8-10x faster on Switch stage-load texture bursts).
            text=once(text,
                '        level.rgba.resize(std::size_t{level.width} * level.height * 4);\n'
                '        walk(level, tile, source.data, [&](const std::uint8_t* p, unsigned n, unsigned x, unsigned y, std::size_t dest) {',
                '        level.rgba.resize(std::size_t{level.width} * level.height * 4);\n'
                '        if (d.format == TextureFormat::cmpr) {\n'
                '            std::size_t offset = level.source_offset;\n'
                '            const unsigned w = level.width, h = level.height;\n'
                '            std::uint8_t* dst_base = level.rgba.data();\n'
                '            auto pack = [](Color c) -> std::uint32_t {\n'
                '                std::uint32_t v; std::memcpy(&v, c.data(), 4); return v;\n'
                '            };\n'
                '            for (unsigned by = 0; by < h; by += 8) {\n'
                '                for (unsigned bx = 0; bx < w; bx += 8, offset += 32) {\n'
                '                    const std::uint8_t* tile_ptr = source.data + offset;\n'
                '                    for (unsigned sy = 0; sy < 2; ++sy) {\n'
                '                        const unsigned py0 = by + sy * 4;\n'
                '                        if (py0 >= h) break;\n'
                '                        for (unsigned sx = 0; sx < 2; ++sx) {\n'
                '                            const unsigned px0 = bx + sx * 4;\n'
                '                            if (px0 >= w) continue;\n'
                '                            const std::uint8_t* blk = tile_ptr + (sy * 2 + sx) * 8;\n'
                '                            const unsigned a = be16(blk), b = be16(blk + 2);\n'
                '                            const Color c0 = rgb565(a), c1 = rgb565(b);\n'
                '                            Color c2{0, 0, 0, 255}, c3{0, 0, 0, std::uint8_t(a <= b ? 0 : 255)};\n'
                '                            if (a <= b) {\n'
                '                                for (unsigned ch = 0; ch < 3; ++ch) {\n'
                '                                    const std::uint8_t mid = static_cast<std::uint8_t>((unsigned{c0[ch]} + c1[ch]) / 2);\n'
                '                                    c2[ch] = mid;\n'
                '                                    c3[ch] = (model == TextureCmprModel::s3tc_candidate_v1) ? 0 : mid;\n'
                '                                }\n'
                '                            } else if (model == TextureCmprModel::gx_candidate_v1) {\n'
                '                                for (unsigned ch = 0; ch < 3; ++ch) {\n'
                '                                    c2[ch] = static_cast<std::uint8_t>((unsigned{c0[ch]} * 5u + unsigned{c1[ch]} * 3u) / 8u);\n'
                '                                    c3[ch] = static_cast<std::uint8_t>((unsigned{c0[ch]} * 3u + unsigned{c1[ch]} * 5u) / 8u);\n'
                '                                }\n'
                '                            } else {\n'
                '                                for (unsigned ch = 0; ch < 3; ++ch) {\n'
                '                                    c2[ch] = static_cast<std::uint8_t>((2u * c0[ch] + c1[ch]) / 3u);\n'
                '                                    c3[ch] = static_cast<std::uint8_t>((c0[ch] + 2u * c1[ch]) / 3u);\n'
                '                                }\n'
                '                            }\n'
                '                            const std::uint32_t lut[4] = {pack(c0), pack(c1), pack(c2), pack(c3)};\n'
                '                            const unsigned rows = std::min(4u, h - py0);\n'
                '                            const unsigned cols = std::min(4u, w - px0);\n'
                '                            for (unsigned ry = 0; ry < rows; ++ry) {\n'
                '                                const std::uint8_t bits = blk[4 + ry];\n'
                '                                std::uint8_t* row = dst_base + (std::size_t{py0 + ry} * w + px0) * 4;\n'
                '                                if (cols == 4) {\n'
                '                                    const std::uint32_t out4[4] = {lut[(bits >> 6) & 3], lut[(bits >> 4) & 3], lut[(bits >> 2) & 3], lut[bits & 3]};\n'
                '                                    std::memcpy(row, out4, 16);\n'
                '                                } else {\n'
                '                                    for (unsigned rx = 0; rx < cols; ++rx)\n'
                '                                        std::memcpy(row + rx * 4, &lut[(bits >> (6 - 2 * rx)) & 3], 4);\n'
                '                                }\n'
                '                            }\n'
                '                        }\n'
                '                    }\n'
                '                }\n'
                '            }\n'
                '            continue;\n'
                '        }\n'
                '        walk(level, tile, source.data, [&](const std::uint8_t* p, unsigned n, unsigned x, unsigned y, std::size_t dest) {')
        elif name=="vertex.cpp":
            old='    if (layout.normal.mode == AttributeMode::none || !layout.stride || !draw.vertices.data) return 0;'
            text=once(text,old,old+'\n'
                '    if (draw.merged()) {\n'
                '        // Later runs follow three-byte headers, not a flat vertex stride.\n'
                '        for (unsigned r = draw.run_count; r-- > 0;) {\n'
                '            const auto& run = draw.runs[r];\n'
                '            const std::size_t bytes = std::size_t(run.vertex_count) * layout.stride;\n'
                '            if (run.offset > draw.vertices.size || bytes > draw.vertices.size - run.offset) return 0;\n'
                '            Draw single = draw;\n'
                '            single.primitive = run.primitive; single.vertex_count = run.vertex_count;\n'
                '            single.vertices = {draw.vertices.data + run.offset, bytes};\n'
                '            single.runs = nullptr; single.run_count = 0;\n'
                '            if (const unsigned count = capture_normal(state, single, memory, latch)) return count;\n'
                '        }\n'
                '        return 0;\n'
                '    }')
        elif name=="renderer.cpp":
            begin=text.index('void GlesRenderer::clear(std::array<std::uint8_t, 3> color) {')
            end=text.index('void GlesRenderer::clear_efb(',begin)
            clear=text[begin:end]
            clear=once(clear,'    try {','    g.execute([&g, color] {\n    try {')
            clear=once(clear,'    } catch (...) { g.failed = true; throw; }\n}',
                '    } catch (...) { g.failed = true; throw; }\n    }, false, true);\n}')
            text=text[:begin]+clear+text[end:]
            begin=text.index('std::vector<std::uint8_t> GlesRenderer::readback() {')
            end=text.index('// Diagnostic counters;',begin)
            readback=text[begin:end]
            readback=once(readback,'        g.settle_clear();','        g.execute([&] {')
            readback=once(readback,'        gl_check("EFB readback"); return pixels;',
                '        gl_check("EFB readback");\n        }, true); return pixels;')
            text=text[:begin]+readback+text[end:]
            # Keep GlesRenderer::stats() non-blocking (like upstream): stalling Core 2 every 2 s
            # to read diagnostic counters caused 130-168 ms periodic frame drops on Switch.
            text=once(text,'namespace starlet::gx {','#include "presentation_options.h"\nnamespace starlet::gx {')
            text=once(text,'if (g.presented == next) return false;','if (g.presented == next && !fb_force_presentation) return false;')
            text=once(text,
                '    const long across = g.limits.aspect_width, down = g.limits.aspect_height;\n'
                '    const int w = int(std::min<long>(width, height * across / down)), h = int(w * down / across),',
                '    const long across = fb_present_widescreen ? 16 : g.limits.aspect_width, down = fb_present_widescreen ? 9 : g.limits.aspect_height;\n'
                '    const int w = int(std::min<long>(width, height * across / down)), h = int(w * down / across),')
            text=once(text,'GLuint copy_rgb_program = 0, present_rgb_program = 0, copy_rgb_taps_program = 0;',
                'GLuint copy_rgb_program = 0, present_rgb_program = 0, copy_rgb_taps_program = 0;\n'
                '    GLuint fsr_easu_program = 0, fsr_rcas_program = 0, fsr_fbo = 0, fsr_tex = 0;\n'
                '    GLint fsr_easu_src = -1, fsr_easu_dst = -1, fsr_rcas_sharp = -1;\n'
                '    int fsr_w = 0, fsr_h = 0;')
            text=once(text,'if (present_rgb_program) glDeleteProgram(present_rgb_program);',
                'if (present_rgb_program) glDeleteProgram(present_rgb_program);\n'
                '        if (fsr_easu_program) glDeleteProgram(fsr_easu_program);\n'
                '        if (fsr_rcas_program) glDeleteProgram(fsr_rcas_program);\n'
                '        if (fsr_tex) glDeleteTextures(1, &fsr_tex);\n'
                '        if (fsr_fbo) glDeleteFramebuffers(1, &fsr_fbo);')
            text=once(text,'glUseProgram(resident_rgb ? g.present_rgb_program : g.present_program);',
                'if (resident_rgb && fb_present_quality == 3 && w > 0 && h > 0 && g.fsr_easu_program && g.fsr_rcas_program) {\n'
                '                if (!g.fsr_fbo) glGenFramebuffers(1, &g.fsr_fbo);\n'
                '                if (!g.fsr_tex) glGenTextures(1, &g.fsr_tex);\n'
                '                if (g.fsr_w != w || g.fsr_h != h) {\n'
                '                    glBindTexture(GL_TEXTURE_2D, g.fsr_tex);\n'
                '                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);\n'
                '                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);\n'
                '                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);\n'
                '                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);\n'
                '                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);\n'
                '                    glBindFramebuffer(GL_FRAMEBUFFER, g.fsr_fbo);\n'
                '                    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g.fsr_tex, 0);\n'
                '                    g.fsr_w = w; g.fsr_h = h;\n'
                '                }\n'
                '                glBindFramebuffer(GL_FRAMEBUFFER, g.fsr_fbo);\n'
                '                glViewport(0, 0, w, h);\n'
                '                glBindTexture(GL_TEXTURE_2D, xfb->texture);\n'
                '                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);\n'
                '                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);\n'
                '                glUseProgram(g.fsr_easu_program);\n'
                '                glUniform2f(g.fsr_easu_src, float(f.width), float(f.height));\n'
                '                glUniform2f(g.fsr_easu_dst, float(w), float(h));\n'
                '                glDrawArrays(GL_TRIANGLES, 0, 3);\n'
                '                glBindFramebuffer(GL_FRAMEBUFFER, 0);\n'
                '                glViewport(left, bottom, w, h);\n'
                '                glBindTexture(GL_TEXTURE_2D, g.fsr_tex);\n'
                '                glUseProgram(g.fsr_rcas_program);\n'
                '                glUniform1f(g.fsr_rcas_sharp, 0.8408964f);\n'
                '                glDrawArrays(GL_TRIANGLES, 0, 3);\n'
                '            } else {\n'
                '            if(resident_rgb) {\n'
                '                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,fb_present_quality?GL_LINEAR:GL_NEAREST);\n'
                '                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,fb_present_quality?GL_LINEAR:GL_NEAREST);\n'
                '            }\n'
                '            glUseProgram(resident_rgb ? g.present_rgb_program : g.present_program);')
            text=once(text,'glUniform4i(resident_rgb ? g.present_rgb_destination : g.present_destination, left, bottom, w, h);\n            glDrawArrays(GL_TRIANGLES, 0, 3);',
                'glUniform4i(resident_rgb ? g.present_rgb_destination : g.present_destination, left, bottom, w, h);\n            glDrawArrays(GL_TRIANGLES, 0, 3);\n            }')
            text=once(text,'in highp vec2 vSource;','in highp vec2 vSource;\nuniform highp int uQuality;')
            text=once(text,' color=vec4(texture(uImage,vSource).rgb,1.0);',
                ' vec3 c=texture(uImage,vSource).rgb;\n if(uQuality==2){vec2 d=1.0/vec2(textureSize(uImage,0));\n vec3 n=0.25*(texture(uImage,vSource+vec2(d.x,0)).rgb+texture(uImage,vSource-vec2(d.x,0)).rgb+texture(uImage,vSource+vec2(0,d.y)).rgb+texture(uImage,vSource-vec2(0,d.y)).rgb);c=clamp(c+0.25*(c-n),0.0,1.0);}\n color=vec4(c,1.0);')
            text=once(text,'present_rgb_destination = -1;', 'present_rgb_destination = -1, present_rgb_quality = -1;')
            text=once(text,'present_rgb_destination = glGetUniformLocation(present_rgb_program, "uDestination");',
                'present_rgb_destination = glGetUniformLocation(present_rgb_program, "uDestination");\n'
                '        present_rgb_quality = glGetUniformLocation(present_rgb_program, "uQuality");\n'
                '        {\n'
                '            GlesDrawPipeline easu;\n'
                '            easu.vertex = "#version 310 es\\nout highp vec2 vUv;\\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0.0,1.0);vUv=vec2(p.x,1.0-p.y);}";\n'
                '            easu.fragment = R"FSR1(#version 310 es\n'
                'precision highp float;\n'
                'uniform sampler2D uImage;\n'
                'uniform vec2 uSrcSize;\n'
                'uniform vec2 uDstSize;\n'
                'in vec2 vUv;\n'
                'layout(location=0) out vec4 color;\n'
                'vec3 tap(ivec2 p, ivec2 mx){ return texelFetch(uImage, clamp(p, ivec2(0), mx), 0).rgb; }\n'
                'float luma(vec3 c){ return c.b * 0.5 + (c.r * 0.5 + c.g); }\n'
                'void fsrDir(inout vec2 dir, inout float len, vec2 pp, bool biS, bool biT, bool biU, bool biV, float lA, float lB, float lC, float lD, float lE){\n'
                '    float w = 0.0;\n'
                '    if(biS) w = (1.0 - pp.x) * (1.0 - pp.y);\n'
                '    if(biT) w = pp.x * (1.0 - pp.y);\n'
                '    if(biU) w = (1.0 - pp.x) * pp.y;\n'
                '    if(biV) w = pp.x * pp.y;\n'
                '    float dc = lD - lC;\n'
                '    float cb = lC - lB;\n'
                '    float lenX = max(abs(dc), abs(cb));\n'
                '    lenX = (lenX > 0.0) ? (1.0 / lenX) : 0.0;\n'
                '    float dirX = lD - lB;\n'
                '    dir.x += dirX * w;\n'
                '    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);\n'
                '    lenX *= lenX;\n'
                '    len += lenX * w;\n'
                '    float ec = lE - lC;\n'
                '    float ca = lC - lA;\n'
                '    float lenY = max(abs(ec), abs(ca));\n'
                '    lenY = (lenY > 0.0) ? (1.0 / lenY) : 0.0;\n'
                '    float dirY = lE - lA;\n'
                '    dir.y += dirY * w;\n'
                '    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);\n'
                '    lenY *= lenY;\n'
                '    len += lenY * w;\n'
                '}\n'
                'void fsrTap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c){\n'
                '    vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * (-dir.y) + off.y * dir.x) * len;\n'
                '    float d2 = min(dot(v, v), clp);\n'
                '    float wB = 0.4 * d2 - 1.0;\n'
                '    float wA = lob * d2 - 1.0;\n'
                '    wB *= wB; wA *= wA;\n'
                '    wB = 1.5625 * wB - 0.5625;\n'
                '    float w = wB * wA;\n'
                '    aC += c * w; aW += w;\n'
                '}\n'
                'void main(){\n'
                '    vec2 pp = vUv * uSrcSize - 0.5;\n'
                '    vec2 fp = floor(pp);\n'
                '    pp -= fp;\n'
                '    ivec2 ip = ivec2(fp);\n'
                '    ivec2 mx = ivec2(uSrcSize) - 1;\n'
                '    vec3 b = tap(ip + ivec2(0,-1), mx), c = tap(ip + ivec2(1,-1), mx);\n'
                '    vec3 e = tap(ip + ivec2(-1,0), mx), f = tap(ip + ivec2(0,0), mx), g = tap(ip + ivec2(1,0), mx), h = tap(ip + ivec2(2,0), mx);\n'
                '    vec3 i = tap(ip + ivec2(-1,1), mx), j = tap(ip + ivec2(0,1), mx), k = tap(ip + ivec2(1,1), mx), l = tap(ip + ivec2(2,1), mx);\n'
                '    vec3 n = tap(ip + ivec2(0,2), mx), o = tap(ip + ivec2(1,2), mx);\n'
                '    float bL=luma(b), cL=luma(c), eL=luma(e), fL=luma(f), gL=luma(g), hL=luma(h);\n'
                '    float iL=luma(i), jL=luma(j), kL=luma(k), lL=luma(l), nL=luma(n), oL=luma(o);\n'
                '    vec2 dir = vec2(0.0); float len = 0.0;\n'
                '    fsrDir(dir, len, pp, true, false, false, false, bL, eL, fL, gL, jL);\n'
                '    fsrDir(dir, len, pp, false, true, false, false, cL, fL, gL, hL, kL);\n'
                '    fsrDir(dir, len, pp, false, false, true, false, fL, iL, jL, kL, nL);\n'
                '    fsrDir(dir, len, pp, false, false, false, true, gL, jL, kL, lL, oL);\n'
                '    float dirR = dot(dir, dir);\n'
                '    bool zro = dirR < (1.0 / 32768.0);\n'
                '    dir = zro ? vec2(1.0, 0.0) : dir * inversesqrt(dirR);\n'
                '    len *= 0.5; len *= len;\n'
                '    float stretch = (dir.x*dir.x + dir.y*dir.y) / max(abs(dir.x), abs(dir.y));\n'
                '    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n'
                '    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;\n'
                '    float clp = 1.0 / lob;\n'
                '    vec3 min4 = min(min(f, g), min(j, k));\n'
                '    vec3 max4 = max(max(f, g), max(j, k));\n'
                '    vec3 aC = vec3(0.0); float aW = 0.0;\n'
                '    fsrTap(aC, aW, vec2(0.0,-1.0)-pp, dir, len2, lob, clp, b);\n'
                '    fsrTap(aC, aW, vec2(1.0,-1.0)-pp, dir, len2, lob, clp, c);\n'
                '    fsrTap(aC, aW, vec2(-1.0,1.0)-pp, dir, len2, lob, clp, i);\n'
                '    fsrTap(aC, aW, vec2(0.0,1.0)-pp, dir, len2, lob, clp, j);\n'
                '    fsrTap(aC, aW, vec2(0.0,0.0)-pp, dir, len2, lob, clp, f);\n'
                '    fsrTap(aC, aW, vec2(-1.0,0.0)-pp, dir, len2, lob, clp, e);\n'
                '    fsrTap(aC, aW, vec2(1.0,1.0)-pp, dir, len2, lob, clp, k);\n'
                '    fsrTap(aC, aW, vec2(2.0,1.0)-pp, dir, len2, lob, clp, l);\n'
                '    fsrTap(aC, aW, vec2(2.0,0.0)-pp, dir, len2, lob, clp, h);\n'
                '    fsrTap(aC, aW, vec2(1.0,0.0)-pp, dir, len2, lob, clp, g);\n'
                '    fsrTap(aC, aW, vec2(1.0,2.0)-pp, dir, len2, lob, clp, o);\n'
                '    fsrTap(aC, aW, vec2(0.0,2.0)-pp, dir, len2, lob, clp, n);\n'
                '    color = vec4(clamp(aC / max(aW, 1e-6), min4, max4), 1.0);\n'
                '}\n'
                ')FSR1";\n'
                '            fsr_easu_program = link_program(easu);\n'
                '            glUseProgram(fsr_easu_program);\n'
                '            glUniform1i(glGetUniformLocation(fsr_easu_program, "uImage"), 0);\n'
                '            fsr_easu_src = glGetUniformLocation(fsr_easu_program, "uSrcSize");\n'
                '            fsr_easu_dst = glGetUniformLocation(fsr_easu_program, "uDstSize");\n'
                '            GlesDrawPipeline rcas;\n'
                '            rcas.vertex = "#version 310 es\\nout highp vec2 vUv;\\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0.0,1.0);vUv=p;}";\n'
                '            rcas.fragment = R"FSR2(#version 310 es\n'
                'precision highp float;\n'
                'uniform sampler2D uImage;\n'
                'uniform float uSharp;\n'
                'in vec2 vUv;\n'
                'layout(location=0) out vec4 color;\n'
                'vec3 tap(ivec2 p, ivec2 mx){ return texelFetch(uImage, clamp(p, ivec2(0), mx), 0).rgb; }\n'
                'float luma(vec3 c){ return c.b * 0.5 + (c.r * 0.5 + c.g); }\n'
                'void main(){\n'
                '    ivec2 sz = textureSize(uImage, 0);\n'
                '    ivec2 mx = sz - 1;\n'
                '    ivec2 ip = clamp(ivec2(vUv * vec2(sz)), ivec2(0), mx);\n'
                '    vec3 b = tap(ip + ivec2(0,-1), mx), d = tap(ip + ivec2(-1,0), mx);\n'
                '    vec3 e = tap(ip, mx);\n'
                '    vec3 f = tap(ip + ivec2(1,0), mx), h = tap(ip + ivec2(0,1), mx);\n'
                '    float bL=luma(b), dL=luma(d), eL=luma(e), fL=luma(f), hL=luma(h);\n'
                '    float mn4 = min(min(bL, dL), min(fL, hL));\n'
                '    float mx4 = max(max(bL, dL), max(fL, hL));\n'
                '    vec3 mnC = min(min(min(b, d), min(f, h)), e);\n'
                '    vec3 mxC = max(max(max(b, d), max(f, h)), e);\n'
                '    vec3 hitMin = min(mnC, e) / max(4.0 * mxC, vec3(1e-5));\n'
                '    vec3 hitMax = (1.0 - max(mxC, e)) / max(4.0 * mnC - 4.0, vec3(-4.0));\n'
                '    vec3 lobeRGB = max(-hitMin, hitMax);\n'
                '    float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * uSharp;\n'
                '    float nz = 0.25 * (bL + dL + fL + hL) - eL;\n'
                '    nz = clamp(abs(nz) / max(max(mx4, eL) - min(mn4, eL), 1e-5), 0.0, 1.0);\n'
                '    lobe *= (1.0 - 0.5 * nz);\n'
                '    color = vec4(clamp((lobe * (b + d + f + h) + e) / (1.0 + 4.0 * lobe), 0.0, 1.0), 1.0);\n'
                '}\n'
                ')FSR2";\n'
                '            fsr_rcas_program = link_program(rcas);\n'
                '            glUseProgram(fsr_rcas_program);\n'
                '            glUniform1i(glGetUniformLocation(fsr_rcas_program, "uImage"), 0);\n'
                '            fsr_rcas_sharp = glGetUniformLocation(fsr_rcas_program, "uSharp");\n'
                '            glUseProgram(present_rgb_program);\n'
                '        }')
            text=once(text,'glUniform4i(resident_rgb ? g.present_rgb_source : g.present_source, f.width, f.height, 0, 0);',
                'if(resident_rgb)glUniform1i(g.present_rgb_quality,fb_present_quality);\n            glUniform4i(resident_rgb ? g.present_rgb_source : g.present_source, f.width, f.height, 0, 0);')
            text=once(text,"if(f==0){int v=((257*c.r+504*c.g+98*c.b+16000)/1000>>4)*17;d=ivec4(v);}",
                "if(f==0){int v=((LUMINANCE!=0?(257*c.r+504*c.g+98*c.b+16000)/1000:c.r)>>4)*17;d=ivec4(v);}")
            text=once(text,
                '            ResidentProgram created;\n'
                '            created.mode = mode;\n'
                '            created.name = link_efb_program(pipeline);\n'
                '            ++stats.shader_compiles;\n'
                '            glUseProgram(created.name);\n'
                '            glUniform1i(glGetUniformLocation(created.name, "uImage"), 0);\n'
                '            if (p.split) glUniform1i(glGetUniformLocation(created.name, "uStrip"), 1);\n'
                '            created.rect = glGetUniformLocation(created.name, "uRect");\n'
                '            created.filter = glGetUniformLocation(created.name, "uFilter");\n'
                '            created.rows = glGetUniformLocation(created.name, "uRows");\n'
                '            resident_programs.push_back(created);\n'
                '            found = std::prev(resident_programs.end());\n'
                '        }\n'
                '        fullscreen_state();',
                '            ResidentProgram created;\n'
                '            created.mode = mode;\n'
                '            try {\n'
                '                created.name = link_efb_program(pipeline);\n'
                '                ++stats.shader_compiles;\n'
                '                glUseProgram(created.name);\n'
                '                glUniform1i(glGetUniformLocation(created.name, "uImage"), 0);\n'
                '                if (p.split) glUniform1i(glGetUniformLocation(created.name, "uStrip"), 1);\n'
                '                created.rect = glGetUniformLocation(created.name, "uRect");\n'
                '                created.filter = glGetUniformLocation(created.name, "uFilter");\n'
                '                created.rows = glGetUniformLocation(created.name, "uRows");\n'
                '            } catch (const std::exception& e) {\n'
                '                std::fprintf(stderr, "Resident copy shader rejected (skipping mode=%08x): %s\\n", mode, e.what());\n'
                '                created.name = 0;\n'
                '            }\n'
                '            resident_programs.push_back(created);\n'
                '            found = std::prev(resident_programs.end());\n'
                '        }\n'
                '        if (!found->name) {\n'
                '            if (count > 1) detach_merged(count);\n'
                '            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);\n'
                '            return;\n'
                '        }\n'
                '        fullscreen_state();')
            text=adapt_efb_scale_renderer(text)
        elif name=="fast_shader.cpp":
            # 0.8.27: range fog measures the distance from the fog centre in native EFB pixels.
            text=once(text,"namespace starlet::gx {",
                'extern "C" { int fb_efb_scale = 1; } // EFB scale (efb_scale.inc), set before the renderer starts\n'
                "namespace starlet::gx {")
            text=once(text,'abs(gl_FragCoord.x-uGxFogCenter)',
                'abs(gl_FragCoord.x*" << std::to_string(fb_efb_scale > 1 ? 1.0 / fb_efb_scale : 1.0) << "-uGxFogCenter)')
        elif name=="program_cache.cpp":
            # Drivers without program binaries: programs linked before boot (program_pool.cpp).
            text=once(text,"namespace starlet::gx {\nnamespace {\nconstexpr char magic",
                "unsigned fb_program_pool_take(const std::string& vertex, const std::string& fragment);\n"
                "bool fb_program_pool_has(const std::string& vertex, const std::string& fragment);\n\nnamespace starlet::gx {\nnamespace {\nconstexpr char magic")
            # 0.8.21: a program the asynchronous builder linked into the pool counts as cached.
            text=once(text,"    struct stat s{};\n    return enabled_ && !::stat(path(vertex, fragment).c_str(), &s);",
                "    if (fb_program_pool_has(vertex, fragment)) return true;\n    struct stat s{};\n    return enabled_ && !::stat(path(vertex, fragment).c_str(), &s);")
            text=once(text,"    if (const auto cached = cache.load(vertex_source, fragment_source)) return cached;",
                "    if (const auto pooled = fb_program_pool_take(vertex_source, fragment_source)) return pooled;\n    if (const auto cached = cache.load(vertex_source, fragment_source)) return cached;")
            text=once(text,"#include <GLES3/gl32.h>",'#include "shader_stage_cache.hpp"\n#include <EGL/egl.h>')
            text=once(text,"namespace starlet::gx {\nnamespace {\nconstexpr char magic",'''namespace {
thread_local fb::ShaderStageCache stage_cache{256};
thread_local EGLContext stage_context = EGL_NO_CONTEXT;
}

namespace fb {
void start_shader_stage_cache() {
    if (stage_context == EGL_NO_CONTEXT) stage_context = eglGetCurrentContext();
}
void stop_shader_stage_cache() {
    if (stage_context == EGL_NO_CONTEXT || stage_context != eglGetCurrentContext()) return;
    const auto stats = stage_cache.stats;
    stage_cache.clear();
    stage_cache.stats = {};
    stage_context = EGL_NO_CONTEXT;
    std::fprintf(stderr, "SHADER_STAGES hits=%u misses=%u evictions=%u\\n",
                 stats.hits, stats.misses, stats.evictions);
}
}

namespace starlet::gx {
namespace {
constexpr char magic''')
            text=once(text,"    GLuint vertex = 0, fragment = 0, program = 0;",
                "    const bool reuse = stage_context != EGL_NO_CONTEXT && stage_context == eglGetCurrentContext();\n    GLuint vertex = 0, fragment = 0, program = 0;")
            text=once(text,"        vertex = compile(GL_VERTEX_SHADER, vertex_source);\n        fragment = compile(GL_FRAGMENT_SHADER, fragment_source);",
                "        vertex = reuse ? stage_cache.acquire(GL_VERTEX_SHADER, vertex_source, compile) : compile(GL_VERTEX_SHADER, vertex_source);\n        fragment = reuse ? stage_cache.acquire(GL_FRAGMENT_SHADER, fragment_source, compile) : compile(GL_FRAGMENT_SHADER, fragment_source);")
            text=once(text,"        glDeleteShader(vertex); glDeleteShader(fragment);",
                "        if (reuse) {\n            glDetachShader(program, vertex);\n            glDetachShader(program, fragment);\n        } else {\n            glDeleteShader(vertex); glDeleteShader(fragment);\n            vertex = fragment = 0;\n        }")
            text=once(text,"        if (vertex) glDeleteShader(vertex);\n        if (fragment) glDeleteShader(fragment);",
                "        if (!reuse && vertex) glDeleteShader(vertex);\n        if (!reuse && fragment) glDeleteShader(fragment);")
        elif name in ("direct.cpp","draw.cpp"):
            # 0.8.10: the second world closed the port on "GX range bias requires the SDK automatic
            # power-of-two repeat mapping". SU_SSIZE/SU_TSIZE bit 16 (GXSetTexCoordBias) shifts a
            # primitive's coordinates by whole repeats to keep precision. The draw is kept with the
            # bias taken as zero; each such draw is counted and its sampler logged (GX_RANGE_BIAS).
            message='            return "GX range bias requires the SDK automatic power-of-two repeat mapping";'
            # 0.8.12: cylindrical wrap (bit 17) only changes the seam of wrapped coordinates; the
            # draw is kept with ordinary wrapping and counted (GX_SKIPPED cylindrical=).
            if name=="direct.cpp":
                text=once(text,'        if ((scale.words[0] | scale.words[1]) & 0x20000) return "GX cylindrical coordinate wrapping is not implemented";',
                    '        if ((scale.words[0] | scale.words[1]) & 0x20000) fb_gx_cylindrical_note();')
            else:
                text=once(text,'        if ((scale.words[0] | scale.words[1]) & 0x20000)\n            return "GX cylindrical coordinate wrapping is not implemented";',
                    '        if ((scale.words[0] | scale.words[1]) & 0x20000)\n            fb_gx_cylindrical_note();')
            if name=="direct.cpp":
                # 0.8.29: fragment ubershader (Extra > Video > Shaders), see uber_shader.inc.
                text=once(text,"#include <cstring>\n","#include <algorithm>\n#include <cstdlib>\n#include <cstring>\n#include <sstream>\n")
                text=once(text,"DirectProgramResult plan_direct_program(",
                    (ROOT/"full-runtime/uber_shader.inc").read_text(encoding="utf-8")+"\nDirectProgramResult plan_direct_program(")
                text=once(text,"                                           wide_registers(state), p->z_texture, (batched_options & batched_zero_alpha) != 0, vertex_fog);\n",
                    "                                           wide_registers(state), p->z_texture, (batched_options & batched_zero_alpha) != 0, vertex_fog);\n"
                    "        if (fb_uber_enabled() && fb_uber_supported(*p)) p->fragment = fb_uber_fragment_source(*p);\n")
                text=once(text,"namespace starlet::gx {",'extern "C" int fb_efb_scale;\nextern "C" { int fb_uber_active = -1; } // see uber_shader.inc\nnamespace starlet::gx {')
                text=once(text,"namespace starlet::gx {",(ROOT/"full-runtime/range_bias_note.inc").read_text(encoding="utf-8")+"namespace starlet::gx {")
                text=once(text,message,
                    "            fb_gx_range_bias_note(unsigned(d.sampler.wrap_s), unsigned(d.sampler.wrap_t), scale.s, scale.t,\n"
                    "                                  (image & 1023) + 1, ((image >> 10) & 1023) + 1);")
            else:
                text=once(text,"namespace starlet::gx {",
                    'extern "C" void fb_gx_range_bias_note(unsigned, unsigned, unsigned, unsigned, unsigned, unsigned);\nextern "C" void fb_gx_cylindrical_note();\nnamespace starlet::gx {')
                text=once(text,message,
                    "            fb_gx_range_bias_note(unsigned(sampler.wrap_s), unsigned(sampler.wrap_t), scale.s, scale.t, desc.width, desc.height);")
        elif name=="program_builder.cpp":
            text=adapt_program_builder(text)
        elif name=="gles_direct.cpp":
            # 0.8.13: programs with identical sources share one GL program (see shared_programs.inc).
            text=once(text,"namespace starlet::gx {",(ROOT/"full-runtime/shared_programs.inc").read_text(encoding="utf-8")+"namespace starlet::gx {")
            # 0.8.21: asynchronous shaders without program binaries (see program_pool.cpp): the builder
            # also runs when the pool carries its programs, and a source already linked is ready.
            text=once(text,"            if (limits.shading == DirectShading::fast && program_cache->enabled() && limits.background_programs)",
                "            if (limits.shading == DirectShading::fast && (program_cache->enabled() || fb_async_programs()) && limits.background_programs)")
            text=once(text,"        if (builder && builder->running() && !program_cache->contains(v, f) && !(p.requested && !builder->building(v, f))) {",
                "        if (builder && builder->running() && !program_cache->contains(v, f) && !fb_shared_programs::known(v, f) &&\n"
                "            !(p.requested && !builder->building(v, f))) {")
            text=once(text,"namespace starlet::gx {","bool fb_async_programs();\nnamespace starlet::gx {")
            # 0.8.27: EFB scale wrappers (viewport/scissor/blits/reads of the EFB), see efb_scale.inc.
            text=once(text,"namespace starlet::gx {",(ROOT/"full-runtime/efb_scale.inc").read_text(encoding="utf-8")+"namespace starlet::gx {")
            # 0.8.26: anisotropic filtering of mipmapped textures (Extra > Video > Filtro anisotropico).
            # fb_gx_anisotropy is the level the frontend allows (1 = off); it keys the sampler cache,
            # so a change takes effect on the next draws.
            text=once(text,"namespace starlet::gx {",'extern "C" { int fb_gx_anisotropy = 1; }\nnamespace starlet::gx {')
            text=once(text,"        if (fast) key |= (std::uint32_t(s.min_lod_sixteenths) << 8) | (std::uint32_t(s.max_lod_sixteenths) << 20);\n",
                "        if (fast) key |= (std::uint32_t(s.min_lod_sixteenths) << 8) | (std::uint32_t(s.max_lod_sixteenths) << 20);\n"
                "        const unsigned mf = unsigned(s.min_filter);\n"
                "        const int aniso = (mf == 1 || mf == 2 || mf == 5 || mf == 6) ? __atomic_load_n(&fb_gx_anisotropy, __ATOMIC_RELAXED) : 1;\n"
                "        if (aniso > 1) key |= std::uint32_t(aniso >= 16 ? 4 : aniso >= 8 ? 3 : aniso >= 4 ? 2 : 1) << 28;\n")
            text=once(text,"        pending.push_back([name, s, fast] {\n            glSamplerParameteri(name, GL_TEXTURE_MIN_FILTER, min_filter(s.min_filter));",
                "        pending.push_back([name, s, fast, aniso] {\n"
                "            if (aniso > 1) glSamplerParameterf(name, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY_EXT */, float(aniso));\n"
                "            glSamplerParameteri(name, GL_TEXTURE_MIN_FILTER, min_filter(s.min_filter));")
            # 0.8.20: per-format CPU decode time and GL upload time of new textures (TEX_PERF).
            text=once(text,"namespace starlet::gx {",(ROOT/"full-runtime/texture_stats.inc").read_text(encoding="utf-8")+"namespace starlet::gx {")
            text=once(text,"            const auto captured = capture_texture(state, static_cast<std::uint8_t>(map), memory, cmpr, {}, nullptr);\n            if (!captured) throw std::runtime_error(captured.message);\n",
                "            const auto fb_decode_start = fb_texture_stats::now_us();\n"
                "            const auto captured = capture_texture(state, static_cast<std::uint8_t>(map), memory, cmpr, {}, nullptr);\n"
                "            if (!captured) throw std::runtime_error(captured.message);\n"
                "            {\n"
                "                std::uint64_t rgba = 0; for (const auto& level : captured.snapshot->levels()) rgba += level.rgba.size();\n"
                "                fb_texture_stats::decoded(unsigned(d.format), fb_texture_stats::now_us() - fb_decode_start,\n"
                "                    captured.snapshot->source_bytes_read(), rgba);\n"
                "            }\n")
            text=once(text,'            sync_stats::Task timed("seg: texture upload");\n',
                '            sync_stats::Task timed("seg: texture upload");\n            const auto fb_upload_start = fb_texture_stats::now_us();\n')
            text=once(text,"            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(levels.size() - 1));\n        });\n        stats.texture_bytes += entry.bytes;",
                "            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(levels.size() - 1));\n"
                "            fb_texture_stats::uploaded(fb_texture_stats::now_us() - fb_upload_start);\n"
                "        });\n        stats.texture_bytes += entry.bytes;")
            text=once(text,"        bool uniform_chain_valid = false; // GL thread; a skipped record breaks its delta chain.",
                "        bool uniform_chain_valid = false; // GL thread; a skipped record breaks its delta chain.\n"
                "        // A shared GL program's uniforms were set by another Program: upload all of them again.\n"
                "        void forget_uniforms() {\n"
                "            auto clear = [](auto& c) { c.set = false; };\n"
                "            for (auto& c : registers) clear(c); for (auto& c : konst) clear(c);\n"
                "            for (auto& c : scales) clear(c); for (auto& c : image_sizes) clear(c);\n"
                "            for (auto& c : indirect_scales) clear(c); for (auto& c : indirect_rows) clear(c);\n"
                "            for (auto& c : sampler_lod) clear(c); for (auto& c : bias) clear(c);\n"
                "            clear(alpha); clear(pixel); clear(constant_alpha); clear(fog); clear(fog_color);\n"
                "            clear(fog_center); clear(fog_table); clear(z_bias);\n"
                "            uniform_chain_valid = false;\n"
                "        }")
            text=once(text,"        p.name = gx::link_program(p.plan->vertex, p.plan->fragment, *program_cache);",
                "        p.name = fb_shared_programs::acquire(p.plan->vertex, p.plan->fragment);\n"
                "        if (!p.name) {\n"
                "            p.name = gx::link_program(p.plan->vertex, p.plan->fragment, *program_cache);\n"
                "            fb_shared_programs::publish(p.plan->vertex, p.plan->fragment, p.name);\n"
                "        }\n"
                "        fb_shared_programs::take_ownership(p.name, &p);")
            text=once(text,"                glUseProgram(r.program->name); program = r.program;",
                "                glUseProgram(r.program->name); program = r.program;\n"
                "                if (fb_shared_programs::take_ownership(r.program->name, r.program)) r.program->forget_uniforms();")
            text=once(text,"for (const auto& p : programs) if (p->name) glDeleteProgram(p->name);",
                "for (const auto& p : programs) if (p->name) fb_shared_programs::release(p->name, p.get());")
            text=once(text,"retiring.push_back([retired] { if (retired->name) glDeleteProgram(retired->name); });",
                "retiring.push_back([retired] { if (retired->name) fb_shared_programs::release(retired->name, retired.get()); });")
            # 0.8.29: fragment ubershader (uber_shader.inc). A GL program built from an ubershader
            # source is shared by every Program with that vertex program; each Program keeps its TEV
            # setup (uGxUber) and uploads it whenever it takes the GL program over.
            text=once(text,"namespace starlet::gx {","namespace starlet { namespace gx { struct DirectProgram; void fb_uber_config(const DirectProgram&, std::int32_t*); } }\nnamespace starlet::gx {")
            text=once(text,"        Cached<std::array<std::uint32_t, 1>> z_bias;\n",
                "        Cached<std::array<std::uint32_t, 1>> z_bias;\n"
                "        // 0.8.29 ubershader: uGxUber (-1 in specialised programs), this Program's TEV setup.\n"
                "        GLint uber_location = -1; std::array<std::int32_t, 68> uber{}; bool uber_set = false;\n")
            text=once(text,"            clear(fog_center); clear(fog_table); clear(z_bias);\n",
                "            clear(fog_center); clear(fog_table); clear(z_bias);\n            uber_set = false;\n")
            text=once(text,'        p.z_bias.location = location("uGxZBias");\n',
                '        p.z_bias.location = location("uGxZBias");\n'
                '        p.uber_location = location("uGxUber[0]"); p.uber_set = false;\n'
                '        if (p.uber_location >= 0) fb_uber_config(*p.plan, p.uber.data());\n')
            text=once(text,"                if (fb_shared_programs::take_ownership(r.program->name, r.program)) r.program->forget_uniforms();\n",
                "                if (fb_shared_programs::take_ownership(r.program->name, r.program)) r.program->forget_uniforms();\n"
                "                if (r.program->uber_location >= 0 && !r.program->uber_set) {\n"
                "                    glUniform4iv(r.program->uber_location, 17, r.program->uber.data()); r.program->uber_set = true;\n"
                "                }\n")
        data=text.encode("utf-8");target=out/name
        if not target.exists() or target.read_bytes()!=data:target.write_bytes(data)
        records.append({"source":relative,"source_sha256":hashlib.sha256(original).hexdigest(),"adapted_sha256":hashlib.sha256(data).hexdigest()})
    (out/"manifest.json").write_text(json.dumps({"reason":"Raw R4/R8 copies, pre-linked program pool for drivers without program binaries, legal GX LOD normalization, merged-run normal latch, frontend filtering/redraw, and GL-thread-safe clear/readback/statistics; game draws preserved",
        "reference":"https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/TextureConversionShader.cpp",
        "sampler_reference":"https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/RenderState.cpp",
        "files":records},indent=2)+"\n",encoding="utf-8")
    print("Prepared R4/R8 copies, GX LOD normalization and GL ownership fixes; original Starlet unchanged")


if __name__=="__main__":main()
