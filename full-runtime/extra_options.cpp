#include "extra_options.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cctype>
#include <unistd.h>
#ifdef __SWITCH__
#include "fs_compat.h"
#endif

namespace fb {
static ExtraOptions options;
ExtraOptions& extra_options(){return options;}
bool load_extra_options(const char* path){
    FILE* f=std::fopen(path,"r");if(!f)return false;
    ExtraOptions next;char line[128];
    while(std::fgets(line,sizeof line,f)){
        char* equal=std::strchr(line,'=');if(!equal)continue;*equal=0;
        const char* key=line;char* end=nullptr;errno=0;
        auto parsed=std::strtoull(equal+1,&end,10);
        if(end==equal+1||errno||parsed>UINT_MAX)continue;
        while(*end&&std::isspace(static_cast<unsigned char>(*end)))++end;
        if(*end)continue;
        unsigned value=unsigned(parsed);
        if(!std::strcmp(key,"show_fps")&&value<=1)next.show_fps=value;
        else if(!std::strcmp(key,"fast_start")&&value<=1)next.fast_start=false;
        else if(!std::strcmp(key,"quality")&&value<=3)next.quality=3;
        else if(!std::strcmp(key,"output_height")&&(value==720||value==1080))next.output_height=720;
        else if(!std::strcmp(key,"gpu_frames")&&(value==1||value==2))next.gpu_frames=2;
        else if(!std::strcmp(key,"widescreen")&&value<=1)next.widescreen=value;
        else if(!std::strcmp(key,"rumble")&&value<=1)next.rumble=value;
        else if(!std::strcmp(key,"gpu_boost")&&value<=1)next.gpu_boost=true;
        else if(!std::strcmp(key,"spanish")&&value<=1)next.spanish=value;
        else if(!std::strcmp(key,"show_stats")&&value<=1)next.show_stats=value;
        else if(!std::strcmp(key,"internal_scale")&&value>=1&&value<=3)next.internal_scale=value;
        else if(!std::strcmp(key,"anisotropy")&&(value==1||value==2||value==4||value==8||value==16))next.anisotropy=value;
        else if(!std::strcmp(key,"hp_mult")&&(value==0||value==1||value==2||value==3||value==5))next.hp_mult=value;
        else if(!std::strcmp(key,"exp_mult")&&(value==1||value==2||value==3||value==5))next.exp_mult=value;
        else if(!std::strcmp(key,"gold_mult")&&(value==1||value==2||value==3||value==5))next.gold_mult=value;
        else if(!std::strcmp(key,"invert_cam_x")&&value<=1)next.invert_cam_x=value;
        else if(!std::strcmp(key,"invert_cam_y")&&value<=1)next.invert_cam_y=value;
    }
    const bool good=!std::ferror(f);std::fclose(f);
    if(good){next.quality=3;next.gpu_frames=2;next.fast_start=false;next.gpu_boost=true;options=next;fb_present_quality=3;fb_present_widescreen=int(next.widescreen);}return good;
}
bool save_extra_options(const char* path){
    const std::string temporary=std::string(path)+".tmp";
    FILE* f=std::fopen(temporary.c_str(),"w");if(!f)return false;
    const auto& o=options;
    bool good=std::fprintf(f,"show_fps=%u\nfast_start=%u\nfps_limit=%u\nquality=%u\noutput_height=%u\ngpu_frames=%u\nwidescreen=%u\nrumble=%u\nhp_mult=%u\nexp_mult=%u\ngold_mult=%u\ngpu_boost=%u\nspanish=%u\nshow_stats=%u\nanisotropy=%u\ninternal_scale=%u\nubershader=%u\ninvert_cam_x=%u\ninvert_cam_y=%u\n",
        unsigned(o.show_fps),0u,o.fps_limit,3u,720u,2u,unsigned(o.widescreen),unsigned(o.rumble),
        o.hp_mult,o.exp_mult,o.gold_mult,unsigned(o.gpu_boost),unsigned(o.spanish),unsigned(o.show_stats),o.anisotropy,o.internal_scale,unsigned(o.ubershader),unsigned(o.invert_cam_x),unsigned(o.invert_cam_y))>0;
    if(std::fflush(f)!=0||fsync(fileno(f))!=0)good=false;
    if(std::fclose(f)!=0)good=false;
    if(good){
#ifdef __SWITCH__
        if(fb_switch_replace_file(temporary.c_str(),path)==0)return true;
#else
        if(std::rename(temporary.c_str(),path)==0)return true;
#endif
    }
    std::remove(temporary.c_str());return false;
}
bool ExtraMenu::restart_pending() const {
    if (!boot_captured_) return false;
    const auto& o = extra_options();
    return o.internal_scale != boot_scale_ || o.spanish != boot_spanish_;
}
bool ExtraMenu::input(unsigned p){
    if(!boot_captured_){
        boot_scale_=extra_options().internal_scale;
        boot_spanish_=extra_options().spanish;
        boot_captured_=true;
    }
    auto close_menu=[&](){
        notice_.clear();
        stack_.resize(1);
        if(restart_pending()) action_=ExtraAction::restart_app;
    };
    if(p&extra_toggle){if(open())close_menu();else{notice_.clear();stack_.push_back(ExtraScreen::main);}return false;}
    if(!open())return false;
    if(p&(extra_up|extra_down|extra_left|extra_right|extra_accept|extra_back))notice_.clear();
    if(p&extra_back){
        if(stack_.size()<=2)close_menu();
        else stack_.pop_back();
        return false;
    }
    auto& row=focus_[unsigned(screen())];
    if(p&extra_up)row=(row+rows()-1)%rows();
    if(p&extra_down)row=(row+1)%rows();
    if(!(p&(extra_left|extra_right|extra_accept)))return false;
    if(screen()==ExtraScreen::main){
        if(row==4){extra_options().spanish=!extra_options().spanish;return true;}
        if(p&extra_accept){
            if(row==5)close_menu();
            else stack_.push_back(row==0?ExtraScreen::video:row==1?ExtraScreen::controls:row==2?ExtraScreen::saves:ExtraScreen::cheats);
        }
        return false;
    }
    if(screen()==ExtraScreen::controls){
        auto& o=extra_options();
        if(row==2){if(p&extra_accept)stack_.pop_back();return false;}
        if(row==0)o.invert_cam_x=!o.invert_cam_x;
        if(row==1)o.invert_cam_y=!o.invert_cam_y;
        return true;
    }
    if(screen()==ExtraScreen::saves){
        if(p&extra_accept){if(row==1)stack_.pop_back();else{stack_.push_back(ExtraScreen::imports);action_=ExtraAction::refresh_imports;}}
        return false;
    }
    if(screen()==ExtraScreen::imports){
        if(p&extra_accept){if(row==imports_.size())stack_.pop_back();else{focus_[unsigned(ExtraScreen::confirm_import)]=0;stack_.push_back(ExtraScreen::confirm_import);}}
        return false;
    }
    if(screen()==ExtraScreen::confirm_import){
        if(p&extra_accept){if(row==0)stack_.pop_back();else action_=ExtraAction::import_and_exit;}
        return false;
    }
    auto& o=extra_options();
    if(screen()==ExtraScreen::cheats){
        if(row==3){if(p&extra_accept)stack_.pop_back();return false;}
        static const unsigned hp_steps[]={1,2,3,5,0}, mult_steps[]={1,2,3,5};
        const bool back=(p&extra_left)!=0;
        auto cycle=[back](unsigned& v,const unsigned* steps,unsigned n){unsigned i=0;while(i<n&&steps[i]!=v)++i;if(i==n)i=0;v=steps[(i+(back?n-1:1))%n];};
        if(row==0)cycle(o.hp_mult,hp_steps,5);
        if(row==1)cycle(o.exp_mult,mult_steps,4);
        if(row==2)cycle(o.gold_mult,mult_steps,4);
        return true;
    }
    if(screen()==ExtraScreen::video){
        // FSR 1 locked permanently; GPU pipeline fixed to 2 frames; GPU clock managed automatically.
        if(row==0){unsigned m=o.show_fps?(o.show_stats?2:1):0;m=(m+((p&extra_left)?2:1))%3;o.show_fps=m>0;o.show_stats=m==2;}
        if(row==1)o.internal_scale=(p&extra_left)?(o.internal_scale+1)%3+1:o.internal_scale%3+1;
        if(row==2){o.widescreen=!o.widescreen;fb_present_widescreen=int(o.widescreen);}
        if(row==3){static const unsigned steps[]={1,2,4,8,16};unsigned i=0;while(i<5&&steps[i]!=o.anisotropy)++i;if(i==5)i=2;o.anisotropy=steps[(i+((p&extra_left)?4:1))%5];}
        if(row==4)o.rumble=!o.rumble;
    }
    return true;
}
std::string ExtraMenu::title()const{
    switch(screen()){
    case ExtraScreen::video: return "Video y pantalla";
    case ExtraScreen::controls: return "Controles";
    case ExtraScreen::saves: return "Partidas";
    case ExtraScreen::imports: return "Importar .gci";
    case ExtraScreen::confirm_import: return "Confirmar importación";
    case ExtraScreen::cheats: return "Trucos";
    default: return "Menú Extra";
    }
}
std::string ExtraMenu::label(unsigned row)const{
    static const char* main_normal[]={"Video y pantalla","Controles","Partidas","Trucos","Idioma (reinicia)","Volver al juego"};
    static const char* main_restart[]={"Video y pantalla","Controles","Partidas","Trucos","Idioma (reinicia)","Aplicar y reiniciar"};
    if(screen()==ExtraScreen::controls){static const char* labels[]={"Invertir cámara X","Invertir cámara Y","Volver"};return labels[row];}
    if(screen()==ExtraScreen::cheats){static const char* labels[]={"Vida (menos daño)","Experiencia","Oro","Volver"};return labels[row];}
    static const char* video[]={"Rendimiento en pantalla","Resolución 3D (reinicia)","Relación de aspecto","Filtro anisotrópico","Vibración (HD Rumble)"};
    if(screen()==ExtraScreen::saves){static const char* labels[]={"Importar .gci","Volver"};return labels[row];}
    if(screen()==ExtraScreen::imports)return row<imports_.size()?imports_[row].substr(0,40):"Volver";
    if(screen()==ExtraScreen::confirm_import)return row==0?"Cancelar":"Importar y salir";
    if(screen()==ExtraScreen::main)return restart_pending()?main_restart[row]:main_normal[row];
    return video[row];
}
// "›" marks an entry that opens a screen; "" a plain action; anything else is a value A or the
// cruceta changes.
std::string ExtraMenu::value(unsigned row)const{
    const auto& o=extra_options();
    auto yes=[](bool v){return std::string(v?"Sí":"No");};
    if(screen()==ExtraScreen::main)return row==5?"":row==4?(o.spanish?"Español":"English"):"›";
    if(screen()==ExtraScreen::controls)return row==0?yes(o.invert_cam_x):row==1?yes(o.invert_cam_y):"";
    if(screen()==ExtraScreen::cheats){
        if(row==3)return "";
        const unsigned v=row==0?o.hp_mult:row==1?o.exp_mult:o.gold_mult;
        if(row==0&&v==0)return "Infinita";
        return v==1?"Normal":"x"+std::to_string(v);
    }
    if(screen()==ExtraScreen::saves)return row==0?"›":"";
    if(screen()==ExtraScreen::imports||screen()==ExtraScreen::confirm_import)return "";
    if(screen()==ExtraScreen::video){
        if(row==0)return !o.show_fps?"No":o.show_stats?"FPS + CPU/GPU/RAM":"FPS";
        if(row==1)return std::to_string(o.internal_scale)+"x ("+std::to_string(640*o.internal_scale)+"×"+std::to_string(480*o.internal_scale)+")";
        if(row==2)return o.widescreen?"16:9":"4:3";
        if(row==3)return o.anisotropy==1?"No":std::to_string(o.anisotropy)+"x";
        return yes(o.rumble);
    }
    return "";
}
std::string ExtraMenu::help(unsigned row)const{
    switch(screen()){
    case ExtraScreen::main:{
        static const char* t[]={"Resolución 3D, FSR 1 activo, aspecto, anisotropía y vibración.",
            "Cámara invertida y mapa de controles Switch › GameCube.",
            "Importación de partidas .gci.",
            "Vida, experiencia y oro. Se guardan con tus ajustes.",
            "Español o inglés. Reinicia automáticamente al cerrar el menú.",
            "Cierra el menú (reinicia automáticamente si hay cambios pendientes)."};
        return row<6?t[row]:"";}
    case ExtraScreen::controls:{
        static const char* t[]={"Invierte el giro horizontal del stick derecho (C-Stick).",
            "Invierte el eje vertical del stick derecho (C-Stick).",
            "Vuelve al menú principal."};
        return row<3?t[row]:"";}
    case ExtraScreen::video:{
        static const char* t[]={"FPS en la esquina superior izquierda; con CPU/GPU/RAM añade el uso de cada núcleo, la GPU y la memoria.",
            "Resolución interna 3D con FSR 1 activo. Reinicia automáticamente al cerrar.",
            "4:3 es el formato original; 16:9 estira la imagen.",
            "Texturas más nítidas en suelos y paredes vistos en ángulo.",
            "Vibración HD de los controles."};
        return row<5?t[row]:"";}
    case ExtraScreen::saves:{
        static const char* t[]={"Coloca la partida en /switch/lostkingdoms2/imports/.","Vuelve al menú anterior."};
        return row<2?t[row]:"";}
    case ExtraScreen::cheats:{
        static const char* t[]={"Divide el daño recibido. Infinita: no pierdes vida.","Multiplica la experiencia que ganas.","Multiplica el oro que ganas.","Vuelve al menú anterior."};
        return row<4?t[row]:"";}
    case ExtraScreen::imports: return "Elige la partida que quieres importar.";
    case ExtraScreen::confirm_import: return "Se hará una copia de tu partida actual antes de importar.";
    default: return "";
    }
}
}
