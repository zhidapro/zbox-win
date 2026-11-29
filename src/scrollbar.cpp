#include "ui.hpp"
#include <commctrl.h>
#include <windowsx.h>
#include <uxtheme.h>

namespace zbox::ui {
namespace {
constexpr UINT ScrollIdleMs=900;
constexpr UINT_PTR ScrollIdleTimer=0x5b01,ScrollRepeatTimer=0x5b02;
struct ScrollColors {
    COLORREF background,thumb;
    void (*paintBackground)(HWND,HDC);
    int pointerAction=SB_ENDSCROLL;
    int grabOffset=0;
    bool visible=false;
};
struct ControlScrollGeometry {
    int minimum,position,range,end,lane,length,thumbTop;
};
bool HorizontalControl(HWND window){
    return (GetWindowLongPtrW(window,GWL_STYLE)&SBS_VERT)==0;
}
ControlScrollGeometry ControlGeometry(HWND window,bool horizontal){
    RECT track{};
    GetClientRect(window,&track);
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};
    if(!GetScrollInfo(window,SB_CTL,&info))return {};
    const int count=info.nMax-info.nMin+1;
    const int range=count-std::max(1,static_cast<int>(info.nPage));
    const int end=GetSystemMetricsForDpi(horizontal?SM_CXHSCROLL:SM_CYVSCROLL,GetDpiForWindow(window));
    const int lane=(horizontal?track.right:track.bottom)-2*end;
    if(range<=0||lane<=0)return {};
    const int length=std::clamp(MulDiv(lane,info.nPage,count),std::min(lane,Scale(window,8)),lane);
    return {info.nMin,info.nPos,range,end,lane,length,end+MulDiv(lane-length,info.nPos-info.nMin,range)};
}
void DrawControlBar(HWND window,HDC dc,const ScrollColors& colors){
    RECT track{};
    GetClientRect(window,&track);
    if(colors.paintBackground)colors.paintBackground(window,dc);
    else Fill(dc,track,colors.background);
    if(!colors.visible)return;
    const bool horizontal=HorizontalControl(window);
    const auto geometry=ControlGeometry(window,horizontal);
    if(!geometry.range)return;
    const int width=Scale(window,4);
    const LONG cross=(horizontal?track.bottom-width:track.right-width)/2;
    const int end=geometry.thumbTop+geometry.length;
    const RECT thumb=horizontal?RECT{geometry.thumbTop,cross,end,cross+width}:
        RECT{cross,geometry.thumbTop,cross+width,end};
    Box(dc,thumb,colors.thumb,colors.thumb,Scale(window,2));
}

int ControlPointerAction(const ControlScrollGeometry& geometry,int y){
    if(y<geometry.end)return SB_LINEUP;
    if(y<geometry.thumbTop)return SB_PAGEUP;
    if(y<geometry.thumbTop+geometry.length)return SB_THUMBTRACK;
    if(y<geometry.end+geometry.lane)return SB_PAGEDOWN;
    return SB_LINEDOWN;
}
void NotifyScroll(HWND window,bool horizontal,int action){
    SendMessageW(GetParent(window),horizontal?WM_HSCROLL:WM_VSCROLL,action,reinterpret_cast<LPARAM>(window));
}
bool HandleControlPointer(HWND window,UINT msg,WPARAM wp,LPARAM lp,ScrollColors& state){
    const bool horizontal=HorizontalControl(window);
    switch(msg){
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:{
        const auto geometry=ControlGeometry(window,horizontal);
        if(!geometry.range||!IsWindowEnabled(window))return true;
        const int pointer=horizontal?GET_X_LPARAM(lp):GET_Y_LPARAM(lp);
        state.pointerAction=ControlPointerAction(geometry,pointer);
        state.grabOffset=pointer-geometry.thumbTop;
        SetCapture(window);
        if(state.pointerAction!=SB_THUMBTRACK){
            SetTimer(window,ScrollRepeatTimer,GetDoubleClickTime(),nullptr);
            NotifyScroll(window,horizontal,state.pointerAction);
        }
        return true;
    }
    case WM_MOUSEMOVE:{
        if(state.pointerAction!=SB_THUMBTRACK)return false;
        if(!(wp&MK_LBUTTON))return true;
        const auto geometry=ControlGeometry(window,horizontal);
        const int travel=geometry.lane-geometry.length;
        if(travel>0){
            const int pointer=horizontal?GET_X_LPARAM(lp):GET_Y_LPARAM(lp);
            const int offset=std::clamp(pointer-state.grabOffset-geometry.end,0,travel);
            const int position=geometry.minimum+MulDiv(offset,geometry.range,travel);
            if(position!=geometry.position){
                // Keep the full scroll position available to the parent.
                SetScrollPos(window,SB_CTL,position,FALSE);
                NotifyScroll(window,horizontal,SB_THUMBTRACK);
                RevealScrollBar(window);
            }
        }
        return true;
    }
    case WM_TIMER:{
        if(wp!=ScrollRepeatTimer||state.pointerAction==SB_ENDSCROLL||state.pointerAction==SB_THUMBTRACK)return false;
        SetTimer(window,ScrollRepeatTimer,50,nullptr);
        POINT cursor{};
        RECT track{};
        GetCursorPos(&cursor);
        ScreenToClient(window,&cursor);
        GetClientRect(window,&track);
        const auto geometry=ControlGeometry(window,horizontal);
        if(geometry.range&&PtInRect(&track,cursor)&&ControlPointerAction(geometry,horizontal?cursor.x:cursor.y)==state.pointerAction)
            NotifyScroll(window,horizontal,state.pointerAction);
        return true;
    }
    case WM_LBUTTONUP: case WM_CANCELMODE:
        if(GetCapture()==window)ReleaseCapture();
        return true;
    case WM_CAPTURECHANGED:
        if(state.pointerAction!=SB_ENDSCROLL){
            state.pointerAction=SB_ENDSCROLL;
            KillTimer(window,ScrollRepeatTimer);
            if(state.visible)SetTimer(window,ScrollIdleTimer,ScrollIdleMs,nullptr);
            NotifyScroll(window,horizontal,SB_ENDSCROLL);
        }
        return true;
    }
    return false;
}

LRESULT CALLBACK ScrollProc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
    auto colors=reinterpret_cast<ScrollColors*>(data);
    if(msg==WM_NCDESTROY){
        KillTimer(window,ScrollIdleTimer);
        KillTimer(window,ScrollRepeatTimer);
        RemoveWindowSubclass(window,ScrollProc,id);
        delete colors;
        return DefSubclassProc(window,msg,wp,lp);
    }
    if((msg==WM_TIMER&&wp==ScrollIdleTimer)||(msg==WM_SHOWWINDOW&&!wp)){
        KillTimer(window,ScrollIdleTimer);
        if(msg==WM_SHOWWINDOW||GetCapture()!=window){
            colors->visible=false;
            InvalidateRect(window,nullptr,FALSE);
        }
        if(msg==WM_TIMER)return 0;
    }
    if(msg==WM_PAINT||msg==WM_PRINTCLIENT||(msg==WM_PRINT&&(lp&PRF_CLIENT))){
        PAINTSTRUCT paint{};
        HDC dc=msg==WM_PAINT?BeginPaint(window,&paint):reinterpret_cast<HDC>(wp);
        DrawControlBar(window,dc,*colors);
        if(msg==WM_PAINT)EndPaint(window,&paint);
        return 0;
    }
    // Native mouse tracking paints the system thumb outside WM_PAINT.
    if(HandleControlPointer(window,msg,wp,lp,*colors))return 0;
    if(msg==WM_THEMECHANGED)InvalidateRect(window,nullptr,FALSE);
    return DefSubclassProc(window,msg,wp,lp);
}

