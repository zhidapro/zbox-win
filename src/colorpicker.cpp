#include "capture.hpp"
#include "native_endpoint.hpp"
#include "screen_color.hpp"
#include "colorpicker_clipboard.hpp"
#include "ui.hpp"
#include "recovery_ui.hpp"
#include <windowsx.h>
#include <climits>
#include <thread>

using namespace zbox;
namespace {
constexpr UINT NativeRequest=WM_APP+1, ParentClosed=WM_APP+2, CaptureDone=WM_APP+3;
struct Display {
    HMONITOR monitor{};
    RECT rect{};
    Image image;
    HWND window{};
    colorpicker::Pixel pixel{};
    POINT pointer{LONG_MIN,LONG_MIN};
};
struct Captured {
    std::vector<Display> displays;
    std::string error;
    bool unsupportedColor=false;
};
struct UnsupportedColor {};
std::unique_ptr<NativeEndpoint> endpoint;
std::optional<ControlMessage> pending;
std::thread captureThread;
Handle captureCancel;
HWND controller{};
std::vector<Display> displays;
Display* active{};
std::string usageID;
bool closing=false, reminding=false;
ui::ReminderContext theme;
colorpicker::Settings settings;

void Finish() {
    if(closing)return;
    closing=true;
    if(controller)PostMessageW(controller,WM_CLOSE,0,0);
}
void Reject(const ControlMessage& request,const char* code,const std::string& message) {
    try{endpoint->Reject(request,code,message);}catch(const ControlChannelError&){Finish();}
}
COLORREF RGBValue(colorpicker::Color color) { return RGB(color.red,color.green,color.blue); }
colorpicker::Color Sample(const Display& display,int dx=0,int dy=0) {
    return colorpicker::Sample(display.image.pixels,display.image.width,display.image.height,
        static_cast<std::int64_t>(display.pixel.x)+dx,static_cast<std::int64_t>(display.pixel.y)+dy);
}
struct WinClipboard final : colorpicker::ClipboardOps {
    HWND owner;
    explicit WinClipboard(HWND window):owner(window){}
    void* Allocate(std::size_t bytes) override {return GlobalAlloc(GMEM_MOVEABLE,bytes);}
    void* Lock(void* memory) override {return GlobalLock(memory);}
    void Unlock(void* memory) override {GlobalUnlock(memory);}
    void Free(void* memory) override {GlobalFree(memory);}
    bool Open() override {return OpenClipboard(owner)!=FALSE;}
    bool Empty() override {return EmptyClipboard()!=FALSE;}
    bool SetText(void* memory) override {return SetClipboardData(CF_UNICODETEXT,memory)!=nullptr;}
    void Close() override {CloseClipboard();}
};
void Pick(Display& display) {
    if(closing||reminding)return;
    WinClipboard clipboard(display.window);
    const auto result=colorpicker::CopyText(clipboard,Wide(colorpicker::Format(Sample(display),settings)));
    if(result==colorpicker::CopyResult::Copied){Finish();return;}
    reminding=true;
    if(result==colorpicker::CopyResult::WriteFailedAfterClear)
        ui::ConfirmReminder(display.window,{{L"无法复制颜色",L"复制未完成，剪贴板内容可能已改变。",L"可重试或取消取色。",L"",L"返回"},{L"Could not copy color",L"Copy failed and clipboard content may have changed.",L"Try again or cancel picking.",L"",L"Back"}},theme);
    else ui::ConfirmReminder(display.window,{{L"无法复制颜色",L"剪贴板当前不可用，请重试。",L"",L"",L"返回"},{L"Could not copy color",L"The clipboard is unavailable. Try again.",L"",L"",L"Back"}},theme);
    reminding=false;
}

RECT CardRect(const Display& display) {
    const auto hwnd=display.window;
    const int width=Scale(hwnd,236),height=Scale(hwnd,226),gap=Scale(hwnd,24),pad=Scale(hwnd,8);
    RECT area{};GetClientRect(hwnd,&area);
    const LONG x=display.pointer.x+gap+width>area.right?display.pointer.x-gap-width:display.pointer.x+gap;
    const LONG y=display.pointer.y+gap;
    const LONG left=std::clamp(x,LONG(pad),std::max(LONG(pad),area.right-width-pad));
    const LONG top=std::clamp(y,LONG(pad),std::max(LONG(pad),area.bottom-height-pad));
    return {left,top,left+width,top+height};
}
void RefreshCard(const Display& display) {
    if(display.pointer.x==LONG_MIN)return;
    auto rect=CardRect(display);
    InflateRect(&rect,Scale(display.window,2),Scale(display.window,2));
    InvalidateRect(display.window,&rect,FALSE);
}
void Activate(Display& display) {
    if(active==&display)return;
    if(active)RefreshCard(*active);
    active=&display;
    SetActiveWindow(display.window);
    SetFocus(display.window);
    RefreshCard(display);
}
void UpdatePointer(Display& display,POINT point) {
    Activate(display);
    if(display.pointer.x==point.x&&display.pointer.y==point.y)return;
    RefreshCard(display);
    RECT area{};GetClientRect(display.window,&area);
    display.pointer=point;
    display.pixel=colorpicker::LocalPixel(point.x,point.y,area.right,area.bottom,display.image.width,display.image.height);
    RefreshCard(display);
}
void MovePixel(Display& display,int dx,int dy) {
    auto& pixel=display.pixel;
    pixel.x=static_cast<UINT>(std::clamp<std::int64_t>(std::int64_t(pixel.x)+dx,0,display.image.width-1));
    pixel.y=static_cast<UINT>(std::clamp<std::int64_t>(std::int64_t(pixel.y)+dy,0,display.image.height-1));
    RECT area{};GetClientRect(display.window,&area);
    auto center=colorpicker::PixelCenter(pixel,display.image.width,display.image.height,area.right,area.bottom);
    RefreshCard(display);
    display.pointer={static_cast<LONG>(center.x),static_cast<LONG>(center.y)};
    SetCursorPos(display.rect.left+display.pointer.x,display.rect.top+display.pointer.y);
    RefreshCard(display);
}
void PickerText(HDC dc,HWND window,const std::wstring& value,RECT rect,int size,COLORREF color) {
    auto font=CreateFontW(-Scale(window,size),0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
    auto previous=font?SelectObject(dc,font):nullptr;
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);
    DrawTextW(dc,value.c_str(),static_cast<int>(value.size()),&rect,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
    if(font){SelectObject(dc,previous);DeleteObject(font);}
}
void DrawPicker(HDC dc,const Display& display) {
    const auto window=display.window;
    const auto card=CardRect(display);
    auto rect=[&](int x,int y,int w,int h){return RECT{card.left+Scale(window,x),card.top+Scale(window,y),
        card.left+Scale(window,x+w),card.top+Scale(window,y+h)};};
    const auto palette=ui::Colors(theme);
    ui::Box(dc,card,palette.surface,palette.line,Scale(window,12));
    for(int row=0;row<11;++row)for(int col=0;col<11;++col)
        Fill(dc,rect(63+col*10,12+row*10,10,10),RGBValue(Sample(display,col-5,row-5)));
    for(int i=0;i<=11;++i){
        const auto vertical=rect(63+i*10,12,0,110),horizontal=rect(63,12+i*10,110,0);
        // Blend grid strokes with the sampled cells, leaving the underlying color bytes intact.
        for(int p=0;p<11;++p){
            const auto darken=[](colorpicker::Color c){return RGB(c.red*4/5,c.green*4/5,c.blue*4/5);};
            auto v=rect(63+i*10,12+p*10,0,10),h=rect(63+p*10,12+i*10,10,0);
            v.left=v.right=vertical.left-(i==11);++v.right;
            h.top=h.bottom=horizontal.top-(i==11);++h.bottom;
            Fill(dc,v,darken(Sample(display,std::min(i,10)-5,p-5)));
            Fill(dc,h,darken(Sample(display,p-5,std::min(i,10)-5)));
        }
    }
    auto outer=rect(111,60,14,14),inner=rect(113,62,10,10);
    FrameRect(dc,&outer,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    InflateRect(&outer,-1,-1);FrameRect(dc,&outer,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    FrameRect(dc,&inner,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    const auto selected=Sample(display);
    ui::Box(dc,rect(14,143,20,20),RGBValue(selected),RGBValue(selected),Scale(window,4));
    PickerText(dc,window,Wide(colorpicker::Format(selected,settings)),rect(42,142,180,20),12,palette.ink);
    PickerText(dc,window,Wide(settings.format=="rgb"?colorpicker::Hex(selected):colorpicker::Rgb(selected)),rect(14,165,208,19),11,palette.secondary);
    const auto dpi=GetDpiForWindow(window);
    Text(dc,theme.english?L"Click / Enter: copy":L"点击 / Enter 复制",rect(14,185,208,18),type::caption,palette.secondary,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX,dpi);
    Text(dc,theme.english?L"Arrows: move · Esc: cancel":L"方向键微调 · Esc / 右键取消",rect(14,203,208,18),type::caption,palette.secondary,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX,dpi);
}
LRESULT CALLBACK OverlayProc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_NCCREATE){
        auto display=static_cast<Display*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(display));
        display->window=hwnd;
    }
    auto display=reinterpret_cast<Display*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(!display)return DefWindowProcW(hwnd,message,wp,lp);
    try {
        if(message==WM_NCDESTROY){display->window=nullptr;SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);}
        if(message==WM_ERASEBKGND)return 1;
        if(message==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_CROSS));return TRUE;}
        if(message==WM_MOUSEMOVE||message==WM_LBUTTONDOWN){
            if(!closing&&!reminding){
                UpdatePointer(*display,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
                if(message==WM_LBUTTONDOWN)Pick(*display);
            }
            return 0;
        }
        if(message==WM_RBUTTONDOWN||message==WM_CLOSE||message==WM_DISPLAYCHANGE){Finish();return 0;}
        if(message==WM_KEYDOWN){
            if(!closing&&!reminding){
                if(wp==VK_ESCAPE)Finish();
                else if(wp==VK_RETURN)Pick(*display);
                else if(wp==VK_LEFT)MovePixel(*display,-1,0);
                else if(wp==VK_RIGHT)MovePixel(*display,1,0);
                else if(wp==VK_UP)MovePixel(*display,0,-1);
                else if(wp==VK_DOWN)MovePixel(*display,0,1);
            }
            return 0;
        }
        if(message==WM_PAINT){
            PAINTSTRUCT paint{};auto dc=BeginPaint(hwnd,&paint);
            struct PaintEnd{HWND window;PAINTSTRUCT* paint;~PaintEnd(){EndPaint(window,paint);}} end{hwnd,&paint};
            const auto dirty=paint.rcPaint;
            if(IsRectEmpty(&dirty))return 0;
            const int width=dirty.right-dirty.left,height=dirty.bottom-dirty.top;
            struct PaintBuffer {
                HDC dc;
                HBITMAP bitmap{};
                HGDIOBJ previous{};
                ~PaintBuffer(){
                    if(previous)SelectObject(dc,previous);
                    if(bitmap)DeleteObject(bitmap);
                    if(dc)DeleteDC(dc);
                }
            } buffer{CreateCompatibleDC(dc)};
            Check(buffer.dc!=nullptr,"Color picker paint DC");
            buffer.bitmap=CreateCompatibleBitmap(dc,width,height);
            Check(buffer.bitmap!=nullptr,"Color picker paint bitmap");
            buffer.previous=SelectObject(buffer.dc,buffer.bitmap);
            Check(buffer.previous!=nullptr,"Select color picker paint bitmap");
            SetViewportOrgEx(buffer.dc,-dirty.left,-dirty.top,nullptr);
            RECT area{};GetClientRect(hwnd,&area);DrawImage(buffer.dc,display->image,area);
            if(active==display&&display->pointer.x!=LONG_MIN)DrawPicker(buffer.dc,*display);
            BitBlt(dc,dirty.left,dirty.top,width,height,buffer.dc,dirty.left,dirty.top,SRCCOPY);
            return 0;
        }
    }catch(const std::exception&){Finish();}
    return DefWindowProcW(hwnd,message,wp,lp);
}

