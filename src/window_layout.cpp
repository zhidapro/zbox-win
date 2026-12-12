#include "window_layout.hpp"
#include <cmath>
namespace zbox::layout {
bool Near(RECT a,RECT b){return abs(a.left-b.left)<=2&&abs(a.top-b.top)<=2&&abs(a.right-b.right)<=2&&abs(a.bottom-b.bottom)<=2;}
RECT Geometry(std::string_view a,RECT c,RECT w){
    LONG mx=w.left+(w.right-w.left)/2,my=w.top+(w.bottom-w.top)/2;
    if(a=="center"){auto width=c.right-c.left,height=c.bottom-c.top;LONG x=w.left+(w.right-w.left-width)/2,y=w.top+(w.bottom-w.top-height)/2;return {x,y,x+width,y+height};}
    if(a=="maximize")return w;
    if(a=="left")return {w.left,w.top,mx,w.bottom};if(a=="right")return {mx,w.top,w.right,w.bottom};
    if(a=="top")return {w.left,w.top,w.right,my};if(a=="bottom")return {w.left,my,w.right,w.bottom};
    if(a=="topLeft")return {w.left,w.top,mx,my};if(a=="topRight")return {mx,w.top,w.right,my};
    if(a=="bottomLeft")return {w.left,my,mx,w.bottom};if(a=="bottomRight")return {mx,my,w.right,w.bottom};
    throw Error("invalid_action");
}
RECT Transfer(RECT c,RECT a,RECT b){LONG width=std::min(c.right-c.left,b.right-b.left),height=std::min(c.bottom-c.top,b.bottom-b.top);double x=double(c.left-a.left)/std::max(1L,a.right-a.left),y=double(c.top-a.top)/std::max(1L,a.bottom-a.top);LONG left=std::clamp(b.left+static_cast<LONG>(std::lround(x*(b.right-b.left))),b.left,b.right-width),top=std::clamp(b.top+static_cast<LONG>(std::lround(y*(b.bottom-b.top))),b.top,b.bottom-height);return {left,top,left+width,top+height};}
std::vector<Monitor> Monitors(){std::vector<Monitor> result;EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM p)->BOOL{MONITORINFOEXW info{};info.cbSize=sizeof(info);if(GetMonitorInfoW(monitor,&info))reinterpret_cast<std::vector<Monitor>*>(p)->push_back({info.rcMonitor,info.rcWork,info.szDevice});return TRUE;},reinterpret_cast<LPARAM>(&result));std::sort(result.begin(),result.end(),[](const auto&a,const auto&b){return a.bounds.left==b.bounds.left?a.bounds.top<b.bounds.top:a.bounds.left<b.bounds.left;});return result;}
RECT Frame(HWND w){RECT rect{};if(FAILED(DwmGetWindowAttribute(w,DWMWA_EXTENDED_FRAME_BOUNDS,&rect,sizeof(rect))))GetWindowRect(w,&rect);return rect;}
Target Identify(HWND w,DWORD excluded){Target target{w};if(!w||!IsWindow(w)||!IsWindowVisible(w)||IsIconic(w)||GetAncestor(w,GA_ROOT)!=w)return {};GetWindowThreadProcessId(w,&target.pid);if(!target.pid||target.pid==GetCurrentProcessId()||target.pid==excluded)return {};wchar_t name[128]{};GetClassNameW(w,name,128);if(w==GetDesktopWindow()||w==GetShellWindow()||wcscmp(name,L"Shell_TrayWnd")==0||wcscmp(name,L"Shell_SecondaryTrayWnd")==0||wcscmp(name,L"Progman")==0||wcscmp(name,L"WorkerW")==0)return {};DWORD cloaked{};DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));if(cloaked)return {};Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,target.pid));FILETIME created{},exit{},kernel{},user{};if(!process||!GetProcessTimes(process.get(),&created,&exit,&kernel,&user))return {};target.created=(static_cast<ULONGLONG>(created.dwHighDateTime)<<32)|created.dwLowDateTime;return target;}
bool Valid(Target t,DWORD excluded){return t.window&&Identify(t.window,excluded)==t;}
static size_t Screen(RECT rect,const std::vector<Monitor>& monitors){size_t best=0;long long area=-1;for(size_t i=0;i<monitors.size();++i){RECT overlap{};IntersectRect(&overlap,&rect,&monitors[i].bounds);long long current=static_cast<long long>(std::max(0L,overlap.right-overlap.left))*std::max(0L,overlap.bottom-overlap.top);if(current>area){area=current;best=i;}}return best;}
bool Arranger::CanRestore(Target t){auto found=records_.find(t.window);if(found==records_.end()||!Valid(t,excluded_)||found->second.target!=t)return false;const auto&r=found->second;if(!Near(Frame(t.window),r.last)||bool(IsZoomed(t.window))!=r.zoomed)return false;auto monitors=Monitors();return std::any_of(monitors.begin(),monitors.end(),[&](const auto&m){return m.device==r.device;});}
bool Arranger::Apply(Target t,std::string_view action){
    if(std::none_of(Actions.begin(),Actions.end(),[&](auto a){return action==a.id;}))throw Error("invalid_action");
    if(!Valid(t,excluded_))throw Error("target_unavailable");auto w=t.window;auto monitors=Monitors();if(monitors.empty())throw Error("display_unavailable");auto current=Frame(w);auto index=Screen(current,monitors);auto style=GetWindowLongPtrW(w,GWL_STYLE);
    if(!(style&WS_CAPTION)&&!IsZoomed(w)&&Near(current,monitors[index].bounds))return false;
    const bool fixedSize=!(style&WS_THICKFRAME);
    const bool crossing=action=="previous"||action=="next";
    if(fixedSize&&(IsZoomed(w)||(!crossing&&action!="center"&&action!="restore")))return false;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,t.pid));HANDLE raw{};if(!process||!OpenProcessToken(process.get(),TOKEN_QUERY,&raw))throw Error("access_denied");Handle token(raw);TOKEN_ELEVATION elevation{};DWORD bytes{};if(!GetTokenInformation(token.get(),TokenElevation,&elevation,sizeof(elevation),&bytes)||elevation.TokenIsElevated)throw Error("access_denied");
    auto existing=records_.find(w);bool continuing=existing!=records_.end()&&existing->second.target==t&&Near(current,existing->second.last)&&bool(IsZoomed(w))==existing->second.zoomed;
    WINDOWPLACEMENT placement{sizeof(placement)};if(!GetWindowPlacement(w,&placement))throw Error("target_unavailable");
    if(action=="restore"){
        if(!continuing){records_.erase(w);if(fixedSize)return false;throw Error("restore_unavailable");}
        auto& r=existing->second;
        if(fixedSize&&(r.placement.showCmd==SW_SHOWMAXIMIZED||r.original.right-r.original.left!=current.right-current.left||r.original.bottom-r.original.top!=current.bottom-current.top))return false;
        if(!CanRestore(t))throw Error("display_disconnected");
        if(!SetWindowPlacement(w,&r.placement))throw Error("access_denied");
        for(int i=0;i<20&&!Near(Frame(w),r.original);++i)Sleep(15);
        if(!Valid(t,excluded_))throw Error("target_unavailable");
        const auto restored=Frame(w);
        const bool zoomed=IsZoomed(w)!=FALSE;
        if(!Near(restored,r.original)||zoomed!=(r.placement.showCmd==SW_SHOWMAXIMIZED)){
            if(!Near(restored,current)||zoomed!=r.zoomed){r.last=restored;r.zoomed=zoomed;r.layout.clear();}
            return false;
        }
        records_.erase(w);return true;
    }
    Record record=continuing?existing->second:Record{t,placement,current,current,IsZoomed(w)!=FALSE,monitors[index].device,L""};
    RECT desired{};bool maximize=action=="maximize";std::wstring layout=Wide(std::string(action));
    auto destination=index;
    if(crossing){
        if(monitors.size()<2)throw Error("single_display");destination=(index+monitors.size()+(action=="next"?1:-1))%monitors.size();auto known=continuing?Utf8(record.layout):"";
        if(known=="maximize"){desired=monitors[destination].work;maximize=true;}else if(!known.empty()&&known!="center"){desired=Geometry(known,current,monitors[destination].work);}else desired=Transfer(current,monitors[index].work,monitors[destination].work);layout=continuing?record.layout:L"";
    }else desired=Geometry(action,current,monitors[index].work);
    if(IsZoomed(w)){ShowWindowAsync(w,SW_RESTORE);for(int i=0;i<20&&IsZoomed(w);++i)Sleep(15);}
    RECT rawRect{};GetWindowRect(w,&rawRect);auto visible=Frame(w);RECT actual{desired.left-(visible.left-rawRect.left),desired.top-(visible.top-rawRect.top),desired.right+(rawRect.right-visible.right),desired.bottom+(rawRect.bottom-visible.bottom)};
    if(!SetWindowPos(w,nullptr,actual.left,actual.top,actual.right-actual.left,actual.bottom-actual.top,SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS|(fixedSize?SWP_NOSIZE:0)))throw Error("access_denied");
    for(int i=0;i<20&&!Near(Frame(w),desired);++i)Sleep(15);
    if(maximize){ShowWindowAsync(w,SW_MAXIMIZE);for(int i=0;i<20&&!IsZoomed(w);++i)Sleep(15);}
    if(!Valid(t,excluded_))throw Error("target_unavailable");
    const auto finalFrame=Frame(w);
    const bool zoomed=IsZoomed(w)!=FALSE;
    const POINT center{(finalFrame.left+finalFrame.right)/2,(finalFrame.top+finalFrame.bottom)/2};
    const bool applied=crossing?PtInRect(&monitors[destination].bounds,center):(maximize?zoomed:Near(finalFrame,desired));
    if(!applied&&Near(finalFrame,current)&&zoomed==(placement.showCmd==SW_SHOWMAXIMIZED))return false;
    record.last=finalFrame;record.zoomed=zoomed;record.layout=applied?layout:L"";
    if(records_.size()>=100&&!records_.contains(w))records_.erase(records_.begin());records_[w]=record;
    return applied;
}
std::wstring Explain(std::string_view code,bool en){
    if(code=="restore_unavailable")return en?L"No restore record, or this window was moved manually.":L"没有可用的恢复记录，或窗口已被手动移动。";
    if(code=="display_disconnected")return en?L"The original display is disconnected. Reconnect it before restoring.":L"原显示器已断开，请重新连接后恢复。";
    if(code=="single_display")return en?L"Connect another display to move this window.":L"当前只有一个显示器，请连接另一显示器后重试。";
    if(code=="access_denied")return en?L"This window cannot be controlled with the current permissions. Arrange it manually.":L"当前权限无法控制此窗口，请手动排列。";
    if(code=="invalid_action")return en?L"The requested layout is not supported.":L"不支持此排列动作。";
    return en?L"No available target window. Activate a resizable application window and try again.":L"没有可用的目标窗口，请先激活可调整尺寸的应用窗口后重试。";
}
}
