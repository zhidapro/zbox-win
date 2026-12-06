#include "recording_core.hpp"
#include "native_endpoint.hpp"
#include "recovery_ui.hpp"
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <oleauto.h>
#include <UIAutomationClient.h>
#include <wrl/client.h>
#include <sstream>
#include <iomanip>
using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+1,ParentClosed=WM_APP+2,Prepared=WM_APP+3,Finished=WM_APP+4,Tray=WM_APP+5,KeyPressed=WM_APP+6,Started=WM_APP+7,Finalizing=WM_APP+8;
enum class Stage{Idle,Selecting,Preparing,Countdown,Starting,Recording,Finishing,Saved,Error};
struct Display{HMONITOR monitor{};RECT bounds{},hover{};HWND window{};};
std::vector<RECT> windowFrames;
using Finalization=recording::Session::Finalization;
struct Result{std::filesystem::path path;std::string error;};
HWND controller{},panel{},cameraWindow{},keyWindow{};std::wstring visibleKey;ULONGLONG visibleKeyAt{};std::unique_ptr<NativeEndpoint> endpoint;PluginManifest manifest;ui::ReminderContext theme;std::filesystem::path dataRoot,savedFile;recording::Preferences preferences;std::unique_ptr<recording::Session> session;Stage stage=Stage::Idle;std::vector<std::unique_ptr<Display>> displays;Display* selected{};
Display* focusedDisplay{};RECT region{},beforeDrag{};POINT dragStart{};int drag=0,countdown=0;bool usageOpen=false;bool dragging=false,closing=false,parentGone=false,cancelled=false,confirming=false;ULONGLONG began{},countAt{};HHOOK keyboardHook{},mouseHook{};std::vector<ControlMessage> closeRequests,stopRequests;std::wstring failure;
Finalization finalization=Finalization::Saving;
bool stopAfterStart{};
std::unique_ptr<Result> deferredResult;
int resultBodyHeight{};
HFONT linkFont{};
HBRUSH linkBackground{};
HWND fileTooltip{};
std::wstring fileTip;
Microsoft::WRL::ComPtr<IUIAutomation> keyAutomation;
std::wstring Tr(const wchar_t* zh,const wchar_t* en){return theme.english?en:zh;}
int S(int value){return Scale(panel?panel:controller,value);}RECT R(int l,int t,int r,int b){return {S(l),S(t),S(r),S(b)};}
HWND Host(){struct Search{DWORD pid;HWND window;};Search s{endpoint?endpoint->ParentPid():0,nullptr};EnumWindows([](HWND w,LPARAM p)->BOOL{auto& s=*reinterpret_cast<Search*>(p);DWORD pid{};GetWindowThreadProcessId(w,&pid);if(pid==s.pid&&IsWindowVisible(w)&&!IsIconic(w)&&GetWindow(w,GW_OWNER)==nullptr){s.window=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&s));return s.window;}
bool HasRegion(HWND window){
    const int minimum=Scale(window,16);
    return region.right-region.left>=minimum&&region.bottom-region.top>=minimum;
}
bool Picking(){return stage==Stage::Selecting||stage==Stage::Preparing||stage==Stage::Countdown;}
bool Floating(){return stage==Stage::Starting||stage==Stage::Recording||stage==Stage::Finishing;}
void SnapshotWindows(){
    windowFrames.clear();
    EnumWindows([](HWND window,LPARAM)->BOOL{
        DWORD pid{},cloaked{};
        GetWindowThreadProcessId(window,&pid);
        if(pid==GetCurrentProcessId()||!IsWindowVisible(window)||IsIconic(window)||
           (GetWindowLongPtrW(window,GWL_EXSTYLE)&(WS_EX_TRANSPARENT|WS_EX_NOACTIVATE)))return TRUE;
        wchar_t name[64]{};
        GetClassNameW(window,name,ARRAYSIZE(name));
        if(window==GetShellWindow()||wcscmp(name,L"WorkerW")==0||wcscmp(name,L"Progman")==0||
           wcscmp(name,L"Shell_TrayWnd")==0||wcscmp(name,L"Shell_SecondaryTrayWnd")==0)return TRUE;
        DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
        RECT frame{};
        if(cloaked||(FAILED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof(frame)))&&
                    !GetWindowRect(window,&frame)))return TRUE;
        const int minimum=Scale(window,30);
        if(frame.right-frame.left>minimum&&frame.bottom-frame.top>minimum)windowFrames.push_back(frame);
        return TRUE;
    },0);
}
RECT CandidateAt(const Display& display,POINT point){
    if(!PtInRect(&display.bounds,point))return {};
    const int minimum=Scale(display.window,16);
    for(const auto& frame:windowFrames){
        RECT clipped{};
        if(PtInRect(&frame,point)&&IntersectRect(&clipped,&display.bounds,&frame)&&
           clipped.right-clipped.left>=minimum&&clipped.bottom-clipped.top>=minimum)return clipped;
    }
    return display.bounds;
}
void RenderOverlay(Display& display){
    const int width=display.bounds.right-display.bounds.left,height=display.bounds.bottom-display.bounds.top;
    auto dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
    void* bytes{};
    auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bytes,nullptr,0);
    if(!bitmap){DeleteDC(dc);return;}
    auto old=SelectObject(dc,bitmap);
    auto pixels=static_cast<uint32_t*>(bytes);
    const bool picking=Picking(),chosen=selected==&display&&!IsRectEmpty(&region);
    const bool preview=stage==Stage::Selecting&&!IsRectEmpty(&display.hover);
    std::fill(pixels,pixels+size_t(width)*height,picking?0x5c000000u:0u);
    auto rect=[&](RECT r,uint32_t color){
        r.left=std::clamp<LONG>(r.left,0,width);r.right=std::clamp<LONG>(r.right,0,width);
        r.top=std::clamp<LONG>(r.top,0,height);r.bottom=std::clamp<LONG>(r.bottom,0,height);
        if(r.left>=r.right)return;
        for(int y=r.top;y<r.bottom;++y)std::fill(pixels+size_t(y)*width+r.left,pixels+size_t(y)*width+r.right,color);
    };
    auto scale=[&](int value){return Scale(display.window,value);};
    auto whiteText=[&](const std::wstring& label,RECT bounds,int size){
        const int textWidth=bounds.right-bounds.left,textHeight=bounds.bottom-bounds.top;
        auto maskDC=CreateCompatibleDC(dc);
        BITMAPINFO maskInfo{};
        maskInfo.bmiHeader={sizeof(BITMAPINFOHEADER),textWidth,-textHeight,1,32,BI_RGB};
        void* maskBytes{};
        auto maskBitmap=CreateDIBSection(maskDC,&maskInfo,DIB_RGB_COLORS,&maskBytes,nullptr,0);
        if(!maskBitmap){DeleteDC(maskDC);return;}
        auto mask=static_cast<uint32_t*>(maskBytes);
        std::fill(mask,mask+size_t(textWidth)*textHeight,0u);
        auto oldBitmap=SelectObject(maskDC,maskBitmap);
        auto font=Font(size,true,GetDpiForWindow(display.window));
        auto oldFont=SelectObject(maskDC,font);
        SetBkMode(maskDC,TRANSPARENT);SetTextColor(maskDC,RGB(255,255,255));
        RECT text{0,0,textWidth,textHeight};
        DrawTextW(maskDC,label.c_str(),-1,&text,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        GdiFlush();
        for(int y=std::max(0L,bounds.top);y<std::min(LONG(height),bounds.bottom);++y){
            for(int x=std::max(0L,bounds.left);x<std::min(LONG(width),bounds.right);++x){
                auto sample=mask[size_t(y-bounds.top)*textWidth+x-bounds.left];
                unsigned alpha=std::max({sample&255,(sample>>8)&255,(sample>>16)&255});
                if(!alpha)continue;
                auto& pixel=pixels[size_t(y)*width+x];
                uint32_t blended{};
                for(int shift=0;shift<32;shift+=8){
                    blended|=(alpha+((pixel>>shift)&255)*(255-alpha)/255)<<shift;
                }
                pixel=blended;
            }
        }
        SelectObject(maskDC,oldFont);DeleteObject(font);
        SelectObject(maskDC,oldBitmap);DeleteObject(maskBitmap);DeleteDC(maskDC);
    };
    if(chosen||preview){
        auto r=chosen?region:display.hover;
        OffsetRect(&r,-display.bounds.left,-display.bounds.top);
        if(picking){
            constexpr int line=1;
            rect(r,0x03030303u);
            auto accent=theme.skin==ui::Skin::Minimal?ui::Colors(theme).accent:RGB(59,123,248);
            uint32_t blue=0xff000000u|(GetRValue(accent)<<16)|(GetGValue(accent)<<8)|GetBValue(accent);
            rect({r.left,r.top,r.right,r.top+line},blue);
            rect({r.left,r.bottom-line,r.right,r.bottom},blue);
            rect({r.left,r.top,r.left+line,r.bottom},blue);
            rect({r.right-line,r.top,r.right,r.bottom},blue);
            if(stage==Stage::Selecting&&chosen&&HasRegion(display.window)){
                int handle=scale(4);
                for(auto x:{r.left,(r.left+r.right)/2,r.right}){
                    for(auto y:{r.top,(r.top+r.bottom)/2,r.bottom}){
                        if(x==(r.left+r.right)/2&&y==(r.top+r.bottom)/2)continue;
                        rect({x-handle,y-handle,x+handle,y+handle},blue);
                    }
                }
            }
            if(stage==Stage::Countdown){
                const int size=scale(120),x=(r.left+r.right-size)/2,y=(r.top+r.bottom-size)/2;
                RECT badge{x,y,x+size,y+size};
                auto rounded=CreateRoundRectRgn(x,y,x+size,y+size,scale(48),scale(48));
                for(int row=std::max(0,y);row<std::min(height,y+size);++row){
                    for(int col=std::max(0,x);col<std::min(width,x+size);++col){
                        if(PtInRegion(rounded,col,row)){
                            auto& pixel=pixels[size_t(row)*width+col];
                            pixel=(166u+((pixel>>24)*89u/255u))<<24;
                        }
                    }
                }
                DeleteObject(rounded);
                whiteText(std::to_wstring(countdown),badge,60);
            }
        }else if(stage==Stage::Recording){
            constexpr int line=1;
            const auto accent=ui::Colors(theme).accent;
            const uint32_t border=0xff000000u|(GetRValue(accent)<<16)|(GetGValue(accent)<<8)|GetBValue(accent);
            rect({r.left,r.top,r.right,r.top+line},border);
            rect({r.left,r.bottom-line,r.right,r.bottom},border);
            rect({r.left,r.top,r.left+line,r.bottom},border);
            rect({r.right-line,r.top,r.right,r.bottom},border);
        }
    }
    if(stage==Stage::Selecting&&!chosen&&(selected!=&display||preview)){
        auto hint=Tr(L"单击选取 · 拖动自定义范围 · Esc 取消",L"Click to select · Drag for a custom area · Esc to cancel");
        auto font=Font(18,true,GetDpiForWindow(display.window));
        auto previous=SelectObject(dc,font);
        SIZE size{};GetTextExtentPoint32W(dc,hint.c_str(),static_cast<int>(hint.size()),&size);
        SelectObject(dc,previous);DeleteObject(font);
        int half=std::min(width/2,int(size.cx/2)+scale(12)),bottom=height-scale(26);
        RECT badge{width/2-half,bottom-size.cy-scale(12),width/2+half,bottom};
        rect(badge,0xba000000u);
        whiteText(hint,badge,18);
    }
    POINT target{display.bounds.left,display.bounds.top},source{};
    SIZE size{width,height};
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    UpdateLayeredWindow(display.window,nullptr,&target,&size,dc,&source,0,&blend,ULW_ALPHA);
    SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
}
void Usage(bool open){if(usageOpen==open)return;endpoint->Usage("recording",open);usageOpen=open;}
void RenderAll(){for(auto& d:displays)RenderOverlay(*d);}
std::wstring Elapsed(){
    auto seconds=(GetTickCount64()-began)/1000;
    std::wostringstream text;
    text<<std::setfill(L'0')<<std::setw(2)<<seconds/3600<<L':'<<std::setw(2)<<seconds/60%60<<L':'<<std::setw(2)<<seconds%60;
    return text.str();
}
void TrayUpdate(UINT message=NIM_MODIFY){
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd=controller;icon.uID=1;
    icon.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    icon.uCallbackMessage=Tray;icon.hIcon=ui::AppIcon();
    auto label=Tr(L"任意录屏 ",L"Screen recording ")+Elapsed()+Tr(L" · 停止并保存",L" · Stop & save");
    wcsncpy_s(icon.szTip,label.c_str(),_TRUNCATE);
    Shell_NotifyIconW(message,&icon);
}
void ClearKey(){
    visibleKey.clear();
    if(session)session->Key({});
    if(keyWindow)ShowWindow(keyWindow,SW_HIDE);
}
void Unhook(){
    ClearKey();keyAutomation.Reset();
    if(cameraWindow)ShowWindow(cameraWindow,SW_HIDE);
    if(keyboardHook)UnhookWindowsHookEx(std::exchange(keyboardHook,nullptr));
    if(mouseHook)UnhookWindowsHookEx(std::exchange(mouseHook,nullptr));
    TrayUpdate(NIM_DELETE);
}
void ClearOverlays(){
    for(auto& display:displays)DestroyWindow(display->window);
    displays.clear();selected=nullptr;focusedDisplay=nullptr;dragging=false;
}
void PanelLayout();
void Stop();
void Cancel();
void Begin();
void SetStage(Stage next){stage=next;PanelLayout();RenderAll();}
bool PasswordFocus(){
    if(!keyAutomation)return true;
    Microsoft::WRL::ComPtr<IUIAutomationElement> element;
    if(FAILED(keyAutomation->GetFocusedElement(&element))||!element)return true;
    BOOL password=TRUE;
    return FAILED(element->get_CurrentIsPassword(&password))||password;
}
LRESULT CALLBACK Keys(int code,WPARAM w,LPARAM l){if(code==HC_ACTION&&stage==Stage::Recording&&(w==WM_KEYDOWN||w==WM_SYSKEYDOWN)){auto k=reinterpret_cast<KBDLLHOOKSTRUCT*>(l);LPARAM info=k->scanCode|((k->flags&LLKHF_EXTENDED)?0x100:0);if(GetAsyncKeyState(VK_CONTROL)&0x8000)info|=0x10000;if(GetAsyncKeyState(VK_MENU)&0x8000)info|=0x20000;if(GetAsyncKeyState(VK_SHIFT)&0x8000)info|=0x40000;if((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000)info|=0x80000;PostMessageW(controller,KeyPressed,k->vkCode,info);}return CallNextHookEx(keyboardHook,code,w,l);}
LRESULT CALLBACK Mouse(int code,WPARAM w,LPARAM l){if(code==HC_ACTION&&stage==Stage::Recording&&(w==WM_LBUTTONDOWN||w==WM_RBUTTONDOWN||w==WM_MBUTTONDOWN)&&session){auto mouse=reinterpret_cast<MSLLHOOKSTRUCT*>(l);if(PtInRect(&region,mouse->pt))session->Click(mouse->pt);}return CallNextHookEx(mouseHook,code,w,l);}
void CaptureStarted(){
    began=GetTickCount64();
    if(stopAfterStart){Stop();return;}
    if(preferences.keys){
        CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&keyAutomation));
        keyboardHook=SetWindowsHookExW(WH_KEYBOARD_LL,Keys,GetModuleHandleW(nullptr),0);
    }
    if(preferences.clicks)mouseHook=SetWindowsHookExW(WH_MOUSE_LL,Mouse,GetModuleHandleW(nullptr),0);
    SetStage(Stage::Recording);
    TrayUpdate(NIM_ADD);
    SetTimer(controller,1,50,nullptr);
}
LRESULT CALLBACK PreviewProc(HWND w,UINT m,WPARAM wp,LPARAM lp){if(m==WM_NCHITTEST)return HTTRANSPARENT;if(m==WM_ERASEBKGND)return 1;if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);RECT r{};GetClientRect(w,&r);Fill(dc,r,RGB(24,24,24));if(w==keyWindow)Text(dc,visibleKey,r,20,RGB(255,255,255),false,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);else if(session){auto frame=session->CameraFrame();if(frame){double ratio=std::max(double(r.right)/frame->width,double(r.bottom)/frame->height);int width=int(frame->width*ratio),height=int(frame->height*ratio),x=(r.right-width)/2,y=(r.bottom-height)/2;SetStretchBltMode(dc,HALFTONE);DrawImage(dc,*frame,{x,y,x+width,y+height});}}EndPaint(w,&ps);return 0;}return DefWindowProcW(w,m,wp,lp);}
void ShowPreviews(){if(stage!=Stage::Recording)return;auto make=[&](HWND& window,const wchar_t* title){if(window)return;window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|(&window==&keyWindow?WS_EX_LAYERED:0),L"zBox.Recording.Preview",title,WS_POPUP,0,0,10,10,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);Check(window!=nullptr,"Recording overlay");Check(SetWindowDisplayAffinity(window,WDA_EXCLUDEFROMCAPTURE),"Exclude compositor preview");};if(!preferences.camera.empty()){make(cameraWindow,L"Camera preview");int inset=Scale(selected->window,8),width=std::min(Scale(selected->window,200),int((region.right-region.left)*.3)),height=std::min(Scale(selected->window,150),int((region.bottom-region.top)*.3));SetWindowPos(cameraWindow,HWND_TOPMOST,region.right-width-inset,region.bottom-height-inset,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);InvalidateRect(cameraWindow,nullptr,FALSE);}const UINT dpi=GetDpiForWindow(selected->window);auto bounds=recording::KeyBounds(region,dpi);int width=bounds.right-bounds.left;if(width>0&&preferences.keys&&!visibleKey.empty()&&GetTickCount64()-visibleKeyAt<800){make(keyWindow,L"Keystroke preview");auto overlay=recording::KeyOverlay(visibleKey,width,dpi);if(overlay.width){auto dc=CreateCompatibleDC(nullptr);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),LONG(overlay.width),-LONG(overlay.height),1,32,BI_RGB};void* bits{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);if(bitmap){auto old=SelectObject(dc,bitmap);memcpy(bits,overlay.pixels.data(),overlay.pixels.size());POINT position{bounds.left,bounds.top},source{};SIZE size{LONG(overlay.width),LONG(overlay.height)};BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};UpdateLayeredWindow(keyWindow,nullptr,&position,&size,dc,&source,0,&blend,ULW_ALPHA);SelectObject(dc,old);DeleteObject(bitmap);ShowWindow(keyWindow,SW_SHOWNOACTIVATE);}DeleteDC(dc);}}else if(keyWindow)ShowWindow(keyWindow,SW_HIDE);}
void Record(){
    KillTimer(controller,2);
    for(auto& display:displays){
        Check(SetWindowDisplayAffinity(display->window,WDA_EXCLUDEFROMCAPTURE),"Exclude recording controls");
        SetWindowLongPtrW(display->window,GWL_EXSTYLE,WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE);
        if(display.get()!=selected)ShowWindow(display->window,SW_HIDE);
    }
    SetStage(Stage::Starting);
    DwmFlush();
    session->Start();
}
void PlaceButton(int id,const std::wstring& label,int x,int y,int width){
    auto button=GetDlgItem(panel,id);
    if(!button)Button(panel,id,label.c_str(),x,y,width,32,BS_OWNERDRAW);
    else{
        SetWindowTextW(button,label.c_str());
        MoveWindow(button,S(x),S(y),S(width),S(32),TRUE);
    }
}
void PanelLayout(){
    if(!panel)return;
    static Stage previous=Stage::Idle;
    static bool layingOut=false;
    if(layingOut)return;
    struct Guard{bool& active;~Guard(){active=false;}} guard{layingOut};
    layingOut=true;
    RECT oldPosition{};
    GetWindowRect(panel,&oldPosition);
    const bool keepPosition=(previous==Stage::Starting||previous==Stage::Recording||previous==Stage::Finishing)&&Floating();
    if(previous!=stage){
        for(int id=1;id<=5;++id)if(auto child=GetDlgItem(panel,id))DestroyWindow(child);
        if(fileTooltip)DestroyWindow(std::exchange(fileTooltip,nullptr));
        if(linkFont)DeleteObject(std::exchange(linkFont,nullptr));
    }
    previous=stage;
    const bool choosing=stage==Stage::Selecting;
    if(!(Floating()||stage==Stage::Saved||stage==Stage::Error||(choosing&&selected&&!dragging&&HasRegion(selected->window)))){
        ShowWindow(panel,SW_HIDE);
        return;
    }

    auto monitor=selected?selected->monitor:MonitorFromWindow(panel,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor,&info);
    RECT anchor=choosing?info.rcMonitor:info.rcWork;
    const bool result=stage==Stage::Saved||stage==Stage::Error;
    const int width=result?400:choosing?340:352;
    int height=choosing?60:56;
    auto scale=[&](int value){return Scale(selected&&!keepPosition?selected->window:panel,value);};
    auto title=Tr(L"任意录屏",L"Screen recording");
    if(result){
        auto dc=GetDC(panel);
        auto font=Font(13,false,GetDpiForWindow(panel));
        auto old=SelectObject(dc,font);
        RECT body{0,0,S(352),0};
        auto text=stage==Stage::Saved?savedFile.filename().wstring():failure;
        DrawTextW(dc,text.c_str(),-1,&body,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL);
        resultBodyHeight=std::max(17,MulDiv(body.bottom,96,GetDpiForWindow(panel))+2);
        SelectObject(dc,old);DeleteObject(font);ReleaseDC(panel,dc);
        height=55+resultBodyHeight+20+32+24;
        title=stage==Stage::Saved?Tr(L"录屏已保存",L"Recording saved"):Tr(L"录屏失败",L"Recording failed");
    }
    int x=anchor.left+(anchor.right-anchor.left-scale(width))/2;
    int y=anchor.top+(anchor.bottom-anchor.top-scale(height))/2;
    if(choosing||Floating()){
        int margin=scale(choosing?12:8);
        x=std::clamp<int>((region.left+region.right-scale(width))/2,anchor.left+margin,std::max<int>(anchor.left+margin,anchor.right-scale(width)-margin));
        y=region.bottom+scale(choosing?8:14);
        if(choosing&&y+scale(height)+margin>anchor.bottom)y=region.top-scale(height+8);
        y=std::clamp<int>(y,anchor.top+margin,std::max<int>(anchor.top+margin,anchor.bottom-scale(height)-margin));
    }
    if(result){
        if(auto host=Host()){
            GetWindowRect(host,&anchor);
            x=anchor.left+(anchor.right-anchor.left-S(width))/2;
            y=anchor.top+(anchor.bottom-anchor.top)/3-S(height)/2;
        }
    }
    if(keepPosition){x=oldPosition.left;y=oldPosition.top;}
    Check(SetWindowDisplayAffinity(panel,Floating()?WDA_EXCLUDEFROMCAPTURE:WDA_NONE),"Recording control affinity");
    SetWindowTextW(panel,title.c_str());
    ui::ThemeWindow(panel,theme);
    ui::ApplyLightAppIcon(panel,theme);
    SetWindowPos(panel,HWND_TOPMOST,x,y,scale(width),scale(height),SWP_NOACTIVATE);
    SetWindowRgn(panel,CreateRoundRectRgn(0,0,S(width)+1,S(height)+1,S(24),S(24)),TRUE);
    if(choosing){
        PlaceButton(2,Tr(L"取消",L"Cancel"),200,14,58);
        PlaceButton(1,Tr(L"开始",L"Start"),270,14,58);
    }else if(stage==Stage::Recording)PlaceButton(3,Tr(L"停止并保存",L"Stop & save"),218,12,124);
    else if(stage==Stage::Saved){
        auto link=GetDlgItem(panel,4);
        if(!link){
            auto markup=L"<a>"+savedFile.filename().wstring()+L"</a>";
            link=CreateWindowExW(0,WC_LINK,markup.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|LWS_TRANSPARENT|LWS_NOPREFIX,
                S(24),S(55),S(352),S(resultBodyHeight),panel,reinterpret_cast<HMENU>(4),GetModuleHandleW(nullptr),nullptr);
            Check(link!=nullptr,"Recording filename link");
            LITEM item{};
            item.mask=LIF_ITEMINDEX|LIF_STATE;item.iLink=0;
            item.stateMask=LIS_DEFAULTCOLORS;item.state=LIS_DEFAULTCOLORS;
            SendMessageW(link,LM_SETITEM,0,reinterpret_cast<LPARAM>(&item));
        }
        auto font=Font(13,false,GetDpiForWindow(panel));
        SendMessageW(link,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
        if(linkFont)DeleteObject(linkFont);
        linkFont=font;
        MoveWindow(link,S(24),S(55),S(352),S(resultBodyHeight),TRUE);
        if(!fileTooltip)fileTooltip=CreateWindowExW(0,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP,
            0,0,0,0,panel,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(fileTooltip){
            TOOLINFOW tip{sizeof(tip),TTF_IDISHWND|TTF_SUBCLASS,panel,reinterpret_cast<UINT_PTR>(link)};
            SendMessageW(fileTooltip,TTM_DELTOOLW,0,reinterpret_cast<LPARAM>(&tip));
            fileTip=Tr(L"点击文件名播放",L"Click the filename to play");
            tip.lpszText=fileTip.data();
            SendMessageW(fileTooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));
        }
        PlaceButton(5,Tr(L"在文件夹中显示",L"Show in folder"),128,height-56,119);
        PlaceButton(2,Tr(L"完成",L"Done"),257,height-56,119);
    }else if(stage==Stage::Error)PlaceButton(2,Tr(L"关闭",L"Close"),264,height-56,112);
    ShowWindow(panel,SW_SHOWNOACTIVATE);
    InvalidateRect(panel,nullptr,TRUE);
}
void Open(){
    if(stage!=Stage::Idle){
        if(IsWindowVisible(panel))SetForegroundWindow(panel);
        else if(focusedDisplay)SetForegroundWindow(focusedDisplay->window);
        return;
    }
    region={};selected=nullptr;cancelled=false;closing=false;stopAfterStart=false;failure.clear();savedFile.clear();
    preferences=recording::Preferences(ReadLightAppSettings(dataRoot,recording::ID));
    SnapshotWindows();stage=Stage::Selecting;
    EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT bounds,LPARAM)->BOOL{
        auto d=std::make_unique<Display>();d->monitor=monitor;d->bounds=*bounds;
        d->window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_APPWINDOW|WS_EX_LAYERED,L"zBox.Recording.Selection",
            Tr(L"任意录屏 · 选择区域",L"Screen recording · Select a region").c_str(),WS_POPUP,
            bounds->left,bounds->top,bounds->right-bounds->left,bounds->bottom-bounds->top,
            nullptr,nullptr,GetModuleHandleW(nullptr),d.get());
        Check(d->window!=nullptr,"Selection window");
        ui::ApplyLightAppIcon(d->window,theme);
        POINT point{};GetCursorPos(&point);
        if(PtInRect(bounds,point)){focusedDisplay=d.get();d->hover=CandidateAt(*d,point);}
        ShowWindow(d->window,SW_SHOW);RenderOverlay(*d);displays.push_back(std::move(d));
        return TRUE;
    },0);
    if(!focusedDisplay&&!displays.empty())focusedDisplay=displays.front().get();
    if(focusedDisplay){
        SetForegroundWindow(focusedDisplay->window);
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,focusedDisplay->window};TrackMouseEvent(&track);
        SetCursor(LoadCursorW(nullptr,IDC_CROSS));
    }
    Usage(true);PanelLayout();
}
void Begin(){if(stage!=Stage::Selecting||!selected||dragging||!HasRegion(selected->window))return;preferences=recording::Preferences(ReadLightAppSettings(dataRoot,recording::ID));SetStage(Stage::Preparing);session=std::make_unique<recording::Session>(preferences,selected->monitor,region,[]{PostMessageW(controller,Prepared,0,0);},[](auto path,auto error){auto result=new Result{std::move(path),std::move(error)};if(!PostMessageW(controller,Finished,0,reinterpret_cast<LPARAM>(result)))delete result;},[]{PostMessageW(controller,Started,0,0);},
        [](Finalization phase){PostMessageW(controller,Finalizing,static_cast<WPARAM>(phase),0);});}
