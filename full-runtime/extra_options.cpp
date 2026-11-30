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
        else if(!std::strcmp(key,"fast_start")&&value<=1)next.fast_start=value;
        else if(!std::strcmp(key,"quality")&&value<=3)next.quality=value;
        else if(!std::strcmp(key,"output_height")&&(value==720||value==1080))next.output_height=value;
        else if(!std::strcmp(key,"gpu_frames")&&(value==1||value==2))next.gpu_frames=value;
        else if(!std::strcmp(key,"widescreen")&&value<=1)next.widescreen=value;
        else if(!std::strcmp(key,"rumble")&&value<=1)next.rumble=value;
        else if(!std::strcmp(key,"gpu_boost")&&value<=1)next.gpu_boost=value;
        else if(!std::strcmp(key,"spanish")&&value<=1)next.spanish=value;
        else if(!std::strcmp(key,"show_stats")&&value<=1)next.show_stats=value;
        else if(!std::strcmp(key,"internal_scale")&&value>=1&&value<=3)next.internal_scale=value;
        else if(!std::strcmp(key,"ubershader")&&value<=1)next.ubershader=value!=0;
        else if(!std::strcmp(key,"anisotropy")&&(value==1||value==2||value==4||value==8||value==16))next.anisotropy=value;
        else if(!std::strcmp(key,"hp_mult")&&(value==0||value==1||value==2||value==3||value==5))next.hp_mult=value;
        else if(!std::strcmp(key,"exp_mult")&&(value==1||value==2||value==3||value==5))next.exp_mult=value;
        else if(!std::strcmp(key,"gold_mult")&&(value==1||value==2||value==3||value==5))next.gold_mult=value;
    }
    const bool good=!std::ferror(f);std::fclose(f);
    if(good){options=next;fb_present_quality=int(next.quality);fb_present_widescreen=int(next.widescreen);}return good;
}
bool save_extra_options(const char* path){
    const std::string temporary=std::string(path)+".tmp";
    FILE* f=std::fopen(temporary.c_str(),"w");if(!f)return false;
    const auto& o=options;
    bool good=std::fprintf(f,"show_fps=%u\nfast_start=%u\nfps_limit=%u\nquality=%u\noutput_height=%u\ngpu_frames=%u\nwidescreen=%u\nrumble=%u\nhp_mult=%u\nexp_mult=%u\ngold_mult=%u\ngpu_boost=%u\nspanish=%u\nshow_stats=%u\nanisotropy=%u\ninternal_scale=%u\nubershader=%u\n",
        unsigned(o.show_fps),unsigned(o.fast_start),o.fps_limit,o.quality,o.output_height,o.gpu_frames,unsigned(o.widescreen),unsigned(o.rumble),
        o.hp_mult,o.exp_mult,o.gold_mult,unsigned(o.gpu_boost),unsigned(o.spanish),unsigned(o.show_stats),o.anisotropy,o.internal_scale,unsigned(o.ubershader))>0;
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
bool ExtraMenu::input(unsigned p){
    if(p&extra_toggle){if(open())stack_.resize(1);else stack_.push_back(ExtraScreen::main);return false;}
    if(!open())return false;
    if(p&extra_back){stack_.pop_back();return false;}
    auto& row=focus_[unsigned(screen())];
    if(p&extra_up)row=(row+rows()-1)%rows();
    if(p&extra_down)row=(row+1)%rows();
    if(!(p&(extra_left|extra_right|extra_accept)))return false;
    if(screen()==ExtraScreen::main){
        if(row==3){extra_options().spanish=!extra_options().spanish;return true;}
        if(p&extra_accept){if(row==4)stack_.pop_back();else stack_.push_back(row==0?ExtraScreen::video:row==1?ExtraScreen::saves:ExtraScreen::cheats);}
        return false;
    }
    if(screen()==ExtraScreen::saves){
        if(row==0){extra_options().fast_start=!extra_options().fast_start;return true;}
        if(p&extra_accept){if(row==2)stack_.pop_back();else{stack_.push_back(ExtraScreen::imports);action_=ExtraAction::refresh_imports;}}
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
        if(row==0)o.show_fps=!o.show_fps;
        if(row==1){o.quality=(o.quality+((p&extra_left)?3:1))%4;fb_present_quality=int(o.quality);}
        if(row==2)o.output_height=o.output_height==720?1080:720;
        if(row==3)o.gpu_frames=o.gpu_frames==1?2:1;
        if(row==4){o.widescreen=!o.widescreen;fb_present_widescreen=int(o.widescreen);}
        if(row==5)o.rumble=!o.rumble;
        if(row==6)o.gpu_boost=!o.gpu_boost;
        if(row==7)o.show_stats=!o.show_stats;
        if(row==10)o.ubershader=!o.ubershader;
        if(row==9)o.internal_scale=(p&extra_left)?(o.internal_scale+1)%3+1:o.internal_scale%3+1;
        if(row==8){static const unsigned steps[]={1,2,4,8,16};unsigned i=0;while(i<5&&steps[i]!=o.anisotropy)++i;if(i==5)i=2;o.anisotropy=steps[(i+((p&extra_left)?4:1))%5];}
    }
    return true;
}
std::string ExtraMenu::title()const{
    switch(screen()){
    case ExtraScreen::video: return "Video y rendimiento";
    case ExtraScreen::saves: return "Partidas";
    case ExtraScreen::imports: return "Importar .gci";
    case ExtraScreen::confirm_import: return "Confirmar importación";
    case ExtraScreen::cheats: return "Trucos";
    default: return "Extra";
    }
}
std::string ExtraMenu::label(unsigned row)const{
    static const char* main[]={"Video y rendimiento","Partidas","Trucos","Idioma (al reiniciar)","Volver al juego"};
    if(screen()==ExtraScreen::cheats){static const char* labels[]={"Vida (menos daño)","Experiencia","Oro","Volver"};return labels[row];}
    static const char* video[]={"Mostrar FPS","Calidad de imagen","Resolución de salida","Cola GPU (cuadros)","Relación de aspecto","Vibración (HD Rumble)","Reloj GPU (batería)","Uso CPU/GPU/RAM","Filtro anisotrópico","Resolución interna (al reiniciar)","Shaders (al reiniciar)"};
    if(screen()==ExtraScreen::saves){static const char* labels[]={"Arranque rápido","Importar .gci","Volver"};return labels[row];}
    if(screen()==ExtraScreen::imports)return row<imports_.size()?imports_[row].substr(0,40):"Volver";
    if(screen()==ExtraScreen::confirm_import)return row==0?"Cancelar":"Importar y salir";
    return screen()==ExtraScreen::main?main[row]:video[row];
}
// "›" marks an entry that opens a screen; "" a plain action; anything else is a value A or the
// cruceta changes.
std::string ExtraMenu::value(unsigned row)const{
    const auto& o=extra_options();
    auto yes=[](bool v){return std::string(v?"Sí":"No");};
    if(screen()==ExtraScreen::main)return row==4?"":row==3?(o.spanish?"Español":"English"):"›";
    if(screen()==ExtraScreen::cheats){
        if(row==3)return "";
        const unsigned v=row==0?o.hp_mult:row==1?o.exp_mult:o.gold_mult;
        if(row==0&&v==0)return "Infinita";
        return v==1?"Normal":"x"+std::to_string(v);
    }
    if(screen()==ExtraScreen::saves)return row==0?yes(o.fast_start):row==1?"›":"";
    if(screen()==ExtraScreen::imports||screen()==ExtraScreen::confirm_import)return "";
    if(screen()==ExtraScreen::video){
        if(row==0)return yes(o.show_fps);
        if(row==1)return o.quality==3?"FSR 1":o.quality==2?"Realce":o.quality?"Suave":"Nítida";
        if(row==2)return std::to_string(o.output_height)+"p";
        if(row==3)return std::to_string(o.gpu_frames);
        if(row==4)return o.widescreen?"16:9":"4:3";
        if(row==5)return yes(o.rumble);
        if(row==6)return o.gpu_boost?"768 MHz":"Normal";
        if(row==7)return yes(o.show_stats);
        if(row==8)return o.anisotropy==1?"No":std::to_string(o.anisotropy)+"x";
        if(row==10)return o.ubershader?"Ubershader":"Normal";
        return std::to_string(o.internal_scale)+"x ("+std::to_string(640*o.internal_scale)+"×"+std::to_string(480*o.internal_scale)+")";
    }
    return "";
}
std::string ExtraMenu::help(unsigned row)const{
    switch(screen()){
    case ExtraScreen::main:{
        static const char* t[]={"Resolución, calidad de imagen, FPS y medidores de rendimiento.","Arranque rápido e importación de partidas .gci.",
            "Vida, experiencia y oro. Se guardan con tus ajustes.","Español o inglés. Se aplica la próxima vez que abras el juego.","Cierra este menú y vuelve al juego."};
        return row<5?t[row]:"";}
    case ExtraScreen::video:{
        static const char* t[]={"Muestra los FPS en la esquina superior izquierda.",
            "Escalado de la imagen: Nítida, Suave, Realce o FSR 1.","720p o 1080p. 1080p puede bajar los FPS en zonas pesadas.",
            "1 = menos retraso. 2 = más fluido si la GPU va cargada (resolución 2x/3x).","4:3 es el formato original; 16:9 estira la imagen.",
            "Vibración HD de los controles.","768 MHz da más margen a la GPU y gasta más batería.",
            "Muestra bajo los FPS el uso de cada núcleo, de la GPU y de la memoria.","Texturas más nítidas en suelos y paredes vistos en ángulo.","Dibuja el 3D a 2x o 3x: más nítido, más carga de GPU. Al reiniciar.",
            "Ubershader: sin tirones por compilar shaders, algo más de carga de GPU. Al reiniciar."};
        return row<11?t[row]:"";}
    case ExtraScreen::saves:{
        static const char* t[]={"Pulsa START en las intros por ti. No es un estado guardado.","Coloca la partida en /switch/lostkingdoms2/imports/.","Vuelve al menú anterior."};
        return row<3?t[row]:"";}
    case ExtraScreen::cheats:{
        static const char* t[]={"Divide el daño recibido. Infinita: no pierdes vida.","Multiplica la experiencia que ganas.","Multiplica el oro que ganas.","Vuelve al menú anterior."};
        return row<4?t[row]:"";}
    case ExtraScreen::imports: return "Elige la partida que quieres importar.";
    case ExtraScreen::confirm_import: return "Se hará una copia de tu partida actual antes de importar.";
    default: return "";
    }
}
}
