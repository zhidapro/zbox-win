#include "screen_color.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace zbox::colorpicker {
Settings ParseSettings(std::string_view format, std::string_view uppercase, std::string_view prefix) {
    Settings result;
    if (format=="hex" || format=="rgb" || format=="hsl") result.format=std::string(format);
    result.uppercase=uppercase!="false"; result.prefix=prefix!="false"; return result;
}
std::string Hex(Color value) {
    char text[8]{}; std::snprintf(text,sizeof(text),"#%02X%02X%02X",static_cast<unsigned>(value.red),static_cast<unsigned>(value.green),static_cast<unsigned>(value.blue)); return text;
}
std::string Rgb(Color value) {
    return "rgb("+std::to_string(value.red)+", "+std::to_string(value.green)+", "+std::to_string(value.blue)+")";
}
std::string Hsl(Color value) {
    const double r=value.red/255.0, g=value.green/255.0, b=value.blue/255.0;
    const double high=std::max({r,g,b}), low=std::min({r,g,b}), delta=high-low, light=(high+low)/2;
    double hue=0;
    if(delta>0) {
        if(high==r) hue=(g-b)/delta;
        else if(high==g) hue=(b-r)/delta+2;
        else hue=(r-g)/delta+4;
        hue=std::fmod(hue*60+360,360);
    }
    const double saturation=delta==0?0:delta/(1-std::abs(2*light-1));
    return "hsl("+std::to_string(static_cast<int>(std::round(hue))%360)+", "+std::to_string(static_cast<int>(std::round(saturation*100)))+"%, "+std::to_string(static_cast<int>(std::round(light*100)))+"%)";
}
std::string Format(Color value, const Settings& settings) {
    if(settings.format=="rgb") return Rgb(value);
    if(settings.format=="hsl") return Hsl(value);
    auto result=Hex(value); if(!settings.prefix) result.erase(0,1);
    if(!settings.uppercase) for(auto& c:result) if(c>='A'&&c<='F') c=static_cast<char>(c-'A'+'a');
    return result;
}
Pixel LocalPixel(double x, double y, double width, double height, std::uint32_t pixelWidth, std::uint32_t pixelHeight) {
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0||!pixelWidth||!pixelHeight) throw std::invalid_argument("invalid display geometry");
    auto coordinate=[](double value,double extent,std::uint32_t pixels) {
        if(value<=0) return std::uint32_t{0};
        if(value>=extent) return pixels-1;
        return static_cast<std::uint32_t>(std::min(std::floor((value/extent)*pixels),static_cast<double>(pixels-1)));
    };
    return {coordinate(x,width,pixelWidth),coordinate(y,height,pixelHeight)};
}
Pixel PixelCenter(Pixel value,std::uint32_t pixelWidth,std::uint32_t pixelHeight,std::uint32_t displayWidth,std::uint32_t displayHeight) {
    if(!pixelWidth||!pixelHeight||!displayWidth||!displayHeight||value.x>=pixelWidth||value.y>=pixelHeight) throw std::invalid_argument("invalid pixel geometry");
    auto center=[](std::uint32_t coordinate,std::uint32_t pixels,std::uint32_t extent) {
        const auto position=std::floor((static_cast<double>(coordinate)+0.5)*extent/pixels);
        return static_cast<std::uint32_t>(std::min(position,static_cast<double>(extent-1)));
    };
    return {center(value.x,pixelWidth,displayWidth),center(value.y,pixelHeight,displayHeight)};
}
Color Sample(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height, std::int64_t x, std::int64_t y) {
    if(!width||!height||static_cast<std::uint64_t>(width)*height>std::numeric_limits<std::size_t>::max()/4) throw std::invalid_argument("invalid image dimensions");
    const auto required=static_cast<std::size_t>(width)*height*4;
    if(pixels.size()<required) throw std::invalid_argument("truncated image");
    const auto px=static_cast<std::size_t>(std::clamp<std::int64_t>(x,0,width-1));
    const auto py=static_cast<std::size_t>(std::clamp<std::int64_t>(y,0,height-1));
    const auto offset=(py*width+px)*4;
    return {pixels[offset+2],pixels[offset+1],pixels[offset]};
}
}
