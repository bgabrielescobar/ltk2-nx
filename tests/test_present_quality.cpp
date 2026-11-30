#include "renderer_adapter.hpp"
#include "extra_options.hpp"
#include "../switch-runtime/ui/extra_overlay.hpp"
#include <EGL/egl.h>
#include <cassert>
#include <cstdio>
#include <vector>
static uint64_t image_hash(int w,int h){
    std::vector<unsigned char> bytes(size_t(w)*h*4);glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
    uint64_t hash=14695981039346656037ull;for(auto byte:bytes){hash^=byte;hash*=1099511628211ull;}return hash;
}
int main(){
    setenv("FB_RESIDENT_COPIES","1",1);setenv("FB_RENDERER_COMPAT","1",1);
    auto display=eglGetPlatformDisplay(0x31dd,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(display,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count;assert(eglChooseConfig(display,attributes,&config,1,&count)&&count==1);
    EGLint version[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,1,EGL_NONE},extent[]={EGL_WIDTH,1920,EGL_HEIGHT,1080,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,version),surface=eglCreatePbufferSurface(display,config,extent);assert(eglMakeCurrent(display,surface,surface,context));
    assert(gcrt::memory_init());
    {
        fb::ExtraOverlay overlay;fb::NativeRenderer renderer;renderer.gpu.program_builder();renderer.gpu.clear({16,48,96});
        glEnable(GL_SCISSOR_TEST);glScissor(321,0,1,480);glClearColor(1,1,1,1);glClear(GL_COLOR_BUFFER_BIT);glDisable(GL_SCISSOR_TEST);
        starlet::gx::DisplayCopy copy;copy.efb.height=480;copy.width=640;copy.height=480;copy.stride=1280;copy.filter={0,64,0};copy.clamp_top=copy.clamp_bottom=true;
        renderer.display_copy(copy,0x1200000);
        starlet::gx::FramebufferView view{{gcrt::phys(0x1200000),640*480*2},640,480,1280};
        fb_force_presentation=1;
        for(int height:{720,1080}){
            const int width=height*16/9;uint64_t hashes[3];
            for(int quality=0;quality<3;++quality){
                fb_present_quality=quality;assert(renderer.gpu.present_framebuffer(view,width,height));
                hashes[quality]=image_hash(width,height);assert(glGetError()==GL_NO_ERROR);
            }
            assert(hashes[0]!=hashes[1]&&hashes[1]!=hashes[2]);
            fb::ExtraMenu menu;menu.input(fb::extra_toggle);overlay.render(menu,29.9f,width,height);
            assert(renderer.gpu.present_framebuffer(view,width,height));assert(image_hash(width,height)==hashes[2]);
            assert(glGetError()==GL_NO_ERROR);
        }
        fb_force_presentation=0;fb_present_quality=0;
    }
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglDestroySurface(display,surface);eglTerminate(display);
    puts("PASS real XFB presentation at 720p/1080p: crisp/smooth/sharpen differ, overlay preserves game output, no GL errors");
}
