#include "save_import.hpp"
#include "file_replace.hpp"
#include <starlet/card/format.hpp>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>
namespace fb {
namespace {
bool read_save(const std::string& path,std::vector<unsigned char>& bytes,std::string& entry_name){
    std::error_code error;const auto size=std::filesystem::file_size(path,error);
    if(error||size<64||size>2*1024*1024)return false;
    bytes.resize(size);std::ifstream stream(path,std::ios::binary);
    if(!stream.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))return false;
    auto gci=starlet::card::read_gci(bytes.data(),bytes.size());
    if(!gci||gci->entry.game()!="GR2E"||gci->entry.company()!="52")return false;
    const auto name=gci->entry.name();
    if(name.empty()||name.find('/')!=std::string::npos||name.find('\\')!=std::string::npos||name.find("..")!=std::string::npos)return false;
    entry_name=name;
    return true;
}
bool write_file(const std::string& path,const std::vector<unsigned char>& bytes){
    FILE* file=std::fopen(path.c_str(),"wb");if(!file)return false;
    bool good=std::fwrite(bytes.data(),1,bytes.size(),file)==bytes.size();
    if(std::fflush(file)!=0||fsync(fileno(file))!=0)good=false;
    if(std::fclose(file)!=0)good=false;
    return good;
}
}
std::vector<SaveCandidate> list_save_imports(const std::string& directory){
    std::vector<SaveCandidate> result;std::error_code error;
    std::filesystem::directory_iterator end,it(directory,error);
    for(;!error&&it!=end;it.increment(error)){
        if(!it->is_regular_file(error)||error)continue;
        auto extension=it->path().extension().string();
        std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return char(std::tolower(c));});
        if(extension!=".gci")continue;
        std::vector<unsigned char> bytes;std::string name;
        if(!read_save(it->path().string(),bytes,name))continue;
        result.push_back({it->path().string(),it->path().filename().string()});
    }
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.label<b.label;});return result;
}
SaveImportResult import_save(const std::string& source,const std::string& card_directory,const std::string& backup_directory,const std::function<int(const char*)>& commit){
    SaveImportResult result;std::vector<unsigned char> bytes;std::string entry_name;
    if(!read_save(source,bytes,entry_name)){result.message="GCI invalido o de otra region/juego (se espera GR2E/52).";return result;}
    namespace fs=std::filesystem;std::error_code error;
    fs::create_directories(card_directory,error);if(error){result.message="No se pudo abrir la carpeta de partidas.";return result;}
    const auto target=fs::path(card_directory)/("52-GR2E-"+entry_name+".gci");
    if(recover_file_replacement(target.string(),commit)!=0){result.message="No se pudo recuperar la partida anterior. Se conserva la copia.";return result;}
    const bool exists=fs::exists(target,error);
    if(error){result.message="No se pudo comprobar la partida actual.";return result;}
    if(exists){
        fs::create_directories(backup_directory,error);if(error){result.message="No se pudo preparar la copia de seguridad.";return result;}
        const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
        const auto backup=fs::path(backup_directory)/("before-import-"+std::to_string(stamp)+".gci");
        if(copy_file_synced(target.string(),backup.string())!=0||commit(backup_directory.c_str())!=0){result.message="No se pudo confirmar la copia anterior. Importacion cancelada.";return result;}
        result.backup=backup.string();
    }
    const auto temporary=target.string()+".importing";
    if(!write_file(temporary,bytes)){std::remove(temporary.c_str());result.message="No se pudo preparar el GCI.";return result;}
    const auto replaced=replace_synced_file(temporary,target.string(),commit);
    result.installed=replaced.installed;result.durable=replaced.durable;
    if(!result.installed){std::remove(temporary.c_str());result.message="No se pudo instalar el GCI. Se conserva la partida anterior.";return result;}
    result.message=result.durable?"Partida importada. Reinicia y carga desde Memory Card.":"Partida copiada, pero no se pudo confirmar la escritura SD. Conserva el backup.";
    return result;
}
}
