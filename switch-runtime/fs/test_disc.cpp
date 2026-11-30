// SPDX-License-Identifier: MIT
#include "starlet/disc/image.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>
int main(int argc,char**argv) {
 assert(argc==3);
 auto image=starlet::disc::open_disc_image(argv[1]);
 starlet::disc::GameVolume volume(*image);
 auto boot=volume.boot();
 assert(std::string(reinterpret_cast<char*>(boot.data()),6)=="GYFEA4");
 std::ifstream input(argv[2],std::ios::binary);
 assert(input);
 std::vector<unsigned char> expected((std::istreambuf_iterator<char>(input)),{});
 assert(volume.main_dol()==expected);
 std::vector<std::thread> workers;
 for(unsigned n=0;n<4;++n)workers.emplace_back([&]{
   for(unsigned i=0;i<16;++i){std::array<unsigned char,0x440> b{};image->read(0,b.data(),b.size());assert(b==boot);}
 });
 for(auto&t:workers)t.join();
 bool rejected=false;
 try{unsigned char b;image->read(image->size(),&b,1);}catch(const starlet::disc::DiscError&){rejected=true;}
 assert(rejected);
 puts("PASS adapted RVZ: gameID,originalDOL byte equality,64concurrent boot reads,EOF rejection");
}
