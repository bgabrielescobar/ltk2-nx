#include "gcrt/runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
extern "C" void fb_dump_unknown_call(const gc_ctx* c,std::uint32_t target){
    static bool done=false;if(done)return;done=true;
    const char* directory=std::getenv("FB_DUMP_DIR");if(!directory)return;
    auto path=std::string(directory)+"/unknown-call.mem1";
    FILE* file=std::fopen(path.c_str(),"wb");
    if(file){auto size=std::fwrite(gcrt::phys(0),1,gcrt::kRamSize,file);std::fclose(file);gcrt::log("Unknown-call MEM1 snapshot: %s (%zu bytes)\n",path.c_str(),size);}
    path=std::string(directory)+"/unknown-call.txt";file=std::fopen(path.c_str(),"w");
    if(file){std::fprintf(file,"target=%08x lr=%08x\n",target,c->lr);for(unsigned n=0;n<32;++n)std::fprintf(file,"r%u=%08x\n",n,c->r[n]);std::fclose(file);}
}
