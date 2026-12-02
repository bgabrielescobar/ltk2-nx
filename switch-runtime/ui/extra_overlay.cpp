// Modern Single-Panel Console Overlay & Telemetry HUD (porting-kit standard).
// Drawn in a 1280x720 logical canvas scaled to output, using the anti-aliased
// Roboto atlas (ui_font_atlas.h) for both deko3d (build_extra_overlay_ndc) and GLES.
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

#ifndef EXTRA_BRAND_TITLE
#define EXTRA_BRAND_TITLE "LOST KINGDOMS II"
#endif
#ifndef EXTRA_BRAND_SUBTITLE
#define EXTRA_BRAND_SUBTITLE "FSR 1 · SWITCH"
#endif

namespace fb {
namespace {
GLuint shader(GLenum kind,const char* source){
    GLuint name=glCreateShader(kind);glShaderSource(name,1,&source,nullptr);glCompileShader(name);
    GLint ok=0;glGetShaderiv(name,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[1024]{};glGetShaderInfoLog(name,sizeof log,nullptr,log);glDeleteShader(name);throw std::runtime_error(std::string("Extra shader: ")+log);}return name;
}
struct Vertex{float x,y,u,v,r,g,b,a;};
using Color=std::array<float,4>;

// Obsidian Slate + Electric Cobalt + Warm Gold Console Palette
constexpr Color scrim{.012f,.016f,.032f,.74f};
constexpr Color shell_shadow{.005f,.008f,.018f,.58f};
constexpr Color shell_border{.45f,.58f,.92f,.20f};
constexpr Color header_bg{.045f,.055f,.086f,.985f};
constexpr Color content_bg{.066f,.080f,.120f,.985f};
constexpr Color card_idle{1.f,1.f,1.f,.030f};
constexpr Color card_focus{.135f,.195f,.335f,1.f};
constexpr Color card_focus_border{.42f,.64f,1.f,.44f};
constexpr Color card_restart{.24f,.17f,.07f,1.f};
constexpr Color card_restart_border{.98f,.74f,.26f,.58f};
constexpr Color divider{1.f,1.f,1.f,.078f};

constexpr Color text_main{.96f,.975f,1.f,1.f};
constexpr Color text_soft{.83f,.87f,.94f,1.f};
constexpr Color text_muted{.57f,.64f,.75f,1.f};
constexpr Color text_dim{.42f,.48f,.59f,1.f};

constexpr Color cobalt{.38f,.64f,1.f,1.f};
constexpr Color cobalt_soft{.38f,.64f,1.f,.17f};
constexpr Color gold{.98f,.78f,.30f,1.f};
constexpr Color gold_soft{.98f,.78f,.30f,.16f};
constexpr Color toggle_on{.22f,.84f,.64f,1.f};
constexpr Color toggle_off{1.f,1.f,1.f,.14f};
constexpr Color good{.30f,.90f,.58f,1.f};
constexpr Color fair{.98f,.80f,.32f,1.f};
constexpr Color bad{.98f,.38f,.38f,1.f};

enum Style{regular=0,medium=1};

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
    bool gl_ready=false;
    explicit Impl(bool init_gl=true){
        vertices.reserve(16000);
        for(const auto& g:ui_font::glyphs)glyphs[g.code|(std::uint32_t(g.style)<<24)]=&g;
        if(!init_gl)return;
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
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,1);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glUseProgram(program);glUniform1i(glGetUniformLocation(program,"glyph"),0);
        glUseProgram(0);glBindVertexArray(0);glBindBuffer(GL_ARRAY_BUFFER,0);glBindTexture(GL_TEXTURE_2D,0);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
        gl_ready=true;
    }
    ~Impl(){if(gl_ready){glDeleteTextures(1,&texture);glDeleteBuffers(1,&buffer);glDeleteVertexArrays(1,&vao);glDeleteProgram(program);}}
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
    void rounded(float x,float y,float w,float h,float r,Color c){
        if(w<=0||h<=0)return;
        r=std::min(r,std::min(w,h)/2);
        const float cx=float(ui_font::circle_x),cy=float(ui_font::circle_y),half=ui_font::circle_size/2.f;
        quad(x,y,r,r,cx,cy,half,half,c);
        quad(x+w-r,y,r,r,cx+half,cy,half,half,c);
        quad(x,y+h-r,r,r,cx,cy+half,half,half,c);
        quad(x+w-r,y+h-r,r,r,cx+half,cy+half,half,half,c);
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
    void toggle_switch(float right,float cy,bool on,bool focused){
        const float tw=52.f,th=28.f,tx=right-tw,ty=cy-th/2.f;
        if(focused)rounded(tx-2,ty-2,tw+4,th+4,(th+4)/2.f,on?Color{.22f,.84f,.64f,.28f}:Color{1,1,1,.14f});
        rounded(tx,ty,tw,th,th/2.f,on?toggle_on:toggle_off);
        const float knob_r=10.f;
        const float kx=on?(tx+tw-14.f):(tx+14.f);
        circle(kx,cy,knob_r,on?Color{.98f,1.f,.99f,1.f}:Color{.78f,.82f,.89f,1.f});
    }
    float badge(float x,float baseline,const std::string& key,const std::string& action){
        const float kw=std::max(28.f,measure(key,17,medium)+16.f),kh=26.f;
        rounded(x,baseline-20,kw,kh,kh/2.f,{.86f,.90f,.98f,.95f});
        text(x+(kw-measure(key,17,medium))/2.f,baseline-1.f,key,17,{.05f,.07f,.12f,1.f},medium);
        return text(x+kw+8.f,baseline,action,19,text_muted)+26.f;
    }
    void build(const ExtraMenu& menu,float fps,int width,int height,bool save_error,std::string_view status_banner,const char* stats,float& canvas_w,float& canvas_h){
        vertices.clear();
        if(!menu.open()&&!extra_options().show_fps&&status_banner.empty())return;
        float scale=std::min(width/1280.f,height/720.f);canvas_w=width/scale;canvas_h=height/scale;
        float left=(canvas_w-1280)/2,top=(canvas_h-720)/2;

        if(menu.open()){
            box(0,0,canvas_w,canvas_h,scrim);

            // Centered Single-Panel Modern Console Card (880 x 596)
            const float x=left+200.f,y=top+62.f,w=880.f,h=596.f,pad=36.f;
            const float header_h=108.f;
            rounded(x-10,y-8,w+20,h+20,28,shell_shadow);
            rounded(x-1.5f,y-1.5f,w+3.f,h+3.f,23.5f,shell_border);
            rounded(x,y,w,h,22,content_bg);

            // Elevated Header Band
            rounded(x,y,w,header_h,22,header_bg);
            box(x,y+header_h-22,w,22,header_bg);
            box(x,y+header_h,w,1,divider);

            // Top luminous dual-tone accent bar (gold -> cobalt)
            rounded(x+28,y,220.f,3.f,1.5f,gold);
            rounded(x+258,y,w-286.f,3.f,1.5f,cobalt);

            // Header Left: Geometric Emblem + Brand/Breadcrumb + Screen Title
            const auto& eo=extra_options();
            const auto scr=menu.screen();
            rounded(x+pad,y+28,46,46,13,cobalt_soft);
            rounded(x+pad+10,y+38,26,26,8,gold);
            rounded(x+pad+17,y+45,12,12,4,header_bg);

            const std::string crumb=scr==ExtraScreen::main
                ?(std::string(EXTRA_BRAND_TITLE)+"  ·  "+EXTRA_BRAND_SUBTITLE)
                :(scr==ExtraScreen::imports||scr==ExtraScreen::confirm_import)
                    ?(std::string(EXTRA_BRAND_TITLE)+"  ›  PARTIDAS")
                    :(std::string(EXTRA_BRAND_TITLE)+"  ›  CONFIGURACIÓN");
            text(x+pad+60,y+40,crumb,14,gold,medium);
            text(x+pad+60,y+76,menu.title(),31,text_main,medium);

            // Header Right: Live Telemetry Pill + Optional Pending-Restart Badge
            const char* res_short=(eo.internal_scale>=3)?"1080p":(eo.internal_scale==2)?"720p":"480p";
            const Color fps_tone=fps>=27.5f?good:fps>=20.f?fair:bad;
            char fps_txt[32];std::snprintf(fps_txt,sizeof fps_txt,"%.0f FPS",fps);
            const std::string meta=std::string(res_short)+" · "+(eo.widescreen?"16:9":"4:3");
            const float fw=measure(fps_txt,15,medium),mw=measure(meta,14,regular);
            const float pill_w=24.f+fw+18.f+mw+16.f;
            const float px=x+w-pad-pill_w,py=menu.restart_pending()?(y+20.f):(y+36.f);
            rounded(px,py,pill_w,32.f,16.f,{1,1,1,.05f});
            circle(px+14,py+16.f,4.5f,fps_tone);
            const float after_f=text(px+24,py+21.f,fps_txt,15,text_main,medium);
            box(after_f+8,py+8,1,16,divider);
            text(after_f+16,py+21.f,meta,14,text_muted);

            if(menu.restart_pending()){
                const std::string rmsg="Reinicia al cerrar";
                const float rw=measure(rmsg,14,medium)+26.f;
                rounded(x+w-pad-rw,y+60.f,rw,26.f,13.f,gold_soft);
                circle(x+w-pad-rw+11,y+73.f,3.8f,gold);
                text(x+w-pad-rw+20,y+78.f,rmsg,14,gold,medium);
            }

            // Option Cards List
            constexpr unsigned per_page=6;
            const unsigned rows=menu.rows(),first=(menu.focus()/per_page)*per_page,last=std::min(rows,first+per_page);
            const float list_y=y+header_h+16.f,row_h=(scr==ExtraScreen::controls)?52.f:58.f;
            const bool cheats_on=(eo.hp_mult!=1||eo.exp_mult>1||eo.gold_mult>1);
            for(unsigned row=first;row<last;++row){
                const float ry=list_y+(row-first)*row_h;
                const bool focused=row==menu.focus();
                const auto lbl=menu.label(row);
                const bool is_restart_row=(scr==ExtraScreen::main&&row==5&&menu.restart_pending());
                const float rx=x+pad,rw=w-2*pad,rh=row_h-8.f;
                if(focused){
                    rounded(rx-1.5f,ry-1.5f,rw+3.f,rh+3.f,13.5f,is_restart_row?card_restart_border:card_focus_border);
                    rounded(rx,ry,rw,rh,12,is_restart_row?card_restart:card_focus);
                    rounded(rx+8,ry+11,4.f,rh-22.f,2.f,is_restart_row?gold:cobalt);
                }else{
                    rounded(rx,ry,rw,rh,12,is_restart_row?gold_soft:card_idle);
                }
                const float baseline=ry+rh/2.f+8.f;
                const float cy_mid=ry+rh/2.f;
                text(rx+24,baseline,lbl,22,focused?(is_restart_row?gold:text_main):(is_restart_row?gold:text_soft),focused||is_restart_row?medium:regular);

                const auto val=menu.value(row);
                const float right=rx+rw-20.f;
                if(val=="›"){
                    // Live summary tag beside submenu chevron on main screen
                    std::string tag;
                    if(scr==ExtraScreen::main){
                        if(row==0)tag=std::string(res_short)+" · "+(eo.widescreen?"16:9":"4:3");
                        else if(row==1){
                            if(eo.invert_cam_x&&eo.invert_cam_y)tag="Inv X/Y";
                            else if(eo.invert_cam_x)tag="Inv X";
                            else if(eo.invert_cam_y)tag="Inv Y";
                            else tag="Estándar";
                        }else if(row==2)tag=".gci";
                        else if(row==3&&cheats_on)tag="Activos";
                    }
                    if(!tag.empty()){
                        const float tw=measure(tag,15,medium)+18.f;
                        rounded(right-38-tw,cy_mid-13.f,tw,26.f,13.f,focused?cobalt_soft:Color{1,1,1,.05f});
                        text(right-38-tw+9.f,cy_mid+5.f,tag,15,focused?text_main:text_muted,medium);
                    }
                    circle(right-14,cy_mid,14,focused?cobalt_soft:Color{1,1,1,.05f});
                    text(right-18.5f,baseline+1.f,"›",26,focused?cobalt:text_dim,medium);
                }else if(val=="Sí"||val=="No"){
                    toggle_switch(right,cy_mid,val=="Sí",focused);
                }else if(!val.empty()){
                    const float vw=measure(val,20,medium),pill_w2=vw+(focused?56.f:28.f),pill_x=right-pill_w2;
                    rounded(pill_x,cy_mid-16.f,pill_w2,32.f,16.f,focused?cobalt_soft:Color{1,1,1,.06f});
                    if(focused){
                        text(pill_x+11,baseline-1.f,"‹",22,cobalt,medium);
                        text_right(right-11,baseline-1.f,"›",22,cobalt,medium);
                    }
                    text(pill_x+(pill_w2-vw)/2.f,baseline-1.f,val,20,focused?text_main:text_muted,medium);
                }
            }
            if(scr==ExtraScreen::controls){
                // Dedicated Switch -> GameCube Control Mapping reference card (LK2 mapping)
                const float mx=x+pad,my=y+290.f,mw=w-2*pad,mh=194.f;
                rounded(mx,my,mw,mh,14,{1,1,1,.032f});
                text(mx+18,my+25,"MAPA DE CONTROLES  ·  SWITCH  ›  GAMECUBE",13,gold,medium);
                box(mx+18,my+36,mw-36,1,divider);
                struct MapRow{const char* key;const char* desc;bool highlight;};
                const MapRow left_col[5]={
                    {"Stick Izq","Stick GameCube",false},
                    {"Stick Der","C-Stick (cámara)",false},
                    {"Cruceta","Cruceta GameCube",false},
                    {"A B X Y","Botones A / B / X / Y",false},
                    {"L / R","Gatillos L / R",false},
                };
                const MapRow right_col[5]={
                    {"ZL / ZR","Botón Z",false},
                    {"+","Start / Pausa",false},
                    {"−","Menú Extra",true},
                    {"+ y −","Salir (mantener 1.5s)",false},
                    {"HD Rumble","Vibración (Video)",false},
                };
                const float half_w=(mw-48.f)/2.f;
                for(unsigned i=0;i<5;++i){
                    const float row_y=my+54.f+i*28.f;
                    auto draw_map=[&](float col_x,const MapRow& mr){
                        const float kw=std::max(84.f,measure(mr.key,14,medium)+18.f);
                        rounded(col_x,row_y-14.f,kw,22.f,7.f,mr.highlight?gold_soft:Color{1,1,1,.07f});
                        text(col_x+(kw-measure(mr.key,14,medium))/2.f,row_y+2.f,mr.key,14,mr.highlight?gold:text_main,medium);
                        text(col_x+kw+12.f,row_y+2.f,mr.desc,16,mr.highlight?gold:text_soft,mr.highlight?medium:regular);
                    };
                    draw_map(mx+18.f,left_col[i]);
                    draw_map(mx+30.f+half_w,right_col[i]);
                }
            }
            if(rows>per_page){
                char page[48];std::snprintf(page,sizeof page,"%u–%u de %u",first+1,last,rows);
                text_right(x+w-pad,list_y+per_page*row_h+16,page,15,text_dim);
                const unsigned pages=(rows+per_page-1)/per_page,current=first/per_page;
                for(unsigned p=0;p<pages;++p)circle(x+pad+8+p*16,list_y+per_page*row_h+10,3.5f,p==current?cobalt:Color{1,1,1,.18f});
            }

            // Contextual Help + Notice + Legend Footer
            const float footer=y+h-98.f;
            box(x+pad,footer,w-2*pad,1,divider);
            const auto help=menu.help(menu.focus());
            if(!menu.notice().empty()){
                circle(x+pad+6,footer+27,4.5f,good);
                text(x+pad+18,footer+33,menu.notice().substr(0,68),18,good,medium);
            }else if(scr==ExtraScreen::confirm_import){
                circle(x+pad+6,footer+27,4.f,gold);
                text(x+pad+18,footer+33,menu.selected_import_name().substr(0,62),18,text_main,medium);
            }else if(!help.empty()){
                circle(x+pad+6,footer+27,4.f,cobalt);
                text(x+pad+18,footer+33,help,18,text_muted);
            }
            float hx=x+pad;const float hy=y+h-26.f;
            const auto fval=menu.value(menu.focus());
            hx=badge(hx,hy,"A",scr==ExtraScreen::main||fval=="›"||fval.empty()?"Aceptar":"Cambiar");
            hx=badge(hx,hy,"B","Volver");
            hx=badge(hx,hy,"−",menu.restart_pending()?"Aplicar":"Cerrar");
            if(save_error)text_right(x+w-pad,hy,"Error al guardar ajustes",17,bad,medium);
            else text_right(x+w-pad,hy,"Cruceta: navegar",17,text_dim);
        }

        // In-Game Minimal Glassmorphic Telemetry HUD (only when menu is closed)
        if(!menu.open()&&extra_options().show_fps){
            const Color tone=fps>=27.5f?good:fps>=20.f?fair:bad;
            char val[16];std::snprintf(val,sizeof val,"%.0f",fps);
            const float vx=left+24.f,vy=top+20.f,ph=38.f;
            const float num_w=measure(val,24,medium),lbl_w=measure("FPS",14,medium);
            float pw=22.f+num_w+5.f+lbl_w+18.f;
            const bool has_stats=(stats&&*stats&&extra_options().show_stats);
            if(has_stats)pw+=18.f+measure(stats,16,regular);
            rounded(vx-1,vy-1,pw+2,ph+2,(ph+2)/2.f,shell_border);
            rounded(vx,vy,pw,ph,ph/2.f,{.038f,.048f,.078f,.82f});
            circle(vx+15,vy+ph/2.f,5.f,tone);
            const float after_n=text(vx+27,vy+27,val,24,text_main,medium);
            const float after_l=text(after_n+4,vy+26,"FPS",14,text_muted,medium);
            if(has_stats){
                box(after_l+10,vy+9,1,ph-18,divider);
                text(after_l+20,vy+25,stats,16,text_soft);
            }
        }
        if(!menu.open()&&!status_banner.empty()){
            const std::string status(status_banner);
            const float sw=measure(status,17,medium)+36.f;
            const float sx=left+1256.f-sw,sy=top+20.f,sh=36.f;
            rounded(sx-1,sy-1,sw+2,sh+2,(sh+2)/2.f,card_restart_border);
            rounded(sx,sy,sw,sh,sh/2.f,{.08f,.06f,.03f,.88f});
            circle(sx+14,sy+sh/2.f,4.5f,gold);
            text(sx+25,sy+24,status,17,gold,medium);
        }
    }
};
void extra_overlay_atlas(const std::uint8_t*& pixels, std::uint32_t& width, std::uint32_t& height){
    pixels=ui_font::atlas;width=ui_font::atlas_width;height=ui_font::atlas_height;
}
void build_extra_overlay_ndc(const ExtraMenu& menu,float fps,int width,int height,bool save_error,std::string_view status_banner,const char* stats,std::vector<ExtraOverlayVertex>& out){
    static ExtraOverlay::Impl cpu_builder(false);
    out.clear();
    float canvas_w=1280.f,canvas_h=720.f;
    cpu_builder.build(menu,fps,width,height,save_error,status_banner,stats,canvas_w,canvas_h);
    if(cpu_builder.vertices.empty())return;
    out.reserve(cpu_builder.vertices.size());
    const float sx=2.f/canvas_w,sy=-2.f/canvas_h;
    for(const auto& v:cpu_builder.vertices){
        out.push_back({v.x*sx-1.f,v.y*sy+1.f,v.u,v.v,v.r,v.g,v.b,v.a});
    }
}
ExtraOverlay::ExtraOverlay():impl_(std::make_unique<Impl>(true)){}
ExtraOverlay::~ExtraOverlay()=default;
void ExtraOverlay::render(const ExtraMenu& menu,float fps,int width,int height,bool save_error,const char* stats,std::string_view status_banner){
    if(!menu.open()&&!extra_options().show_fps&&status_banner.empty())return;
    auto& g=*impl_;float canvas_w=1280.f,canvas_h=720.f;
    g.build(menu,fps,width,height,save_error,status_banner,stats,canvas_w,canvas_h);
    if(g.vertices.empty())return;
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
