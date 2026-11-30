#include "drawable_extent.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
int main(){
    for(int h:{720,1080}){
        const int w=h*16/9;
        auto good=fb::resolve_drawable_extent(w,h,true,w,h,true,w,h);assert(good.width==w&&good.height==h&&!good.from_native_window);
        auto mesa=fb::resolve_drawable_extent(w,h,true,0,0,true,w,h);assert(mesa.width==w&&mesa.height==h&&mesa.from_native_window);
        assert(!fb::resolve_drawable_extent(w,h,true,0,0,false,w,h).width);
        assert(!fb::resolve_drawable_extent(w,h,false,0,0,true,w,h).width);
        assert(!fb::resolve_drawable_extent(w,h,true,0,h,true,w,h).width);
        assert(!fb::resolve_drawable_extent(w,h,true,w+1,h,true,w,h).width);
        assert(!fb::resolve_drawable_extent(w,h,true,0,0,true,0,0).width);
        assert(!fb::resolve_drawable_extent(w,h,true,0,0,true,640,480).width);
    }
    assert(!fb::resolve_drawable_extent(640,480,true,0,0,true,640,480).width);
    assert(!fb::resolve_drawable_extent(720,720,true,0,0,true,720,720).width);
    puts("PASS EGL 0x0 with verified NWindow at 720p/1080p; missing, partial, conflicting and invalid extents rejected");
}
