#include "log_archive.hpp"
#include <cassert>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>
namespace fs=std::filesystem;
static std::string read(const fs::path& p){std::ifstream f(p);return {std::istreambuf_iterator<char>(f),{}};}
int main(){
    char root[]="/tmp/fb-log-archive-XXXXXX";assert(mkdtemp(root));
    const auto current=fs::path(root)/"runtime.log",folder=fs::path(root)/"logs";
    auto commit=[](const char*){return 0;};
    auto missing=fb::archive_runtime_log(current.c_str(),folder.c_str(),1,commit);
    assert(!missing.error&&missing.path.empty()&&!fs::exists(folder));
    {std::ofstream f(current);f<<"original diagnostic\n";}
    auto first=fb::archive_runtime_log(current.c_str(),folder.c_str(),1,commit);
    assert(!first.error&&read(first.path)==read(current));
    {std::ofstream f(current);f<<"next session\n";}
    auto second=fb::archive_runtime_log(current.c_str(),folder.c_str(),1,commit);
    assert(!second.error&&second.path!=first.path&&read(first.path)=="original diagnostic\n"&&read(second.path)==read(current));
    auto uncommitted=fb::archive_runtime_log(current.c_str(),folder.c_str(),2,[](const char*){return EIO;});
    assert(uncommitted.error==EIO&&!uncommitted.path.empty()&&read(current)=="next session\n");
    auto bad_folder=fb::archive_runtime_log(current.c_str(),current.c_str(),3,commit);
    assert(bad_folder.error==ENOTDIR&&read(current)=="next session\n");
    auto link=fs::path(root)/"link.log";fs::create_symlink(current,link);
    auto bad_source=fb::archive_runtime_log(link.c_str(),folder.c_str(),3,commit);
    assert(bad_source.error==EINVAL&&read(current)=="next session\n");
    fs::remove_all(root); // Exact private mkdtemp directory created above.
    std::cout<<"PASS log archive: missing, copy, collision, commit failure, folder type, symlink; source retained\n";
}
