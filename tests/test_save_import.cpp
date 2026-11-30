#include "save_import.hpp"
#include <starlet/card/format.hpp>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>
static std::vector<unsigned char> gci(unsigned char value,const char* game="GYFE"){
    starlet::card::File file;file.entry.set_owner(game,"A4");file.entry.set_name("Yu_Gi_Oh_FK");
    file.entry.bytes[0x38]=0;file.entry.bytes[0x39]=3;file.data.assign(3*8192,value);
    return starlet::card::write_gci(file);
}
static void write(const std::filesystem::path& path,const std::vector<unsigned char>& bytes){std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());assert(f.good());}
static std::vector<unsigned char> read(const std::filesystem::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};}
int main(int argc,char** argv){
    char pattern[]="/tmp/fb-save-import-XXXXXX";char* directory=mkdtemp(pattern);assert(directory);
    const std::filesystem::path root(directory),imports=root/"imports",card=root/"card",backups=root/"backups";
    std::filesystem::create_directories(imports);std::filesystem::create_directories(card);
    const auto old=gci(42),next=gci(73);
    write(imports/"good.gci",next);write(imports/"wrong-region.gci",gci(1,"GYFP"));write(imports/"broken.gci",{1,2,3});
    auto list=fb::list_save_imports(imports.string());assert(list.size()==1&&list[0].label=="good.gci");
    const auto target=card/"A4-GYFE-Yu_Gi_Oh_FK.gci";write(target,old);
    auto result=fb::import_save(list[0].path,card.string(),backups.string(),[](const char*){return 0;});
    assert(result.installed&&result.durable&&read(target)==next&&read(result.backup)==old);
    result=fb::import_save((imports/"wrong-region.gci").string(),card.string(),backups.string(),[](const char*){return 0;});
    assert(!result.installed&&read(target)==next);
    write(target,old);
    result=fb::import_save(list[0].path,card.string(),backups.string(),[](const char*){return 5;});
    assert(!result.installed&&!result.durable&&read(target)==old);
    result=fb::import_save(list[0].path,card.string(),backups.string(),[&](const char* folder){return std::filesystem::path(folder)==card&&std::filesystem::exists(target)&&read(target)==next?5:0;});
    assert(result.installed&&!result.durable&&read(result.backup)==old);
    if(argc>1){
        result=fb::import_save(argv[1],(root/"real-card").string(),(root/"real-backups").string(),[](const char*){return 0;});
        assert(result.installed&&result.durable&&read(root/"real-card/A4-GYFE-Yu_Gi_Oh_FK.gci")==read(argv[1]));
        puts("PASS actual original-game starter GCI imported byte-for-byte");
    }
    std::filesystem::remove_all(root);
    puts("PASS GCI import: correct owner/size, invalid region rejected, prior save backed up, commit failures never reported as durable");
}
