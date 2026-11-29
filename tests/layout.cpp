#include "layout_hover.hpp"
#include <iostream>
using namespace zbox::layout;
void Require(bool value){if(!value)throw std::runtime_error("layout assertion failed");}
int main(){try{
    RECT work{-1920,40,0,1080},current{-1800,100,-1000,700};
    Require(Near(Geometry("left",current,work),{-1920,40,-960,1080}));
    Require(Near(Geometry("right",current,work),{-960,40,0,1080}));
    Require(Near(Geometry("center",current,work),{-1360,260,-560,860}));
    RECT odd{10,30,1011,831};auto left=Geometry("left",current,odd),right=Geometry("right",current,odd);Require(left.right==right.left&&left.left==odd.left&&right.right==odd.right);
    auto topLeft=Geometry("topLeft",current,odd),bottomRight=Geometry("bottomRight",current,odd);Require(topLeft.right==bottomRight.left&&topLeft.bottom==bottomRight.top);
    for(auto action:Actions)if(std::string_view(action.id)!="restore"&&std::string_view(action.id)!="previous"&&std::string_view(action.id)!="next"){auto r=Geometry(action.id,current,odd);Require(r.right>r.left&&r.bottom>r.top);}
    auto moved=Transfer({-1900,50,-100,1050},work,{0,0,800,600});Require(Near(moved,{0,0,800,600}));
    bool rejected=false;try{Geometry("unknown",current,work);}catch(const Error&){rejected=true;}Require(rejected);
    Arranger arranger(0);Require(!arranger.CanRestore({}));rejected=false;try{arranger.Apply({},"left");}catch(const Error&e){rejected=std::string_view(e.what())=="target_unavailable";}Require(rejected);
    const auto original=reinterpret_cast<HWND>(1),target=reinterpret_cast<HWND>(2),other=reinterpret_cast<HWND>(3);
    Require(!HoverFocusChanged(original,target,nullptr));
    Require(!HoverFocusChanged(nullptr,target,original));
    Require(!HoverFocusChanged(original,target,target));
    Require(HoverFocusChanged(target,target,other));
    const RECT button{80,10,120,36},below{20,42,105,450},above{20,-420,105,4};
    Require(InHoverGap(button,below,{100,39})&&InHoverGap(button,above,{100,7}));
    Require(!InHoverGap(button,below,{110,39})&&!InHoverGap(button,below,{100,42}));
    Require(!InHoverGap(button,{20,33,105,450},{100,35}));
    std::cout<<"layout geometry, monitor transfer, target and hover continuity checks passed\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