// Sample the SDR desktop frame, before any display-specific calibration.
// Advanced Color uses a different composition pipeline and needs explicit mapping.
void RequireSDR(const std::vector<Display>& screens) {
    UINT32 pathCount{},modeCount{};
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    LONG result{};
    do {
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&pathCount,&modeCount)!=ERROR_SUCCESS)throw UnsupportedColor{};
        paths.resize(pathCount);modes.resize(modeCount);
        result=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&pathCount,paths.data(),&modeCount,modes.data(),nullptr);
    }while(result==ERROR_INSUFFICIENT_BUFFER);
    if(result!=ERROR_SUCCESS)throw UnsupportedColor{};
    for(const auto& screen:screens){
        MONITORINFOEXW monitor{};monitor.cbSize=sizeof(monitor);
        if(!GetMonitorInfoW(screen.monitor,&monitor))throw UnsupportedColor{};
        bool matched=false;
        for(UINT32 i=0;i<pathCount;++i){
            const auto& path=paths[i];
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(source),path.sourceInfo.adapterId,path.sourceInfo.id};
            if(DisplayConfigGetDeviceInfo(&source.header)!=ERROR_SUCCESS||wcscmp(source.viewGdiDeviceName,monitor.szDevice)!=0)continue;
            matched=true;
            DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
            color.header={DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO,sizeof(color),path.targetInfo.adapterId,path.targetInfo.id};
            if(DisplayConfigGetDeviceInfo(&color.header)!=ERROR_SUCCESS||color.advancedColorEnabled)throw UnsupportedColor{};
        }
        if(!matched)throw UnsupportedColor{};
    }
}
BOOL CALLBACK AddDisplay(HMONITOR monitor,HDC,LPRECT rect,LPARAM parameter) {
    auto& screens=*reinterpret_cast<std::vector<Display>*>(parameter);
    try{Display display;display.monitor=monitor;display.rect=*rect;screens.push_back(std::move(display));return TRUE;}
    catch(...){return FALSE;}
}
void BeginCapture(const ControlMessage& request) {
    if(closing){Reject(request,"capture_cancelled","");return;}
    if(active){endpoint->Reply(request,{{"state","picking"}});SetForegroundWindow(active->window);return;}
    if(pending){endpoint->Reply(request,{{"state","preparing"}});return;}
    captureCancel=Handle(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    Check(static_cast<bool>(captureCancel),"Capture cancellation event");
    pending=request;
    captureThread=std::thread([owner=controller,cancel=captureCancel.get()]{
        auto result=std::make_unique<Captured>();
        try{
            ComApartment com;
            Check(EnumDisplayMonitors(nullptr,nullptr,AddDisplay,reinterpret_cast<LPARAM>(&result->displays))&&!result->displays.empty(),"Enumerate displays");
            RequireSDR(result->displays);
            for(auto& display:result->displays){
                if(WaitForSingleObject(cancel,0)==WAIT_OBJECT_0)return;
                display.image=CaptureMonitor(display.monitor,cancel);
            }
        }catch(const UnsupportedColor&){result->unsupportedColor=true;}
        catch(const std::exception& error){result->error=error.what();}
        catch(...){result->error="capture_failed";}
        if(WaitForSingleObject(cancel,0)==WAIT_OBJECT_0)return;
        if(PostMessageW(owner,CaptureDone,0,reinterpret_cast<LPARAM>(result.get())))result.release();
    });
}
void ShowDisplays(Captured captured) {
    displays=std::move(captured.displays);
    POINT point{};Check(GetCursorPos(&point),"Cursor position");
    const auto monitor=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
    auto selected=std::find_if(displays.begin(),displays.end(),[&](const Display& display){return display.monitor==monitor;});
    Check(selected!=displays.end(),"Display changed during capture");
    for(auto& display:displays){
        auto rect=display.rect;
        Check(CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"zBox.ColorPicker",
            theme.english?L"Screen color picker":L"屏幕取色",WS_POPUP,
            rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,GetModuleHandleW(nullptr),&display)!=nullptr,"Color picker overlay");
        ui::ApplyLightAppIcon(display.window,theme);
    }
    for(auto& display:displays)ShowWindow(display.window,SW_SHOWNOACTIVATE);
    SetForegroundWindow(selected->window);
    ScreenToClient(selected->window,&point);
    UpdatePointer(*selected,point);
}
LRESULT CALLBACK ControllerProc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    if(message==NativeRequest){
        auto request=endpoint->Take(lp);
        try{
            if(request->action=="context"){
                theme=ui::ContextFromValues(request->values);
                auto value=[&](const char* key){auto found=request->values.find(key);return found==request->values.end()?std::string{}:found->second;};
                settings=colorpicker::ParseSettings(value("format"),value("uppercase"),value("prefix"));
                auto icon=ui::ManifestIcon(ReadOwnNativeManifest(),theme);
                if(!icon.empty())ui::UseLightAppIcon(ExeDirectory()/icon);
                for(auto& display:displays){
                    SetWindowTextW(display.window,theme.english?L"Screen color picker":L"屏幕取色");
                    ui::ApplyLightAppIcon(display.window,theme);
                }
                if(active)RefreshCard(*active);
                if(reminding)EnumThreadWindows(GetCurrentThreadId(),[](HWND dialog,LPARAM)->BOOL{
                    wchar_t name[64]{};
                    GetClassNameW(dialog,name,static_cast<int>(std::size(name)));
                    if(wcscmp(name,ui::RecoveryWindowClass)==0)
                        SendMessageW(dialog,ui::ReminderContextChanged,0,reinterpret_cast<LPARAM>(&theme));
                    return TRUE;
                },0);
                return 0;
            }
            if(request->action=="prepareClose"){endpoint->PreparedClose(*request,true);return 0;}
            if(request->action=="stop"){if(endpoint->Reply(*request))Finish();return 0;}
            if(request->action=="open"){BeginCapture(*request);return 0;}
            Reject(*request,"unsupported_action","Unsupported action.");
        }catch(const std::exception& error){
            if(request->action!="context")Reject(*request,"capture_failed",error.what());
            if(request->action=="open"){pending.reset();Finish();}
        }
        return 0;
    }
    if(message==CaptureDone){
        std::unique_ptr<Captured> captured(reinterpret_cast<Captured*>(lp));
        if(captureThread.joinable())captureThread.join();
        if(!pending||closing)return 0;
        auto request=std::exchange(pending,std::nullopt);
        try{
            if(captured->unsupportedColor)throw UnsupportedColor{};
            if(!captured->error.empty())throw std::runtime_error(captured->error);
            ShowDisplays(std::move(*captured));
            usageID=request->id;
            endpoint->Usage(usageID,true);
            endpoint->Reply(*request,{{"state","picking"}});
        }catch(const UnsupportedColor&){
            Reject(*request,"unsupported_color",theme.english
                ?"This display configuration cannot be sampled accurately. Use standard sRGB SDR and retry."
                :"当前显示配置无法准确取色。请在标准 sRGB SDR 模式下重试。");
            Finish();
        }catch(const std::exception&){
            Reject(*request,"capture_failed",theme.english?"Could not read the screen. Go back and try again.":"无法读取屏幕。请返回后重试。");
            Finish();
        }
        return 0;
    }
    if(message==ParentClosed){pending.reset();Finish();return 0;}
    if(message==WM_DISPLAYCHANGE){Finish();return 0;}
    if(message==WM_SETTINGCHANGE||message==WM_THEMECHANGED){if(active)RefreshCard(*active);return 0;}
    if(message==WM_CLOSE){
        closing=true;
        if(captureCancel)SetEvent(captureCancel.get());
        if(pending){Reject(*pending,"capture_cancelled","");pending.reset();}
        if(!usageID.empty())endpoint->Usage(usageID,false);
        usageID.clear();active=nullptr;
        for(auto& display:displays)if(display.window)DestroyWindow(display.window);
        DestroyWindow(hwnd);
        return 0;
    }
    if(message==WM_DESTROY){
        if(captureThread.joinable())captureThread.join();
        MSG queued{};
        while(PeekMessageW(&queued,hwnd,CaptureDone,CaptureDone,PM_REMOVE))delete reinterpret_cast<Captured*>(queued.lParam);
        PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    try{
        ComApartment com;
        if(!NativeEndpoint::Requested())return 2;
        auto manifest=ReadOwnNativeManifest();
        if(manifest.id!=colorpicker::ID)return 2;
        WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=OverlayProc;cls.lpszClassName=L"zBox.ColorPicker";cls.hCursor=LoadCursorW(nullptr,IDC_CROSS);
        Check(RegisterClassW(&cls)!=0,"Color picker class");
        cls.lpfnWndProc=ControllerProc;cls.lpszClassName=L"zBox.ColorPickerController";
        Check(RegisterClassW(&cls)!=0,"Color picker controller class");
        controller=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
        Check(controller!=nullptr,"Color picker controller");
        endpoint=std::make_unique<NativeEndpoint>(controller,NativeRequest,ParentClosed,manifest);
        int code=MessageLoop();endpoint.reset();ui::ClearImages();return code;
    }catch(const std::exception&){return 1;}
}
