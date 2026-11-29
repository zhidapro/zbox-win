#pragma once
#include "window_layout.hpp"
#include "ui.hpp"
#include <functional>
namespace zbox::layout {
inline bool HoverFocusChanged(HWND previous,HWND target,HWND current){
    return current&&previous&&current!=previous&&current!=target;
}
inline bool InHoverGap(RECT button,RECT menu,POINT point){
    const auto top=std::min(button.bottom,menu.bottom),bottom=std::max(button.top,menu.top);
    const RECT gap{std::max(button.left,menu.left),top,std::min(button.right,menu.right),bottom};
    return PtInRect(&gap,point)!=FALSE;
}
// A nonactivating button-sized input surface cancels native Snap hover. Clicking
// the original button still follows the original application's system behavior.
class Hover {
    HWND owner_{},anchor_{},menu_{};DWORD excluded_{};Arranger& arranger_;
    ui::ReminderContext context_;Target target_;RECT button_{},frame_{};HWND foreground_{};
    ULONGLONG entered_{},outside_{},lastProbe_{};POINT pointer_{};HWND pointerWindow_{};
    bool enabled_=false,blocked_=false,visible_=false,stationary_=false,buffered_=false;int selected_=-1;
    std::function<void(bool)> usage_;std::function<void(Target,std::string_view)> apply_;
    HHOOK keyboard_{};static HWND keyboardMenu_;
    static LRESULT CALLBACK KeyboardProc(int,WPARAM,LPARAM);
    static LRESULT CALLBACK Proc(HWND,UINT,WPARAM,LPARAM);
    void Paint(HWND,HDC);void SelectRow(int);void Forward(bool);int Row(POINT)const;bool Available(int);
public:
    Hover(HWND owner,DWORD excluded,Arranger&,std::function<void(bool)> usage,std::function<void(Target,std::string_view)> apply);
    ~Hover();void Configure(bool,const ui::ReminderContext&);void Tick();void Dismiss(bool block=false);
    UINT Interval()const{return stationary_&&!IsWindowVisible(anchor_)?200:50;}
    void Forget(HWND window){if(target_.window==window)Dismiss(true);}
};
void DrawLayoutGlyph(HDC,std::string_view,RECT,COLORREF,COLORREF);
}
