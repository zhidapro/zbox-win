#include "image.hpp"
#include "pin_adjustment.hpp"
#include "ipc.hpp"
#include "host_preferences.hpp"
#include <thread>
#include <atomic>
#include <cmath>
#include <imm.h>
#include "ui.hpp"
#include "light_app_titlebar.hpp"
#include "native_endpoint.hpp"
#include "recovery_ui.hpp"
#include <charconv>
#include <sstream>
#include <commctrl.h>
#include <uxtheme.h>
#include <windowsx.h>
#pragma comment(lib,"comctl32.lib")

using namespace zbox;
namespace {
constexpr UINT CommandMessage=WM_APP+1;
constexpr UINT NativeRequest=WM_APP+2,ParentClosed=WM_APP+3;
constexpr UINT PinIdle=WM_APP+4;
constexpr int ToolbarWidth=480,ToolbarHeight=54;
enum ToolbarControl { TopLabel=1, ZoomSlider, ZoomLabel, OpacityLabel, OpacitySlider, AlphaLabel, SettingsButton };
std::unique_ptr<NativeEndpoint> endpoint;
ui::ReminderContext context;
bool closeReminder=false;
std::map<uint64_t,ControlMessage> replies;
uint64_t sequence=0;
HWND emptyWindow{};
ui::LightAppTitleBar emptyTitleBar;
bool emptyCounted=false;
std::filesystem::path dataRoot;
std::optional<POINT> lastPosition;
Channel channel;
HWND controller{};
std::vector<HWND> windows;
bool hidden=false, closing=false, settingsInFront=false, pinWindowSettings=false;
uint64_t pendingRequest=0;
struct Pin {
    Handle mapping;
    const BYTE* view=nullptr;
    Image owned;
    uint32_t width=0,height=0;
    double zoom=1;
    BYTE alpha=255;
    bool top=true,zooming=false;
    std::string usageID;
    bool counted=false;
    HWND toolbar{},zoomSlider{},alphaSlider{};
    HBRUSH toolbarBrush{};HFONT toolbarFont{},valueFont{};
    ~Pin() { if(toolbarBrush)DeleteObject(toolbarBrush);if(toolbarFont)DeleteObject(toolbarFont);if(valueFont)DeleteObject(valueFont);if(view) UnmapViewOfFile(view); }
    const BYTE* Pixels() const { return view ? view : owned.pixels.data(); }
};
void SetPinsHidden(bool value,int show=SW_SHOWNOACTIVATE){hidden=value;for(auto window:windows){ShowWindow(window,value?SW_HIDE:show);auto pin=reinterpret_cast<Pin*>(GetWindowLongPtrW(window,GWLP_USERDATA));if(pin&&pin->toolbar)ShowWindow(pin->toolbar,value?SW_HIDE:SW_SHOWNOACTIVATE);}}
void SyncSlider(HWND slider,int value,HWND label,int percent) {
    if(SendMessageW(slider,TBM_GETPOS,0,0)!=value)SendMessageW(slider,TBM_SETPOS,TRUE,value);
    const auto text=std::to_wstring(percent)+L"%";
    wchar_t current[8]{};
    GetWindowTextW(label,current,static_cast<int>(std::size(current)));
    if(text!=current)SetWindowTextW(label,text.c_str());
}
void SyncZoom(const Pin& p) {
    const int value=static_cast<int>(std::lround(p.zoom*100));
    SyncSlider(p.zoomSlider,value,GetDlgItem(p.toolbar,ZoomLabel),value);
}
void SyncOpacity(const Pin& p) {
    SyncSlider(p.alphaSlider,p.alpha,GetDlgItem(p.toolbar,AlphaLabel),static_cast<int>(std::lround(p.alpha*100.0/255)));
}
void SyncTop(const Pin& p) {
    SetDlgItemTextW(p.toolbar,TopLabel,p.top?(context.english?L"On top":L"置顶"):(context.english?L"Normal":L"普通"));
}
void RefreshControls(Pin& p,UINT dpi) {
    if(!p.toolbar)return;
    const auto palette=ui::Colors(context);
    if(auto brush=CreateSolidBrush(palette.surface)){
        if(p.toolbarBrush)DeleteObject(p.toolbarBrush);
        p.toolbarBrush=brush;
    }
    auto setFont=[&](HFONT& current,TextStyle style,int first,int second){
        if(auto font=Font(style,dpi)){
            for(int id:{first,second})SendDlgItemMessageW(p.toolbar,id,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
            if(auto old=std::exchange(current,font))DeleteObject(old);
        }
    };
    setFont(p.toolbarFont,type::badge,TopLabel,OpacityLabel);
    setFont(p.valueFont,type::caption,ZoomLabel,AlphaLabel);
    SetWindowTextW(p.toolbar,context.english?L"Pinned image controls":L"贴图工具栏");
    SyncTop(p);
    SetWindowTextW(p.zoomSlider,context.english?L"Zoom":L"缩放");
    SetDlgItemTextW(p.toolbar,OpacityLabel,context.english?L"Opacity":L"透明度");
    SetWindowTextW(p.alphaSlider,context.english?L"Opacity":L"透明度");
    SetDlgItemTextW(p.toolbar,SettingsButton,context.english?L"Open light app settings":L"打开轻应用设置");
    const int positions[][2]={{32,48},{82,104},{194,44},{253,53},{307,86},{401,38},{439,32}};
    auto batch=BeginDeferWindowPos(SettingsButton);
    for(int id=TopLabel;batch&&id<=SettingsButton;++id){
        if(auto child=GetDlgItem(p.toolbar,id))batch=DeferWindowPos(batch,child,nullptr,MulDiv(positions[id-1][0],dpi,96),
            MulDiv(12,dpi,96),MulDiv(positions[id-1][1],dpi,96),MulDiv(30,dpi,96),SWP_NOZORDER|SWP_NOACTIVATE);
    }
    if(batch)EndDeferWindowPos(batch);
    RedrawWindow(p.toolbar,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_NOERASE);
}
void PositionControls(HWND hwnd,const Pin& p) {
    if(!p.toolbar||IsIconic(hwnd))return;
    RECT r{};GetWindowRect(hwnd,&r);
    const int width=Scale(hwnd,ToolbarWidth),height=Scale(hwnd,ToolbarHeight);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
    const auto work=monitor.rcWork;
    const int x=std::clamp(r.left+(r.right-r.left)/2-width/2,work.left,std::max(work.left,work.right-width));
    const int gap=Scale(hwnd,8);
    if(r.top<work.top+height+gap){
        SetWindowPos(hwnd,nullptr,r.left,work.top+height+gap,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        GetWindowRect(hwnd,&r);
    }
    const int y=std::clamp(r.top-height-gap,work.top,std::max(work.top,work.bottom-height));
    RECT current{},target{x,y,x+width,y+height};GetWindowRect(p.toolbar,&current);
    if(EqualRect(&current,&target))return;
    SetWindowPos(p.toolbar,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
}
void ApplyTopmost(HWND hwnd,const Pin& p) {
    const HWND order=p.top&&!settingsInFront?HWND_TOPMOST:HWND_NOTOPMOST;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    SetWindowPos(hwnd,order,0,0,0,0,flags);
    if(p.toolbar)SetWindowPos(p.toolbar,order,0,0,0,0,flags);
}
void SettingsInFront(bool value) {
    if(settingsInFront==value)return;
    settingsInFront=value;
    for(auto window:windows)if(auto p=reinterpret_cast<Pin*>(GetWindowLongPtrW(window,GWLP_USERDATA)))ApplyTopmost(window,*p);
}
void Respond(Op op, uint64_t request) {
    if(endpoint){auto found=replies.find(request);if(found==replies.end())return;auto value=std::move(found->second);replies.erase(found);endpoint->Reply(value,{{"status",op==Op::Cancel?"cancelled":"shown"}});return;}
    Message m; m.op=op; m.request=request; m.code=static_cast<uint32_t>(windows.size()); channel.Send(m);
}
bool ConfirmClose(HWND owner){return !endpoint||!closeReminder||ui::ConfirmReminder(owner,{{L"关闭提醒",L"关闭后将移除当前贴图。",L"原始图片不会被删除。",L"关闭贴图",L"保留贴图"},{L"Close reminder",L"Closing removes the displayed images.",L"Original files will be kept.",L"Close images",L"Keep images"}},context);}
void LoadPosition() {
    try {
        std::istringstream input(ReadLightAppDocument(dataRoot,"official.pin","window.txt",64));
        POINT point{};
        std::string extra;
        if(input>>point.x>>point.y&&!(input>>extra))lastPosition=point;
    } catch(const std::exception&) { /* A missing or unreadable position uses the screen center. */ }
}
void RememberPosition(HWND window) {
    RECT bounds{};
    if(IsIconic(window)||!GetWindowRect(window,&bounds))return;
    if(lastPosition&&lastPosition->x==bounds.left&&lastPosition->y==bounds.top)return;
    lastPosition=POINT{bounds.left,bounds.top};
    if(dataRoot.empty())return;
    try {
        SaveLightAppDocument(dataRoot,"official.pin","window.txt",
            std::to_string(bounds.left)+" "+std::to_string(bounds.top),64);
    } catch(const std::exception&) { /* Keep the position for this session. */ }
}
RECT PlacementWorkArea() {
    POINT anchor{};
    if(lastPosition)anchor=*lastPosition;
    else GetCursorPos(&anchor);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST),&monitor);
    return monitor.rcWork;
}
POINT WindowPosition(const RECT& work,int width,int height,int offset=0) {
    const auto x=lastPosition?lastPosition->x:work.left+(work.right-work.left-width)/2;
    const auto y=lastPosition?lastPosition->y:work.top+(work.bottom-work.top-height)/2;
    const auto right=std::max(work.left,work.right-width),bottom=std::max(work.top,work.bottom-height);
    return {
        static_cast<LONG>(std::clamp<long long>(x+static_cast<long long>(offset),work.left,right)),
        static_cast<LONG>(std::clamp<long long>(y+static_cast<long long>(offset),work.top,bottom))
    };
}
void Resize(HWND hwnd, Pin& pin) {
    const int inset=Scale(hwnd,2);
    const int width=std::max(Scale(hwnd,300),static_cast<int>(std::lround(pin.width*pin.zoom)))+2*inset;
    const int height=std::max(Scale(hwnd,50),static_cast<int>(std::lround(pin.height*pin.zoom)))+2*inset;
    RECT previous{};GetWindowRect(hwnd,&previous);
    if(width==previous.right-previous.left&&height==previous.bottom-previous.top)return;
    const int center=previous.left+(previous.right-previous.left)/2;
    // Resizing around the top center moves the image's left edge, not the toolbar.
    pin.zooming=true;
    SetWindowPos(hwnd,nullptr,center-width/2,previous.top,width,height,
        SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOCOPYBITS);
    pin.zooming=false;
    if(IsWindowVisible(hwnd))UpdateWindow(hwnd);
}
void SetZoom(HWND hwnd,Pin& p,double zoom) {
    if(p.zoom==zoom)return;
    p.zoom=zoom;
    Resize(hwnd,p);
    SyncZoom(p);
    if(p.zoomSlider)InvalidateRect(p.zoomSlider,nullptr,FALSE);
}
void SetOpacity(HWND hwnd,Pin& p,BYTE alpha) {
    if(p.alpha==alpha)return;
    p.alpha=alpha;
    SetLayeredWindowAttributes(hwnd,0,alpha,LWA_ALPHA);
    SyncOpacity(p);
    if(p.alphaSlider)InvalidateRect(p.alphaSlider,nullptr,FALSE);
}
void ToggleTop(HWND hwnd,Pin& p) {
    p.top=!p.top;
    SyncTop(p);
    RECT icon{Scale(hwnd,10),Scale(hwnd,18),Scale(hwnd,28),Scale(hwnd,36)};
    if(p.toolbar)InvalidateRect(p.toolbar,&icon,FALSE);
    ApplyTopmost(hwnd,p);
}
LRESULT CALLBACK SliderProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,SliderProc,id);
    if(msg==WM_LBUTTONDOWN){
        RECT thumb{},channelRect{};
        SendMessageW(hwnd,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
        const int x=GET_X_LPARAM(lp);
        if(x<thumb.left||x>=thumb.right){
            SendMessageW(hwnd,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channelRect));
            const int inset=(thumb.right-thumb.left)/2;
            const int left=channelRect.left+inset,right=channelRect.right-inset;
            const int min=static_cast<int>(SendMessageW(hwnd,TBM_GETRANGEMIN,0,0));
            const int max=static_cast<int>(SendMessageW(hwnd,TBM_GETRANGEMAX,0,0));
            const int value=min+MulDiv(std::clamp(x,left,std::max(left,right))-left,max-min,std::max(1,right-left));
            SendMessageW(hwnd,TBM_SETPOS,TRUE,value);
            SendMessageW(GetParent(hwnd),WM_HSCROLL,MAKEWPARAM(TB_THUMBTRACK,value),reinterpret_cast<LPARAM>(hwnd));
            SendMessageW(hwnd,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
            lp=MAKELPARAM((thumb.left+thumb.right)/2,(thumb.top+thumb.bottom)/2);
        }
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
LRESULT DrawSlider(const NMCUSTOMDRAW& item) {
    if(item.dwDrawStage!=CDDS_PREPAINT)return CDRF_DODEFAULT;
    const auto slider=item.hdr.hwndFrom;
    const auto palette=ui::Colors(context);
    RECT client{},channelRect{},thumb{};
    GetClientRect(slider,&client);
    SendMessageW(slider,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channelRect));
    SendMessageW(slider,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
    const int middle=(thumb.top+thumb.bottom)/2;
    const int half=Scale(slider,2), radius=Scale(slider,8), center=(thumb.left+thumb.right)/2;
    const bool focused=GetFocus()==slider&&!(SendMessageW(slider,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS);
    Fill(item.hdc,client,palette.surface);
    ui::Box(item.hdc,{channelRect.left,middle-half,channelRect.right,middle+half},palette.line,palette.line,half);
    const auto edge=focused||GetCapture()==slider?palette.accent:ui::IsDark(context)?palette.secondary:palette.line;
    ui::Box(item.hdc,{center-radius,middle-radius,center+radius+1,middle+radius+1},palette.surface,edge,radius+1);
    return CDRF_SKIPDEFAULT;
}
LRESULT CALLBACK PinToolbarProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto p=reinterpret_cast<Pin*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE){
        p=static_cast<Pin*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));
    }
    if(!p)return DefWindowProcW(hwnd,msg,wp,lp);
    const auto owner=GetWindow(hwnd,GW_OWNER);
    switch(msg){
    case WM_NCDESTROY:
        if(p->toolbar==hwnd)p->toolbar=nullptr;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
        break;
    case WM_ACTIVATE:
        if(LOWORD(wp)!=WA_INACTIVE)SettingsInFront(false);
        break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        PAINTSTRUCT paint{};auto dc=BeginPaint(hwnd,&paint);
        RECT client{};GetClientRect(hwnd,&client);
        const auto palette=ui::Colors(context);
        Fill(dc,client,palette.surface);
        ui::Box(dc,client,palette.surface,palette.line,Scale(hwnd,9));
        auto s=[hwnd](int n){return Scale(hwnd,n);};
        ui::Icon(dc,L"pin",{s(10),s(18),s(28),s(36)},false,false,p->top?palette.ink:palette.secondary);
        Fill(dc,{s(243),s(16),s(244),s(38)},palette.line);
        EndPaint(hwnd,&paint);return 0;
    }
    case WM_CTLCOLORSTATIC:if(p->toolbarBrush){
        const auto dc=reinterpret_cast<HDC>(wp);
        const auto palette=ui::Colors(context);
        const auto id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        SetTextColor(dc,id==TopLabel||id==OpacityLabel?palette.ink:palette.secondary);
        SetBkColor(dc,palette.surface);
        return reinterpret_cast<LRESULT>(p->toolbarBrush);
    }break;
    case WM_NOTIFY:{
        const auto item=reinterpret_cast<NMCUSTOMDRAW*>(lp);
        if(item->hdr.code==NM_CUSTOMDRAW&&(item->hdr.hwndFrom==p->zoomSlider||item->hdr.hwndFrom==p->alphaSlider))return DrawSlider(*item);
        break;
    }
    case WM_DRAWITEM:if(wp==SettingsButton){
        const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        const auto palette=ui::Colors(context);
        const auto fill=ui::ButtonFill(item,palette.surface,palette.ink);
        Fill(item.hDC,item.rcItem,palette.surface);
        ui::Box(item.hDC,item.rcItem,fill,palette.line,Scale(hwnd,7));
        auto icon=item.rcItem;InflateRect(&icon,-Scale(hwnd,8),-Scale(hwnd,7));
        ui::Icon(item.hDC,L"settings",icon,false,false,item.itemState&ODS_DISABLED?palette.secondary:palette.ink);
        return TRUE;
    }break;
    case WM_HSCROLL:{
        const auto control=reinterpret_cast<HWND>(lp);
        if(control==p->zoomSlider)SetZoom(owner,*p,SendMessageW(control,TBM_GETPOS,0,0)/100.0);
        else if(control==p->alphaSlider)SetOpacity(owner,*p,static_cast<BYTE>(SendMessageW(control,TBM_GETPOS,0,0)));
        if(control&&(control==p->zoomSlider||control==p->alphaSlider)&&LOWORD(wp)==TB_ENDTRACK)InvalidateRect(control,nullptr,FALSE);
        return 0;
    }
    case WM_COMMAND:if(LOWORD(wp)==SettingsButton&&HIWORD(wp)==BN_CLICKED&&endpoint&&pinWindowSettings){
        SettingsInFront(true);
        try{endpoint->OpenSettings();}catch(const ControlChannelError&){SettingsInFront(false);}
        return 0;
    }break;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void CreateControls(HWND owner,Pin& p) {
    const auto dpi=GetDpiForWindow(owner);
    p.toolbar=CreateWindowExW(WS_EX_TOOLWINDOW,L"ZboxPinToolbar",context.english?L"Pinned image controls":L"贴图工具栏",WS_POPUP|WS_CLIPCHILDREN,
        0,0,Scale(owner,ToolbarWidth),Scale(owner,ToolbarHeight),owner,nullptr,GetModuleHandleW(nullptr),&p);
    if(!p.toolbar)return;
    const DWM_WINDOW_CORNER_PREFERENCE corners=DWMWCP_ROUND;
    DwmSetWindowAttribute(p.toolbar,DWMWA_WINDOW_CORNER_PREFERENCE,&corners,sizeof(corners));
    auto add=[&](const wchar_t* cls,DWORD style,int id){
        return CreateWindowExW(0,cls,L"",WS_CHILD|WS_VISIBLE|style,0,0,0,0,p.toolbar,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    };
    add(L"STATIC",SS_CENTERIMAGE,TopLabel);
    p.zoomSlider=add(TRACKBAR_CLASSW,TBS_HORZ|TBS_NOTICKS|WS_TABSTOP,ZoomSlider);
    add(L"STATIC",SS_CENTERIMAGE,ZoomLabel);
    add(L"STATIC",SS_CENTERIMAGE,OpacityLabel);
    p.alphaSlider=add(TRACKBAR_CLASSW,TBS_HORZ|TBS_NOTICKS|WS_TABSTOP,OpacitySlider);
    add(L"STATIC",SS_CENTERIMAGE,AlphaLabel);
    add(L"BUTTON",BS_OWNERDRAW|WS_TABSTOP|(pinWindowSettings?0:WS_DISABLED),SettingsButton);
    SendMessageW(p.zoomSlider,TBM_SETRANGE,FALSE,MAKELPARAM(10,400));
    SendMessageW(p.alphaSlider,TBM_SETRANGE,FALSE,MAKELPARAM(38,255));
    SetWindowSubclass(p.zoomSlider,SliderProc,1,0);
    SetWindowSubclass(p.alphaSlider,SliderProc,1,0);
    RefreshControls(p,dpi);
    SyncZoom(p);SyncOpacity(p);
    PositionControls(owner,p);
    ApplyTopmost(owner,p);
    ShowWindow(p.toolbar,SW_SHOWNOACTIVATE);
}
void FillOutside(HDC dc,RECT outer,RECT inner,COLORREF color) {
    Fill(dc,{outer.left,outer.top,outer.right,inner.top},color);
    Fill(dc,{outer.left,inner.bottom,outer.right,outer.bottom},color);
    Fill(dc,{outer.left,inner.top,inner.left,inner.bottom},color);
    Fill(dc,{inner.right,inner.top,outer.right,inner.bottom},color);
}
void DrawPin(HWND hwnd,HDC dc,const Pin& p,RECT client) {
    const auto palette=ui::Colors(context);
    const int inset=Scale(hwnd,2);
    RECT picture=client;
    InflateRect(&picture,-inset,-inset);
    if(IsRectEmpty(&picture)){Fill(dc,client,palette.accent);return;}
    FillOutside(dc,client,picture,palette.accent);
    const zbox::pin::Size available{picture.right-picture.left,picture.bottom-picture.top};
    const auto fit=zbox::pin::FitPicture({static_cast<int>(p.width),static_cast<int>(p.height)},available);
    const auto inner=picture;
    picture.left+=(available.width-fit.width)/2;
    picture.top+=(available.height-fit.height)/2;
    picture.right=picture.left+fit.width;
    picture.bottom=picture.top+fit.height;
    if(fit.width!=available.width||fit.height!=available.height)FillOutside(dc,inner,picture,palette.surface);
    DrawImage(dc,p.Pixels(),p.width,p.height,picture);
}
LRESULT CALLBACK PinProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto pin=reinterpret_cast<Pin*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE) { pin=static_cast<Pin*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams); SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(pin)); ImmAssociateContext(hwnd,nullptr); }
    if(!pin) return DefWindowProcW(hwnd,msg,wp,lp);
    if(msg==WM_MEASUREITEM&&ui::MeasureMenu(hwnd,*reinterpret_cast<MEASUREITEMSTRUCT*>(lp)))return TRUE;
    if(msg==WM_DRAWITEM&&ui::DrawMenu(hwnd,*reinterpret_cast<DRAWITEMSTRUCT*>(lp),context))return TRUE;
    switch(msg) {
    case WM_SETTINGCHANGE:case WM_THEMECHANGED:if(endpoint){auto icon=ui::ManifestIcon(ReadOwnNativeManifest(),context);if(!icon.empty())ui::UseLightAppIcon(ExeDirectory()/icon);ui::ApplyLightAppIcon(hwnd,context);}ui::ThemeWindow(hwnd,context);RefreshControls(*pin,GetDpiForWindow(hwnd));return 0;
    case WM_ERASEBKGND: return 1;
    case WM_ACTIVATE:if(LOWORD(wp)!=WA_INACTIVE)SettingsInFront(false);break;
    case WM_SHOWWINDOW:if(!wp&&endpoint&&pin->counted){endpoint->Usage(pin->usageID,false);pin->counted=false;}break;
    case WM_SIZE: if(wp==SIZE_MINIMIZED&&endpoint&&pin->counted){endpoint->Usage(pin->usageID,false);pin->counted=false;}InvalidateRect(hwnd,nullptr,FALSE);return 0;
    case WM_MOVE:if(!pin->zooming)PositionControls(hwnd,*pin);return 0;
    case WM_EXITSIZEMOVE:RememberPosition(hwnd);return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
        RECT client{},dirty{};GetClientRect(hwnd,&client);
        if(GetClipBox(dc,&dirty)>NULLREGION&&pin->Pixels()){
            HDC buffer{};
            auto frame=BeginBufferedPaint(dc,&dirty,BPBF_COMPATIBLEBITMAP,nullptr,&buffer);
            DrawPin(hwnd,frame?buffer:dc,*pin,client);
            if(frame)EndBufferedPaint(frame,TRUE);
        }
        EndPaint(hwnd,&ps);
        if(endpoint&&!pin->counted&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)){pin->counted=true;endpoint->Usage(pin->usageID,true);}
        return 0;
    }
    case WM_LBUTTONDOWN:{
        POINT cursor{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd,&cursor);
        SendMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,MAKELPARAM(cursor.x,cursor.y));
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta=GET_WHEEL_DELTA_WPARAM(wp);
        if(GetKeyState(VK_CONTROL)<0) {
            SetOpacity(hwnd,*pin,static_cast<BYTE>(zbox::pin::Opacity(pin->alpha,delta)));
        } else SetZoom(hwnd,*pin,zbox::pin::Zoom(pin->zoom,delta));
        return 0;
    }
    case WM_KEYDOWN:
        if(wp==VK_ESCAPE) SendMessageW(hwnd,WM_CLOSE,0,0);
        else if(wp=='T')ToggleTop(hwnd,*pin);
        else if(wp=='0')SetZoom(hwnd,*pin,1);
        return 0;
    case WM_CONTEXTMENU: {
        auto selected=ui::PopupMenu(hwnd,{{1,context.english?L"Always on top (T)":L"置顶 (T)",pin->top},{2,context.english?L"Original size (0)":L"恢复原始尺寸 (0)"},{3,context.english?L"Close image (Esc)":L"关闭这张贴图 (Esc)"}},context);
        if(selected==1)ToggleTop(hwnd,*pin);else if(selected==2)SetZoom(hwnd,*pin,1);else if(selected==3)SendMessageW(hwnd,WM_CLOSE,0,0);
        return 0;
    }
    case WM_CLOSE: if(ConfirmClose(hwnd))DestroyWindow(hwnd);return 0;
    case WM_DPICHANGED:{
        if(pin->zooming)return 0;
        const auto r=reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd,nullptr,r->left,r->top,0,0,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSIZE);
        Resize(hwnd,*pin);
        PositionControls(hwnd,*pin);
        RefreshControls(*pin,HIWORD(wp));
        return 0;
    }
    case WM_DESTROY:if(windows.size()==1&&windows.front()==hwnd&&!emptyWindow)RememberPosition(hwnd);break;
    case WM_NCDESTROY:
        if(endpoint&&pin->counted){try{endpoint->Usage(pin->usageID,false);}catch(...){}}
        if(pin->toolbar)DestroyWindow(pin->toolbar);windows.erase(std::remove(windows.begin(),windows.end(),hwnd),windows.end()); delete pin; SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
        if(windows.empty()&&!closing) PostMessageW(controller,PinIdle,0,0);
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void OpenPin(std::unique_ptr<Pin> pin,uint64_t request) {
    auto bytes=ImageBytes(pin->width,pin->height);if(windows.size()>=63)throw std::runtime_error("pin_window_limit");for(auto window:windows){auto existing=reinterpret_cast<Pin*>(GetWindowLongPtrW(window,GWLP_USERDATA));bytes+=ImageBytes(existing->width,existing->height);}if(bytes>256ull*1024*1024)throw std::runtime_error("pin_image_budget");
    if(endpoint)pin->usageID="pin-"+std::to_string(++pendingRequest);
    const auto work=PlacementWorkArea();
    double maxW=(work.right-work.left)*0.65,maxH=(work.bottom-work.top)*0.65;
    pin->zoom=std::max(0.1,std::min({1.0,maxW/pin->width,maxH/pin->height}));
    auto raw=pin.release();
    const int offset=static_cast<int>(windows.size()%8)*28;
    const auto start=WindowPosition(work,400,300,offset);
    auto hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TOPMOST,L"ZboxPin",context.english?L"Pinned image · ZBox":L"贴图 · ZBox",WS_POPUP,
        start.x,start.y,400,300,nullptr,nullptr,GetModuleHandleW(nullptr),raw);
    if(!hwnd) { delete raw; throw std::runtime_error("Could not create pin window"); }
    const DWM_WINDOW_CORNER_PREFERENCE corners=DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd,DWMWA_WINDOW_CORNER_PREFERENCE,&corners,sizeof(corners));
    if(hidden) SetPinsHidden(false);
    windows.push_back(hwnd); hidden=false; Resize(hwnd,*raw);
    RECT bounds{};GetWindowRect(hwnd,&bounds);
    const auto position=WindowPosition(work,bounds.right-bounds.left,bounds.bottom-bounds.top,offset);
    SetWindowPos(hwnd,nullptr,position.x,position.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    if(!lastPosition)RememberPosition(hwnd);
    SetLayeredWindowAttributes(hwnd,0,raw->alpha,LWA_ALPHA);CreateControls(hwnd,*raw);
    if(endpoint){ui::ThemeWindow(hwnd,context);ui::ApplyLightAppIcon(hwnd,context);}
    ShowWindow(hwnd,SW_SHOWNORMAL); InvalidateRect(hwnd,nullptr,FALSE); UpdateWindow(hwnd);
    if(request){
        DwmFlush();
        try{Respond(Op::Ack,request);}catch(const ControlChannelError&){/* Keep the image after a broken host reply. */}
    }
}
void OpenImage(Image image,uint64_t request){auto pin=std::make_unique<Pin>();pin->width=image.width;pin->height=image.height;pin->owned=std::move(image);OpenPin(std::move(pin),request);}
int PinMessageLoop() {
    MSG message{};
    int result=0;
    while((result=GetMessageW(&message,nullptr,0,0))>0){
        const auto root=message.hwnd?GetAncestor(message.hwnd,GA_ROOT):nullptr;
        const auto owner=root?GetWindow(root,GW_OWNER):nullptr;
        if(owner&&std::find(windows.begin(),windows.end(),owner)!=windows.end()){
            const auto p=reinterpret_cast<Pin*>(GetWindowLongPtrW(owner,GWLP_USERDATA));
            if(p->toolbar==root){
                if(message.message==WM_KEYDOWN&&(message.wParam==VK_ESCAPE||message.wParam=='0'||message.wParam=='T')){
                    SendMessageW(owner,WM_KEYDOWN,message.wParam,message.lParam);
                    continue;
                }
                if(IsDialogMessageW(root,&message))continue;
            }
        }
        TranslateMessage(&message);DispatchMessageW(&message);
    }
    return result<0?1:static_cast<int>(message.wParam);
}
LRESULT CALLBACK EmptyProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    try {
        if(auto result=emptyTitleBar.Message(msg,wp,lp))return *result;
        constexpr int header=ui::LightAppTitleBar::Height;
        if(msg==WM_CREATE){Button(hwnd,1,context.english?L"Choose image":L"选择本地图片",24,110+header,180,32,BS_OWNERDRAW);Button(hwnd,2,context.english?L"Close":L"关闭",218,110+header,180,32,BS_OWNERDRAW);return 0;}
        if(msg==WM_DRAWITEM){ui::DrawButton(hwnd,*reinterpret_cast<DRAWITEMSTRUCT*>(lp),context);return TRUE;}
        if(msg==WM_EXITSIZEMOVE||(msg==WM_DESTROY&&windows.empty()))RememberPosition(hwnd);
        if((msg==WM_SHOWWINDOW&&!wp)||(msg==WM_SIZE&&wp==SIZE_MINIMIZED)){if(endpoint&&emptyCounted){endpoint->Usage("empty",false);emptyCounted=false;}}
        if(msg==WM_PAINT){if(endpoint&&!emptyCounted&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)){endpoint->Usage("empty",true);emptyCounted=true;}PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT r{};GetClientRect(hwnd,&r);auto palette=ui::Colors(context);Fill(dc,r,palette.surface);Text(dc,context.english?L"No pinned images":L"暂无贴图",{Scale(hwnd,24),Scale(hwnd,header+20),r.right-Scale(hwnd,24),Scale(hwnd,header+50)},type::windowTitle,palette.ink);Text(dc,context.english?L"No image in the clipboard. Choose a local image.":L"剪贴板中没有图片，可选择本地图片作为贴图。",{Scale(hwnd,24),Scale(hwnd,header+56),r.right-Scale(hwnd,24),Scale(hwnd,header+100)},type::detail,palette.secondary,DT_WORDBREAK);emptyTitleBar.Paint(dc);EndPaint(hwnd,&ps);return 0;}
        if(msg==WM_COMMAND){if(LOWORD(wp)==1){auto path=PickImage(hwnd);if(!path.empty()){OpenImage(LoadImageFile(path),0);DestroyWindow(hwnd);}}else if(LOWORD(wp)==2)DestroyWindow(hwnd);return 0;}
        if(msg==WM_NCDESTROY){if(endpoint&&emptyCounted){try{endpoint->Usage("empty",false);emptyCounted=false;}catch(...){}}emptyWindow=nullptr;if(windows.empty()&&!closing)PostMessageW(controller,PinIdle,0,0);}
    }catch(const std::exception& e){ui::ConfirmReminder(hwnd,{{L"无法打开图片",Wide(e.what()),L"",L"",L"返回"},{L"Cannot open image",Wide(e.what()),L"",L"",L"Back"}},context);}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void OpenEmpty(){
    if(!emptyWindow){
        const auto work=PlacementWorkArea();
        const int width=Scale(controller,470),height=Scale(controller,225);
        const auto start=WindowPosition(work,width,height);
        emptyWindow=CreateWindowExW(WS_EX_TOOLWINDOW,L"zBox.PinEmpty",context.english?L"Pinned images":L"贴图展示",
            WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN,start.x,start.y,width,height,
            nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        Check(emptyWindow!=nullptr,"Empty pin window");
        const int scaledWidth=Scale(emptyWindow,470),scaledHeight=Scale(emptyWindow,225);
        const auto position=WindowPosition(work,scaledWidth,scaledHeight);
        SetWindowPos(emptyWindow,nullptr,position.x,position.y,scaledWidth,scaledHeight,SWP_NOZORDER|SWP_NOACTIVATE);
        if(!lastPosition)RememberPosition(emptyWindow);
        std::function<void()> openSettings;
        if(pinWindowSettings)openSettings=[]{endpoint->OpenSettings();};
        emptyTitleBar.Attach(emptyWindow,std::move(openSettings));
    }
    ui::ThemeWindow(emptyWindow,context);ui::ApplyLightAppIcon(emptyWindow,context);emptyTitleBar.SetAppearance(context);
    ShowWindow(emptyWindow,SW_RESTORE);SetForegroundWindow(emptyWindow);UpdateWindow(emptyWindow);
}
uint64_t Number(const ControlMessage& request,const char* key){auto& text=request.values.at(key);uint64_t value=0;auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),value);if(error!=std::errc{}||end!=text.data()+text.size()||!value)throw std::runtime_error("invalid_image_argument");return value;}
LRESULT CALLBACK ControllerProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==NativeRequest){auto request=endpoint->Take(lp);uint64_t token=0;try{
        if(request->action=="context"){
            context=ui::ContextFromValues(request->values);
            if(auto root=request->values.find("dataRoot");dataRoot.empty()&&root!=request->values.end()){
                dataRoot=Wide(root->second);
                if(!dataRoot.empty())LoadPosition();
            }
            if(auto support=request->values.find("pinWindowSettings");support!=request->values.end())pinWindowSettings=support->second=="true";
            auto icon=ui::ManifestIcon(ReadOwnNativeManifest(),context);
            if(!icon.empty())ui::UseLightAppIcon(ExeDirectory()/icon);
            auto reminder=request->values.find("closeReminder");closeReminder=reminder!=request->values.end()&&reminder->second=="true";
            for(auto window:windows){
                ui::ThemeWindow(window,context);ui::ApplyLightAppIcon(window,context);
                SetWindowTextW(window,context.english?L"Pinned image · ZBox":L"贴图 · ZBox");
                if(auto pin=reinterpret_cast<Pin*>(GetWindowLongPtrW(window,GWLP_USERDATA)))RefreshControls(*pin,GetDpiForWindow(window));
            }
            if(emptyWindow){
                ui::ThemeWindow(emptyWindow,context);ui::ApplyLightAppIcon(emptyWindow,context);
                SetWindowTextW(emptyWindow,context.english?L"Pinned images":L"贴图展示");emptyTitleBar.SetAppearance(context);
                SetWindowTextW(GetDlgItem(emptyWindow,1),context.english?L"Choose image":L"选择本地图片");
                SetWindowTextW(GetDlgItem(emptyWindow,2),context.english?L"Close":L"关闭");
            }
            return 0;
        }
        if(request->action=="prepareClose"){endpoint->PreparedClose(*request,windows.empty()||ConfirmClose(windows.front()));return 0;}
        if(request->action=="stop"){if(endpoint->Reply(*request))PostMessageW(hwnd,WM_CLOSE,0,0);return 0;}
        token=++sequence;replies.emplace(token,*request);
        if(request->action=="pin.receive"){
            auto width=Number(*request,"width"),height=Number(*request,"height"),remote=Number(*request,"handle");if(width>UINT32_MAX||height>UINT32_MAX)throw std::runtime_error("invalid_image_size");auto bytes=ImageBytes(static_cast<uint32_t>(width),static_cast<uint32_t>(height));
            Handle parent(OpenProcess(PROCESS_DUP_HANDLE,FALSE,endpoint->ParentPid()));Check(bool(parent),"Image source process");HANDLE local{};Check(DuplicateHandle(parent.get(),reinterpret_cast<HANDLE>(remote),GetCurrentProcess(),&local,FILE_MAP_READ,FALSE,0),"Receive parent image");
            auto pin=std::make_unique<Pin>();pin->mapping=Handle(local);pin->width=static_cast<uint32_t>(width);pin->height=static_cast<uint32_t>(height);pin->view=static_cast<const BYTE*>(MapViewOfFile(local,FILE_MAP_READ,0,0,bytes));Check(pin->view!=nullptr,"Image mapping size");OpenPin(std::move(pin),token);
        }else if(request->action=="open"&&!windows.empty()){SetPinsHidden(false,SW_RESTORE);SetForegroundWindow(windows.back());Respond(Op::Ack,token);}
        else if(request->action=="open"||request->action=="pin.clipboard"){
            if(!IsClipboardFormatAvailable(CF_DIB)&&!IsClipboardFormatAvailable(CF_DIBV5)&&!IsClipboardFormatAvailable(CF_BITMAP)){OpenEmpty();Respond(Op::Ack,token);}else OpenImage(ClipboardImage(hwnd),token);
        }else if(request->action=="pin.file"||request->action=="pin.open"){auto path=request->action=="pin.file"?PickImage(windows.empty()?emptyWindow:windows.front()):std::filesystem::path(Wide(request->values.at("path")));if(path.empty())Respond(Op::Cancel,token);else OpenImage(LoadImageFile(path),token);}
        else if(request->action=="pin.toggle"){SetPinsHidden(!hidden);Respond(Op::Ack,token);}
        else throw std::runtime_error("unsupported_action");
    }catch(const std::exception& error){if(token)replies.erase(token);endpoint->Reject(*request,"pin_failed",error.what());}return 0;}
    if(msg==PinIdle){if(windows.empty()&&!emptyWindow)SendMessageW(hwnd,WM_CLOSE,0,0);return 0;}
    if(msg==ParentClosed){PostMessageW(hwnd,WM_CLOSE,0,0);return 0;}
    if(msg==CommandMessage) {
        std::unique_ptr<Message> m(reinterpret_cast<Message*>(lp));
        try {
            if(m->op==Op::Pin) {
                Handle mapping(reinterpret_cast<HANDLE>(m->handle));
                auto bytes=ImageBytes(m->width,m->height);
                auto pin=std::make_unique<Pin>(); pin->mapping=std::move(mapping); pin->width=m->width; pin->height=m->height;
                pin->view=static_cast<const BYTE*>(MapViewOfFile(pin->mapping.get(),FILE_MAP_READ,0,0,bytes)); Check(pin->view!=nullptr,"Map pin image");
                OpenPin(std::move(pin),m->request);
            } else if(m->op==Op::Clipboard||m->op==Op::File) {
                Image image;
                if(m->op==Op::Clipboard) image=ClipboardImage(hwnd);
                else { auto path=PickImage(hwnd); if(path.empty()) { Respond(Op::Cancel,m->request); if(windows.empty()) PostMessageW(hwnd,WM_CLOSE,0,0); return 0; } image=LoadImageFile(path); }
                auto pin=std::make_unique<Pin>(); pin->width=image.width; pin->height=image.height; pin->owned=std::move(image); OpenPin(std::move(pin),m->request);
            } else if(m->op==Op::Toggle) {
                SetPinsHidden(!hidden); Respond(Op::Ack,m->request);
            } else if(m->op==Op::CloseAll||m->op==Op::Exit) {
                closing=true; auto copy=windows; for(auto window:copy) DestroyWindow(window); Respond(Op::Ack,m->request); DestroyWindow(hwnd);
            } else throw std::runtime_error("Unsupported pin action");
        } catch(const std::exception& error) {
            channel.Send(Failure(m->request,error)); if(windows.empty()) PostMessageW(hwnd,WM_CLOSE,0,0);
        }
        return 0;
    }
    if(msg==WM_CLOSE) { closing=true; auto copy=windows; for(auto window:copy) DestroyWindow(window);if(emptyWindow)DestroyWindow(emptyWindow); DestroyWindow(hwnd); return 0; }
    if(msg==WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    try {
        const struct BufferedPaintScope {
            const bool initialized=SUCCEEDED(BufferedPaintInit());
            ~BufferedPaintScope(){if(initialized)BufferedPaintUnInit();}
        } bufferedPaint;
        ComApartment com;if(!NativeEndpoint::Requested())channel=ConnectPipe(Argument(L"--pipe"));else {auto manifest=ReadOwnNativeManifest();if(manifest.icon)ui::UseLightAppIcon(ExeDirectory()/Wide(*manifest.icon));}
        INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES};InitCommonControlsEx(&common);WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=PinProc; cls.lpszClassName=L"ZboxPin"; cls.hCursor=LoadCursorW(nullptr,IDC_ARROW); cls.hIcon=ui::AppIcon(); RegisterClassW(&cls);
        cls.lpfnWndProc=PinToolbarProc;cls.lpszClassName=L"ZboxPinToolbar";cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_BTNFACE+1);RegisterClassW(&cls);cls.hbrBackground=nullptr;
        cls.lpfnWndProc=ControllerProc; cls.lpszClassName=L"ZboxPinController"; RegisterClassW(&cls);
        controller=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr); Check(controller!=nullptr,"Pin controller");
        cls.lpfnWndProc=EmptyProc;cls.lpszClassName=L"zBox.PinEmpty";RegisterClassW(&cls);
        if(NativeEndpoint::Requested()){endpoint=std::make_unique<NativeEndpoint>(controller,NativeRequest,ParentClosed,ReadOwnNativeManifest());auto result=PinMessageLoop();endpoint.reset();ui::ClearImages();return result;}
        Message ready; ready.code=GetCurrentProcessId(); channel.Send(ready);
        std::thread([] {
            try { for(;;) { auto m=std::make_unique<Message>(channel.Receive(INFINITE)); if(!PostMessageW(controller,CommandMessage,0,reinterpret_cast<LPARAM>(m.get()))) break; m.release(); } }
            catch(...) { PostMessageW(controller,WM_CLOSE,0,0); }
        }).detach();
        return PinMessageLoop();
    } catch(const std::exception& error) {if(Argument(L"--pipe").empty())ui::ConfirmReminder(nullptr,{{L"贴图未能启动",Wide(error.what()),L"",L"",L"返回"},{L"Pin could not start",Wide(error.what()),L"",L"",L"Back"}},context);return 1;}
}
