// SPDX-License-Identifier: MIT
#include "fs_compat.h"
#include <array>
#include <cassert>
#include <fcntl.h>
#include <thread>
#include <unistd.h>
#include <vector>
int main(int argc,char**argv) {
 assert(argc==2);
 int fd=open(argv[1],O_RDWR|O_CREAT|O_EXCL,0600);assert(fd>=0);
 std::array<unsigned char,4096> data{};
 for(unsigned i=0;i<data.size();++i)data[i]=i*17u+3;
 assert(write(fd,data.data(),data.size())==ssize_t(data.size()));
 assert(lseek(fd,777,SEEK_SET)==777);
 std::vector<std::thread> threads;
 for(unsigned thread=0;thread<8;++thread)threads.emplace_back([&,thread]{
   for(unsigned i=0;i<100;++i){unsigned offset=(i*71+thread*41)%4000;std::array<unsigned char,64>b{};
    assert(fb_switch_pread(fd,b.data(),b.size(),offset)==64);
    for(unsigned k=0;k<64;++k)assert(b[k]==data[offset+k]);
   }
 });
 for(auto&t:threads)t.join();
 assert(lseek(fd,0,SEEK_CUR)==777);
 unsigned char byte=0;assert(fb_switch_pread(fd,&byte,1,4096)==0);
 assert(fb_switch_pread(fd,&byte,1,-1)==-1);
 assert(fb_switch_pread(-1,&byte,1,0)==-1);
 assert(close(fd)==0);assert(unlink(argv[1])==0);
 puts("PASS positioned I/O:800concurrent reads,offset preservation,EOF,invalid offset/fd");
}
