#pragma once
#include "../../full-runtime/extra_options.hpp"
#include <memory>
namespace fb {
class ExtraOverlay {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    ExtraOverlay();
    ~ExtraOverlay();
    void render(const ExtraMenu&,float fps,int width,int height,bool save_error=false);
};
}
