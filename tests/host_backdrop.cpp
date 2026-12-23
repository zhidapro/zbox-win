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
        for(auto appearance:{ui::Appearance::Light,ui::Appearance::Dark}){
            context.appearance=appearance;
            backdrop.Draw(memory,window,window,context);
            const auto surface=ui::Colors(context).surface;
            for(auto x:{20,200,600,1000})for(auto y:{55,110,650,690})
                Require(pixel(x,y)==surface,"host has one continuous surface beneath the top navigation");
        }
        backdrop.Draw(memory,window,window,context);
        GdiFlush();
        const auto brushColor=GetDCBrushColor(memory);
        auto gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        for(int i=0;i<30;++i){context.appearance=i%2?ui::Appearance::Light:ui::Appearance::Dark;backdrop.Draw(memory,window,window,context);}
        GdiFlush();
        Require(GetDCBrushColor(memory)==brushColor,"drawing restores the caller's brush color");
        Require(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=gdi,"backdrop replacement releases GDI objects");
        SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);DestroyWindow(window);
        std::cout<<"PASS light and dark host surfaces, 30 appearance changes\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
