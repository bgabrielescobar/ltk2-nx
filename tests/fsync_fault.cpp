#include <cerrno>
extern "C" int __real_fsync(int);
int fb_test_fsync_calls=0,fb_test_fsync_fail_at=0;
extern "C" int __wrap_fsync(int fd){
    if(++fb_test_fsync_calls==fb_test_fsync_fail_at){errno=EIO;return -1;}
    return __real_fsync(fd);
}
