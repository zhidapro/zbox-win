// Computer Use fixture only. Owns its session and its test target through the job.
#include "../src/plugin_channel.hpp"
#include <tlhelp32.h>
#include <fstream>

using namespace zbox;
namespace {
std::unique_ptr<NativeSession> session;HWND status{},target{};DWORD targetPID{};int stage=0;ULONGLONG deadline{};
std::filesystem::path directory;std::string last;
PluginManifest Manifest(){PluginManifest m;m.id="example.switch-fixture";m.runtime="native";m.version="1.0.0";m.actions={{"activate","Activate",{{"path",{"",true}}},{{"status",""}},false,false}};return m;}
void Label(const wchar_t* text){SetWindowTextW(status,text);}
void Log(bool ok,const char* reason){std::ofstream out(directory/(L"endpoint-interactive-"+std::to_wstring(GetCurrentProcessId())+L".txt"),std::ios::app);out<<(ok?"PASS ":"FAIL ")<<reason<<" result="<<last<<'\n';}
void Observe(const char* reason){std::ofstream out(directory/(L"endpoint-interactive-"+std::to_wstring(GetCurrentProcessId())+L".txt"),std::ios::app);out<<"OBS "<<reason<<" result="<<last<<'\n';}
bool Owned(DWORD pid){Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot)return false;PROCESSENTRY32W entry{sizeof(entry)};if(Process32FirstW(snapshot.get(),&entry))do{if(entry.th32ProcessID==pid)return entry.th32ParentProcessID==session->Pid();}while(Process32NextW(snapshot.get(),&entry));return false;}
HWND FindFixture(){struct Search{HWND result{};} search;EnumWindows([](HWND window,LPARAM value)->BOOL{wchar_t name[80]{};GetClassNameW(window,name,80);if(std::wstring_view(name)==L"zBox.SwitchOwnedFixture"){reinterpret_cast<Search*>(value)->result=window;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&search));return search.result;}
bool Call(bool grant=true){
    // A real click gives this foreground process the opportunity to delegate to
    // its own endpoint; the OS can refuse or revoke this transient permission.
    if(grant&&!AllowSetForegroundWindow(session->Pid())){last="foreground_grant_failed_"+std::to_string(GetLastError());return false;}
    auto result=session->Call("activate",{{"path",Utf8((directory/L"switch-owned-target.exe").wstring())}}).result;
    last=result.ok?result.values.at("status"):result.code.value_or("unknown");return result.ok;
}
LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_CREATE){CreateWindowW(L"BUTTON",L"1. 通过协议启动自有目标",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,20,300,38,window,reinterpret_cast<HMENU>(1),nullptr,nullptr);CreateWindowW(L"BUTTON",L"2. 立即授权并恢复",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,70,300,38,window,reinterpret_cast<HMENU>(2),nullptr,nullptr);CreateWindowW(L"BUTTON",L"3. 授权后等待额外输入",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,120,300,38,window,reinterpret_cast<HMENU>(3),nullptr,nullptr);CreateWindowW(L"BUTTON",L"4. 新输入后不重新授权执行",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,170,300,38,window,reinterpret_cast<HMENU>(4),nullptr,nullptr);status=CreateWindowW(L"STATIC",L"点击 1 后，选择 2 或依次点击 3、4。",WS_CHILD|WS_VISIBLE,20,225,440,65,window,nullptr,nullptr,nullptr);return 0;}
    if(message==WM_COMMAND&&LOWORD(wp)==1){try{
        if(stage||FindFixture()){Label(L"已有测试窗口，未执行；请先关闭。");return 0;}
        if(!Call()||last!="launched"){stage=3;Log(false,"launch");Label(L"协议启动失败，详见结果文件。");return 0;}
        stage=1;deadline=GetTickCount64()+10000;SetTimer(window,1,100,nullptr);Label(L"等待自有目标窗口……");
    }catch(const std::exception&){stage=3;last="exception";Log(false,"launch");Label(L"协议调用异常。");}return 0;}
    if(message==WM_TIMER&&wp==1){auto candidate=FindFixture();DWORD pid{};if(candidate)GetWindowThreadProcessId(candidate,&pid);if(candidate&&Owned(pid)){target=candidate;targetPID=pid;ShowWindow(target,SW_MINIMIZE);if(IsIconic(target)){KillTimer(window,1);stage=2;Log(true,"launched-owned-minimized");Label(L"自有目标已启动并最小化，请点击按钮 2。");return 0;}}if(GetTickCount64()>=deadline){KillTimer(window,1);stage=3;Log(false,"owned-window-timeout");Label(L"未找到自有目标，测试失败。");}return 0;}
    if(message==WM_COMMAND&&LOWORD(wp)==2){try{
        DWORD pid{};if(stage!=2||!target||!IsWindow(target)||!GetWindowThreadProcessId(target,&pid)||pid!=targetPID||!Owned(pid)){Label(L"没有可安全操作的自有目标。");return 0;}
        if(!Call()||last!="activation_requested"){stage=3;Log(false,"activation-request");Label(L"系统限制或恢复失败，详见结果文件。");return 0;}
        stage=3;deadline=GetTickCount64()+5000;SetTimer(window,2,100,nullptr);Label(L"已请求恢复，正在检查前台……");
    }catch(const std::exception&){stage=3;last="exception";Log(false,"activation-request");Label(L"协议调用异常。");}return 0;}
    if(message==WM_COMMAND&&LOWORD(wp)==3){
        if(stage!=2||!target||!IsWindow(target)||!Owned(targetPID)){Label(L"没有可安全操作的自有目标。");return 0;}
        if(!AllowSetForegroundWindow(session->Pid())){last="foreground_grant_failed_"+std::to_string(GetLastError());Log(false,"deferred-grant");Label(L"前台授权失败。");return 0;}
        stage=4;last="granted";Log(true,"deferred-grant");Label(L"已授权；点击按钮 4 产生额外输入并执行。");return 0;
    }
    if(message==WM_COMMAND&&LOWORD(wp)==4){try{
        DWORD pid{};if(stage!=4||!target||!IsWindow(target)||!GetWindowThreadProcessId(target,&pid)||pid!=targetPID||!Owned(pid)){Label(L"没有待验证的自有目标。");return 0;}
        bool ok=Call(false);stage=3;Observe("extra-input-result");
        if(ok){deadline=GetTickCount64()+5000;SetTimer(window,3,100,nullptr);Label(L"已请求切换，正在检查前台……");}
        else Label(L"未获切换请求；请查看实际结果文件。");
    }catch(const std::exception&){stage=3;last="exception";Log(false,"extra-input-exception");Label(L"协议调用异常。");}return 0;}
    if(message==WM_TIMER&&wp==2){bool ok=target&&IsWindow(target)&&!IsIconic(target)&&GetForegroundWindow()==target;if(ok||GetTickCount64()>=deadline){KillTimer(window,2);Log(ok,ok?"foreground":"foreground-timeout");Label(ok?L"通过：自有目标恢复并成为前台。":L"未确认目标成为前台，测试失败。");}return 0;}
    if(message==WM_TIMER&&wp==3){bool ok=target&&IsWindow(target)&&!IsIconic(target)&&GetForegroundWindow()==target;if(ok||GetTickCount64()>=deadline){KillTimer(window,3);Observe(ok?"extra-input-foreground":"extra-input-no-foreground");Label(ok?L"额外输入后目标仍成为前台。":L"额外输入后未确认目标前台。");}return 0;}
    if(message==WM_DESTROY){try{if(session){auto result=session->CloseControl(3000);Log(!result.forced,result.forced?"eof-forced":"eof-exit");session.reset();}}catch(...){Log(false,"eof-exception");session.reset();}PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{
    directory=ExeDirectory();session=NativeSession::Start(Manifest(),directory/L"switch-endpoint.exe",{{"fixture.enabled","true"},{"fixture.real","true"}});
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=L"zBox.SwitchEndpointController";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);Check(RegisterClassW(&cls)!=0,"register controller");
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"zBox 快切协议隔离验证",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,500,360,nullptr,nullptr,instance,nullptr);Check(window!=nullptr,"create controller");ShowWindow(window,SW_SHOW);return MessageLoop();
}catch(...){return 1;}}
