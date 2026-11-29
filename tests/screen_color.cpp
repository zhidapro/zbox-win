#include "../src/screen_color.hpp"
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace zbox::colorpicker;
void Require(bool value) { if(!value) throw std::runtime_error("screen color check failed"); }
int Run() {
    Color color{59,123,248};
    Require(Format(color,ParseSettings("","",""))=="#3B7BF8");
    Require(Format(color,ParseSettings("invalid","false","false"))=="3b7bf8");
    Require(Format(color,ParseSettings("rgb","false","false"))=="rgb(59, 123, 248)");
    Require(Format(color,ParseSettings("hsl","",""))=="hsl(220, 93%, 60%)");
    Require(Hsl({255,0,0})=="hsl(0, 100%, 50%)");
    Require(Hsl({0,255,0})=="hsl(120, 100%, 50%)");
    Require(Hsl({0,0,255})=="hsl(240, 100%, 50%)");
    Require(Hsl({255,0,128})=="hsl(330, 100%, 50%)");
    Require(Hsl({0,0,0})=="hsl(0, 0%, 0%)");
    Require(Hsl({255,255,255})=="hsl(0, 0%, 100%)");
    Require(Hsl({128,128,128})=="hsl(0, 0%, 50%)");
    auto p=LocalPixel(10.75,29.75,100,50,200,100); Require(p.x==21&&p.y==59);
    p=LocalPixel(-1,-1,100,50,200,100); Require(p.x==0&&p.y==0);
    p=LocalPixel(100,50,100,50,200,100); Require(p.x==199&&p.y==99);
    auto center=PixelCenter({1,1},100,50,200,100); Require(center.x==3&&center.y==3);
    p=LocalPixel(center.x,center.y,200,100,100,50); Require(p.x==1&&p.y==1);
    center=PixelCenter({99,49},100,50,200,100); Require(center.x==199&&center.y==99);
    const std::array<std::uint8_t,16> pixels{0,0,255,255, 0,255,0,255, 255,0,0,255, 86,52,18,0};
    auto a=Sample(pixels,2,2,-5,-1); Require(Hex(a)=="#FF0000");
    auto b=Sample(pixels,2,2,20,20); Require(Hex(b)=="#123456");
    auto c=Sample(pixels,2,2,0,1); Require(Hex(c)=="#0000FF");
    bool rejected=false; try { (void)Sample(std::span(pixels).first(15),2,2,0,0); } catch(const std::invalid_argument&) { rejected=true; } Require(rejected);
    rejected=false; try { (void)LocalPixel(std::numeric_limits<double>::infinity(),0,100,50,200,100); } catch(const std::invalid_argument&) { rejected=true; } Require(rejected);
    rejected=false; try { (void)Sample(pixels,0,2,0,0); } catch(const std::invalid_argument&) { rejected=true; } Require(rejected);
    rejected=false; try { (void)PixelCenter({100,0},100,50,200,100); } catch(const std::invalid_argument&) { rejected=true; } Require(rejected);
    return 0;
}
int main() { try { return Run(); } catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; } }
