#include "host_backdrop.hpp"
#include <objidl.h>
#include <gdiplus.h>

namespace zbox {
namespace {
struct GraphicsRuntime {ULONG_PTR token{};GraphicsRuntime(){Gdiplus::GdiplusStartupInput input;Check(Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok,"Host graphics startup");}~GraphicsRuntime(){Gdiplus::GdiplusShutdown(token);}};
Gdiplus::Color Color(unsigned rgb,BYTE alpha=255){return {alpha,static_cast<BYTE>(rgb>>16),static_cast<BYTE>(rgb>>8),static_cast<BYTE>(rgb)};}
}
void HostBackdrop::Draw(HDC dc,HWND main,HWND part,const ui::ReminderContext& context){
    static GraphicsRuntime runtime;
    RECT bounds{};GetClientRect(main,&bounds);auto dpi=GetDpiForWindow(main);auto dark=ui::IsDark(context);
    if(!bitmap_||width_!=bounds.right||height_!=bounds.bottom||dpi_!=dpi||skin_!=context.skin||dark_!=dark){
        auto bitmap=CreateCompatibleBitmap(dc,std::max(1L,bounds.right),std::max(1L,bounds.bottom));Check(bitmap!=nullptr,"Host backdrop bitmap");
        auto memory=CreateCompatibleDC(dc);auto old=SelectObject(memory,bitmap);
        {
            Gdiplus::Graphics graphics(memory);graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);graphics.ScaleTransform(dpi/96.f,dpi/96.f);
            float width=bounds.right*96.f/dpi,height=bounds.bottom*96.f/dpi;
            if(context.skin==ui::Skin::Minimal){auto canvas=dark?0x212121u:0xFFFFFFu,sidebar=dark?0x171717u:0xF9F9F9u;Gdiplus::SolidBrush body{Color(canvas)},side{Color(sidebar)};graphics.FillRectangle(&body,0.f,0.f,width,height);graphics.FillRectangle(&side,0.f,44.f,208.f,std::max(0.f,height-44.f));}
            else if(dark){auto colors=ui::Colors(context);Gdiplus::SolidBrush canvas(Gdiplus::Color(255,GetRValue(colors.canvas),GetGValue(colors.canvas),GetBValue(colors.canvas))),surface(Gdiplus::Color(255,GetRValue(colors.surface),GetGValue(colors.surface),GetBValue(colors.surface)));graphics.FillRectangle(&surface,0.f,0.f,width,height);graphics.FillRectangle(&canvas,0.f,44.f,208.f,std::max(0.f,height-44.f));}
            else {
                // sidebar start/end, workspace start/end, three decorative shapes.
                unsigned p[7]={0xEDF1F7,0xF7F9FC,0xF2F6FC,0xFFFFFF,0xD9E5F8,0xE0EAF9,0xEBF1FA};
                auto set=[&](std::initializer_list<unsigned> values){std::copy(values.begin(),values.end(),p);};
                switch(context.skin){case ui::Skin::ClearSky:set({0xE8EFF9,0xF2F6FC,0xEEF4FC,0xFAFCFF,0xD5E5FA,0xDCE9FA,0xE5EFFC});break;case ui::Skin::Warm:set({0xE8E4DA,0xF2EFE8,0xF0EDE5,0xFAF8F3,0xD8CDB9,0xE4DAC9,0xEAE2D4});break;case ui::Skin::Rose:set({0xEDE1E4,0xF7F1F2,0xF5EEF0,0xFFFAFB,0xEACCD5,0xF1D5DD,0xF4E1E6});break;case ui::Skin::Lavender:set({0xE5E0FC,0xF0ECFF,0xF0ECFF,0xF8F6FF,0xDAD1FF,0xDCD1FF,0xE6DEFF});break;default:break;}
                // Reverse the palette endpoints for the top-to-bottom gradient.
                auto region=[&](Gdiplus::RectF rect,bool sidebar){auto state=graphics.Save();graphics.SetClip(rect);Gdiplus::LinearGradientBrush gradient(rect,Color(p[sidebar?1:3]),Color(p[sidebar?0:2]),Gdiplus::LinearGradientModeVertical);graphics.FillRectangle(&gradient,rect);
                    if(sidebar){Gdiplus::SolidBrush shape(Color(p[4],89));graphics.FillEllipse(&shape,-170.f,rect.GetBottom()-270.f,310.f,390.f);}
                    else {Gdiplus::SolidBrush upper(Color(p[5],64)),lower(Color(p[6],64));graphics.FillEllipse(&upper,rect.GetRight()-220.f,rect.Y-130.f,340.f,260.f);graphics.FillEllipse(&lower,rect.GetRight()-145.f,rect.Y-140.f,340.f,360.f);}
                    graphics.Restore(state);};
                // Paint the full workspace before overlaying the header and sidebar.
                region({0.f,0.f,width,height},false);region({0.f,0.f,width,44.f},false);region({0.f,44.f,208.f,std::max(1.f,height-44.f)},true);
            }
        }
        SelectObject(memory,old);DeleteDC(memory);if(bitmap_)DeleteObject(bitmap_);bitmap_=bitmap;width_=bounds.right;height_=bounds.bottom;dpi_=dpi;skin_=context.skin;dark_=dark;
    }
    POINT origin{};if(part!=main)MapWindowPoints(part,main,&origin,1);RECT area{};GetClientRect(part,&area);auto source=CreateCompatibleDC(dc);auto old=SelectObject(source,bitmap_);BitBlt(dc,0,0,area.right,area.bottom,source,origin.x,origin.y,SRCCOPY);SelectObject(source,old);DeleteDC(source);
}
}
