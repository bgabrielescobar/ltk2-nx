#include <starlet/gx/gles/renderer.hpp>
#include "draw_fixture.hpp"
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace starlet::gx;
struct DrawSink final:CommandSink{
    GlesRenderer& renderer;unsigned packets=0,vertices=0,merged=0;
    explicit DrawSink(GlesRenderer& value):renderer(value){}
    bool draw(const State& state,const Draw& draw,MemoryReader& memory)override{
        ++packets;vertices+=draw.total_vertices();if(draw.merged())++merged;
        renderer.draw_direct(state,draw,memory);return true;
    }
    bool bp_write(const State&,uint8_t,uint32_t)override{return true;}
    bool invalidate_vertices()override{return true;}
};
static void configure(Decoder& decoder,const State& reference){
    for(unsigned r:{0x50,0x60,0x70,0x80}){assert(decoder.write_u8(8));assert(decoder.write_u8(r));assert(decoder.write_u32(reference.cp(r)));}
    const auto xf=[&](unsigned r){assert(decoder.write_u8(0x10));assert(decoder.write_u32(r));assert(decoder.write_u32(reference.xf(r)));};
    for(unsigned row:{0u,60u})for(unsigned n=0;n<12;++n)xf(row*4+n);
    for(unsigned r:{0x1018,0x1009,0x100e,0x1010,0x103f,0x1040,0x1041,0x1026})xf(r);
    for(unsigned r=0x101a;r<0x1026;++r)xf(r);
    for(unsigned r:{0x20,0x21,0x59,0x00,0x40,0x41,0x44,0xf3,0xc0,0xc1,0x28,0xf6,0xf7,0x32,0x33,0x83,0x87,0x8b,0x97}){
        assert(decoder.write_u8(0x61));assert(decoder.write_u32((r<<24)|reference.bp(r)));
    }
}
struct Result{std::vector<uint8_t> image;unsigned packets,vertices,merged;};
static Result render(bool merge,bool worker,size_t chunk,EGLDisplay display,EGLSurface surface,EGLContext context){
    GlesLimits limits;limits.direct.shading=DirectShading::fast;limits.direct.background_programs=false;
    GlesRenderer renderer(limits);test::Fixture fixture;fixture.full_opaque_quad();
    auto unbind=[=]{assert(eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));};
    auto bind=[=]{assert(eglBindAPI(EGL_OPENGL_ES_API));assert(eglMakeCurrent(display,surface,surface,context));};
    if(worker)renderer.start_submission(unbind,bind,unbind);
    renderer.clear({7,19,43});DrawSink sink(renderer);Limits decoding;decoding.merge_primitives=merge;
    Decoder decoder(fixture.memory,sink,decoding);configure(decoder,fixture.decoder.state());
    std::vector<uint8_t> stream;
    for(unsigned n=0;n<18;++n){
        if(n==6||n==12){ // A real BP command separates runs even when its value is unchanged.
            stream.push_back(0x61);test::append(stream,(0x41u<<24)|fixture.decoder.state().bp(0x41));
        }
        stream.push_back(n%3==0?0x80:n%3==1?0x98:0xa0);stream.push_back(0);stream.push_back(4);
        auto vertices=fixture.vertices;
        for(unsigned v=0;v<4;++v){
            float position[2]={float(20+(n%6)*65+((v==1||v==2)?180:0)),float(20+(n/6)*110+(v>=2?150:0))};
            for(unsigned axis=0;axis<2;++axis){uint32_t bits;std::memcpy(&bits,&position[axis],4);for(unsigned b=0;b<4;++b)vertices[v*32+axis*4+b]=bits>>(24-b*8);}
            vertices[v*32+12]=uint8_t(30+n*11);vertices[v*32+13]=uint8_t(220-n*9);vertices[v*32+14]=uint8_t(50+n*7);vertices[v*32+15]=255;
        }
        stream.insert(stream.end(),vertices.begin(),vertices.end());
    }
    for(size_t at=0;at<stream.size();at+=chunk)assert(decoder.feed({stream.data()+at,std::min(chunk,stream.size()-at)}));
    assert(decoder.finish());auto image=renderer.readback();const auto stats=renderer.stats();
    assert(!stats.direct.dropped_draws&&!stats.direct.unready_draws);
    assert(sink.vertices==72);if(chunk>=stream.size())assert(sink.packets==(merge?3u:18u));
    if(worker){renderer.stop_submission();bind();}
    assert(glGetError()==GL_NO_ERROR);
    return {std::move(image),sink.packets,sink.vertices,sink.merged};
}
int main(){
    auto display=eglGetPlatformDisplay(0x31dd,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(display,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count;assert(eglChooseConfig(display,attributes,&config,1,&count)&&count==1);
    EGLint version[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,1,EGL_NONE},extent[]={EGL_WIDTH,640,EGL_HEIGHT,480,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,version),surface=eglCreatePbufferSurface(display,config,extent);assert(eglMakeCurrent(display,surface,surface,context));
    auto reference=render(false,false,100000,display,surface,context);
    bool visible=false;for(size_t n=4;n<reference.image.size();n+=4)if(std::memcmp(reference.image.data(),reference.image.data()+n,3)){visible=true;break;}
    assert(visible);
    for(bool worker:{false,true})for(size_t chunk:{size_t(1),size_t(7),size_t(100000)}){
        const auto actual=render(true,worker,chunk,display,surface,context);assert(actual.image==reference.image);
        printf("MERGE_COMPARE worker=%d chunk=%zu packets=%u vertices=%u merged_groups=%u pixels_identical=1\n",worker,chunk,actual.packets,actual.vertices,actual.merged);
    }
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglDestroySurface(display,surface);eglTerminate(display);
    puts("PASS primitive merge: 18 commands to 3 packets; quads/strips/fans, BP boundaries, fragmented FIFO, inline/worker all pixel-identical");
}
