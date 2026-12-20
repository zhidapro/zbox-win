#include "native_endpoint.hpp"
#include "switch_core.hpp"
#include <objbase.h>
#include "ui.hpp"
#include <memory>

using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+1,ParentClosed=WM_APP+2;
constexpr UINT_PTR RaiseTimer=1;
std::unique_ptr<NativeEndpoint> endpoint;
appswitch::WindowsPlatform platform;
bool english=false;
void CALLBACK Foreground(HWINEVENTHOOK,DWORD,HWND window,LONG,LONG,DWORD,DWORD){platform.RememberForeground(reinterpret_cast<std::uintptr_t>(window));}
void CancelRaise(HWND hwnd){
    KillTimer(hwnd,RaiseTimer);
    platform.CancelRaise();
}
void CheckRaise(HWND hwnd){
    // Recheck asynchronous z-order changes without blocking the next hotkey or closing the app.
    if(!platform.RaiseCoveredSiblings()||!SetTimer(hwnd,RaiseTimer,80,nullptr))CancelRaise(hwnd);
}
const char* Status(appswitch::Outcome value){using enum appswitch::Outcome;switch(value){case Launched:return "launched";case ActivationRequested:return "activated";case InvalidPath:return "invalid_path";case Missing:return "missing";case AccessDenied:return "access_denied";case DiscoveryFailed:return "discovery_failed";case DiscoveryUncertain:return "discovery_uncertain";case LaunchFailed:return "launch_failed";case RunningNoWindow:return "running_no_window";case RestoreFailed:return "restore_failed";case ActivationRestricted:return "activation_restricted";default:return "cancelled";}}
std::string Explain(appswitch::Outcome value){using enum appswitch::Outcome;switch(value){
case Missing:case InvalidPath:return english?"The app was removed or its path changed. Add it again in App switch settings.":"应用已移除或路径发生变化，请在应用快切设置中重新添加。";
case AccessDenied:case DiscoveryUncertain:return english?"The app cannot be identified or accessed. Check its permissions and switch manually.":"无法确认或访问目标应用，请检查应用权限后手动切换。";
case RunningNoWindow:return english?"The app is running without an available window. Open a window in the app.":"应用正在运行，但没有可用窗口。请先在目标应用中打开窗口。";
case ActivationRestricted:return english?"Windows restricted foreground activation. Switch to the app manually.":"Windows 限制了窗口激活，请手动切换至目标应用。";
case RestoreFailed:return english?"The window could not be restored. Try again.":"无法恢复目标窗口，请重试。";
default:return english?"The app could not be started or identified. Check its path and try again.":"无法启动或识别目标应用，请检查路径后重试。";}}
LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==ParentClosed){PostQuitMessage(0);return 0;}
    if(msg==WM_TIMER&&wp==RaiseTimer){CheckRaise(hwnd);return 0;}
    if(msg==Request){auto request=endpoint->Take(lp);try{
        if(request->action=="context"){auto it=request->values.find("language");english=it!=request->values.end()&&it->second=="en";}
        else if(request->action=="stop"){endpoint->Reply(*request);PostQuitMessage(0);}
        else if(request->action=="prepareClose")endpoint->PreparedClose(*request,true);
        else if(request->action=="open"){endpoint->OpenSettings();endpoint->Reply(*request,{{"status","settings"}});}
        else if(request->action=="activate"){
            CancelRaise(hwnd);
            auto result=appswitch::Activate(platform,Wide(request->values.at("path")));
            if(result==appswitch::Outcome::ActivationRequested)CheckRaise(hwnd);
            if(result==appswitch::Outcome::Launched||result==appswitch::Outcome::ActivationRequested)endpoint->Reply(*request,{{"status",Status(result)}});
            else endpoint->Reject(*request,Status(result),Explain(result));
        }
        else endpoint->Reject(*request,"unknown_action","Unknown action");
    }catch(const std::exception&){endpoint->Reject(*request,"activation_failed",english?"Could not switch to the app.":"无法切换至目标应用。");}return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{if(!NativeEndpoint::Requested())return 1;CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=L"ZBoxAppSwitch";RegisterClassW(&cls);auto hwnd=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);Check(hwnd!=nullptr,"Switch endpoint");endpoint=std::make_unique<NativeEndpoint>(hwnd,Request,ParentClosed,ReadOwnNativeManifest());auto hook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Foreground,0,0,WINEVENT_OUTOFCONTEXT);platform.RememberForeground(reinterpret_cast<std::uintptr_t>(GetForegroundWindow()));MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}if(hook)UnhookWinEvent(hook);endpoint.reset();DestroyWindow(hwnd);CoUninitialize();return 0;}catch(...){return 1;}}
