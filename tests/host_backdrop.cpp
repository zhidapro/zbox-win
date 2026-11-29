#include "host_backdrop.hpp"
#include <iostream>

using namespace zbox;
void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int main(){
    try {
        auto window=CreateWindowExW(0,L"STATIC",L"Backdrop fixture",WS_POPUP,0,0,1040,700,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        Require(window!=nullptr,"fixture window");auto dpi=GetDpiForWindow(window);SetWindowPos(window,nullptr,0,0,MulDiv(1040,dpi,96),MulDiv(700,dpi,96),SWP_NOZORDER|SWP_NOACTIVATE);
        RECT rect{};GetClientRect(window,&rect);auto dc=GetDC(window),memory=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,rect.right,rect.bottom);auto old=SelectObject(memory,bitmap);
        auto pixel=[&](int x,int y){return GetPixel(memory,MulDiv(x,dpi,96),MulDiv(y,dpi,96));};
        HostBackdrop backdrop;ui::ReminderContext context;context.appearance=ui::Appearance::Light;
        for(auto skin:{ui::Skin::Classic,ui::Skin::ClearSky,ui::Skin::Warm,ui::Skin::Rose,ui::Skin::Lavender}){
            context.skin=skin;backdrop.Draw(memory,window,window,context);
            Require(GetRValue(pixel(200,55))>GetRValue(pixel(200,690)),"Mac angle-90 gradient is lighter at top");
            Require(pixel(20,110)==pixel(200,110),"sidebar top has no ellipse");
            Require(pixel(20,650)!=pixel(200,650),"sidebar ellipse is at bottom left");
            Require(pixel(1000,55)!=pixel(600,55),"workspace ellipse is at top right");
            Require(pixel(1000,650)==pixel(600,650),"workspace bottom has no ellipse");
            context.appearance=ui::Appearance::Dark;backdrop.Draw(memory,window,window,context);auto colors=ui::Colors(context);
            Require(pixel(20,650)==colors.canvas&&pixel(1000,55)==colors.surface,"dark surface has no decorative shapes");context.appearance=ui::Appearance::Light;
        }
        context.skin=ui::Skin::Minimal;context.appearance=ui::Appearance::Light;backdrop.Draw(memory,window,window,context);Require(pixel(20,110)==RGB(249,249,249)&&pixel(1000,55)==RGB(255,255,255),"minimal light has flat sidebar and workspace");context.appearance=ui::Appearance::Dark;backdrop.Draw(memory,window,window,context);Require(pixel(20,110)==RGB(23,23,23)&&pixel(1000,55)==RGB(33,33,33),"minimal dark has flat sidebar and workspace");
        backdrop.Draw(memory,window,window,context);auto gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        for(int i=0;i<30;++i){context.appearance=i%2?ui::Appearance::Light:ui::Appearance::Dark;backdrop.Draw(memory,window,window,context);}
        Require(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=gdi,"backdrop replacement releases GDI objects");
        SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);DestroyWindow(window);
        std::cout<<"PASS five Mac palettes, gradient direction, ellipse anchors, dark surfaces, 30 cache replacements\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
