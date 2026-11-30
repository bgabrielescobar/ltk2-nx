// Contract fixture: FS rename fails when the destination exists.
// Link only host tests/diagnostics with --wrap=rename; never in a release NRO.
#include <cerrno>
#include <sys/stat.h>
extern "C" int __real_rename(const char*,const char*);
int fb_test_rename_calls=0,fb_test_rename_fail_from=0,fb_test_rename_fail_to=0;
extern "C" int __wrap_rename(const char* source,const char* target){
    ++fb_test_rename_calls;
    if(fb_test_rename_fail_from&&fb_test_rename_calls>=fb_test_rename_fail_from&&fb_test_rename_calls<=fb_test_rename_fail_to){errno=EIO;return -1;}
    struct stat s{};
    if(lstat(target,&s)==0){errno=EEXIST;return -1;}
    return __real_rename(source,target);
}
