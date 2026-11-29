#include "host_bootstrap.hpp"
#include <iostream>

using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
HWND OwnedWindow(DWORD pid,const wchar_t* name){
    struct Match {DWORD pid;const wchar_t* name;HWND found=nullptr;} match{pid,name};
    EnumWindows([](HWND hwnd,LPARAM pointer)->BOOL{auto& value=*reinterpret_cast<Match*>(pointer);DWORD owner{};GetWindowThreadProcessId(hwnd,&owner);wchar_t name[128]{};GetClassNameW(hwnd,name,128);if(owner==value.pid&&std::wstring_view(name)==value.name){value.found=hwnd;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&match));return match.found;
}
HWND Await(DWORD pid,const wchar_t* name){auto deadline=GetTickCount64()+5000;HWND hwnd{};while(GetTickCount64()<deadline){hwnd=OwnedWindow(pid,name);if(hwnd&&IsWindowVisible(hwnd))return hwnd;Sleep(10);}throw std::runtime_error("expected visible owned window");}
constexpr auto FeedbackClass=L"zBox.CapturePinFeedback";
void Select(DWORD pid){auto hwnd=Await(pid,L"ZboxScreenshot");Require(PostMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(20,20))&&PostMessageW(hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(60,60))&&PostMessageW(hwnd,WM_LBUTTONUP,0,MAKELPARAM(60,60)),"post owned selection");}
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 2;std::cout<<std::unitbuf;
    try{
        ComApartment com;auto root=fs::absolute(argv[2]);Require(!fs::exists(root),"fixture already exists");fs::create_directories(root/L"data");fs::create_directory(root/L"staging");
        auto package=PreparePluginPackage(fs::absolute(argv[1]),root/L"staging",WindowsHost,PackageSource::Bundled);PluginInstaller::Install(package,root/L"data",WindowsHost,InstallIntent::Install);PluginInstaller::SetEnabled(root/L"data","official.capture-pin",true);
        InstalledNativeSupervisor runtime(root/L"data",WindowsHost);const std::string id="official.capture-pin";
        auto cancel=[&](DWORD pid){return runtime.Call(id,"capture",{{"mode","region"}},false,15000,[&](const ControlMessage& event){if(event.action=="overlay.ready")Require(PostMessageW(Await(pid,L"ZboxScreenshot"),WM_KEYDOWN,VK_ESCAPE,0)!=FALSE,"post owned cancellation");});};
        for(int i=0;i<3;++i){
            auto pid=runtime.Start(id,{{"language","en"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(bool(process),"retain capture process");
            auto result=cancel(pid);Require(result.result.ok&&result.result.values.at("status")=="cancelled","empty cancellation result");
            Require(!OwnedWindow(pid,FeedbackClass),"cancel must not display success feedback");
            Require(WaitForSingleObject(process.get(),250)==WAIT_TIMEOUT,"cancel response must not race autonomous idle exit");
            runtime.BeginPrepareClose(id);Require(runtime.WaitPrepareClose(id,5000)==ClosePreparation::Allowed,"empty cancellation can negotiate close");Require(!runtime.Stop(id).forced,"cancel closes cooperatively");
        }
        std::cout<<"PASS empty cancellation stays alive until negotiated close (3 sessions)\n";
        auto pid=runtime.Start(id,{{"language","en"},{"closeReminder","true"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(bool(process),"retain pin process");
        auto result=runtime.Call(id,"capture",{{"mode","region"}},false,15000,[&](const ControlMessage& event){if(event.action=="overlay.ready")Select(pid);});Require(result.result.ok&&result.result.values.at("status")=="pinned","create original pin");auto pin=Await(pid,L"zBox.CapturePin");
        auto feedback=Await(pid,FeedbackClass);
        Require(GetWindow(feedback,GW_OWNER)==pin,"success feedback belongs to the visible pin");
        wchar_t label[64]{};GetWindowTextW(feedback,label,64);
        Require(std::wstring_view(label)==L"Screenshot pinned","feedback confirms the capture and pin action");
        const auto feedbackStyle=GetWindowLongPtrW(feedback,GWL_EXSTYLE);
        Require((feedbackStyle&(WS_EX_NOACTIVATE|WS_EX_TRANSPARENT))==(WS_EX_NOACTIVATE|WS_EX_TRANSPARENT),"feedback must not take focus or intercept clicks");
        RECT bounds{};const int border=MulDiv(2,GetDpiForWindow(pin),96);
        Require(GetClientRect(pin,&bounds)&&bounds.right==40+2*border&&bounds.bottom==40+2*border,"frame must preserve image dimensions");
        auto deadline=GetTickCount64()+3500;
        while(IsWindow(feedback)&&GetTickCount64()<deadline)Sleep(10);
        Require(!IsWindow(feedback)&&IsWindow(pin),"feedback should disappear while the pin stays open");
        result=cancel(pid);Require(result.result.ok&&result.result.values.at("status")=="cancelled-with-pins"&&IsWindow(pin),"cancel retains existing pin");
        runtime.BeginPrepareClose(id);auto reminder=Await(pid,ui::RecoveryWindowClass);Require(PostMessageW(reminder,WM_COMMAND,IDCANCEL,0)!=FALSE,"keep pin");Require(runtime.WaitPrepareClose(id,5000)==ClosePreparation::Denied&&IsWindow(pin),"denied prepare retains old pin");
        runtime.UpdateContext(id,{{"language","en"}});runtime.BeginPrepareClose(id);Require(runtime.WaitPrepareClose(id,5000)==ClosePreparation::Allowed,"default close needs no reminder");Require(!runtime.Stop(id).forced&&!IsWindow(pin),"default close releases pin");
        std::cout<<"PASS cancellation with original pin, close denial and reminder context\n";
        pid=runtime.Start(id,{{"language","en"}});process=Handle(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(bool(process),"retain idle process");
        result=runtime.Call(id,"capture",{{"mode","region"}},false,15000,[&](const ControlMessage& event){if(event.action=="overlay.ready")Select(pid);});Require(result.result.ok&&result.result.values.at("status")=="pinned","create final pin");pin=Await(pid,L"zBox.CapturePin");
        Await(pid,FeedbackClass);
        result=cancel(pid);
        Require(result.result.ok&&result.result.values.at("status")=="cancelled-with-pins"&&!OwnedWindow(pid,FeedbackClass),"new capture removes previous feedback and cancellation leaves the pin");
        Require(PostMessageW(pin,WM_CLOSE,0,0)!=FALSE,"close final owned pin");Require(WaitForSingleObject(process.get(),5000)==WAIT_OBJECT_0,"last actual pin still exits idle");Require(runtime.CollectExited(id),"collect idle exit");
        std::cout<<"PASS last actual pin retains idle cleanup\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
