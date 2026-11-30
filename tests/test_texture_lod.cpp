#include <starlet/gx/gles/renderer.hpp>
#include "draw_fixture.hpp"
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <cassert>
#include <cstdio>
using namespace starlet::gx;
static std::vector<uint8_t> render(unsigned mode0,unsigned mode1,unsigned min_lod,unsigned max_lod,unsigned levels){
    test::Fixture f;f.bp(0x83,mode0);f.bp(0x87,mode1);f.memory.bytes.resize(128);
    for(unsigned n=0;n<128;++n)f.memory.bytes[n]=uint8_t(17+(n/32)*64);
    TextureDescriptor descriptor;
    assert(describe_texture(f.decoder.state(),3,TextureCmprModel::reject_unverified,{},descriptor));
    assert(descriptor.bp_words[0]==mode0&&descriptor.bp_words[1]==mode1);
    assert(descriptor.sampler.min_lod_sixteenths==min_lod&&descriptor.sampler.max_lod_sixteenths==max_lod);
    const auto captured=capture_texture(f.decoder.state(),3,f.memory);assert(captured);
    assert(captured.snapshot->levels().size()==levels);
    GlesLimits limits;limits.direct.shading=DirectShading::fast;limits.direct.background_programs=false;
    GlesRenderer renderer(limits);renderer.clear({7,19,43});renderer.draw_direct(f.decoder.state(),f.command(),f.memory);
    auto pixels=renderer.readback();assert(!renderer.failed());assert(glGetError()==GL_NO_ERROR);return pixels;
}
int main(){
    auto display=eglGetPlatformDisplay(0x31dd,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(display,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count;assert(eglChooseConfig(display,attributes,&config,1,&count)&&count==1);
    EGLint version[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,1,EGL_NONE},extent[]={EGL_WIDTH,640,EGL_HEIGHT,480,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,version),surface=eglCreatePbufferSurface(display,config,extent);assert(eglMakeCurrent(display,surface,surface,context));
    for(unsigned filter:{0u,4u}){
        const auto base=render(filter<<5,0,0,0,1);
        assert(base==render(filter<<5,(255u<<8)|200u,200,255,1));
        assert(base==render(filter<<5,(32u<<8)|64u,32,32,1));
        for(unsigned aniso:{1u,2u})assert(base==render((filter<<5)|(aniso<<19)|256u,0,0,0,1));
    }
    for(unsigned filter:{1u,2u,5u,6u}){
        assert(render(filter<<5,255u<<8,0,255,4)==render(filter<<5,48u<<8,0,48,4));
        assert(render(filter<<5,(32u<<8)|64u,32,32,3)==render(filter<<5,(32u<<8)|32u,32,32,3));
    }
    test::Fixture invalid;invalid.bp(0x83,3u<<5);TextureDescriptor d;assert(!describe_texture(invalid.decoder.state(),3,TextureCmprModel::reject_unverified,{},d));
    invalid.bp(0x83,0);invalid.bp(0x87,1u<<16);assert(!describe_texture(invalid.decoder.state(),3,TextureCmprModel::reject_unverified,{},d));
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglDestroySurface(display,surface);eglTerminate(display);
    puts("PASS real GLES legal LOD: reversed range uses max, 8-bit max stops at 1x1, non-mip ignores mip range, diagonal/aniso fast path draws; reserved state rejected");
}
