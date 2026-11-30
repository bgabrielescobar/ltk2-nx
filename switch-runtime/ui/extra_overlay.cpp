// Extra menu and FPS/load HUD (0.8.26 redesign). Drawn in a 1280x720 logical canvas scaled to the
// output, with an anti-aliased Roboto atlas (ui_font_atlas.h, scripts/make_ui_font.py) sampled with
// linear filtering and mipmaps, rounded panels built from a circle in the same atlas, and UTF-8 text.
#include "extra_overlay.hpp"
#include "ui_font_atlas.h"
#include <GLES3/gl31.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>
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
// Palette: deep blue-grey panels, teal accent, warm warning.
constexpr Color text_main{.95f,.97f,1,1},text_muted{.62f,.68f,.76f,1},text_dim{.45f,.50f,.58f,1};
constexpr Color accent{.27f,.86f,.78f,1},accent_soft{.27f,.86f,.78f,.16f},warning{1,.62f,.36f,1};
constexpr Color panel{.055f,.07f,.10f,.97f},panel_header{.075f,.095f,.135f,1},row_focus{.11f,.19f,.23f,1},divider{1,1,1,.07f};
constexpr Color good{.40f,.92f,.55f,1},fair{1,.82f,.35f,1},bad{1,.42f,.40f,1};
enum Style{regular=0,medium=1};

