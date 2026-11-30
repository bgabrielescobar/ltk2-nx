#include "extra_overlay.hpp"
#include "font8x8_basic.h"
#include <GLES3/gl31.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace fb {
namespace {
GLuint shader(GLenum kind,const char* source){
    GLuint name=glCreateShader(kind);glShaderSource(name,1,&source,nullptr);glCompileShader(name);
    GLint ok=0;glGetShaderiv(name,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[1024]{};glGetShaderInfoLog(name,sizeof log,nullptr,log);glDeleteShader(name);throw std::runtime_error(std::string("Extra shader: ")+log);}return name;
}
struct Vertex{float x,y,u,v,r,g,b,a;};
using Color=std::array<float,4>;
constexpr Color white{.94f,.96f,1,1},muted{.64f,.70f,.78f,1},cyan{.25f,.91f,.83f,1};
}
struct ExtraOverlay::Impl{
    GLuint program=0,vao=0,buffer=0,texture=0;
    std::vector<Vertex> vertices;
    float width=1280,height=720;
    Impl(){
        const char* vs="#version 310 es\nlayout(location=0)in vec2 p;layout(location=1)in vec2 uv;layout(location=2)in vec4 tint;uniform vec2 extent;out vec2 at;out vec4 c;void main(){gl_Position=vec4(p/extent*vec2(2,-2)+vec2(-1,1),0,1);at=uv;c=tint;}";
        const char* fs="#version 310 es\nprecision mediump float;in vec2 at;in vec4 c;uniform sampler2D glyph;layout(location=0)out vec4 color;void main(){color=vec4(c.rgb,c.a*texture(glyph,at).r);}";
        const auto a=shader(GL_VERTEX_SHADER,vs),b=shader(GL_FRAGMENT_SHADER,fs);
        program=glCreateProgram();glAttachShader(program,a);glAttachShader(program,b);glLinkProgram(program);glDeleteShader(a);glDeleteShader(b);
        GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);if(!ok)throw std::runtime_error("Extra program link failed");
        glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenBuffers(1,&buffer);glBindBuffer(GL_ARRAY_BUFFER,buffer);
        const unsigned counts[]={2,2,4};const size_t offsets[]={0,2*sizeof(float),4*sizeof(float)};
        for(unsigned n=0;n<3;++n){glEnableVertexAttribArray(n);glVertexAttribPointer(n,counts[n],GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsets[n]));}
        std::array<unsigned char,128*65> pixels{};
        for(unsigned ch=0;ch<128;++ch)for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)
            pixels[((ch/16)*8+y)*128+(ch%16)*8+x]=(font8x8_basic[ch][y]&(1u<<x))?255:0;
        std::fill(pixels.begin()+128*64,pixels.end(),255);
        glGenTextures(1,&texture);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
        glTexImage2D(GL_TEXTURE_2D,0,GL_R8,128,65,0,GL_RED,GL_UNSIGNED_BYTE,pixels.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glUseProgram(program);glUniform1i(glGetUniformLocation(program,"glyph"),0);
        vertices.reserve(6000);
        glUseProgram(0);glBindVertexArray(0);glBindBuffer(GL_ARRAY_BUFFER,0);glBindTexture(GL_TEXTURE_2D,0);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    }
    ~Impl(){glDeleteTextures(1,&texture);glDeleteBuffers(1,&buffer);glDeleteVertexArrays(1,&vao);glDeleteProgram(program);}
    void quad(float x,float y,float w,float h,float u,float v,float du,float dv,Color c){
        auto put=[&](float px,float py,float tu,float tv){vertices.push_back({px,py,tu,tv,c[0],c[1],c[2],c[3]});};
        put(x,y,u,v);put(x+w,y,u+du,v);put(x,y+h,u,v+dv);
        put(x,y+h,u,v+dv);put(x+w,y,u+du,v);put(x+w,y+h,u+du,v+dv);
    }
    void box(float x,float y,float w,float h,Color color){quad(x,y,w,h,.5f/128,64.5f/65,0,0,color);}
    void text(float x,float y,const std::string& text,float size,Color color=white){
        const float advance=size*8;
        for(unsigned char ch:text){if(ch>=128)ch='?';quad(x,y,advance,advance,float((ch%16)*8)/128,float((ch/16)*8)/65,8.f/128,8.f/65,color);x+=advance;}
    }
};
ExtraOverlay::ExtraOverlay():impl_(std::make_unique<Impl>()){}
ExtraOverlay::~ExtraOverlay()=default;
void ExtraOverlay::render(const ExtraMenu& menu,float fps,int width,int height,bool save_error,const char* stats){
    if(!menu.open()&&!extra_options().show_fps)return;
    auto& g=*impl_;g.vertices.clear();
    float scale=std::min(width/1280.f,height/720.f),canvas_w=width/scale,canvas_h=height/scale;
    float left=(canvas_w-1280)/2,top=(canvas_h-720)/2;
    if(menu.open()){
        float x=left+180,y=top+95,w=920,h=565;
        g.box(0,0,canvas_w,canvas_h,{0,0,0,.52f});g.box(x,y,w,h,{.035f,.05f,.075f,.98f});g.box(x,y,w,5,cyan);
        g.text(x+36,y+29,menu.title(),4);g.text(x+36,y+85,"LOST KINGDOMS II",2,muted);
        const unsigned first=(menu.focus()/4)*4;
        for(unsigned row=first;row<std::min(menu.rows(),first+4);++row){
            float row_y=y+140+(row-first)*60;
            if(row==menu.focus()){g.box(x+24,row_y-12,w-48,53,{.10f,.26f,.29f,1});g.box(x+24,row_y-12,5,53,cyan);}
            g.text(x+46,row_y,menu.label(row),2.7f);
            auto value=menu.value(row);g.text(x+w-46-value.size()*21.6f,row_y,value,2.7f,cyan);
        }
        const auto note=menu.screen()==ExtraScreen::video?"Salida 720p/1080p; el juego conserva su detalle original.":
            menu.screen()==ExtraScreen::saves?"Arranque rapido pulsa START en intros; no es savestate.":
            menu.screen()==ExtraScreen::imports?"Coloca GCI USA (GR2E) en /switch/lostkingdoms2/imports/.":
            menu.screen()==ExtraScreen::confirm_import?"Se hara copia de la partida actual antes de importar.":"Ajustes de video, FPS y partidas durante el juego.";
        g.text(x+36,y+h-111,note,1.8f,muted);
        if(menu.screen()==ExtraScreen::video)g.text(x+36,y+h-84,"30/60 es el limite. 1080p puede reducir los FPS.",1.8f,muted);
        if(menu.screen()==ExtraScreen::confirm_import)g.text(x+36,y+h-84,menu.selected_import_name().substr(0,52),1.8f,muted);
        g.text(x+36,y+h-54,"Cruceta: elegir  A: cambiar  B: volver  -: cerrar",2,white);
        if(save_error)g.text(x+36,y+h-27,"No se pudo aplicar/guardar la configuracion.",1.7f,{1,.55f,.35f,1});
    }
    if(extra_options().show_fps||menu.open()){
        char value[64];std::snprintf(value,sizeof value,"FPS %4.1f / %u",fps,extra_options().fps_limit);
        g.box(left+36,top+28,322,42,{.025f,.035f,.055f,.92f});g.text(left+48,top+38,value,2.5f,cyan);
        if(stats&&*stats&&extra_options().show_stats){
            const float w=24+std::strlen(stats)*16.f;
            g.box(left+36,top+74,w,34,{.025f,.035f,.055f,.92f});g.text(left+48,top+83,stats,2.f,white);
        }
    }
    GLint program,vao,buffer,active,texture,sampler,viewport[4],src_rgb,dst_rgb,src_a,dst_a,eq_rgb,eq_a,framebuffer;
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&buffer);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer);
    glGetIntegerv(GL_BLEND_SRC_RGB,&src_rgb);glGetIntegerv(GL_BLEND_DST_RGB,&dst_rgb);glGetIntegerv(GL_BLEND_SRC_ALPHA,&src_a);glGetIntegerv(GL_BLEND_DST_ALPHA,&dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&eq_rgb);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&eq_a);
    const GLenum caps[]={GL_BLEND,GL_DEPTH_TEST,GL_STENCIL_TEST,GL_SCISSOR_TEST,GL_CULL_FACE,GL_RASTERIZER_DISCARD};
    GLboolean enabled[6];for(unsigned n=0;n<6;++n){enabled[n]=glIsEnabled(caps[n]);glDisable(caps[n]);}
    glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);glViewport(0,0,width,height);glUseProgram(g.program);
    glUniform2f(glGetUniformLocation(g.program,"extent"),canvas_w,canvas_h);
    glBindVertexArray(g.vao);glBindBuffer(GL_ARRAY_BUFFER,g.buffer);glBufferData(GL_ARRAY_BUFFER,g.vertices.size()*sizeof(Vertex),g.vertices.data(),GL_STREAM_DRAW);
    glBindSampler(0,0);glBindTexture(GL_TEXTURE_2D,g.texture);glDrawArrays(GL_TRIANGLES,0,GLsizei(g.vertices.size()));
    glBindTexture(GL_TEXTURE_2D,texture);glBindSampler(0,sampler);glActiveTexture(active);
    glBindBuffer(GL_ARRAY_BUFFER,buffer);glBindVertexArray(vao);glUseProgram(program);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,framebuffer);glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glBlendFuncSeparate(src_rgb,dst_rgb,src_a,dst_a);glBlendEquationSeparate(eq_rgb,eq_a);
    for(unsigned n=0;n<6;++n){if(enabled[n])glEnable(caps[n]);else glDisable(caps[n]);}
}
}
