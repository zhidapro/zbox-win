#include "host_backdrop.hpp"

namespace zbox {
void HostBackdrop::Draw(HDC dc,HWND,HWND part,const ui::ReminderContext& context){
    RECT area{};
    GetClientRect(part,&area);
    const auto previous=SetDCBrushColor(dc,ui::Colors(context).surface);
    FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc,previous);
}
}
