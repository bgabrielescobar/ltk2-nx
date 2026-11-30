// SPDX-License-Identifier: MIT
#include "log_archive.hpp"
#include <cerrno>
#include <sys/stat.h>
namespace fb {
LogArchive archive_runtime_log(const char* current,const char* folder,
    std::uint64_t stamp,const FileCommit& commit){
    struct stat info{};
    if(lstat(current,&info)!=0)return {{},errno==ENOENT?0:errno};
    if(!S_ISREG(info.st_mode))return {{},EINVAL};
    if(mkdir(folder,0777)!=0&&errno!=EEXIST)return {{},errno};
    if(lstat(folder,&info)!=0)return {{},errno};
    if(!S_ISDIR(info.st_mode))return {{},ENOTDIR};
    for(unsigned attempt=0;attempt<128;++attempt){
        auto path=std::string(folder)+"/runtime-"+std::to_string(stamp)+"-"+std::to_string(attempt)+".log";
        const int error=copy_file_synced(current,path.c_str());
        if(error==EEXIST)continue;
        if(error)return {{},error};
        return {path,commit(folder)};
    }
    return {{},EEXIST};
}
}
