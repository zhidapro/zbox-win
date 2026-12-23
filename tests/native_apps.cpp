#include "host_bootstrap.hpp"
#include "image.hpp"
#include "host_hotkeys.hpp"
#include <commctrl.h>
#include <future>
#include <fstream>
#include <iostream>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool value,const char* what){if(!value)throw std::runtime_error(what);}
LRESULT CALLBACK FixtureProc(HWND window,UINT message,WPARAM wp,LPARAM lp){if(message==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);RECT rect{};GetClientRect(window,&rect);auto brush=CreateSolidBrush(RGB(32,96,160));FillRect(dc,&rect,brush);DeleteObject(brush);EndPaint(window,&ps);return 0;}return DefWindowProcW(window,message,wp,lp);}
HWND Window(DWORD pid,const wchar_t* name){struct Match{DWORD pid;const wchar_t* name;HWND found;}match{pid,name,nullptr};EnumWindows([](HWND hwnd,LPARAM param)->BOOL{auto& value=*reinterpret_cast<Match*>(param);DWORD pid{};GetWindowThreadProcessId(hwnd,&pid);wchar_t name[160]{};GetClassNameW(hwnd,name,160);if(pid==value.pid&&std::wstring_view(name)==value.name){value.found=hwnd;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&match));return match.found;}
HWND Await(DWORD pid,const wchar_t* name){auto until=GetTickCount64()+5000;HWND window{};while(!(window=Window(pid,name))&&GetTickCount64()<until)Sleep(10);Require(window!=nullptr,"expected native window");return window;}
void ChooseClose(InstalledNativeSupervisor& runtime,DWORD pid,bool allow){runtime.BeginPrepareClose("official.pin");auto window=Await(pid,ui::RecoveryWindowClass);PostMessageW(window,WM_COMMAND,allow?IDOK:IDCANCEL,0);Require(runtime.WaitPrepareClose("official.pin",5000)==(allow?ClosePreparation::Allowed:ClosePreparation::Denied),"close decision");}
}
int wmain(int argc,wchar_t** argv){
    const bool pinCloseFixture=argc==3&&std::wstring_view(argv[2])==L"--pin-close-default";
    if(argc!=2&&!pinCloseFixture)return 2;std::cout<<std::unitbuf;ComApartment com;auto root=fs::absolute(argv[1]);
    if(fs::exists(root)){std::cerr<<"fixture already exists\n";return 2;}fs::create_directories(root/L"data");fs::create_directory(root/L"staging");
    try{
        if(pinCloseFixture){
            const std::string id="official.pin";
            const auto data=root/L"data";
            auto package=PreparePluginPackage(ExeDirectory()/L"Bundled"/L"official.pin.zhplugin",root/L"staging",WindowsHost,PackageSource::Bundled);
            PluginInstaller::Install(package,data,WindowsHost,InstallIntent::Install);
            PluginInstaller::SetEnabled(data,id,true);
            const auto image=root/L"pin.png";
            SavePng(Image(160,100),image);
            InstalledNativeSupervisor runtime(data,WindowsHost);
            auto open=[&](const std::map<std::string,std::string>& context){
                auto pid=runtime.Start(id,context);
                Require(runtime.Call(id,"pin.open",{{"path",Utf8(image.wstring())}}).result.ok,"open fixture image");
                return pid;
            };
            auto pid=open({{"language","en"}});
            auto pin=Await(pid,L"ZboxPin");
            runtime.BeginPrepareClose(id);
            Require(runtime.WaitPrepareClose(id,2000)==ClosePreparation::Allowed,"default pin closes without reminder");
            Require(!runtime.Stop(id).forced&&!IsWindow(pin),"default close cooperatively releases pin");
            pid=open({{"language","en"},{"closeReminder","true"}});
            pin=Await(pid,L"ZboxPin");
            ChooseClose(runtime,pid,false);
            Require(IsWindow(pin),"cancel opted-in close keeps image");
            ChooseClose(runtime,pid,true);
            Require(!runtime.Stop(id).forced&&!IsWindow(pin),"confirmed close cooperatively releases pin");
            std::cout<<"PASS actual pin closes directly by default and honors explicit reminder\n";return 0;
        }
        POINT originalCursor{};GetCursorPos(&originalCursor);WNDCLASSW fixtureClass{};fixtureClass.lpfnWndProc=FixtureProc;fixtureClass.hInstance=GetModuleHandleW(nullptr);fixtureClass.lpszClassName=L"zBox.FormalFixture";RegisterClassW(&fixtureClass);auto fixture=CreateWindowExW(WS_EX_TOPMOST,fixtureClass.lpszClassName,L"P1 owned test fixture",WS_POPUP,0,0,500,400,nullptr,nullptr,fixtureClass.hInstance,nullptr);Require(fixture!=nullptr,"fixture window");struct Cleanup{HWND window;POINT cursor;~Cleanup(){DestroyWindow(window);SetCursorPos(cursor.x,cursor.y);}}cleanup{fixture,originalCursor};ShowWindow(fixture,SW_SHOW);UpdateWindow(fixture);SetCursorPos(180,200);DwmFlush();
        for(const auto& bundle:WindowsBundles()){auto package=PreparePluginPackage(bundle.archive,root/L"staging",WindowsHost,PackageSource::Bundled);auto state=PluginInstaller::Install(package,root/L"data",WindowsHost,InstallIntent::Install);Require(!state.enabled&&PluginInstaller::Describe(root/L"data",bundle.id,WindowsHost).id==bundle.id,"disabled installed metadata available");PluginInstaller::SetEnabled(root/L"data",bundle.id,true);}Require(PluginInstaller::InstalledIDs(root/L"data").size()==WindowsBundles().size(),"all installed stable IDs");
        std::cout<<"PASS actual bundled payload admission, install and explicit enable\n";
        InstalledNativeSupervisor runtime(root/L"data",WindowsHost);
        std::vector<ControlMessage> usage;auto observe=[&](const ControlMessage& event){usage.push_back(event);};
        auto pid=runtime.Start("official.screenshot",{{"language","en"},{"theme","dark"},{"skin","lavender"}},5000,observe);
        auto capture=runtime.Call("official.screenshot","capture",{{"mode","region"}},false,15000,[&](const ControlMessage& event){
            if(event.action!="overlay.ready")return;auto window=Await(pid,L"ZboxScreenshot");PostMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(100,120));PostMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(260,220));PostMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(260,220));PostMessageW(window,WM_COMMAND,109,0);
        });
        if(!capture.result.ok)throw std::runtime_error(capture.result.message.value_or(capture.result.code.value_or("capture failed")));
        Require(capture.result.values.at("status")=="image","actual screenshot image result");auto& values=capture.result.values;auto width=static_cast<uint32_t>(std::stoul(values.at("width"))),height=static_cast<uint32_t>(std::stoul(values.at("height")));Require(width==160&&height==100,"actual selection dimensions");
        auto mapping=runtime.TakeImage("official.screenshot",std::stoull(values.at("handle")),width,height);auto pixels=ReadImageHandle(mapping.get(),width,height);SavePng(pixels,root/L"capture.png");Require(runtime.Call("official.screenshot","image.ack").result.ok,"image ack");runtime.BeginPrepareClose("official.screenshot");Require(runtime.WaitPrepareClose("official.screenshot")==ClosePreparation::Allowed,"finished capture closes");Require(!runtime.Stop("official.screenshot").forced,"capture cooperative exit");
        std::cout<<"PASS formal capture action, first frame, selected pixels, bounded mapping, ACK and cooperative exit\n";
        Require(usage.size()==2&&usage[0].action=="usage.opened"&&usage[1].action=="usage.closed","capture usage lifecycle");usage.clear();
        pid=runtime.Start("official.pin",{{"language","en"},{"theme","light"},{"skin","clear-sky"}},5000,observe);
        Require(runtime.Call("official.pin","pin.receive",{{"handle",std::to_string(reinterpret_cast<uint64_t>(mapping.get()))},{"width",std::to_string(width)},{"height",std::to_string(height)}},false,5000).result.ok,"pin first paint");auto pin=Await(pid,L"ZboxPin");Require(IsWindowVisible(pin),"pin visible");
        auto invalid=runtime.Call("official.pin","pin.receive",{{"handle","0"},{"width","160"},{"height","100"}});Require(!invalid.result.ok&&IsWindow(pin),"invalid mapping preserves existing pin");
        Require(runtime.Call("official.pin","open").result.ok&&Window(pid,L"ZboxPin")==pin,"repeat open keeps window");runtime.UpdateContext("official.pin",{{"language","zh-CN"},{"theme","dark"},{"skin","rose-white"}});
        for(const auto* skin:{"classic","clear-sky","warm-workbench","rose-white","lavender","minimal"})for(const auto* theme:{"system","light","dark"}){runtime.UpdateContext("official.pin",{{"language","en"},{"theme",theme},{"skin",skin}});Sleep(150);Require(IsWindow(pin),"live pin survives each context combination");}
        std::cout<<"PASS actual pin first paint, invalid input, process/window reuse and context delivery\n";
        runtime.UpdateContext("official.pin",{{"language","en"},{"closeReminder","true"}});
        ChooseClose(runtime,pid,false);Require(IsWindow(pin)&&PluginInstaller::Read(root/L"data","official.pin")->enabled,"cancel retains data and enable state");
        bool rejected=false;try{runtime.Disable("official.pin");}catch(const ControlChannelError& e){rejected=e.code=="close_not_allowed";}Require(rejected&&IsWindow(pin),"cannot bypass denied close");
        ChooseClose(runtime,pid,true);auto disabled=runtime.Disable("official.pin");Require(disabled.exit&&!disabled.exit->forced&&!disabled.state.enabled&&!IsWindow(pin),"confirmed disable closes cooperatively");
        Require(usage.size()==2&&usage[0].action=="usage.opened"&&usage[1].action=="usage.closed","repeat activation does not count another opened window");
        SaveLightAppData(root/L"data","official.pin",{false,1,100});PluginInstaller::Uninstall(root/L"data","official.pin");Require(ReadLightAppData(root/L"data","official.pin").opens==1&&!ReadLightAppData(root/L"data","official.pin").closeReminder,"uninstall retains data and statistics");
        std::cout<<"PASS cancel keeps image and registration; confirmed close releases process and disables; statistics survive uninstall\n";
        pid=runtime.Start("official.capture-pin",{{"language","zh-CN"}});
        auto cancelled=runtime.Call("official.capture-pin","open",{},false,15000,[&](const ControlMessage& event){if(event.action=="overlay.ready")PostMessageW(Await(pid,L"ZboxScreenshot"),WM_KEYDOWN,VK_ESCAPE,0);});Require(cancelled.result.ok&&cancelled.result.values.at("status")=="cancelled","capture pin cancel");runtime.BeginPrepareClose("official.capture-pin");Require(runtime.WaitPrepareClose("official.capture-pin")==ClosePreparation::Allowed,"capture pin ready to close");Require(!runtime.Stop("official.capture-pin").forced,"capture pin exit");
        std::cout<<"PASS third stable ID uses same declared runtime and cancellation\n";
        {auto keys=std::make_unique<HostHotkeys>(fixture);WORD old=MAKEWORD(VK_F24,HOTKEYF_CONTROL|HOTKEYF_ALT),next=MAKEWORD(VK_F23,HOTKEYF_CONTROL|HOTKEYF_ALT);
            auto result=keys->Reconcile({{"open",old}});Require(!result.registrationFailed&&!result.pendingCount,"initial key registration");
            result=keys->Apply({{"open",next}},[]()->HostHotkeyCommit{throw std::runtime_error("disk failure");});
            Require(result.commit==HostHotkeyCommit::Unknown&&result.commitError&&keys->Action(100).empty()&&keys->Action(101).empty(),"ambiguous save quarantines old and candidate events");
            bool original=false;try{std::rethrow_exception(result.commitError);}catch(const std::runtime_error& error){original=std::string(error.what())=="disk failure";}Require(original,"save failure preserves original error");
            result=keys->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return std::map<std::string,WORD>{{"open",old}};});
            Require(result.commit==HostHotkeyCommit::RuntimeOnly&&!result.registrationFailed&&!result.pendingCount&&keys->Action(102)=="open","verified old snapshot restores old shortcut");
            Require(!RegisterHotKey(fixture,99,MOD_CONTROL|MOD_ALT,VK_F24),"recovered old key is registered");Require(RegisterHotKey(fixture,99,MOD_CONTROL|MOD_ALT,VK_F23),"recovery releases candidate");UnregisterHotKey(fixture,99);
            result=keys->Apply({{"open",old},{"other",old}},[]{return HostHotkeyCommit::Committed;});Require(result.commit==HostHotkeyCommit::NotCommitted&&result.registrationFailed,"duplicate shortcuts rejected");
            result=keys->Reconcile({});Require(!result.registrationFailed&&!result.pendingCount,"clear key");Require(RegisterHotKey(fixture,99,MOD_CONTROL|MOD_ALT,VK_F24),"cleared shortcut released");UnregisterHotKey(fixture,99);}
        std::cout<<"PASS native hotkey registration, failed-save rollback, collision and clear\n";std::ofstream(root/L"result.txt")<<"passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';std::ofstream(root/L"result.txt")<<"failed: "<<e.what()<<'\n';return 1;}
}
