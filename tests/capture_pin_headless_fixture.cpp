#include "../src/plugin_session.hpp"
#include <filesystem>
#include <iostream>

using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 2;
    try{
        fs::path bundle=fs::absolute(argv[1]),root=fs::absolute(argv[2]);
        Require(!fs::exists(root),"fixture root already exists");
        fs::create_directories(root/L"data");fs::create_directory(root/L"staging");
        HostCompatibility host{"0.1.0","windows-x86_64",1};
        auto package=PreparePluginPackage(bundle,root/L"staging",host,PackageSource::Bundled);
        auto state=PluginInstaller::Install(package,root/L"data",host,InstallIntent::Install);
        Require(!state.enabled,"fresh app must be disabled");
        PluginInstaller::SetEnabled(root/L"data","official.capture-pin",true);
        Require(!PluginInstaller::Read(root/L"data","official.pin"),"pin must be absent");
        InstalledNativeSupervisor runtime(root/L"data",host);
        auto pid=runtime.Start("official.capture-pin",{{"language","en"}});
        Require(pid!=0,"capture-pin did not start");
        bool duplicate=false;try{runtime.Start("official.capture-pin");}catch(const ControlChannelError& e){duplicate=e.code=="already_running";}
        Require(duplicate,"duplicate session accepted");
        auto invalid=runtime.Call("official.capture-pin","capture",{{"mode","invalid"}},false,5000);
        Require(!invalid.result.ok,"invalid mode accepted");
        invalid=runtime.Call("official.capture-pin","capture",{{"mode","invalid"}},false,5000);
        Require(!invalid.result.ok,"repeat invalid mode accepted");
        runtime.BeginPrepareClose("official.capture-pin");
        Require(runtime.WaitPrepareClose("official.capture-pin",5000)==ClosePreparation::Allowed,"idle close denied");
        auto exit=runtime.Stop("official.capture-pin",5000);
        Require(!exit.forced,"child was forcibly stopped");
        auto disabled=PluginInstaller::SetEnabled(root/L"data","official.capture-pin",false);
        Require(!disabled.enabled,"lease not released on stop");
        PluginInstaller::SetEnabled(root/L"data","official.capture-pin",true);
        auto second=InstalledNativeSession::Start(root/L"data","official.capture-pin",host,{{"language","en"}});
        second->BeginPrepareClose();
        Require(second->WaitPrepareClose(5000)==ClosePreparation::Allowed,"EOF close not prepared");
        auto eof=second->CloseControl(5000);
        Require(!eof.forced,"EOF required forced termination");
        second.reset();disabled=PluginInstaller::SetEnabled(root/L"data","official.capture-pin",false);
        Require(!disabled.enabled,"lease not released after EOF");
        Require(!PluginInstaller::Read(root/L"data","official.pin"),"pin unexpectedly installed");
        std::cout<<"PASS absent pin, duplicate start, repeat invalid mode, idle prepare/stop, EOF, lease release\n";
        std::cout<<"NOT TESTED selection, cancellation, floating windows or GUI\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
