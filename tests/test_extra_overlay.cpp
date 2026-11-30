#include "../switch-runtime/ui/extra_overlay.hpp"
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <vector>
int main(int argc,char** argv){
    auto display=eglGetPlatformDisplay(0x31dd,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(display,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count;assert(eglChooseConfig(display,attributes,&config,1,&count)&&count==1);
    EGLint version[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,1,EGL_NONE},extent[]={EGL_WIDTH,1920,EGL_HEIGHT,1080,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,version),surface=eglCreatePbufferSurface(display,config,extent);
    assert(eglMakeCurrent(display,surface,surface,context));
    {
        fb::ExtraOverlay overlay;
        const int dimensions[][2]={{960,540},{1280,720},{1920,1080}};
        for(auto& dimension:dimensions){
          fb::ExtraMenu menu;menu.input(fb::extra_toggle);
          // Pages: main, Video (first rows), Video page 2, Partidas, Importar, Confirmar, Trucos.
          for(unsigned page=0;page<7;++page){
            if(page==1){menu.input(fb::extra_accept);assert(menu.screen()==fb::ExtraScreen::video);menu.input(fb::extra_down);menu.input(fb::extra_down);}
            if(page==2){for(int i=0;i<5;++i)menu.input(fb::extra_down);assert(menu.focus()==7);}
            if(page==3){menu.input(fb::extra_back);menu.input(fb::extra_down);menu.input(fb::extra_accept);assert(menu.screen()==fb::ExtraScreen::saves);}
            if(page==4){menu.input(fb::extra_down);menu.input(fb::extra_accept);assert(menu.take_action()==fb::ExtraAction::refresh_imports);menu.set_imports({"Inicio_Tara_Capitulo1.gci","Respaldo_jefe_final.gci"});assert(menu.screen()==fb::ExtraScreen::imports);}
            if(page==5){menu.input(fb::extra_accept);assert(menu.screen()==fb::ExtraScreen::confirm_import&&menu.focus()==0);assert(menu.selected_import_name()=="Inicio_Tara_Capitulo1.gci");assert(menu.take_action()==fb::ExtraAction::none);}
            if(page==6){menu.input(fb::extra_back);menu.input(fb::extra_back);menu.input(fb::extra_back);menu.input(fb::extra_down);menu.input(fb::extra_accept);assert(menu.screen()==fb::ExtraScreen::cheats);}
            int w=dimension[0],h=dimension[1];
            glDisable(GL_SCISSOR_TEST);glViewport(11,12,33,44);glClearColor(.08f,.1f,.14f,1);glClear(GL_COLOR_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);glEnable(GL_CULL_FACE);glEnable(GL_BLEND);glBlendFunc(GL_ONE,GL_ZERO);
            overlay.render(menu,29.9f,w,h);
            assert(glIsEnabled(GL_DEPTH_TEST)&&glIsEnabled(GL_CULL_FACE)&&glIsEnabled(GL_BLEND));
            GLint viewport[4],source;glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_BLEND_SRC_RGB,&source);
            assert(viewport[0]==11&&viewport[1]==12&&viewport[2]==33&&viewport[3]==44&&source==GL_ONE);
            assert(glGetError()==GL_NO_ERROR);
            std::vector<unsigned char> image(size_t(w)*h*4);glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,image.data());
            unsigned bright=0;for(size_t n=0;n<image.size();n+=4)bright+=image[n]>160&&image[n+1]>160;
            assert(bright>1200);
            if(argc>1&&w==1280){
                std::filesystem::create_directories(argv[1]);auto file=std::filesystem::path(argv[1])/(std::to_string(page)+".ppm");
                FILE* f=std::fopen(file.c_str(),"wb");assert(f);std::fprintf(f,"P6\n%d %d\n255\n",w,h);
                for(int y=h-1;y>=0;--y)for(int x=0;x<w;++x)std::fwrite(image.data()+(size_t(y)*w+x)*4,1,3,f);
                std::fclose(f);
            }
          }
        }
    }
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglDestroySurface(display,surface);eglTerminate(display);
    puts("PASS Extra GL overlay: 6 pages including GCI selection/confirmation at 540p/720p/1080p, cancel default, visible text, restored GL state, no GL errors");
}
