#include "../src/switch_core.hpp"
#include <windows.h>
#include <iostream>
#include <stdexcept>

using namespace zbox::appswitch;
void Require(bool value){if(!value)throw std::runtime_error("switch core check failed");}
struct Fake final:Platform {
    Target target{ResolveStatus::Ready,L"C:\\Fixture\\app.exe",L"canonical",L"app.exe"};Discovery discovery{true,false,{}};bool launch=true,restore=true,foreground=true,cancelled=false,cancelAfterRestore=false,cancelAfterDiscovery=false;int resolved=0,discovered=0,launched=0,restored=0,activated=0;std::uintptr_t selected=0;
    bool Cancelled()const override{return cancelled;}
    Target Resolve(const std::wstring&)override{++resolved;return target;}
    Discovery Discover(const Target&)override{++discovered;if(cancelAfterDiscovery)cancelled=true;return discovery;}
    bool Launch(const Target&)override{++launched;return launch;}
    bool Restore(const Window& w)override{++restored;selected=w.handle;if(cancelAfterRestore)cancelled=true;return restore;}
    bool RequestForeground(const Window& w)override{++activated;selected=w.handle;return foreground;}
};
int main(){try{
    Fake f;f.target.status=ResolveStatus::Invalid;Require(Activate(f,L"bad")==Outcome::InvalidPath&&f.discovered==0&&f.launched==0);
    Require(CouldBeTargetImage(L"APP.EXE",f.target)&&!CouldBeTargetImage(L"unrelated.exe",f.target));auto alias=f.target;alias.executable=L"C:\\Fixture\\shortcut.exe";Require(CouldBeTargetImage(L"shortcut.exe",alias)&&CouldBeTargetImage(L"app.exe",alias));
    f.cancelled=true;Require(Activate(f,L"cancel")==Outcome::Cancelled&&f.resolved==1);f.cancelled=false;
    f.target.status=ResolveStatus::Missing;Require(Activate(f,L"missing")==Outcome::Missing&&f.discovered==0);
    f.target.status=ResolveStatus::Denied;Require(Activate(f,L"denied")==Outcome::AccessDenied&&f.launched==0);
    f.target.status=ResolveStatus::Ready;f.discovery.ok=false;Require(Activate(f,L"x")==Outcome::DiscoveryFailed&&f.launched==0);
    f.discovery={true,false,{}};f.cancelAfterDiscovery=true;Require(Activate(f,L"x")==Outcome::Cancelled&&f.launched==0);f.cancelAfterDiscovery=false;f.cancelled=false;
    f.discovery={true,true,{}};Require(Activate(f,L"x")==Outcome::RunningNoWindow&&f.launched==0);
    f.discovery={true,false,{},true};Require(Activate(f,L"x")==Outcome::DiscoveryUncertain&&f.launched==0);
    f.discovery={true,false,{}};f.launch=false;Require(Activate(f,L"x")==Outcome::LaunchFailed&&f.launched==1);f.launch=true;Require(Activate(f,L"x")==Outcome::Launched&&f.launched==2);
    f.discovery={true,true,{{123,7,true},{456,7,false}}};f.restore=false;Require(Activate(f,L"x")==Outcome::RestoreFailed&&f.activated==0);
    f.restore=true;f.cancelAfterRestore=true;Require(Activate(f,L"x")==Outcome::Cancelled&&f.activated==0);f.cancelAfterRestore=false;f.cancelled=false;
    f.restore=true;f.foreground=false;Require(Activate(f,L"x")==Outcome::ActivationRestricted&&f.selected==123);
    f.foreground=true;Require(Activate(f,L"x")==Outcome::ActivationRequested&&f.selected==123);
    const int restored=f.restored;f.discovery={true,true,{{456,7,false}}};Require(Activate(f,L"x")==Outcome::ActivationRequested&&f.restored==restored&&f.selected==456);
    WindowsPlatform native;Require(native.Resolve(L"relative.exe").status==ResolveStatus::Invalid);Require(native.Resolve(L"C:\\folder\\test.txt").status==ResolveStatus::Invalid);Require(native.Resolve(std::wstring(L"C:\\x\0.exe",9)).status==ResolveStatus::Invalid);
    wchar_t directory[MAX_PATH]{};Require(GetTempPathW(MAX_PATH,directory)>0);const auto file=std::wstring(directory)+L"zbox-switch-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".exe";
    Require(native.Resolve(file).status==ResolveStatus::Missing);HANDLE handle=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);Require(handle!=INVALID_HANDLE_VALUE);CloseHandle(handle);
    const auto target=native.Resolve(file);auto aliasPath=file+L"-alias.exe";Require(CreateHardLinkW(aliasPath.c_str(),file.c_str(),nullptr)!=FALSE);const auto aliasTarget=native.Resolve(aliasPath);const bool removedAlias=DeleteFileW(aliasPath.c_str())!=FALSE;const bool removed=DeleteFileW(file.c_str())!=FALSE;Require(removed&&removedAlias&&target.status==ResolveStatus::Ready&&!target.identity.empty()&&aliasTarget.identity==target.identity);
    std::cout<<"PASS decision branches and isolated real executable path resolution; no launch or window activation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