void SetFinalization(Finalization phase){
    finalization=phase;
    if(stage!=Stage::Finishing){
        Unhook();KillTimer(controller,1);KillTimer(controller,2);
        SetStage(Stage::Finishing);
    }else InvalidateRect(panel,nullptr,FALSE);
}
void Stop(){
    if(!session||stage==Stage::Finishing)return;
    session->Stop();
    SetFinalization(Finalization::Saving);
}
void Cancel(){
    if(session){
        if(!Picking())return;
        cancelled=true;
        session->Stop();
        KillTimer(controller,2);
        ClearOverlays();
        stage=Stage::Finishing;
        ShowWindow(panel,SW_HIDE);
        return;
    }
    ClearOverlays();stage=Stage::Idle;PanelLayout();Usage(false);
}
void CloseCapture(){
    if(Picking())Cancel();
    else if(stage==Stage::Starting)stopAfterStart=true;
    else if(stage==Stage::Recording)Stop();
}
bool ConfirmStop(){
    if(!recording::Preferences(ReadLightAppSettings(dataRoot,recording::ID)).closeReminder)return true;
    confirming=true;
    bool result=ui::ConfirmReminder(Host(),{
        {L"结束当前录屏？",L"录屏将停止并保存到设置的目录。继续录制可保留当前会话。",L"",L"停止并保存",L"继续录制"},
        {L"End this recording?",L"The recording will stop and save to the selected directory. Continue to keep recording.",L"",L"Stop & save",L"Keep recording"}},theme);
    confirming=false;
    if(deferredResult&&PostMessageW(controller,Finished,0,reinterpret_cast<LPARAM>(deferredResult.get())))deferredResult.release();
    return result;
}
enum DragPart { NewArea=0,Left=1,Right=2,Top=4,Bottom=8,Move=16 };
int HitSelection(const Display& display,POINT point){
    if(selected!=&display||IsRectEmpty(&region))return NewArea;
    const int radius=Scale(display.window,8);
    RECT hit=region;InflateRect(&hit,radius,radius);
    if(!PtInRect(&hit,point))return NewArea;
    const auto left=abs(point.x-region.left),right=abs(point.x-region.right);
    const auto top=abs(point.y-region.top),bottom=abs(point.y-region.bottom);
    int edge=NewArea;
    if(std::min(left,right)<radius)edge|=left<=right?Left:Right;
    if(std::min(top,bottom)<radius)edge|=top<=bottom?Top:Bottom;
    return edge?edge:PtInRect(&region,point)?Move:NewArea;
}
void SelectionCursor(int part){
    auto cursor=IDC_CROSS;
    switch(part){
    case Move:cursor=IDC_SIZEALL;break;
    case Left:case Right:cursor=IDC_SIZEWE;break;
    case Top:case Bottom:cursor=IDC_SIZENS;break;
    case Top|Left:case Bottom|Right:cursor=IDC_SIZENWSE;break;
    case Top|Right:case Bottom|Left:cursor=IDC_SIZENESW;break;
    }
    SetCursor(LoadCursorW(nullptr,cursor));
}
void UpdateDrag(Display& display,POINT p){
    const RECT bounds=display.bounds;
    p.x=std::clamp(p.x,bounds.left,bounds.right);
    p.y=std::clamp(p.y,bounds.top,bounds.bottom);
    auto dx=p.x-dragStart.x,dy=p.y-dragStart.y;
    int cursor=drag;
    if(drag==NewArea){
        int threshold=Scale(display.window,3);
        if(!IsRectEmpty(&display.hover)&&double(dx)*dx+double(dy)*dy<double(threshold)*threshold)return;
        display.hover={};
        region={std::min(p.x,dragStart.x),std::min(p.y,dragStart.y),std::max(p.x,dragStart.x),std::max(p.y,dragStart.y)};
    }else if(drag==Move){
        region=beforeDrag;
        OffsetRect(&region,std::clamp(dx,bounds.left-region.left,bounds.right-region.right),
                           std::clamp(dy,bounds.top-region.top,bounds.bottom-region.bottom));
    }else{
        region=beforeDrag;
        if(drag&Left)region.left=std::clamp(region.left+dx,bounds.left,bounds.right);
        if(drag&Right)region.right=std::clamp(region.right+dx,bounds.left,bounds.right);
        if(drag&Top)region.top=std::clamp(region.top+dy,bounds.top,bounds.bottom);
        if(drag&Bottom)region.bottom=std::clamp(region.bottom+dy,bounds.top,bounds.bottom);
        if(region.left>region.right){std::swap(region.left,region.right);cursor^=Left|Right;}
        if(region.top>region.bottom){std::swap(region.top,region.bottom);cursor^=Top|Bottom;}
    }
    SelectionCursor(cursor);
}
LRESULT CALLBACK SelectionProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    auto d=reinterpret_cast<Display*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(m==WM_NCCREATE){
        d=static_cast<Display*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(d));return TRUE;
    }
    if(!d)return DefWindowProcW(w,m,wp,lp);
    if(m==WM_KEYDOWN){if(wp==VK_ESCAPE)Cancel();else if(wp==VK_RETURN)Begin();return 0;}
    if(m==WM_CLOSE){Cancel();return 0;}
    if(stage!=Stage::Selecting)return DefWindowProcW(w,m,wp,lp);
    if(m==WM_SETCURSOR&&LOWORD(lp)==HTCLIENT){
        if(!dragging){POINT point{};GetCursorPos(&point);SelectionCursor(HitSelection(*d,point));}
        return TRUE;
    }
    POINT p{GET_X_LPARAM(lp)+d->bounds.left,GET_Y_LPARAM(lp)+d->bounds.top};
    if(m==WM_LBUTTONDOWN){
        focusedDisplay=d;drag=HitSelection(*d,p);
        for(auto& display:displays)display->hover={};
        if(drag==NewArea){selected=d;region={};d->hover=CandidateAt(*d,p);}
        beforeDrag=region;dragStart=p;dragging=true;
        SetCapture(w);SetForegroundWindow(w);SelectionCursor(drag);RenderAll();PanelLayout();return 0;
    }
    if(m==WM_MOUSEMOVE){
        if(dragging&&selected==d){
            UpdateDrag(*d,p);RenderOverlay(*d);
        }else if(!dragging){
            SelectionCursor(HitSelection(*d,p));
            if(selected!=d){
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w};TrackMouseEvent(&track);
                auto hover=CandidateAt(*d,p);
                if(!EqualRect(&hover,&d->hover)){d->hover=hover;RenderOverlay(*d);}
            }
        }
        return 0;
    }
    if(m==WM_MOUSELEAVE&&!dragging&&!IsRectEmpty(&d->hover)){
        d->hover={};RenderOverlay(*d);return 0;
    }
    if((m==WM_LBUTTONUP||m==WM_CAPTURECHANGED)&&dragging&&selected==d){
        if(m==WM_LBUTTONUP){
            UpdateDrag(*d,p);
            if(!IsRectEmpty(&d->hover))region=d->hover;
        }
        dragging=false;d->hover={};
        if(m==WM_LBUTTONUP)ReleaseCapture();
        if(!HasRegion(w)){
            region={};selected=nullptr;
            if(m==WM_LBUTTONUP)d->hover=CandidateAt(*d,p);
        }
        if(m==WM_LBUTTONUP)SelectionCursor(HitSelection(*d,p));
        RenderAll();PanelLayout();return 0;
    }
    return DefWindowProcW(w,m,wp,lp);
}
LRESULT CALLBACK PanelProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_ERASEBKGND)return 1;
    if(m==WM_NCHITTEST&&Floating()){
        auto hit=DefWindowProcW(w,m,wp,lp);
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(w,&point);
        return hit==HTCLIENT&&point.x<S(210)?HTCAPTION:hit;
    }
    if(m==WM_CLOSE){
        if(stage==Stage::Recording||stage==Stage::Starting){
            if(!confirming&&ConfirmStop())CloseCapture();
        }else Cancel();
        return 0;
    }
    if(m==WM_DPICHANGED){
        auto r=reinterpret_cast<RECT*>(lp);
        SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOACTIVATE|SWP_NOZORDER);
        PanelLayout();
        return 0;
    }
    if(m==WM_NOTIFY){
        auto note=reinterpret_cast<NMHDR*>(lp);
        if(note->idFrom==4&&(note->code==NM_CLICK||note->code==NM_RETURN)){
            ShellExecuteW(w,L"open",savedFile.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            return 0;
        }
    }
    if(m==WM_CTLCOLORSTATIC&&reinterpret_cast<HWND>(lp)==GetDlgItem(w,4)){
        auto dc=reinterpret_cast<HDC>(wp);
        auto colors=ui::Colors(theme);
        SetTextColor(dc,colors.accent);
        SetBkMode(dc,TRANSPARENT);
        if(linkBackground)DeleteObject(linkBackground);
        linkBackground=CreateSolidBrush(colors.surface);
        return reinterpret_cast<LRESULT>(linkBackground);
    }
    if(m==WM_COMMAND){
        switch(LOWORD(wp)){
        case 1:Begin();break;
        case 2:Cancel();break;
        case 3:if(stage==Stage::Recording)Stop();break;
        case 5:{
            PIDLIST_ABSOLUTE item{};
            if(SUCCEEDED(SHParseDisplayName(savedFile.c_str(),nullptr,&item,0,nullptr))){
                auto result=SHOpenFolderAndSelectItems(item,0,nullptr,0);
                CoTaskMemFree(item);
                if(SUCCEEDED(result))Cancel();
            }
            break;
        }}
        return 0;
    }
    if(m==WM_DRAWITEM){
        auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        auto colors=ui::Colors(theme);
        Fill(item.hDC,item.rcItem,colors.surface);
        const bool primary=item.CtlID==1||item.CtlID==3||(item.CtlID==2&&(stage==Stage::Saved||stage==Stage::Error));
        ui::DrawReminderButton(w,item,theme,primary);
        return TRUE;
    }
    if(m==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(w,&ps);
        auto colors=ui::Colors(theme);
        RECT client{};
        GetClientRect(w,&client);
        ui::Box(dc,client,colors.surface,ui::DialogBorder(theme),S(12));
        if(stage==Stage::Selecting&&selected){
            auto dpi=GetDpiForWindow(selected->window);
            auto size=std::to_wstring(MulDiv(region.right-region.left,96,dpi))+L" × "+std::to_wstring(MulDiv(region.bottom-region.top,96,dpi));
            Text(dc,size,R(12,12,190,48),12,colors.secondary);
        }else if(stage==Stage::Recording){
            RoundBox(dc,R(12,24,20,32),RGB(224,63,63),RGB(224,63,63),S(4));
            Text(dc,Elapsed(),R(27,10,206,46),13,colors.ink,false);
        }else if(Floating()){
            auto status=stage==Stage::Starting?Tr(L"正在启动…",L"Starting…"):
                finalization==Finalization::ExportingGif?Tr(L"正在生成 GIF…",L"Exporting GIF…"):
                finalization==Finalization::Optimizing?Tr(L"正在优化文件大小…",L"Optimizing file size…"):
                Tr(L"正在保存…",L"Saving…");
            Text(dc,status,R(12,0,340,56),13,colors.ink);
        }else if(stage==Stage::Saved||stage==Stage::Error){
            Text(dc,stage==Stage::Saved?Tr(L"录屏已保存",L"Recording saved"):Tr(L"录屏失败",L"Recording failed"),R(24,24,376,47),17,colors.ink,true);
            if(stage==Stage::Error)Text(dc,failure,R(24,55,376,55+resultBodyHeight),13,colors.ink,false,DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL);
        }
        EndPaint(w,&ps);
        return 0;
    }
    return DefWindowProcW(w,m,wp,lp);
}
void RespondClosed(bool allowed){
    for(auto& request:closeRequests)endpoint->PreparedClose(request,allowed);
    closeRequests.clear();
}
std::wstring FailureText(const Result& result){
    auto detail=Wide(result.error);
    auto newline=detail.find(L'\n');
    auto reason=detail.substr(0,newline);
    auto translation=reason.find(L" / ");
    if(translation!=reason.npos)reason=theme.english?reason.substr(0,translation):reason.substr(translation+3);
    auto text=Tr(L"录屏未能完成。请检查所选设备、访问权限或保存位置后重试。",
                 L"Recording could not finish. Check the selected devices, permissions or save location and retry.");
    if(!reason.empty())text+=L"\n"+reason;
    if(newline!=detail.npos)text+=L"\n"+Tr(L"已有文件保留在：",L"Existing files retained at: ")+detail.substr(newline+1);
    else if(!result.path.empty())text+=L"\n"+Tr(L"已有文件保留在：",L"Existing file retained at: ")+result.path.wstring();
    return text;
}
void Complete(std::unique_ptr<Result> result){
    if(confirming){deferredResult=std::move(result);return;}
    session.reset();
    Unhook();KillTimer(controller,1);KillTimer(controller,2);ClearOverlays();
    savedFile=result->path;
    const bool success=!savedFile.empty()&&result->error.empty();
    for(auto& request:stopRequests){
        if(success)endpoint->Reply(request,{{"state","saved"}});
        else endpoint->Reject(request,"recording_failed",result->error);
    }
    stopRequests.clear();
    const bool quiet=parentGone||cancelled||(success&&(closing||!closeRequests.empty()));
    if(quiet)Cancel();
    else{
        failure=success?L"":FailureText(*result);
        SetStage(success?Stage::Saved:Stage::Error);
        SetForegroundWindow(panel);
        SetFocus(GetDlgItem(panel,2));
    }
    RespondClosed(success||cancelled);
    if(parentGone||closing)PostQuitMessage(0);
}
void ApplyContext(const ControlMessage& request){
    theme=ui::ContextFromValues(request.values);
    dataRoot=Wide(request.values.at("dataRoot"));
    ui::UseLightAppIcon(ExeDirectory()/ui::ManifestIcon(manifest,theme));
    for(auto& display:displays){
        ui::ApplyLightAppIcon(display->window,theme);
        SetWindowTextW(display->window,Tr(L"任意录屏 · 选择区域",L"Screen recording · Select a region").c_str());
    }
    PanelLayout();RenderAll();
    if(stage==Stage::Recording)TrayUpdate();
    EnumThreadWindows(GetCurrentThreadId(),[](HWND dialog,LPARAM)->BOOL{
        wchar_t name[128]{};
        GetClassNameW(dialog,name,128);
        if(wcscmp(name,ui::RecoveryWindowClass)==0)SendMessageW(dialog,ui::ReminderContextChanged,0,reinterpret_cast<LPARAM>(&theme));
        return TRUE;
    },0);
}
void DispatchRequest(const ControlMessage& request){
    if(request.action=="context"){ApplyContext(request);return;}
    if(request.action=="open"||request.action=="recording.stop"){
        if(!request.values.empty()){
            endpoint->Reject(request,"invalid_parameters","Recording actions take no parameters");
            return;
        }
        if(request.action=="open"){
            Open();endpoint->Reply(request,{{"state","opened"}});
        }else if(stage==Stage::Recording||(stage==Stage::Finishing&&!cancelled)){
            stopRequests.push_back(request);
            Stop();
        }else endpoint->Reject(request,"not_recording",theme.english?"No recording is active.":"当前没有正在录制的内容。");
    }else if(request.action=="prepareClose"){
        if(confirming||((stage==Stage::Recording||stage==Stage::Starting)&&!ConfirmStop())){
            endpoint->PreparedClose(request,false);
        }else if(session){
            closeRequests.push_back(request);
            CloseCapture();
        }else{
            Cancel();
            endpoint->PreparedClose(request,true);
        }
    }else if(request.action=="stop"){
        endpoint->Reply(request);
        closing=true;
        if(session)CloseCapture();
        else PostQuitMessage(0);
    }else endpoint->Reject(request,"unknown_action","Unknown action");
}
LRESULT CALLBACK ControllerProc(HWND w,UINT m,WPARAM wp,LPARAM lp){try{
    if(m==Started){
        if(stage==Stage::Starting)CaptureStarted();
        return 0;
    }
    if(m==Prepared){
        if(stage!=Stage::Preparing)return 0;
        countdown=preferences.countdown;
        if(countdown){countAt=GetTickCount64();SetStage(Stage::Countdown);SetTimer(w,2,50,nullptr);}
        else Record();
        return 0;
    }
    if(m==Finalizing){
        if(!cancelled)SetFinalization(static_cast<Finalization>(wp));
        return 0;
    }
    if(m==Finished){
        Complete(std::unique_ptr<Result>(reinterpret_cast<Result*>(lp)));
        return 0;
    }
    if(m==WM_TIMER){
        if(wp==1&&stage==Stage::Recording){
            if(!visibleKey.empty()&&(GetTickCount64()-visibleKeyAt>=800||PasswordFocus()))ClearKey();
            InvalidateRect(panel,nullptr,FALSE);TrayUpdate();ShowPreviews();
        }else if(wp==2&&stage==Stage::Countdown){
            int remaining=preferences.countdown-int((GetTickCount64()-countAt)/1000);
            if(remaining<=0)Record();
            else if(countdown!=remaining){countdown=remaining;RenderOverlay(*selected);}
        }
        return 0;
    }
    if(m==KeyPressed){
        if(stage!=Stage::Recording||!session||!preferences.keys)return 0;
        if(PasswordFocus()){ClearKey();return 0;}
        UINT key=UINT(wp);
        if(key==VK_SHIFT||key==VK_CONTROL||key==VK_MENU||key==VK_LWIN||key==VK_RWIN)return 0;
        std::wstring label;
        if(lp&0x10000)label+=L"Ctrl + ";
        if(lp&0x20000)label+=L"Alt + ";
        if(lp&0x40000)label+=L"Shift + ";
        if(lp&0x80000)label+=L"Win + ";
        wchar_t name[96]{};
        if(GetKeyNameTextW(LONG((lp&0x1ff)<<16),name,96)){
            visibleKey=label+name;visibleKeyAt=GetTickCount64();
            session->Key(visibleKey);
        }
        return 0;
    }
    if(m==Tray){
        if(stage==Stage::Recording&&!confirming){
            if(lp==WM_LBUTTONUP)Stop();
            else if(lp==WM_RBUTTONUP){
                SetForegroundWindow(panel);
                if(ui::PopupMenu(panel,{{1,Tr(L"停止并保存",L"Stop & save")}},theme)==1&&stage==Stage::Recording)Stop();
            }
        }
        return 0;
    }
    if(m==WM_DISPLAYCHANGE||(m==WM_POWERBROADCAST&&wp==PBT_APMSUSPEND)){
        if(session)CloseCapture();
        else if(Picking())Cancel();
        return TRUE;
    }
    if(m==ParentClosed){
        parentGone=true;
        if(session)CloseCapture();
        else PostQuitMessage(0);
        return 0;
    }
    if(m==Request){
        auto request=endpoint->Take(lp);
        try{DispatchRequest(*request);}
        catch(const std::exception& e){endpoint->Reject(*request,"recording_failed",e.what());throw;}
        return 0;
    }
}catch(const std::exception& e){
    if(session)Stop();
    else{
        ClearOverlays();
        failure=FailureText({{},e.what()});
        SetStage(Stage::Error);
        SetForegroundWindow(panel);
    }
}
    return DefWindowProcW(w,m,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{
    if(!NativeEndpoint::Requested())return 1;
    ComApartment com;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LINK_CLASS|ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    manifest=ReadOwnNativeManifest();
    WNDCLASSW c{};
    c.hInstance=instance;c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    c.lpfnWndProc=ControllerProc;c.lpszClassName=L"zBox.Recording.Controller";RegisterClassW(&c);
    controller=CreateWindowExW(WS_EX_TOOLWINDOW,c.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
    c.lpfnWndProc=SelectionProc;c.lpszClassName=L"zBox.Recording.Selection";RegisterClassW(&c);
    c.lpfnWndProc=PreviewProc;c.lpszClassName=L"zBox.Recording.Preview";RegisterClassW(&c);
    c.lpfnWndProc=PanelProc;c.lpszClassName=L"zBox.Recording.Panel";RegisterClassW(&c);
    panel=CreateWindowExW(WS_EX_TOPMOST|WS_EX_APPWINDOW,c.lpszClassName,L"任意录屏",WS_POPUP|WS_CLIPCHILDREN,0,0,340,60,nullptr,nullptr,instance,nullptr);
    endpoint=std::make_unique<NativeEndpoint>(controller,Request,ParentClosed,manifest);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){
        if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE){Cancel();continue;}
        if(msg.message==WM_KEYDOWN&&msg.wParam==VK_RETURN){
            auto focus=GetFocus();
            if(stage==Stage::Selecting)Begin();
            else if(stage==Stage::Saved&&focus==GetDlgItem(panel,4)){
                NMHDR link{focus,4,NM_RETURN};
                SendMessageW(panel,WM_NOTIFY,4,reinterpret_cast<LPARAM>(&link));
            }else if(stage==Stage::Saved||stage==Stage::Error||stage==Stage::Recording){
                if(IsChild(panel,focus))SendMessageW(focus,BM_CLICK,0,0);
                else if(stage!=Stage::Recording)Cancel();
            }
            continue;
        }
        if(IsWindowVisible(panel)&&IsDialogMessageW(panel,&msg))continue;
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    Unhook();session.reset();ClearOverlays();Usage(false);endpoint.reset();
    if(cameraWindow)DestroyWindow(cameraWindow);
    if(keyWindow)DestroyWindow(keyWindow);
    if(fileTooltip)DestroyWindow(fileTooltip);
    DestroyWindow(panel);DestroyWindow(controller);
    if(linkFont)DeleteObject(linkFont);
    if(linkBackground)DeleteObject(linkBackground);
    ui::ClearImages();
    return 0;
}catch(const std::exception& e){OutputDebugStringA(e.what());return 1;}}