// UTF-8 code points of s.
std::vector<std::uint32_t> decode(const std::string& s){
    std::vector<std::uint32_t> out;
    for(std::size_t i=0;i<s.size();){
        const unsigned char c=s[i];
        std::uint32_t cp=c;int extra=0;
        if(c>=0xf0){cp=c&7;extra=3;}else if(c>=0xe0){cp=c&15;extra=2;}else if(c>=0xc0){cp=c&31;extra=1;}
        ++i;
        for(int k=0;k<extra&&i<s.size();++k,++i)cp=(cp<<6)|(static_cast<unsigned char>(s[i])&63);
        out.push_back(cp);
    }
    return out;
}
}
struct ExtraOverlay::Impl{
    GLuint program=0,vao=0,buffer=0,texture=0;
    std::vector<Vertex> vertices;
    std::unordered_map<std::uint32_t,const ui_font::Glyph*> glyphs;
    Impl(){
        const char* vs="#version 310 es\nlayout(location=0)in vec2 p;layout(location=1)in vec2 uv;layout(location=2)in vec4 tint;uniform vec2 extent;out vec2 at;out vec4 c;void main(){gl_Position=vec4(p/extent*vec2(2,-2)+vec2(-1,1),0,1);at=uv;c=tint;}";
        const char* fs="#version 310 es\nprecision mediump float;in vec2 at;in vec4 c;uniform sampler2D glyph;layout(location=0)out vec4 color;void main(){color=vec4(c.rgb,c.a*texture(glyph,at).r);}";
        const auto a=shader(GL_VERTEX_SHADER,vs),b=shader(GL_FRAGMENT_SHADER,fs);
        program=glCreateProgram();glAttachShader(program,a);glAttachShader(program,b);glLinkProgram(program);glDeleteShader(a);glDeleteShader(b);
        GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);if(!ok)throw std::runtime_error("Extra program link failed");
        glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenBuffers(1,&buffer);glBindBuffer(GL_ARRAY_BUFFER,buffer);
        const unsigned counts[]={2,2,4};const size_t offsets[]={0,2*sizeof(float),4*sizeof(float)};
        for(unsigned n=0;n<3;++n){glEnableVertexAttribArray(n);glVertexAttribPointer(n,counts[n],GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsets[n]));}
        glGenTextures(1,&texture);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
        glTexImage2D(GL_TEXTURE_2D,0,GL_R8,ui_font::atlas_width,ui_font::atlas_height,0,GL_RED,GL_UNSIGNED_BYTE,ui_font::atlas);
        glGenerateMipmap(GL_TEXTURE_2D);
        // Two mip levels at most: glyphs keep 2 px of padding, so deeper levels would bleed.
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,1);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glUseProgram(program);glUniform1i(glGetUniformLocation(program,"glyph"),0);
        vertices.reserve(12000);
        for(const auto& g:ui_font::glyphs)glyphs[g.code|(std::uint32_t(g.style)<<24)]=&g;
        glUseProgram(0);glBindVertexArray(0);glBindBuffer(GL_ARRAY_BUFFER,0);glBindTexture(GL_TEXTURE_2D,0);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    }
    ~Impl(){glDeleteTextures(1,&texture);glDeleteBuffers(1,&buffer);glDeleteVertexArrays(1,&vao);glDeleteProgram(program);}
    // Quad in canvas pixels with atlas texels (u, v, du, dv in atlas pixels).
    void quad(float x,float y,float w,float h,float u,float v,float du,float dv,Color c){
        const float sx=1.f/ui_font::atlas_width,sy=1.f/ui_font::atlas_height;
        u*=sx;v*=sy;du*=sx;dv*=sy;
        auto put=[&](float px,float py,float tu,float tv){vertices.push_back({px,py,tu,tv,c[0],c[1],c[2],c[3]});};
        put(x,y,u,v);put(x+w,y,u+du,v);put(x,y+h,u,v+dv);
        put(x,y+h,u,v+dv);put(x+w,y,u+du,v);put(x+w,y+h,u+du,v+dv);
    }
    void box(float x,float y,float w,float h,Color c){
        if(w<=0||h<=0)return;
        quad(x,y,w,h,float(ui_font::block_x),float(ui_font::block_y),0,0,c);
    }
    // Rounded rectangle: four circle quarters and three boxes.
    void rounded(float x,float y,float w,float h,float r,Color c){
        r=std::min(r,std::min(w,h)/2);
        const float cx=float(ui_font::circle_x),cy=float(ui_font::circle_y),half=ui_font::circle_size/2.f;
        quad(x,y,r,r,cx,cy,half,half,c);                       // top left
        quad(x+w-r,y,r,r,cx+half,cy,half,half,c);              // top right
        quad(x,y+h-r,r,r,cx,cy+half,half,half,c);              // bottom left
        quad(x+w-r,y+h-r,r,r,cx+half,cy+half,half,half,c);     // bottom right
        box(x+r,y,w-2*r,h,c);box(x,y+r,r,h-2*r,c);box(x+w-r,y+r,r,h-2*r,c);
    }
    void circle(float cx,float cy,float r,Color c){
        quad(cx-r,cy-r,2*r,2*r,float(ui_font::circle_x),float(ui_font::circle_y),float(ui_font::circle_size),float(ui_font::circle_size),c);
    }
    const ui_font::Glyph* glyph(std::uint32_t cp,Style style){
        auto it=glyphs.find(cp|(std::uint32_t(style)<<24));
        if(it!=glyphs.end())return it->second;
        it=glyphs.find(std::uint32_t('?')|(std::uint32_t(style)<<24));
        return it!=glyphs.end()?it->second:nullptr;
    }
    float measure(const std::string& s,float px,Style style){
        const float k=px/ui_font::source_size;float w=0;
        for(auto cp:decode(s))if(auto g=glyph(cp,style))w+=g->advance*k;
        return w;
    }
    // Text with its baseline at y.
    float text(float x,float y,const std::string& s,float px,Color c,Style style=regular){
        const float k=px/ui_font::source_size;
        for(auto cp:decode(s)){
            const auto* g=glyph(cp,style);if(!g)continue;
            if(g->w&&g->h)quad(x+g->x0*k,y+g->y0*k,g->w*k,g->h*k,float(g->x),float(g->y),float(g->w),float(g->h),c);
            x+=g->advance*k;
        }
        return x;
    }
    float text_right(float right,float y,const std::string& s,float px,Color c,Style style=regular){
        return text(right-measure(s,px,style),y,s,px,c,style);
    }
    // Button badge: a filled circle with its letter, then the action label; returns the end x.
    float badge(float x,float baseline,const std::string& key,const std::string& action){
        const float r=15;
        circle(x+r,baseline-9,r,{.88f,.92f,.97f,1});
        text(x+r-measure(key,20,medium)/2,baseline-1,key,20,{.06f,.08f,.11f,1},medium);
        return text(x+2*r+9,baseline,action,21,text_muted)+30;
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
        g.box(0,0,canvas_w,canvas_h,{.01f,.015f,.025f,.62f});
        const float x=left+200,y=top+70,w=880,h=580,pad=40;
        g.rounded(x-2,y-2,w+4,h+4,22,{1,1,1,.06f});   // hairline border
        g.rounded(x,y,w,h,20,panel);
        // Header: breadcrumb, title, game name.
        g.rounded(x,y,w,108,20,panel_header);g.box(x,y+88,w,20,panel_header);
        g.box(x,y+108,w,1,divider);
        const std::string crumb=menu.screen()==ExtraScreen::main?"MENÚ":menu.screen()==ExtraScreen::imports||menu.screen()==ExtraScreen::confirm_import?"EXTRA  ›  PARTIDAS":"EXTRA";
        g.text(x+pad,y+38,crumb,17,accent,medium);
        g.text(x+pad,y+82,menu.title(),36,text_main,medium);
        g.text_right(x+w-pad,y+38,"LOST KINGDOMS II",17,text_dim,medium);
        // Rows: six per page.
        constexpr unsigned per_page=6;
        const unsigned rows=menu.rows(),first=(menu.focus()/per_page)*per_page,last=std::min(rows,first+per_page);
        const float list_y=y+122,row_h=54;
        for(unsigned row=first;row<last;++row){
            const float ry=list_y+(row-first)*row_h;
            const bool focused=row==menu.focus();
            if(focused){g.rounded(x+18,ry,w-36,row_h-6,12,row_focus);g.rounded(x+18,ry+12,5,row_h-30,2.5f,accent);}
            const float baseline=ry+row_h/2+6;
            g.text(x+pad+8,baseline,menu.label(row),25,focused?text_main:Color{.84f,.87f,.92f,1},focused?medium:regular);
            const auto value=menu.value(row);
            const float right=x+w-pad-6;
            if(value=="›"){
                g.text_right(right,baseline+2,"›",34,focused?accent:text_dim,medium);
            }else if(!value.empty()){
                const float vw=g.measure(value,23,medium),pill_w=vw+(focused?64:32),pill_x=right-pill_w;
                g.rounded(pill_x,ry+10,pill_w,row_h-26,(row_h-26)/2,focused?accent_soft:Color{1,1,1,.05f});
                if(focused){
                    g.text(pill_x+12,baseline,"‹",24,accent,medium);
                    g.text_right(right-12,baseline,"›",24,accent,medium);
                }
                g.text(pill_x+(pill_w-vw)/2,baseline,value,23,focused?accent:text_muted,medium);
            }
        }
        // Page indicator when the list scrolls.
        if(rows>per_page){
            char page[48];std::snprintf(page,sizeof page,"%u–%u de %u",first+1,last,rows);
            g.text_right(x+w-pad,list_y+per_page*row_h+22,page,17,text_dim);
            const unsigned pages=(rows+per_page-1)/per_page,current=first/per_page;
            for(unsigned p=0;p<pages;++p)g.circle(x+pad+8+p*16,list_y+per_page*row_h+16,4,p==current?accent:Color{1,1,1,.18f});
        }
        // Help for the focused row, then the button hints.
        const float footer=y+h-96;
        g.box(x,footer,w,1,divider);
        const auto help=menu.help(menu.focus());
        if(menu.screen()==ExtraScreen::confirm_import)g.text(x+pad,footer+34,menu.selected_import_name().substr(0,60),20,text_main,medium);
        else if(!help.empty())g.text(x+pad,footer+34,help,20,text_muted);
        float hx=x+pad;const float hy=y+h-26;
        hx=g.badge(hx,hy,"A",menu.screen()==ExtraScreen::main||menu.value(menu.focus())=="›"||menu.value(menu.focus()).empty()?"Elegir":"Cambiar");
        hx=g.badge(hx,hy,"B","Volver");
        hx=g.badge(hx,hy,"−","Cerrar");
        g.text(hx,hy,"Cruceta: moverse",21,text_dim);
        if(save_error)g.text_right(x+w-pad,hy,"No se pudo guardar la configuración",20,warning,medium);
    }
    if(extra_options().show_fps||menu.open()){
        // FPS pill, colored by how close it is to the limit; load line under it.
        const float limit=float(extra_options().fps_limit);
        const Color tone=fps>=std::min(limit,30.f)-2.5f?good:fps>=20?fair:bad;
        char value[32];std::snprintf(value,sizeof value,"%.0f",fps);
        char cap[24];std::snprintf(cap,sizeof cap,"FPS / %u",extra_options().fps_limit);
        const float vx=left+30,vy=top+24,vw=g.measure(value,30,medium)+g.measure(cap,17,medium)+44;
        g.rounded(vx,vy,vw,46,23,{.03f,.04f,.06f,.80f});
        g.circle(vx+20,vy+23,6,tone);
        const float after=g.text(vx+34,vy+35,value,30,text_main,medium);
        g.text(after+6,vy+34,cap,17,text_muted,medium);
        if(stats&&*stats&&extra_options().show_stats){
            const float sw=g.measure(stats,19,regular)+32;
            g.rounded(vx,vy+52,sw,34,17,{.03f,.04f,.06f,.80f});
            g.text(vx+16,vy+75,stats,19,{.86f,.89f,.94f,1});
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
