#include "renderer_adapter.hpp"
#include <EGL/egl.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>

int main(int argc,char** argv) {
    const bool threaded=argc>1&&std::strcmp(argv[1],"--submission")==0;
    setenv("FB_RESIDENT_COPIES","1",1);
    setenv("FB_RENDERER_COMPAT","1",1);
    auto display=eglGetPlatformDisplay(0x31dd,EGL_DEFAULT_DISPLAY,nullptr);
    assert(eglInitialize(display,nullptr,nullptr));
    assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count=0;
    assert(eglChooseConfig(display,attributes,&config,1,&count)&&count==1);
    EGLint version[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,1,EGL_NONE};
    EGLint size[]={EGL_WIDTH,32,EGL_HEIGHT,32,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,version);
    auto surface=eglCreatePbufferSurface(display,config,size);
    assert(eglMakeCurrent(display,surface,surface,context));
    assert(gcrt::memory_init());
    {
        fb::NativeRenderer renderer;
        const auto release=[=]{assert(eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));};
        const auto bind=[=]{assert(eglBindAPI(EGL_OPENGL_ES_API));assert(eglMakeCurrent(display,surface,surface,context));};
        if(threaded)renderer.gpu.start_submission(release,bind,release);
        renderer.gpu.program_builder(); // Start the real direct path without guest draws.
        renderer.gpu.clear({17,85,153});
        starlet::gx::TextureCopy copy;
        copy.efb.height=480;copy.width=4;copy.height=4;copy.format=4;copy.stride=32;
        const uint32_t at=0x4000;
        renderer.texture_copy(copy,at);
        assert(renderer.resident_in(at,32));
        assert(gc_ld16(gc_mem,0xc0004000)==0x12b3);
        assert(!renderer.resident_in(at,32));
        // A CPU write must preserve other GPU bytes and remain visible after a
        // later materialization of the rest of the same copy.
        renderer.texture_copy(copy,at);
        assert(renderer.resident_in(at,32));
        gc_st8(gc_mem,0x80004000,0xee);
        assert(gc_ld16(gc_mem,0x4002)==0x12b3);
        assert(gc_ld8(gc_mem,0xc0004000)==0xee);
        assert(!renderer.resident_in(at,32));
        // A full overwrite drops the GPU version without replacing CPU data.
        renderer.texture_copy(copy,at);
        gc_st64(gc_mem,0x80004000,0x0123456789abcdefull);
        assert(gc_ld64(gc_mem,0xc0004000)==0x0123456789abcdefull);
        assert(gc_ld16(gc_mem,0x4008)==0x12b3);
        // Format 0 is raw R4 unless intensity conversion is explicitly enabled.
        // These two legal copies must produce distinct nibble values.
        copy.width=8;copy.height=8;copy.format=0;copy.stride=32;
        copy.luminance=false;
        renderer.texture_copy(copy,0x8000);
        assert(gc_ld16(gc_mem,0xc0008000)==0x1111);
        copy.luminance=true;
        renderer.texture_copy(copy,0x9000);
        assert(gc_ld16(gc_mem,0x80009000)==0x4444);
        copy.width=copy.height=4;copy.format=4;copy.luminance=false;
        for(unsigned n=0;n<16;++n){renderer.gpu.clear({uint8_t(n*8),85,153});renderer.texture_copy(copy,0x10000+n*32);}
        for(unsigned n=0;n<16;++n)assert(gc_ld16(gc_mem,0x80010000+n*32)==((n<<11)|(21u<<5)|19u));
        const auto pixels=renderer.gpu.readback();assert(pixels.size()==640*480*4);assert(pixels[0]==120&&pixels[1]==85&&pixels[2]==153);
        const auto stats=renderer.gpu.stats();assert(!stats.direct.dropped_draws&&!stats.direct.unready_draws);
        if(threaded){
            renderer.gpu.stop_submission();bind();
            // The pause/menu path must be able to reacquire the same context,
            // then hand it back and continue without rebuilding GPU resources.
            assert(eglGetCurrentContext()==context);
            renderer.gpu.start_submission(release,bind,release);
            renderer.gpu.clear({17,85,153});renderer.texture_copy(copy,0x20000);
            assert(gc_ld16(gc_mem,0x80020000)==0x12b3);
            renderer.gpu.stop_submission();bind();
        }
        printf("PASS GL submission mode=%s: 16 ordered GPU copies, real CPU readback, context stop/restart, no dropped/unready draws\n",threaded?"worker":"inline");
        puts("PASS GPU coherence: real resident RGB565 copy, CPU alias read, partial CPU write, preserved neighbors");
    }
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroyContext(display,context);eglDestroySurface(display,surface);eglTerminate(display);
}
