// Real GLES comparison for the upstream one-depth fog optimization.
#include <starlet/gx/gles/renderer.hpp>
#include "draw_fixture.hpp"
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <chrono>
using namespace starlet::gx;
static uint32_t float20(float v){uint32_t bits;std::memcpy(&bits,&v,4);return bits>>12;}
struct Result {std::vector<uint8_t> pixels;GlesDirectStats stats;};
static Result render(bool optimized,unsigned fog,bool orthographic,bool varied,bool range){
    GlesLimits limits;limits.direct.shading=DirectShading::fast;
    limits.direct.background_programs=false;limits.direct.vertex_fog=optimized;
    GlesRenderer renderer(limits);test::Fixture f;f.full_opaque_quad();
    f.bp(0xee,float20(.375f));f.bp(0xef,0xffffff);f.bp(0xf0,2);
    f.bp(0xf1,(fog<<21)|(unsigned(orthographic)<<20)|float20(.025f));f.bp(0xf2,0x285a91);
    if(varied){float depth=-.25f;uint32_t bits;std::memcpy(&bits,&depth,4);for(unsigned b=0;b<4;++b)f.vertices[2*32+8+b]=bits>>(24-b*8);}
    if(range){f.bp(0xe8,(1u<<10)|342u);for(unsigned r=0xe9;r<=0xed;++r)f.bp(r,0x100100);}
    renderer.clear({12,45,78});renderer.draw_direct(f.decoder.state(),f.command(),f.memory);
    auto image=renderer.readback();assert(glGetError()==GL_NO_ERROR);
    return {std::move(image),renderer.stats().direct};
}
int main(){
    auto display=eglGetPlatformDisplay(0x31dd,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(display,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count;assert(eglChooseConfig(display,attributes,&config,1,&count)&&count==1);
    EGLint version[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,1,EGL_NONE},extent[]={EGL_WIDTH,640,EGL_HEIGHT,480,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,version),surface=eglCreatePbufferSurface(display,config,extent);assert(eglMakeCurrent(display,surface,surface,context));
    printf("GL_PROBE version=%s renderer=%s\n",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    unsigned cases=0,changed=0,maximum=0;
    for(unsigned fog:{2u,4u,5u,6u,7u})for(bool ortho:{false,true})for(unsigned condition=0;condition<3;++condition){
        const auto plain=render(false,fog,ortho,condition==1,condition==2);
        const auto fast=render(true,fog,ortho,condition==1,condition==2);
        assert(plain.pixels.size()==fast.pixels.size());
        unsigned differences=0,max_error=0;
        for(size_t n=0;n<plain.pixels.size();++n){unsigned error=std::abs(int(plain.pixels[n])-int(fast.pixels[n]));if(error)++differences;max_error=std::max(max_error,error);}
        const auto expected=condition==0?1u:0u;
        assert(fast.stats.vertex_fog_draws==expected&&plain.stats.vertex_fog_draws==0);
        const auto no_fog=render(false,0,ortho,condition==1,condition==2);
        assert(plain.pixels!=no_fog.pixels); // The comparison must exercise nonzero fog.
        printf("FOG_COMPARE type=%u orthographic=%u varied=%u range=%u changed_channels=%u max_error=%u optimized_draws=%llu\n",fog,ortho,condition==1,condition==2,differences,max_error,(unsigned long long)fast.stats.vertex_fog_draws);
        ++cases;if(differences)++changed;maximum=std::max(maximum,max_error);
    }
    printf("FOG_RESULT cases=%u differing_cases=%u max_error=%u\n",cases,changed,maximum);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglDestroySurface(display,surface);eglTerminate(display);
    return changed?1:0;
}
