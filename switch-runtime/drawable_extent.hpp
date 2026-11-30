#pragma once
namespace fb {
struct DrawableExtent {int width=0,height=0;bool from_native_window=false;};
// Mesa Switch 20.1 allocates buffers from NWindow dimensions, but never assigns
// _EGLSurface::Width/Height in switch_create_window_surface. EGL queries return 0.
// Validate the actual NWindow instead of replacing a valid extent with those zeros.
inline DrawableExtent resolve_drawable_extent(int requested_width,int requested_height,
    bool egl_ok,int egl_width,int egl_height,bool native_ok,int native_width,int native_height){
    if(requested_height!=720&&requested_height!=1080)return {};
    if(requested_width!=requested_height*16/9||!native_ok||!egl_ok)return {};
    if(native_width!=requested_width||native_height!=requested_height)return {};
    if(egl_width==0&&egl_height==0)return {native_width,native_height,true};
    if(egl_width!=native_width||egl_height!=native_height)return {};
    return {egl_width,egl_height,false};
}
}