struct NativeScrollState {COLORREF background;bool visible=false,tracking=false;};

void PaintHiddenNativeBars(HWND window,COLORREF background,HDC printDC=nullptr){
    RECT bounds{};
    GetWindowRect(window,&bounds);
    const auto style=GetWindowLongPtrW(window,GWL_STYLE);
    for(const auto [flag,object]:{std::pair{WS_VSCROLL,OBJID_VSCROLL},std::pair{WS_HSCROLL,OBJID_HSCROLL}}){
        if(!(style&flag))continue;
        SCROLLBARINFO bar{sizeof(bar)};
        if(!GetScrollBarInfo(window,object,&bar)||(bar.rgstate[0]&STATE_SYSTEM_INVISIBLE))continue;
        OffsetRect(&bar.rcScrollBar,-bounds.left,-bounds.top);
        auto dc=printDC?printDC:GetWindowDC(window);
        if(dc){
            Fill(dc,bar.rcScrollBar,background);
            if(!printDC)ReleaseDC(window,dc);
        }
    }
}

bool NativeScrollInput(UINT msg){
    switch(msg){
    case WM_MOUSEWHEEL:case WM_MOUSEHWHEEL:case WM_KEYDOWN:case WM_CHAR:case WM_IME_COMPOSITION:
    case WM_VSCROLL:case WM_HSCROLL:case EM_SCROLL:case EM_LINESCROLL:case EM_SCROLLCARET:
    case WM_LBUTTONDOWN:case WM_MOUSEMOVE:case LVM_SCROLL:case LVM_ENSUREVISIBLE:
        return true;
    default:return false;
    }
}

std::pair<int,int> NativeScrollPosition(HWND window){
    return {GetScrollPos(window,SB_HORZ),GetScrollPos(window,SB_VERT)};
}

