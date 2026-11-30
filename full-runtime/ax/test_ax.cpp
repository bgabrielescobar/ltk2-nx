// SPDX-License-Identifier: GPL-2.0-or-later
#include "ax.hpp"
#include "AXStructs.h"
#include <cassert>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <cstdio>
static std::vector<std::function<void()>> events;
namespace gcrt {
uint64_t schedule_in(uint64_t ns,std::function<void()> f) { assert(ns==30865); events.push_back(std::move(f)); return events.size(); }
}
struct Api : gcrt::DspApi {
 std::vector<uint8_t> mem=std::vector<uint8_t>(24*1024*1024), aram=std::vector<uint8_t>(16*1024*1024);
 std::vector<uint32_t> mails;
 void send_mail(uint32_t m,bool irq) override { assert(irq); mails.push_back(m); }
 void raise_interrupt() override { assert(false); }
 uint8_t* main_memory(uint32_t a,uint32_t n) override { a&=0x3fffffff; return a<mem.size()&&n<=mem.size()-a?mem.data()+a:nullptr; }
 uint8_t* aram_memory() override {return aram.data();}
 unsigned output_rate() override {return 32000;}
 void word(unsigned a,uint16_t v){mem[a]=v>>8;mem[a+1]=v;}
 uint16_t word(unsigned a){return(uint16_t(mem[a])<<8)|mem[a+1];}
 void submit(gcrt::Microcode& m,const std::vector<uint16_t>& cmd) {
   for(size_t i=0;i<cmd.size();++i)word(0x1000+i*2,cmd[i]);
   m.mail(0xBABE0000|cmd.size());m.mail(0x1000);
 }
};
int main(int argc,char** argv) {
 Api api;
 std::unique_ptr<gcrt::Microcode> m(gcrt::create_falsebound_ax(api));m->start();
 assert(api.mails==std::vector<uint32_t>{0xDCD10000});
 if(argc>1) {
   std::string mode=argv[1];
   if(mode=="bad")api.submit(*m,{0xFFFF});
   if(mode=="short")api.submit(*m,{0});
   if(mode=="unknown08")api.submit(*m,{8,15});
   if(mode=="task")m->mail(0xDEADBEEF);
   return 99;
 }
 // Genuine SETUP->OUTPUT->END produces initialized constant L/R, not a fake ACK.
 api.word(0x2000,0);api.word(0x2002,1200);api.word(0x2004,0);
 api.word(0x2006,0xFFFF);api.word(0x2008,uint16_t(-900));api.word(0x200A,0);
 api.submit(*m,{0,0,0x2000,14,0,0x3000,0,0x4000,15});
 assert(api.mails.size()==1 && events.size()==1);
 for(unsigned i=0;i<160;++i){assert(api.word(0x4000+4*i)==uint16_t(-900));assert(api.word(0x4002+4*i)==1200);}
 events.back()();events.clear();assert(api.mails.back()==0xDCD10002);
 m->mail(0xCDD10003); // CONTINUE has no ACK.
 assert(api.mails.size()==2);
 // One real PCM16 voice via PB, nearest sampling, unity gain/envelopes.
 std::memset(api.mem.data()+0x2000,0,54);
 DSP::HLE::AXPB pb{};
 pb.src_type=DSP::HLE::SRCTYPE_NEAREST;pb.running=1;pb.mixer_control=3;
 pb.mixer.main_left.volume=0x8000;pb.mixer.main_right.volume=0x8000;
 pb.vol_env.cur_volume=0x7FFF;
 pb.audio_addr.sample_format=DSP::HLE::AUDIOFORMAT_PCM16;
 pb.audio_addr.cur_addr_lo=0x100;pb.audio_addr.end_addr_lo=0x1000;
 pb.adpcm.gain=0x800;pb.src.ratio_hi=1;
 auto* raw=reinterpret_cast<const uint16_t*>(&pb);
 for(unsigned i=0;i<sizeof(pb)/2;++i)api.word(0x5000+i*2,raw[i]);
 for(unsigned i=0;i<160;++i){int16_t x=int16_t(i*41-3000);api.aram[0x200+2*i]=uint16_t(x)>>8;api.aram[0x201+2*i]=x;}
 api.submit(*m,{0,0,0x2000,2,0,0x5000,3,14,0,0x3000,0,0x4000,15});
 assert(events.size()==1);
 for(unsigned i=0;i<160;++i){int16_t x=int16_t(i*41-3000);int16_t want=int16_t((int32_t(x)*0x7FFF)>>15); assert(api.word(0x4000+4*i)==uint16_t(want));assert(api.word(0x4002+4*i)==uint16_t(want));}
 events.back()();events.clear();assert(api.mails.back()==0xDCD10002);
 std::puts("PASS AX: INIT, actual SETUP/OUTPUT, delayed YIELD, CONTINUE,160PCM16voice samples and stereo memory output");
}
