#include "file_replace.hpp"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>
extern int fb_test_rename_calls,fb_test_rename_fail_from,fb_test_rename_fail_to;
extern int fb_test_fsync_calls,fb_test_fsync_fail_at;
namespace fs=std::filesystem;
static void write(const fs::path& p,const char* value){std::ofstream f(p,std::ios::binary);f<<value;assert(f.good());}
static std::string read(const fs::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
struct Interrupted{};
int main(){
    char pattern[]="/tmp/fb-replace-XXXXXX";const char* created=mkdtemp(pattern);assert(created);const fs::path root(created);
    auto prepare=[&]{
        fb_test_rename_calls=fb_test_rename_fail_from=fb_test_rename_fail_to=0;
        fb_test_fsync_calls=fb_test_fsync_fail_at=0;
        fs::remove_all(root);fs::create_directories(root);
        write(root/"save.gci","OLD COMPLETE SAVE");write(root/"save.tmp","NEW COMPLETE SAVE");
    };
    const auto target=(root/"save.gci").string(),temporary=(root/"save.tmp").string(),previous=target+".fb-previous";
    auto good=[](const char*){return 0;};unsigned cases=0;
    prepare();auto r=fb::replace_synced_file(temporary,target,good);
    assert(r.installed&&r.durable&&!r.error&&read(target)=="NEW COMPLETE SAVE"&&!fs::exists(previous));++cases;
    prepare();r=fb::replace_synced_file(temporary,target,[](const char*){return EIO;});
    assert(!r.installed&&!r.durable&&read(target)=="OLD COMPLETE SAVE"&&read(temporary)=="NEW COMPLETE SAVE");++cases;
    prepare();fb_test_rename_fail_from=fb_test_rename_fail_to=3;r=fb::replace_synced_file(temporary,target,good);
    assert(!r.installed&&read(target)=="OLD COMPLETE SAVE"&&!fs::exists(previous));++cases;
    prepare();fb_test_rename_fail_from=3;fb_test_rename_fail_to=4;r=fb::replace_synced_file(temporary,target,good);
    assert(!r.installed&&r.retained_backup==previous&&!fs::exists(target)&&read(previous)=="OLD COMPLETE SAVE");
    fb_test_rename_fail_from=0;assert(!fb::recover_folder_replacements(root.string(),good));
    assert(read(target)=="OLD COMPLETE SAVE"&&!fs::exists(previous));++cases;
    prepare();r=fb::replace_synced_file(temporary,target,[&](const char*){return fs::exists(target)&&read(target)=="NEW COMPLETE SAVE"?EIO:0;});
    assert(r.installed&&!r.durable&&read(target)=="NEW COMPLETE SAVE"&&read(previous)=="OLD COMPLETE SAVE");
    assert(fb::recover_file_replacement(target,[](const char*){return EIO;})==EIO&&fs::exists(previous));
    assert(!fb::recover_file_replacement(target,good)&&!fs::exists(previous)&&read(target)=="NEW COMPLETE SAVE");++cases;
    prepare();try{fb::replace_synced_file(temporary,target,[](const char*)->int{throw Interrupted{};});assert(false);}catch(const Interrupted&){}
    assert(!fs::exists(target)&&read(previous)=="OLD COMPLETE SAVE");
    assert(!fb::recover_folder_replacements(root.string(),good)&&read(target)=="OLD COMPLETE SAVE");++cases;
    prepare();try{fb::replace_synced_file(temporary,target,[&](const char*)->int{if(fs::exists(target))throw Interrupted{};return 0;});assert(false);}catch(const Interrupted&){}
    assert(read(target)=="NEW COMPLETE SAVE"&&read(previous)=="OLD COMPLETE SAVE");
    assert(!fb::recover_folder_replacements(root.string(),good)&&read(target)=="NEW COMPLETE SAVE"&&!fs::exists(previous));++cases;
    prepare();fs::remove(target);fs::create_directory(target);r=fb::replace_synced_file(temporary,target,good);
    assert(!r.installed&&r.error==EISDIR&&fs::is_directory(target)&&fs::exists(temporary));++cases;
    prepare();fs::remove(temporary);r=fb::replace_synced_file(temporary,target,good);
    assert(!r.installed&&r.error==ENOENT&&read(target)=="OLD COMPLETE SAVE");++cases;
    prepare();fs::create_directory(root/"other");r=fb::replace_synced_file(temporary,(root/"other/save").string(),good);
    assert(!r.installed&&r.error==EXDEV&&read(target)=="OLD COMPLETE SAVE");++cases;
    prepare();assert(!fb::copy_file_synced(target,(root/"backup").string())&&read(root/"backup")=="OLD COMPLETE SAVE"&&fb_test_fsync_calls==1);
    assert(fb::copy_file_synced(temporary,(root/"backup").string())==EEXIST&&read(root/"backup")=="OLD COMPLETE SAVE");++cases;
    prepare();fb_test_fsync_fail_at=1;
    assert(fb::copy_file_synced(target,(root/"backup").string())==EIO&&!fs::exists(root/"backup")&&read(target)=="OLD COMPLETE SAVE");++cases;
    fs::remove_all(root);
    std::printf("PASS file replacement: %u real-filesystem cases with no-replace rename; parking/install/commit faults, interrupted-process recovery, durable flags, synced backups; not a physical SD power-loss test\n",cases);
}