LRESULT CALLBACK NativeScrollProc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
    auto state=reinterpret_cast<NativeScrollState*>(data);
    if(msg==WM_NCDESTROY){
        KillTimer(window,ScrollIdleTimer);
        RemoveWindowSubclass(window,NativeScrollProc,id);
        delete state;
        return DefSubclassProc(window,msg,wp,lp);
    }
    if(msg==WM_TIMER&&wp==ScrollIdleTimer){
        if(!state->tracking){
            KillTimer(window,ScrollIdleTimer);
            state->visible=false;
            PaintHiddenNativeBars(window,state->background);
        }
        return 0;
    }
    const bool input=NativeScrollInput(msg);
    const auto before=input?NativeScrollPosition(window):std::pair<int,int>{};
    const bool track=msg==WM_NCLBUTTONDOWN&&(wp==HTVSCROLL||wp==HTHSCROLL);
    if(track)state->tracking=true;
    if(msg==WM_SHOWWINDOW&&!wp){
        state->visible=false;
        KillTimer(window,ScrollIdleTimer);
    }
    auto result=DefSubclassProc(window,msg,wp,lp);
    if(!IsWindow(window))return result;
    if(track){
        state->tracking=false;
        if(state->visible)SetTimer(window,ScrollIdleTimer,ScrollIdleMs,nullptr);
    }
    if(input&&NativeScrollPosition(window)!=before)RevealScrollBar(window);
    if(!state->visible){
        if(msg==WM_NCHITTEST&&(result==HTVSCROLL||result==HTHSCROLL))return HTBORDER;
        if(msg==WM_PRINT&&(lp&PRF_NONCLIENT))PaintHiddenNativeBars(window,state->background,reinterpret_cast<HDC>(wp));
        if(input||msg==WM_NCPAINT||msg==WM_NCACTIVATE||msg==WM_PAINT||msg==WM_SETTEXT||msg==WM_SETFONT||
           msg==WM_WINDOWPOSCHANGED||msg==WM_STYLECHANGED||msg==WM_THEMECHANGED)
            PaintHiddenNativeBars(window,state->background);
    }
    return result;
}

LRESULT CALLBACK ComboScrollProc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(window,ComboScrollProc,id);
    const bool input=NativeScrollInput(msg)&&SendMessageW(window,CB_GETDROPPEDSTATE,0,0);
    COMBOBOXINFO info{sizeof(info)};
    if(input)GetComboBoxInfo(window,&info);
    const auto before=info.hwndList?NativeScrollPosition(info.hwndList):std::pair<int,int>{};
    const auto result=DefSubclassProc(window,msg,wp,lp);
    if(info.hwndList&&IsWindowVisible(info.hwndList)&&NativeScrollPosition(info.hwndList)!=before)
        RevealScrollBar(info.hwndList);
    return result;
}
}

void ThemeScrollBar(HWND window,COLORREF background,COLORREF thumb,void (*paintBackground)(HWND,HDC)){
    constexpr UINT_PTR id=1;
    DWORD_PTR data{};
    if(GetWindowSubclass(window,ScrollProc,id,&data)){
        auto& colors=*reinterpret_cast<ScrollColors*>(data);
        colors.background=background;
        colors.thumb=thumb;
        colors.paintBackground=paintBackground;
    }else{
        auto colors=std::make_unique<ScrollColors>(ScrollColors{background,thumb,paintBackground});
        if(!SetWindowSubclass(window,ScrollProc,id,reinterpret_cast<DWORD_PTR>(colors.get())))return;
        colors.release();
    }
    InvalidateRect(window,nullptr,FALSE);
}

void RevealScrollBar(HWND window){
    DWORD_PTR data{};
    if(GetWindowSubclass(window,ScrollProc,1,&data)){
        auto state=reinterpret_cast<ScrollColors*>(data);
        state->visible=true;
        InvalidateRect(window,nullptr,FALSE);
    }else if(GetWindowSubclass(window,NativeScrollProc,1,&data)){
        auto state=reinterpret_cast<NativeScrollState*>(data);
        if(!state->visible){
            state->visible=true;
            RedrawWindow(window,nullptr,nullptr,RDW_FRAME|RDW_INVALIDATE);
        }
    }else return;
    SetTimer(window,ScrollIdleTimer,ScrollIdleMs,nullptr);
}

void ThemeNativeScrollControl(HWND window,const ReminderContext& context){
    const auto theme=IsDark(context)?L"DarkMode_Explorer":L"Explorer";
    const auto background=Colors(context).surface;
    SetWindowTheme(window,theme,nullptr);
    COMBOBOXINFO combo{sizeof(combo)};
    if(GetComboBoxInfo(window,&combo)&&combo.hwndList){
        SetWindowSubclass(window,ComboScrollProc,1,0);
        window=combo.hwndList;
        SetWindowTheme(window,theme,nullptr);
    }
    DWORD_PTR data{};
    if(GetWindowSubclass(window,NativeScrollProc,1,&data))
        reinterpret_cast<NativeScrollState*>(data)->background=background;
    else{
        auto state=std::make_unique<NativeScrollState>(NativeScrollState{background});
        if(SetWindowSubclass(window,NativeScrollProc,1,reinterpret_cast<DWORD_PTR>(state.get())))state.release();
    }
    if(IsWindowVisible(window))RedrawWindow(window,nullptr,nullptr,RDW_FRAME|RDW_INVALIDATE);
}
}
