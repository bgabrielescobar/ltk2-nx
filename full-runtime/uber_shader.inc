// Inserted into the private copy of src/gx/direct.cpp by prepare_gx.py (0.8.29), inside
// namespace starlet::gx after the anonymous helpers.
//
// Fragment ubershader. Shader compiles stall frames on Switch Mesa (no program binaries, no
// program sharing between EGL contexts). Console program lists show the vertex programs settle
// early (48 distinct sources) while new TEV setups keep adding fragment programs (47 -> 58). With
// FB_UBERSHADER=1 every fast program that has no indirect texturing or Z texture gets one
// fragment source per vertex interface: the TEV setup is data (uGxUber), not code, so a new TEV
// setup reuses an already linked GL program and never compiles. The arithmetic follows
// fast_fragment_source term by term; gxLow8 is applied to every register operand, which equals
// the fast model's choice because gxLow8 is the identity on [0,1].
//
// uGxUber[0]: x = stage count | compare0 << 5 | compare1 << 8 | logic << 11 | zero_alpha << 13 |
//                 constant_alpha << 14 | fog << 15 (type | orthographic << 3 | range << 4)
// uGxUber[1 + i], stage i:
//   x colour:  a | b << 4 | c << 8 | d << 12 | op << 16 | bias << 20 | scale << 22 | clamp << 24 | dest << 25
//   y alpha:   a | b << 3 | c << 6 | d << 9 | op << 12 | bias << 16 | scale << 18 | clamp << 20 | dest << 21
//   z inputs:  samples | coord << 1 | map << 4 | constant texture << 7 | raster (0, 1, 2 = zero) << 8 |
//              texture swap << 10 | raster swap << 18
//   w konst:   colour kind | index << 2 | component << 5 | (alpha kind | index << 2 | component << 5) << 8
inline constexpr unsigned fb_uber_rows = 17;
// fb_uber_active: -1 = read FB_UBERSHADER on first use, 0 off, 1 on. The program prewarm turns it
// off when the driver needs too long to compile an ubershader (0.8.30: the 0.8.29 console log shows
// ~17 s per program from the unrolled 16-stage loop), so later programs plan specialised sources.
inline bool fb_uber_enabled() {
    if (fb_uber_active < 0) { const char* e = std::getenv("FB_UBERSHADER"); fb_uber_active = e && !std::strcmp(e, "1") ? 1 : 0; }
    return fb_uber_active == 1;
}
// Programs the ubershader can draw: fast shading without indirect texturing or a Z texture.
bool fb_uber_supported(const DirectProgram& p) {
    if (!p.fast || p.z_texture.op || p.indirect.lookup_mask || p.tev.stage_count < 1 || p.tev.stage_count > 16) return false;
    for (unsigned i = 0; i < p.tev.stage_count; ++i) if (indirect_coordinate(p.indirect.stages[i])) return false;
    return true;
}
void fb_uber_config(const DirectProgram& p, std::int32_t* out) {
    auto u = [](auto v) { return static_cast<std::uint32_t>(v); };
    std::fill(out, out + fb_uber_rows * 4, 0);
    const auto& t = p.tev;
    const std::uint32_t zero_alpha = (p.batched_options & batched_zero_alpha) ? 1 : 0;
    out[0] = std::int32_t(u(t.stage_count) | u(t.alpha_compare[0]) << 5 | u(t.alpha_compare[1]) << 8 | u(t.alpha_logic) << 11 |
                          zero_alpha << 13 | u(p.constant_alpha) << 14 | u(p.fog) << 15);
    out[1] = 4; // operand count: a uniform bound keeps the operand loop rolled (one copy of the selection code)
    for (unsigned i = 0; i < t.stage_count; ++i) {
        const auto& s = t.stages[i];
        const auto& c = s.color; const auto& a = s.alpha;
        const auto use = tev_input_use(s);
        auto swap = [&](const std::array<std::uint8_t, 4>& w) { return u(w[0]) | u(w[1]) << 2 | u(w[2]) << 4 | u(w[3]) << 6; };
        auto konst = [&](const TevKonstSelection& k) { return u(k.kind) | u(k.index) << 2 | u(k.component) << 5; };
        std::int32_t* row = out + 4 * (1 + i);
        row[0] = std::int32_t(u(c.inputs[0]) | u(c.inputs[1]) << 4 | u(c.inputs[2]) << 8 | u(c.inputs[3]) << 12 | u(c.operation) << 16 |
                              u(c.bias) << 20 | u(c.scale) << 22 | u(c.clamp) << 24 | u(c.destination) << 25);
        row[1] = std::int32_t(u(a.inputs[0]) | u(a.inputs[1]) << 3 | u(a.inputs[2]) << 6 | u(a.inputs[3]) << 9 | u(a.operation) << 12 |
                              u(a.bias) << 16 | u(a.scale) << 18 | u(a.clamp) << 20 | u(a.destination) << 21);
        const std::uint32_t raster = s.raster == TevRaster::zero ? 2 : u(s.raster);
        row[2] = std::int32_t(u(use.texture) | u(s.texture_coord & 7) << 1 | u(s.texture_map & 7) << 4 |
                              u(use.constant_texture && t.disabled_texture) << 7 | raster << 8 | swap(s.texture_swap) << 10 |
                              swap(s.raster_swap) << 18);
        row[3] = std::int32_t(konst(s.color_konst) | konst(s.alpha_konst) << 8);
    }
}
// The ubershader for p's vertex program: its inputs mirror the vertex outputs (texture
// coordinates as vec2 where affine), so one source serves every TEV setup drawn with it.
std::string fb_uber_fragment_source(const DirectProgram& p) {
    const auto& v = p.vertex;
    std::ostringstream f;
    f << "#version 310 es\n// fb ubershader 1\n";
    if (p.early_depth) f << "layout(early_fragment_tests) in;\n";
    f << "precision mediump float;\nprecision highp int;\nin mediump vec4 gx_color0;\nin mediump vec4 gx_color1;\n";
    std::string coordinates;
    for (unsigned i = 0; i < 8; ++i) {
        const auto n = std::to_string(i);
        const bool v2 = v.find("out vec2 gx_tex" + n + ";") != std::string::npos || v.find("out highp vec2 gx_tex" + n + ";") != std::string::npos;
        const bool v3 = v.find("out vec3 gx_tex" + n + ";") != std::string::npos || v.find("out highp vec3 gx_tex" + n + ";") != std::string::npos;
        if (!v2 && !v3) continue;
        f << "in highp " << (v2 ? "vec2" : "vec3") << " gx_tex" << n << ";\n";
        coordinates += "    case " + n + ": return " + (v2 ? "gx_tex" + n : "gx_tex" + n + ".xy/gx_tex" + n + ".z") + ";\n";
    }
    const bool batched = v.find("out mediump vec4 gx_register0;") != std::string::npos;
    const bool vertex_fog = v.find(" gx_fog;") != std::string::npos;
    for (unsigned map = 0; map < 8; ++map) f << "uniform mediump sampler2D uGxTexture" << map << ";\n";
    if (batched) for (unsigned i = 0; i < 4; ++i) f << "flat in mediump vec4 gx_register" << i << ";\n";
    else f << "uniform vec4 uGxTevRegisters[4];\n";
    f << "uniform vec4 uGxTevKonst[4];\nuniform highp ivec2 uGxTevAlphaRef;\nuniform highp vec2 uGxCoordinateScale[16];\n"
         "uniform float uGxSamplerBias[8];\nuniform vec3 uGxConstantAlpha;\nuniform mediump vec3 uGxFogColor;\n";
    if (vertex_fog) f << "flat in highp float gx_fog;\n";
    else f << "uniform highp vec4 uGxFog;\nuniform highp float uGxFogCenter;\nuniform highp float uGxFogTable[10];\n";
    f << "uniform highp ivec4 uGxUber[" << fb_uber_rows << "];\n"
         "layout(location=0) out vec4 gxFragmentColor;\n"
         "vec4 gxLow8(vec4 v) { return v-floor(v*(255.0/256.0)+(0.5/256.0))*(256.0/255.0); }\n"
         "highp vec2 gxCoord(int c) {\n    switch (c) {\n" << coordinates << "    }\n    return vec2(0.0);\n}\n"
         "vec4 gxSample(int map, highp vec2 uv) {\n    switch (map) {\n";
    for (unsigned map = 0; map < 8; ++map)
        f << "    case " << map << ": return texture(uGxTexture" << map << ",uv,uGxSamplerBias[" << map << "]);\n";
    f << "    }\n    return vec4(0.0);\n}\n"
         "vec4 gxSwap(vec4 v, int s) { return vec4(v[s&3],v[(s>>2)&3],v[(s>>4)&3],v[(s>>6)&3]); }\n"
         "float gxFraction(int i) { return i==0?1.0:float(256-i*32)/255.0; }\n"
         "int gxPacked(ivec3 q, int width) { return q.r+(width>=1?q.g*256:0)+(width>=2?q.b*65536:0); }\n"
         "bool gxAlphaTest(int op, int alpha, int reference) {\n"
         "    switch (op) {\n    case 0: return false;\n    case 1: return alpha<reference;\n    case 2: return alpha==reference;\n"
         "    case 3: return alpha<=reference;\n    case 4: return alpha>reference;\n    case 5: return alpha!=reference;\n"
         "    case 6: return alpha>=reference;\n    }\n    return true;\n}\n"
         // 0.8.30: registers as four variables read through selects and the stage loop bounded by a
         // uniform: Switch Mesa unrolled the constant 16-stage loop with indexed arrays (~17 s/link).
         "vec4 gxReg(int i, vec4 r0, vec4 r1, vec4 r2, vec4 r3) { return i==0?r0:i==1?r1:i==2?r2:r3; }\n"
         "vec3 gxColorIn(int v, bool wrap, vec4 r0, vec4 r1, vec4 r2, vec4 r3, vec4 tex, vec4 ras, vec3 kc) {\n"
         "    if (v<8) { vec4 reg=gxReg(v>>1,r0,r1,r2,r3); if (wrap) reg=gxLow8(reg); return (v&1)!=0?vec3(reg.a):reg.rgb; }\n"
         "    if (v==8) return tex.rgb;\n    if (v==9) return vec3(tex.a);\n    if (v==10) return ras.rgb;\n    if (v==11) return vec3(ras.a);\n"
         "    if (v==12) return vec3(1.0);\n    if (v==13) return vec3(128.0/255.0);\n    if (v==14) return kc;\n    return vec3(0.0);\n}\n"
         "float gxAlphaIn(int v, bool wrap, vec4 r0, vec4 r1, vec4 r2, vec4 r3, vec4 tex, vec4 ras, float ka) {\n"
         "    if (v<4) { vec4 reg=gxReg(v,r0,r1,r2,r3); return wrap?gxLow8(reg).a:reg.a; }\n"
         "    if (v==4) return tex.a;\n    if (v==5) return ras.a;\n    if (v==6) return ka;\n    return 0.0;\n}\n"
         "void main() {\n";
    for (unsigned i = 0; i < 4; ++i)
        f << "    vec4 r" << i << "=" << (batched ? "gx_register" + std::to_string(i) : "uGxTevRegisters[" + std::to_string(i) + "]") << ";\n";
    f << R"(    highp ivec4 g=uGxUber[0];
    int stages=g.x&31, lastColor=0, lastAlpha=0;
    const float half8=128.0/255.0, low=-1024.0/255.0, high=1023.0/255.0;
    for (int i=0;i<stages;++i) {
        highp ivec4 s=uGxUber[1+i];
        vec4 tex=(s.z&1)!=0 ? gxSwap(gxSample((s.z>>4)&7,gxCoord((s.z>>1)&7)*uGxCoordinateScale[i]),(s.z>>10)&255)
                            : vec4(((s.z>>7)&1)!=0?1.0:0.0);
        int rs=(s.z>>8)&3;
        vec4 ras=rs==2?vec4(0.0):gxSwap(rs==0?gx_color0:gx_color1,(s.z>>18)&255);
        int ck=s.w&3, ci=(s.w>>2)&7, cc=(s.w>>5)&3, ak=(s.w>>8)&3, ai=(s.w>>10)&7, ac=(s.w>>13)&3;
        vec3 kc=ck==0?vec3(gxFraction(ci)):ck==1?uGxTevKonst[ci].rgb:vec3(uGxTevKonst[ci][cc]);
        float ka=ak==0?gxFraction(ai):uGxTevKonst[ai][ac];
        vec3 ca,cb,cc3,cd; float aa,ab,ac1,ad;
        for (int n=0;n<g.y;++n) {
            vec3 c=gxColorIn((s.x>>(4*n))&15,n<3,r0,r1,r2,r3,tex,ras,kc);
            float a=gxAlphaIn((s.y>>(3*n))&7,n<3,r0,r1,r2,r3,tex,ras,ka);
            if (n==0) { ca=c; aa=a; } else if (n==1) { cb=c; ab=a; } else if (n==2) { cc3=c; ac1=a; } else { cd=c; ad=a; }
        }
        int cop=(s.x>>16)&15, aop=(s.y>>12)&15;
        vec3 nextColor;
        if (cop>=8) {
            int width=(cop>>1)&3; bool eq=(cop&1)!=0;
            ivec3 qa=ivec3(ca*255.0+0.5), qb=ivec3(cb*255.0+0.5);
            if (width==3) nextColor=cd+mix(vec3(0.0),cc3,vec3(eq?equal(qa,qb):greaterThan(qa,qb)));
            else { int pa=gxPacked(qa,width), pb=gxPacked(qb,width); nextColor=cd+((eq?pa==pb:pa>pb)?cc3:vec3(0.0)); }
        } else {
            int bias=(s.x>>20)&3, scale=(s.x>>22)&3;
            vec3 sum=cop==1?cd-mix(ca,cb,cc3):cd+mix(ca,cb,cc3);
            sum+=bias==1?half8:bias==2?-half8:0.0;
            nextColor=sum*(scale==1?2.0:scale==2?4.0:scale==3?0.5:1.0);
        }
        nextColor=((s.x>>24)&1)!=0?clamp(nextColor,0.0,1.0):clamp(nextColor,low,high);
        float nextAlpha;
        if (aop>=8) {
            int width=(aop>>1)&3; bool eq=(aop&1)!=0;
            int pa=width<3?gxPacked(ivec3(ca*255.0+0.5),width):int(aa*255.0+0.5);
            int pb=width<3?gxPacked(ivec3(cb*255.0+0.5),width):int(ab*255.0+0.5);
            nextAlpha=ad+((eq?pa==pb:pa>pb)?ac1:0.0);
        } else {
            int bias=(s.y>>16)&3, scale=(s.y>>18)&3;
            float sum=aop==1?ad-mix(aa,ab,ac1):ad+mix(aa,ab,ac1);
            sum+=bias==1?half8:bias==2?-half8:0.0;
            nextAlpha=sum*(scale==1?2.0:scale==2?4.0:scale==3?0.5:1.0);
        }
        nextAlpha=((s.y>>20)&1)!=0?clamp(nextAlpha,0.0,1.0):clamp(nextAlpha,low,high);
        lastColor=(s.x>>25)&3; lastAlpha=(s.y>>21)&3;
        if (lastColor==0) r0.rgb=nextColor; else if (lastColor==1) r1.rgb=nextColor; else if (lastColor==2) r2.rgb=nextColor; else r3.rgb=nextColor;
        if (lastAlpha==0) r0.a=nextAlpha; else if (lastAlpha==1) r1.a=nextAlpha; else if (lastAlpha==2) r2.a=nextAlpha; else r3.a=nextAlpha;
    }
    vec4 color=vec4(gxLow8(gxReg(lastColor,r0,r1,r2,r3)).rgb,gxLow8(gxReg(lastAlpha,r0,r1,r2,r3)).a);
    int c0=(g.x>>5)&7, c1=(g.x>>8)&7, logic=(g.x>>11)&3;
    if (!(c0==7&&c1==7&&logic==0)) {
        int alpha=int(color.a*255.0+0.5);
        bool t0=gxAlphaTest(c0,alpha,uGxTevAlphaRef[0]), t1=gxAlphaTest(c1,alpha,uGxTevAlphaRef[1]);
        bool pass=logic==0?t0&&t1:logic==1?t0||t1:logic==2?t0!=t1:t0==t1;
        if (!pass) { if (((g.x>>13)&1)!=0) color.a=0.0; else discard; }
    }
    bool constantAlpha=((g.x>>14)&1)!=0;
    float blendAlpha=color.a;
    if (constantAlpha) color.a=uGxConstantAlpha.y>0.5?blendAlpha:uGxConstantAlpha.x;
    int fog=(g.x>>15)&31, fogType=fog&7;
    if (fogType!=0) {
)";
    if (vertex_fog) f << "        color.rgb=mix(color.rgb,uGxFogColor,gx_fog);\n";
    else {
        // fast_fog_glsl with the fog type, orthographic and range bits read at run time.
        const double x_scale = fb_efb_scale > 1 ? 1.0 / fb_efb_scale : 1.0;
        f << "        highp float z=gl_FragCoord.z;\n"
             "        highp float fogDepth=(fog&8)!=0?uGxFog.x*z:uGxFog.x/max(uGxFog.y-z*uGxFog.z,1e-9);\n"
             "        if ((fog&16)!=0) {\n"
             "            highp float fogStep=min(abs(gl_FragCoord.x*" << std::to_string(x_scale) << "-uGxFogCenter)/32.0,10.0);\n"
             "            int fogIndex=int(fogStep);\n"
             "            highp float fogBelow=fogIndex==0?1.0:uGxFogTable[min(fogIndex-1,9)];\n"
             "            fogDepth*=mix(fogBelow,uGxFogTable[min(fogIndex,9)],fogStep-float(fogIndex));\n"
             "        }\n"
             "        highp float fogX=clamp(fogDepth-uGxFog.w,0.0,1.0);\n"
             "        highp float factor=fogType==2?fogX:fogType==4?1.0-exp2(-8.0*fogX):fogType==5?1.0-exp2(-8.0*fogX*fogX)\n"
             "                          :fogType==6?exp2(-8.0*(1.0-fogX)):exp2(-8.0*(1.0-fogX)*(1.0-fogX));\n"
             "        color.rgb=mix(color.rgb,uGxFogColor,factor);\n";
    }
    f << "    }\n"
         "    if (constantAlpha) color.rgb*=uGxConstantAlpha.z>1.5?1.0-blendAlpha:(uGxConstantAlpha.z>0.5?blendAlpha:1.0);\n"
         "    gxFragmentColor=color;\n}\n";
    return f.str();
}
