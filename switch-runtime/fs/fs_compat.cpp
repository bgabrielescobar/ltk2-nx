// SPDX-License-Identifier: MIT
#include "fs_compat.h"
#include "file_replace.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <fcntl.h>
#endif

ssize_t fb_switch_pread(int fd, void* destination, size_t size, off_t offset) {
    static_assert(sizeof(off_t)>=8,"Disc offsets require64bit off_t");
    static std::mutex positioning;
    std::lock_guard<std::mutex> lock(positioning);
    if(offset<0 || size>static_cast<size_t>(std::numeric_limits<ssize_t>::max())) { errno=EINVAL;return -1; }
    off_t saved=lseek(fd,0,SEEK_CUR);
    if(saved<0)return -1;
    if(lseek(fd,offset,SEEK_SET)<0)return -1;
    ssize_t result=read(fd,destination,size);
    int error=errno;
    if(lseek(fd,saved,SEEK_SET)<0)return -1;
    errno=error;
    return result;
}

std::int64_t fb_switch_utc_offset(std::time_t now) {
#ifdef __SWITCH__
    Result rc=timeInitialize();
    if(R_FAILED(rc))throw std::runtime_error("Cannot initialize Switch time service");
    TimeCalendarTime calendar{};
    TimeCalendarAdditionalInfo extra{};
    rc=timeToCalendarTimeWithMyRule(static_cast<u64>(now),&calendar,&extra);
    timeExit();
    if(R_FAILED(rc))throw std::runtime_error("Cannot resolve Switch timezone offset");
    return extra.offset;
#else
    std::tm local{};
    if(!localtime_r(&now,&local))throw std::runtime_error("Cannot resolve host timezone");
    return local.tm_gmtoff;
#endif
}

int fb_switch_commit_folder(const char* folder) {
#ifdef __SWITCH__
    FsFileSystem* device=nullptr;
    char translated[FS_MAX_PATH];
    if(fsdevTranslatePath(folder,&device,translated)<0 || !device)return errno?errno:EIO;
    Result rc=fsFsCommit(device);
    if(R_FAILED(rc)) { std::fprintf(stderr,"Filesystem commit failed: %08x (%s)\n",rc,folder);return EIO; }
    return 0;
#else
    int fd=open(folder,O_RDONLY|O_DIRECTORY);
    if(fd<0)return errno;
    int result=fsync(fd),error=errno;
    if(close(fd)<0 && !result){result=-1;error=errno;}
    return result?error:0;
#endif
}

int fb_switch_replace_file(const char* temporary,const char* target){
    const auto result=fb::replace_synced_file(temporary,target,fb_switch_commit_folder);
    std::fprintf(stderr,"SAVE_FILE installed=%d durable=%d error=%d target=%s retained=%s\n",
        result.installed,result.durable,result.error,target,result.retained_backup.c_str());
    return result.installed&&result.durable?0:result.error?result.error:EIO;
}
int fb_switch_recover_file(const char* target){return fb::recover_file_replacement(target,fb_switch_commit_folder);}
int fb_switch_recover_folder(const char* folder){return fb::recover_folder_replacements(folder,fb_switch_commit_folder);}
