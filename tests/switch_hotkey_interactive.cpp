// Computer Use only. Posts a synthetic WM_HOTKEY to this owned window; never
// registers a system hotkey, synthesizes input or touches an external target.
#include "../src/plugin_channel.hpp"
#include <tlhelp32.h>
#include <fstream>

using namespace zbox;
namespace {
constexpr WPARAM FixtureHotkey=71;
constexpr LPARAM FixtureKeys=MAKELPARAM(MOD_CONTROL|MOD_ALT,'K');
std::unique_ptr<NativeSession> session;std::filesystem::path directory;HWND status{},target{};DWORD targetPID{};int stage=0;ULONGLONG deadline{};std::string result;
PluginManifest Manifest(){PluginManifest m;m.id="example.switch-fixture";m.runtime="native";m.version="1.0.0";m.actions={{"activate","Activate",{{"path",{"",true}}},{{"status",""}},false,false}};return m;}
void Label(const wchar_t* text){SetWindowTextW(status,text);}
void Log(const char* kind,const char* reason){std::ofstream out(directory/(L"hotkey-interactive-"+std::to_wstring(GetCurrentProcessId())+L".txt"),std::ios::app);out<<kind<<' '<<reason<<" result="<<result<<'\n';}
bool Owned(DWORD pid){Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot)return false;PROCESSENTRY32W entry{sizeof(entry)};if(Process32FirstW(snapshot.get(),&entry))do{if(entry.th32ProcessID==pid)return entry.th32ParentProcessID==session->Pid();}while(Process32NextW(snapshot.get(),&entry));return false;}
HWND FindFixture(){struct Search{HWND found{};} search;EnumWindows([](HWND window,LPARAM value)->BOOL{wchar_t name[80]{};GetClassNameW(window,name,80);if(std::wstring_view(name)==L"zBox.SwitchOwnedFixture"){reinterpret_cast<Search*>(value)->found=window;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&search));return search.found;}
bool Call(){auto response=session->Call("activate",{{"path",Utf8((directory/L"switch-owned-target.exe").wstring())}}).result;result=response.ok?response.values.at("status"):response.code.value_or("unknown");return response.ok;}
LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_CREATE){CreateWindowW(L"BUTTON",L"1. 启动自有测试目标",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,20,300,38,window,reinterpret_cast<HMENU>(1),nullptr,nullptr);CreateWindowW(L"BUTTON",L"2. 投递模拟快捷键事件",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,70,300,38,window,reinterpret_cast<HMENU>(2),nullptr,nullptr);status=CreateWindowW(L"STATIC",L"先点击按钮 1。未注册任何系统快捷键。",WS_CHILD|WS_VISIBLE,20,125,440,65,window,nullptr,nullptr,nullptr);return 0;}
    if(message==WM_COMMAND&&LOWORD(wp)==1){try{
        if(stage||FindFixture()){Label(L"已有测试窗口，未执行；请先关闭。");return 0;}
        if(!Call()||result!="launched"){stage=3;Log("FAIL","launch");Label(L"启动自有目标失败，请查看日志。");return 0;}
        stage=1;deadline=GetTickCount64()+10000;if(!SetTimer(window,1,100,nullptr))throw std::runtime_error("timer");Label(L"等待自有目标窗口……");
    }catch(...){stage=3;result="exception";Log("FAIL","launch");Label(L"启动异常。");}return 0;}
    if(message==WM_TIMER&&wp==1){auto candidate=FindFixture();DWORD pid{};if(candidate)GetWindowThreadProcessId(candidate,&pid);if(candidate&&Owned(pid)){target=candidate;targetPID=pid;ShowWindow(target,SW_MINIMIZE);if(IsIconic(target)){KillTimer(window,1);stage=2;Log("PASS","launched-owned-minimized");Label(L"目标已最小化，点击按钮 2 投递模拟事件。");return 0;}}if(GetTickCount64()>=deadline){KillTimer(window,1);stage=3;Log("FAIL","owned-window-timeout");Label(L"未找到自有目标。");}return 0;}
    if(message==WM_COMMAND&&LOWORD(wp)==2){if(stage!=2){Label(L"没有待恢复的自有目标。");return 0;}if(!PostMessageW(window,WM_HOTKEY,FixtureHotkey,FixtureKeys)){stage=3;result="post_failed";Log("FAIL","post-hotkey");Label(L"无法投递模拟事件。");}else Label(L"已投递至本窗口，等待处理……");return 0;}
    if(message==WM_HOTKEY){try{
        if(wp!=FixtureHotkey||lp!=FixtureKeys||stage!=2)return 0;
        DWORD pid{};if(!target||!IsWindow(target)||!GetWindowThreadProcessId(target,&pid)||pid!=targetPID||!Owned(pid)){stage=3;result="not_owned";Log("FAIL","hotkey-target");Label(L"目标身份已改变，拒绝操作。");return 0;}
        Log("PASS","synthetic-hotkey-received");
        if(!AllowSetForegroundWindow(session->Pid())){stage=3;result="foreground_grant_failed_"+std::to_string(GetLastError());Log("FAIL","grant");Label(L"系统拒绝前台授权。");return 0;}
        if(!Call()||result!="activation_requested"){stage=3;Log("FAIL","activation-request");Label(L"系统限制或恢复失败，请查看日志。");return 0;}
        stage=3;deadline=GetTickCount64()+5000;if(!SetTimer(window,2,100,nullptr))throw std::runtime_error("timer");Label(L"已请求切换，正在检查实际前台……");
    }catch(...){stage=3;result="exception";Log("FAIL","hotkey-exception");Label(L"模拟事件处理异常。");}return 0;}
    if(message==WM_TIMER&&wp==2){bool ok=target&&IsWindow(target)&&!IsIconic(target)&&GetForegroundWindow()==target;if(ok||GetTickCount64()>=deadline){KillTimer(window,2);Log(ok?"PASS":"FAIL",ok?"foreground":"foreground-timeout");Label(ok?L"通过：目标恢复并成为前台。":L"未确认目标成为前台。");}return 0;}
    if(message==WM_DESTROY){try{if(session){auto exit=session->CloseControl(3000);Log(exit.forced?"FAIL":"PASS",exit.forced?"eof-forced":"eof-exit");session.reset();}}catch(...){Log("FAIL","eof-exception");session.reset();}PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{
    directory=ExeDirectory();session=NativeSession::Start(Manifest(),directory/L"switch-endpoint.exe",{{"fixture.enabled","true"},{"fixture.real","true"}});
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=L"zBox.SwitchSyntheticHotkey";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);Check(RegisterClassW(&cls)!=0,"register controller");
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"zBox 快切模拟快捷键隔离验证",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,500,260,nullptr,nullptr,instance,nullptr);Check(window!=nullptr,"create controller");ShowWindow(window,SW_SHOW);return MessageLoop();
}catch(...){return 1;}}
