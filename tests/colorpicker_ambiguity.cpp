// Synthetic-only information-loss sample: never touches the desktop or clipboard.
#include "../src/screen_color.hpp"
#include <array>
#include <iostream>
#include <stdexcept>

using namespace zbox::colorpicker;
void Require(bool value) { if(!value)throw std::runtime_error("ambiguity sample failed"); }
std::uint8_t HalfBlend(std::uint8_t foreground,std::uint8_t background) {
    return static_cast<std::uint8_t>((static_cast<unsigned>(foreground)+background+1)/2);
}
int main() {
    try {
        // A 50% white overlay on red can yield exactly the same observed pixel
        // as an unobscured pink target. The frame alone cannot tell them apart.
        Color underlying{255,0,0}, direct{255,128,128};
        Color blended{HalfBlend(255,underlying.red),HalfBlend(255,underlying.green),HalfBlend(255,underlying.blue)};
        std::array<std::uint8_t,4> first{blended.blue,blended.green,blended.red,255};
        std::array<std::uint8_t,4> second{direct.blue,direct.green,direct.red,255};
        auto a=Sample(first,1,1,0,0);auto b=Sample(second,1,1,0,0);
        Require(Hex(a)==Hex(b));Require(Hex(underlying)!=Hex(direct));
        std::cout<<"PASS identical observed pixel, different underlying colors\n";return 0;
    } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
