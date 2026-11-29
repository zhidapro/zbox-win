#pragma once
#include <algorithm>
#include <cmath>
namespace zbox::pin {
inline double Zoom(double value,int delta){return delta==0?value:std::clamp(value*(delta>0?1.05:0.95),0.1,4.0);}
inline int Opacity(int value,int delta){return delta==0?value:std::clamp(value+(delta>0?16:-16),38,255);}

struct Size { int width,height; };

inline Size FitPicture(Size source,Size available) {
    const double scale=std::min(double(available.width)/source.width,double(available.height)/source.height);
    return {std::max(1,static_cast<int>(std::lround(source.width*scale))),
            std::max(1,static_cast<int>(std::lround(source.height*scale)))};
}
}
