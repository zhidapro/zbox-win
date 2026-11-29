#pragma once
#include "ui.hpp"

namespace zbox {
// Cache the backdrop at the current DPI.
class HostBackdrop {
    HBITMAP bitmap_{};
    int width_{},height_{};UINT dpi_{};ui::Skin skin_{};bool dark_{};
public:
    ~HostBackdrop(){if(bitmap_)DeleteObject(bitmap_);}
    HostBackdrop()=default;
    HostBackdrop(const HostBackdrop&)=delete;
    HostBackdrop& operator=(const HostBackdrop&)=delete;
    void Draw(HDC,HWND main,HWND part,const ui::ReminderContext&);
};
}
