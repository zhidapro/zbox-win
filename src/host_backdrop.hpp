#pragma once
#include "ui.hpp"

namespace zbox {
// A flat, shared surface keeps child controls seamless without a window-sized bitmap.
struct HostBackdrop {
    void Draw(HDC,HWND main,HWND part,const ui::ReminderContext&);
};
}
