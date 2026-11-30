#include "file_replace.hpp"
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
namespace fb {
namespace {
constexpr const char* suffix=".fb-previous";
int regular(const std::string& path,bool& exists){
    struct stat st{};exists=false;
    if(lstat(path.c_str(),&st)!=0)return errno==ENOENT?0:errno;
    if(!S_ISREG(st.st_mode))return S_ISDIR(st.st_mode)?EISDIR:EINVAL;
    exists=true;return 0;
}
std::string parent(const std::string& path){auto p=std::filesystem::path(path).parent_path();return p.empty()?".":p.lexically_normal().string();}
int committed(const std::string& folder,const FileCommit& commit){const int rc=commit(folder.c_str());return rc<0?EIO:rc;}
}
int recover_file_replacement(const std::string& target,const FileCommit& commit){
    const std::string previous=target+suffix;bool exists=false;
    if(const int error=regular(previous,exists))return error;
    if(!exists)return 0;
    if(const int error=regular(target,exists))return error;
    const auto folder=parent(target);
    if(!exists){
        if(std::rename(previous.c_str(),target.c_str())!=0)return errno;
        const int error=committed(folder,commit);
        std::fprintf(stderr,"FILE_REPLACE recovery=restored error=%d target=%s\n",error,target.c_str());
        return error;
    }
    // Both files exist: the new target was installed. Make its directory entry
    // durable before deleting the old payload. If commit fails, keep both.
    if(const int error=committed(folder,commit))return error;
    if(std::remove(previous.c_str())!=0)return errno;
    return committed(folder,commit);
}
int recover_folder_replacements(const std::string& folder,const FileCommit& commit){
    std::error_code error;std::filesystem::directory_iterator end,it(folder,error);
    if(error)return error==std::errc::no_such_file_or_directory?0:error.value();
    for(;it!=end;it.increment(error)){
        if(error)return error.value();
        const auto name=it->path().filename().string();
        const std::string ending=suffix;
        if(name.size()<=ending.size()||name.compare(name.size()-ending.size(),ending.size(),ending))continue;
        const auto target=it->path().parent_path() / name.substr(0,name.size()-ending.size());
        if(const int result=recover_file_replacement(target.string(),commit))return result;
    }
    return error?error.value():0;
}
FileReplaceResult replace_synced_file(const std::string& temporary,const std::string& target,const FileCommit& commit){
    FileReplaceResult result;
    if(temporary==target||temporary.empty()||target.empty()){result.error=EINVAL;return result;}
    if(parent(temporary)!=parent(target)){result.error=EXDEV;return result;}
    if((result.error=recover_file_replacement(target,commit)))return result;
    bool exists=false;
    if((result.error=regular(temporary,exists)))return result;
    if(!exists){result.error=ENOENT;return result;}
    if((result.error=regular(target,exists)))return result;
    const auto folder=parent(target);
    if(std::rename(temporary.c_str(),target.c_str())==0){
        result.installed=true;result.error=committed(folder,commit);result.durable=!result.error;return result;
    }
    result.error=errno;
    if(result.error!=EEXIST)return result;
    // Horizon-style rename cannot replace an existing entry. Never delete it
    // first: park it in the same folder, commit, then install and commit new data.
    const std::string previous=target+suffix;
    if((result.error=regular(target,exists)))return result;
    if(!exists){result.error=ENOENT;return result;}
    if(std::rename(target.c_str(),previous.c_str())!=0){result.error=errno;return result;}
    result.retained_backup=previous;
    const auto rollback=[&]{
        if(std::rename(previous.c_str(),target.c_str())==0){result.retained_backup.clear();committed(folder,commit);}
    };
    if((result.error=committed(folder,commit))){rollback();return result;}
    if(std::rename(temporary.c_str(),target.c_str())!=0){result.error=errno;rollback();return result;}
    result.installed=true;
    if((result.error=committed(folder,commit)))return result;
    result.durable=true;
    if(std::remove(previous.c_str())==0){
        result.retained_backup.clear();
        if(const int error=committed(folder,commit))std::fprintf(stderr,"FILE_REPLACE cleanup_commit=%d target=%s primary_durable=1\n",error,target.c_str());
    }
    return result;
}
int copy_file_synced(const std::string& source,const std::string& target){
    const int input=open(source.c_str(),O_RDONLY);if(input<0)return errno;
    const int output=open(target.c_str(),O_WRONLY|O_CREAT|O_EXCL,0644);
    if(output<0){const int error=errno;close(input);return error;}
    int error=0;char buffer[16384];
    for(;;){
        ssize_t got=read(input,buffer,sizeof buffer);
        if(got<0&&errno==EINTR)continue;
        if(got<0){error=errno;break;}if(!got)break;
        for(ssize_t at=0;at<got;){const ssize_t written=write(output,buffer+at,size_t(got-at));
            if(written<0&&errno==EINTR)continue;
            if(written<=0){error=written<0?errno:EIO;break;}at+=written;
        }
        if(error)break;
    }
    if(!error&&fsync(output)!=0)error=errno;
    if(close(output)!=0&&!error)error=errno;
    if(close(input)!=0&&!error)error=errno;
    if(error)std::remove(target.c_str());
    return error;
}
}
