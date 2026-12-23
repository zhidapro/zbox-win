#pragma once
#include <windows.h>

namespace zbox::clipboard {
// Resolve the window under the pointer only on button presses, never on
// mouse movement, wheel scrolling, or release.
inline bool OutsidePress(const RAWINPUT& event,DWORD ownerPid,auto&& targetPid){
    if(event.header.dwType!=RIM_TYPEMOUSE)return false;
    constexpr USHORT down=RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_DOWN|RI_MOUSE_MIDDLE_BUTTON_DOWN|
        RI_MOUSE_BUTTON_4_DOWN|RI_MOUSE_BUTTON_5_DOWN;
    return (event.data.mouse.usButtonFlags&down)&&targetPid()!=ownerPid;
}
}
