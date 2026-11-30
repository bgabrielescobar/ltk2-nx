#include <starlet/gx/vertex.hpp>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace starlet::gx;
struct NoArrays:MemoryReader{bool copy(uint32_t,uint8_t*,size_t)override{return false;}};
static void word(std::vector<uint8_t>& bytes,uint32_t value){for(int b=24;b>=0;b-=8)bytes.push_back(uint8_t(value>>b));}
static void check(unsigned components,bool indexed_position,bool disabled_tail){
    State state;NoArrays memory;Draw draw;
    draw.layout.position={indexed_position?AttributeMode::index8:AttributeMode::direct,3,4,0,1,indexed_position?1u:12u};
    draw.layout.normal={AttributeMode::direct,uint8_t(components),4,0,1,components*4u};
    draw.layout.matrix_indices[0]=true;
    draw.layout.stride=1+draw.layout.position.fifo_bytes+draw.layout.normal.fifo_bytes;
    std::vector<uint8_t> bytes,expected;PrimitiveRun runs[3];
    for(unsigned r=0;r<3;++r){
        const unsigned count=r==1?3:4;
        if(r){bytes.push_back(0x90);bytes.push_back(0);bytes.push_back(uint8_t(count));}
        runs[r]={uint8_t(r==0?0x80:r==1?0x90:0x98),uint16_t(count),uint32_t(bytes.size())};
        for(unsigned v=0;v<count;++v){
            bytes.push_back(0); // PN matrix index precedes position and normal.
            const bool disabled=disabled_tail&&r==2;
            if(indexed_position)bytes.push_back(disabled?255:uint8_t(v));
            else for(unsigned c=0;c<3;++c)word(bytes,0);
            std::vector<uint8_t> normal;
            for(unsigned c=0;c<components;++c)word(normal,0x3f000000u+r*0x10000u+v*0x100u+c);
            if(!disabled)expected=normal;
            bytes.insert(bytes.end(),normal.begin(),normal.end());
        }
    }
    draw.primitive=runs[0].primitive;draw.vertex_count=runs[0].vertex_count;
    draw.vertices={bytes.data(),bytes.size()};draw.runs=runs;draw.run_count=3;
    LatchedNormal actual;assert(capture_normal(state,draw,memory,actual)==components);
    assert(!std::memcmp(actual.bytes.data(),expected.data(),expected.size()));
    // Compare with the original ordered individual commands, including a final
    // disabled-position run which must leave the previous normal untouched.
    LatchedNormal reference;
    for(const auto& run:runs){Draw single=draw;single.primitive=run.primitive;single.vertex_count=run.vertex_count;
        single.vertices={bytes.data()+run.offset,run.vertex_count*draw.layout.stride};single.runs=nullptr;single.run_count=0;
        capture_normal(state,single,memory,reference);
    }
    assert(actual.count==reference.count&&!std::memcmp(actual.bytes.data(),reference.bytes.data(),components*4));
}
int main(){
    for(unsigned components:{3u,9u}){
        check(components,false,false);check(components,true,false);check(components,true,true);
    }
    puts("PASS merged normal latch: XYZ/NBT, matrix index, embedded headers, disabled final run, identical to ordered original draws");
}
