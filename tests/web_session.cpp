#include "plugin_session.hpp"
#include "host_version.h"
#include "light_app_titlebar.hpp"
#include <fstream>
#include <iostream>
using namespace zbox;
namespace fs=std::filesystem;
void Require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
HWND CheckTitleBar(DWORD pid){
    struct WindowSearch{DWORD pid;HWND window{};} search{pid};
    EnumWindows([](HWND window,LPARAM value)->BOOL{
        auto& match=*reinterpret_cast<WindowSearch*>(value);
        DWORD owner{};
        GetWindowThreadProcessId(window,&owner);
        if(owner!=match.pid||!IsWindowVisible(window)||!GetDlgItem(window,0xE100))return TRUE;
        match.window=window;
        return FALSE;
    },reinterpret_cast<LPARAM>(&search));
    Require(search.window!=nullptr,"Web light app title bar");
    Require((GetWindowLongPtrW(search.window,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_APPWINDOW))==WS_EX_TOOLWINDOW,
        "Web light app has no taskbar button");
    const int barHeight=Scale(search.window,ui::LightAppTitleBar::Height);
    for(int id=0xE100;id<=0xE103;++id){
        RECT bounds{};
        Require(GetWindowRect(GetDlgItem(search.window,id),&bounds)!=FALSE,"title bar button");
        MapWindowPoints(HWND_DESKTOP,search.window,reinterpret_cast<POINT*>(&bounds),2);
        Require(std::abs(bounds.top+bounds.bottom-barHeight)<=1,"settings and caption buttons share the title bar center");
    }
    return search.window;
}
// Optional paths exercise the exact archive shipped from the authoring host.
void OfflineSession(const fs::path& root,const fs::path& file){
    const HostCompatibility host{ZBOX_HOST_VERSION,"windows-x86_64",1};
    const auto data=root/L"data";
    auto package=PreparePluginPackage(file,root/L"staging",host,PackageSource::LocalImport);
    const auto& app=package.Manifest();
    Require(app.schemaVersion==3&&app.runtime=="web","expected an offline Web package");
    const auto installed=PluginInstaller::Install(package,data,host,InstallIntent::InstallEnabled);
    Require(installed.sha256==PluginArchiveSha256(file),"unchanged package");
    std::string grants;
    for(const auto& key:installed.grants){
        Require(key!="file.export","export requires an explicit grant");
        if(!grants.empty())grants+=',';
        grants+=key;
    }
    InstalledNativeSupervisor supervisor(data,host);
    auto pid=supervisor.Start(app.id,{{"dataRoot",Utf8(data.wstring())},{"language","zh-CN"},{"theme","light"},
        {"closeReminder","true"},{"skin","classic"},{"localWebGrants",grants}});
    Require(supervisor.Call(app.id,"open",{},false,30000).result.ok,"offline WebView2 open");
    CheckTitleBar(pid);
    if(app.id=="test.route-probe"){
        auto reply=supervisor.Call(app.id,"roundtrip",{{"text","跨平台草稿😀"}}).result;
        Require(reply.ok&&reply.values.at("text")=="跨平台草稿😀","WebView2 SDK round trip after a route change");
        std::ifstream saved(data/L"business"/Wide(app.id)/L"web-storage"/L"drafts"/L"current.txt",std::ios::binary);
        Require(std::string(std::istreambuf_iterator<char>(saved),{})=="跨平台草稿😀","UTF-8 file persisted on disk");
    }
    Require(supervisor.Call(app.id,"open").result.ok&&supervisor.Pid(app.id)==pid,"reuse session");
    Require(PluginInstaller::Read(data,app.id)->opened,"mark working checkpoint only after successful open");
    supervisor.BeginPrepareClose(app.id);
    Require(supervisor.WaitPrepareClose(app.id)==ClosePreparation::Allowed,"close clean session");
    Require(!supervisor.Disable(app.id).state.enabled,"disable");
    PluginInstaller::Uninstall(data,app.id);
    std::cout<<"PASS "<<app.id<<" sha256="<<installed.sha256<<std::endl;
}
int wmain(int argc,wchar_t** argv){try{
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto root=fs::temp_directory_path()/(L"zbox-web-session-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));fs::create_directories(root/L"data");fs::create_directories(root/L"staging");
    if(argc>1){
        for(int i=1;i<argc;++i)OfflineSession(root,fs::absolute(argv[i]));
        fs::remove_all(root);
        return 0;
    }
    for(const auto* id:{"official.json","official.sql","official.diff","official.image-workbench","official.wechat-editor","official.calendar","official.translator",
                        "official.timestamp","official.network-assistant","official.hot-news","official.prompt-library","official.computer-info"}){
    HostCompatibility host{ZBOX_HOST_VERSION,"windows-x86_64",1};auto package=PreparePluginPackage(ExeDirectory()/L"Bundled"/(Wide(id)+L".zbox"),root/L"staging",host,PackageSource::Bundled);
    auto installed=PluginInstaller::Install(package,root/L"data",host,InstallIntent::Install);Require(!installed.enabled,"install must remain disabled");
    bool denied=false;try{InstalledNativeSession::Start(root/L"data",id,host);}catch(const InstallError& e){denied=e.code=="disabled";}Require(denied,"disabled launch denied");
    PluginInstaller::SetEnabled(root/L"data",id,true);
    if(std::string_view(id)=="official.wechat-editor"){
        auto business=root/L"data/business"/Wide(id);fs::create_directories(business);fs::create_directories(root/L"articles");std::ofstream(business/L"archive-location.txt",std::ios::binary)<<Utf8((root/L"articles").wstring());
    }
    InstalledNativeSupervisor supervisor(root/L"data",host);
    const auto launch=std::chrono::steady_clock::now();
    auto pid=supervisor.Start(id,{{"language","en"},{"skin","minimal"},{"theme","dark"},{"jsonIndent","4"},{"dataRoot",Utf8((root/L"data").wstring())},{"closeReminder",std::string_view(id)=="official.wechat-editor"?"false":"true"}});
    const auto opening=std::chrono::steady_clock::now();
    Require(supervisor.Call(id,"open",{},false,30000).result.ok,"real WebView2 open");
    const auto ready=std::chrono::steady_clock::now();
    std::cout<<id<<" start="<<std::chrono::duration_cast<std::chrono::milliseconds>(opening-launch).count()
        <<" ms open="<<std::chrono::duration_cast<std::chrono::milliseconds>(ready-opening).count()<<" ms"<<std::endl;
    auto window=CheckTitleBar(pid);
    SendMessageW(GetDlgItem(window,0xE101),BM_CLICK,0,0);
    Require(IsIconic(window),"Web light app minimizes");
    Require(pid!=0&&supervisor.Call(id,"open").result.ok&&supervisor.Contains(id),"repeat open reuses registered session");
    Require(IsWindowVisible(window)&&!IsIconic(window),"reopening restores the minimized Web light app");
    supervisor.UpdateContext(id,{{"language","zh-CN"},{"skin","clear-sky"},{"theme","light"},{"jsonIndent","2"},{"dataRoot",Utf8((root/L"data").wstring())},{"closeReminder",std::string_view(id)=="official.wechat-editor"?"false":"true"}});
    supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Allowed,"empty Web app closes without reminder");
    auto result=supervisor.Disable(id);Require(!result.state.enabled,"disable persists");
    fs::create_directories(root/L"data/business"/Wide(id));std::ofstream(root/L"data/business"/Wide(id)/L"sentinel.txt")<<"test";
    PluginInstaller::Uninstall(root/L"data",id);Require(fs::exists(root/L"data/business"/Wide(id)/L"sentinel.txt"),"uninstall retains business data");
    }
    std::cout<<"PASS Web payload admission, disabled launch, real open, reuse, context, close, disable and uninstall retention\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
