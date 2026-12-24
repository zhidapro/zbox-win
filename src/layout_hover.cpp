#include "layout_hover.hpp"
#include <uxtheme.h>
#include <windowsx.h>
namespace zbox::layout {
HWND Hover::keyboardMenu_{};
LRESULT CALLBACK Hover::KeyboardProc(int code,WPARAM message,LPARAM data){if(code==HC_ACTION&&(message==WM_KEYDOWN||message==WM_SYSKEYDOWN)){auto key=reinterpret_cast<KBDLLHOOKSTRUCT*>(data)->vkCode;if(key==VK_ESCAPE||key==VK_CONTROL||key==VK_LCONTROL||key==VK_RCONTROL)PostMessageW(keyboardMenu_,WM_APP+11,0,0);}return CallNextHookEx(nullptr,code,message,data);}
namespace {constexpr int order[]={4,5,2,3,6,7,8,9,1,0,10,11,12};bool Inside(RECT r,POINT p){return PtInRect(&r,p)!=FALSE;}int Y(int row){return 8+row*29+(row>=4?7:0)+(row>=8?7:0)+(row>=11?7:0);} HWND ForegroundRoot(){return GetAncestor(GetForegroundWindow(),GA_ROOTOWNER);} }
void DrawLayoutGlyph(HDC dc,std::string_view action,RECT r,COLORREF ink,COLORREF soft){
    ui::Box(dc,r,soft,ink,2);RECT inset{r.left+2,r.top+2,r.right-2,r.bottom-2};
    if(action=="previous"||action=="next"||action=="restore"){Text(dc,action=="previous"?L"←":action=="next"?L"→":L"↶",r,12,ink,true,DT_CENTER|DT_VCENTER|DT_SINGLELINE);return;}
    if(action=="center"){int x=(r.left+r.right)/2,y=(r.top+r.bottom)/2;inset={x-3,y-3,x+3,y+3};}
    else if(action!="maximize")inset=Geometry(action,inset,inset);
    Fill(dc,inset,ink);
}
Hover::Hover(HWND owner,DWORD excluded,Arranger& arranger,std::function<void(bool)> usage,std::function<void(Target,std::string_view)> apply):owner_(owner),excluded_(excluded),arranger_(arranger),usage_(std::move(usage)),apply_(std::move(apply)){
    buffered_=SUCCEEDED(BufferedPaintInit());
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=Proc;cls.lpszClassName=L"ZBox.Layout.Hover";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
    auto flags=WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST;
    anchor_=CreateWindowExW(flags|WS_EX_LAYERED,cls.lpszClassName,L"",WS_POPUP,0,0,0,0,owner,nullptr,cls.hInstance,this);SetLayeredWindowAttributes(anchor_,0,1,LWA_ALPHA);
    menu_=CreateWindowExW(flags,cls.lpszClassName,L"桌面排列",WS_POPUP,0,0,0,0,owner,nullptr,cls.hInstance,this);
}
Hover::~Hover(){Dismiss();DestroyWindow(menu_);DestroyWindow(anchor_);if(buffered_)BufferedPaintUnInit();}
void Hover::Configure(bool enabled,const ui::ReminderContext& context){enabled_=enabled;context_=context;lastProbe_=0;stationary_=false;ui::ThemeWindow(menu_,context);if(!enabled)Dismiss();InvalidateRect(menu_,nullptr,FALSE);}
void Hover::Dismiss(bool block){if(keyboard_){UnhookWindowsHookEx(keyboard_);keyboard_=nullptr;keyboardMenu_=nullptr;}if(visible_){visible_=false;ShowWindow(menu_,SW_HIDE);usage_(false);}if(IsWindowVisible(anchor_))ShowWindow(anchor_,SW_HIDE);outside_=0;selected_=-1;if(block)blocked_=true;}
bool Hover::Available(int row){if(row<0||row>=13)return false;auto i=order[row];return i==10?arranger_.CanRestore(target_):i>=11?Monitors().size()>1:true;}
int Hover::Row(POINT p)const{ScreenToClient(menu_,&p);int y=MulDiv(p.y,96,GetDpiForWindow(menu_));for(int i=0;i<13;++i)if(y>=Y(i)&&y<Y(i)+27)return i;return -1;}
void Hover::SelectRow(int row){
    if(row==selected_)return;
    const int previous=std::exchange(selected_,row);
    RECT client{};GetClientRect(menu_,&client);
    for(const int changed:{previous,row})if(changed>=0){
        const RECT dirty{Scale(menu_,8),Scale(menu_,Y(changed)),client.right-Scale(menu_,8),Scale(menu_,Y(changed)+27)};
        InvalidateRect(menu_,&dirty,FALSE);
    }
}
void Hover::Forward(bool right){Dismiss(true);INPUT input[2]{};for(auto&i:input)i.type=INPUT_MOUSE;input[0].mi.dwFlags=right?MOUSEEVENTF_RIGHTDOWN:MOUSEEVENTF_LEFTDOWN;input[1].mi.dwFlags=right?MOUSEEVENTF_RIGHTUP:MOUSEEVENTF_LEFTUP;SendInput(2,input,sizeof(INPUT));}
void Hover::Tick(){
    POINT p{};GetCursorPos(&p);auto now=GetTickCount64();
    stationary_=lastProbe_&&p.x==pointer_.x&&p.y==pointer_.y;pointer_=p;
    if(!enabled_){Dismiss();return;}if(GetAsyncKeyState(VK_CONTROL)&0x8000||GetAsyncKeyState(VK_ESCAPE)&0x8000){Dismiss(true);return;}
    if(blocked_){if(Inside(button_,p))return;blocked_=false;}
    if(IsWindowVisible(anchor_)){
        RECT current{};
        const auto foreground=ForegroundRoot();
        if(!Valid(target_,excluded_)||!GetWindowRect(target_.window,&current)||!Near(current,frame_)||
            HoverFocusChanged(foreground_,GetAncestor(target_.window,GA_ROOTOWNER),foreground)){Dismiss(true);return;}
        if(foreground)foreground_=foreground;
        RECT menuRect{};GetWindowRect(menu_,&menuRect);
        const bool inMenu=visible_&&Inside(menuRect,p),inButton=Inside(button_,p);
        if((GetAsyncKeyState(VK_LBUTTON)&0x8000||GetAsyncKeyState(VK_RBUTTON)&0x8000)&&!inButton&&!inMenu){Dismiss(true);return;}
        if(!inButton&&!inMenu&&!(visible_&&InHoverGap(button_,menuRect,p))){
            if(!outside_)outside_=now;
            if(now-outside_>=350)Dismiss();
            return;
        }
        outside_=0;
        if(!visible_&&now-entered_>=180){
            MONITORINFO monitor{sizeof(monitor)};
            GetMonitorInfoW(MonitorFromRect(&button_,MONITOR_DEFAULTTONEAREST),&monitor);
            const int width=Scale(anchor_,220),height=Scale(anchor_,Y(12)+35);
            const int x=std::clamp(button_.right-width,monitor.rcWork.left,std::max(monitor.rcWork.left,monitor.rcWork.right-width));
            int y=button_.bottom+Scale(anchor_,4);
            if(y+height>monitor.rcWork.bottom)y=std::max(monitor.rcWork.top,button_.top-height);
            if(SetWindowPos(menu_,HWND_TOPMOST,x,y,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW)){
                visible_=true;
                InvalidateRect(menu_,nullptr,FALSE);
                UpdateWindow(menu_);
                usage_(true);
            }
        }
        SelectRow(inMenu?Row(p):-1);
        return;
    }
    auto window=GetAncestor(WindowFromPoint(p),GA_ROOT);
    if(stationary_&&window==pointerWindow_&&now-lastProbe_<400)return;
    pointerWindow_=window;lastProbe_=now;
    RECT wr{};if(!window||!GetWindowRect(window,&wr))return;auto dpi=GetDpiForWindow(window);
    if(p.y>wr.top+GetSystemMetricsForDpi(SM_CYCAPTION,dpi)+GetSystemMetricsForDpi(SM_CYFRAME,dpi)+16)return;
    auto target=Identify(window,excluded_);if(!target.window)return;
    TITLEBARINFOEX info{};info.cbSize=sizeof(info);DWORD_PTR value{};
    SendMessageTimeoutW(window,WM_GETTITLEBARINFOEX,0,reinterpret_cast<LPARAM>(&info),SMTO_ABORTIFHUNG,40,&value);RECT candidate=info.rgrect[3];
    bool native=!(info.rgstate[3]&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_UNAVAILABLE))&&Inside(candidate,p);
    if(!native){if(!SendMessageTimeoutW(window,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y),SMTO_ABORTIFHUNG,40,&value)||value!=HTMAXBUTTON)return;
        candidate={p.x,p.y,p.x+1,p.y+1};auto hit=[&](int x,int y){DWORD_PTR v{};return SendMessageTimeoutW(window,WM_NCHITTEST,0,MAKELPARAM(x,y),SMTO_ABORTIFHUNG,15,&v)&&v==HTMAXBUTTON;};
        while(candidate.left>wr.left&&p.x-candidate.left<180&&hit(candidate.left-1,p.y))--candidate.left;
        while(candidate.right<wr.right&&candidate.right-p.x<180&&hit(candidate.right,p.y))++candidate.right;
        while(candidate.top>wr.top&&p.y-candidate.top<100&&hit(p.x,candidate.top-1))--candidate.top;
        while(candidate.bottom<wr.bottom&&candidate.bottom-p.y<100&&hit(p.x,candidate.bottom))++candidate.bottom;
    }
    if(candidate.right<=candidate.left||candidate.bottom<=candidate.top||candidate.left<wr.left||candidate.right>wr.right)return;
    if(!GetWindowRect(window,&frame_))return;
    target_=target;button_=candidate;foreground_=ForegroundRoot();entered_=GetTickCount64();
    if(!SetWindowPos(anchor_,HWND_TOPMOST,button_.left,button_.top,button_.right-button_.left,button_.bottom-button_.top,SWP_NOACTIVATE|SWP_SHOWWINDOW))return;
    keyboardMenu_=menu_;keyboard_=SetWindowsHookExW(WH_KEYBOARD_LL,KeyboardProc,GetModuleHandleW(nullptr),0);
    TRACKMOUSEEVENT track{sizeof(track),TME_CANCEL|TME_HOVER|TME_NONCLIENT,window,0};TrackMouseEvent(&track);
}
void Hover::Paint(HWND window,HDC dc){auto colors=ui::Colors(context_);RECT bounds{};GetClientRect(window,&bounds);Fill(dc,bounds,colors.surface);ui::Box(dc,bounds,colors.surface,ui::DialogBorder(context_),Scale(window,10));auto face=Font(type::body,GetDpiForWindow(window));auto previous=SelectObject(dc,face);SetBkMode(dc,TRANSPARENT);for(int row=0;row<13;++row){int y=Y(row);RECT rect{Scale(window,8),Scale(window,y),bounds.right-Scale(window,8),Scale(window,y+27)};bool available=Available(row);auto color=available?colors.ink:colors.secondary;if(row==selected_&&available)ui::Box(dc,rect,colors.soft,colors.soft,Scale(window,5));auto action=Actions[order[row]];DrawLayoutGlyph(dc,action.id,{Scale(window,15),Scale(window,y+6),Scale(window,37),Scale(window,y+20)},available?colors.accent:colors.secondary,colors.surface);rect.left=Scale(window,48);SetTextColor(dc,color);DrawTextW(dc,context_.english?action.en:action.zh,-1,&rect,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);if(row==3||row==7||row==10)Fill(dc,{Scale(window,8),Scale(window,y+31),bounds.right-Scale(window,8),Scale(window,y+32)},colors.line);}SelectObject(dc,previous);DeleteObject(face);}
LRESULT CALLBACK Hover::Proc(HWND w,UINT m,WPARAM wp,LPARAM lp){auto self=reinterpret_cast<Hover*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){self=static_cast<Hover*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}if(!self)return DefWindowProcW(w,m,wp,lp);if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;if(m==WM_MOUSEWHEEL||m==WM_MOUSEHWHEEL){self->Dismiss(true);return 0;}if(m==WM_ERASEBKGND)return 1;
    if(m==WM_APP+11){self->Dismiss(true);return 0;}
    if(w==self->anchor_){if(m==WM_LBUTTONDOWN||m==WM_RBUTTONDOWN)return 0;if(m==WM_LBUTTONUP||m==WM_RBUTTONUP){self->Forward(m==WM_RBUTTONUP);return 0;}}
    if(w==self->menu_){
        if(m==WM_PAINT){
            PAINTSTRUCT paint{};auto dc=BeginPaint(w,&paint);
            if(!IsRectEmpty(&paint.rcPaint)){
                HDC buffer{};
                const auto frame=BeginBufferedPaint(dc,&paint.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&buffer);
                self->Paint(w,frame?buffer:dc);
                if(frame)EndBufferedPaint(frame,TRUE);
            }
            EndPaint(w,&paint);return 0;
        }
        if(m==WM_LBUTTONUP){POINT p{};GetCursorPos(&p);auto row=self->Row(p);bool available=self->Available(row);self->Dismiss(true);if(available)self->apply_(self->target_,Actions[order[row]].id);return 0;}
    }
    return DefWindowProcW(w,m,wp,lp);
}
}
