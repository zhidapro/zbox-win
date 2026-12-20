#include "../src/switch_core.hpp"
#include <windows.h>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <system_error>

using namespace zbox::appswitch;
void Require(bool value,std::source_location where=std::source_location::current()){
    if(!value)throw std::runtime_error("switch core check failed on line "+std::to_string(where.line()));
}
struct Fake final:Platform {
    Target target{ResolveStatus::Ready,L"C:\\Fixture\\app.exe",L"canonical",L"app.exe"};Discovery discovery{true,false,{}};bool launch=true,restore=true,foreground=true,cancelled=false,cancelAfterRestore=false,cancelAfterDiscovery=false;int resolved=0,discovered=0,launched=0,restored=0,activated=0;std::uintptr_t selected=0;
    bool Cancelled()const override{return cancelled;}
    Target Resolve(const std::wstring&)override{++resolved;return target;}
    Discovery Discover(const Target&)override{++discovered;if(cancelAfterDiscovery)cancelled=true;return discovery;}
    bool Launch(const Target&)override{++launched;return launch;}
    bool Restore(const Window& w)override{++restored;selected=w.handle;if(cancelAfterRestore)cancelled=true;return restore;}
    std::vector<Window> candidates;
    bool RequestForeground(const std::vector<Window>& windows)override{++activated;candidates=windows;selected=windows.front().handle;return foreground;}
};
void TestMultiMonitor(){
    const Frame primary{0,0,1920,1080},secondary{-1440,-420,0,480},third{1920,0,3200,980};
    const Layer recent{{1,10},{-1100,-300,-200,300},true};
    const Layer other{{2,10},{80,40,980,640},true};
    const Layer lower{{3,10},{120,60,1020,660},true};
    const Layer same{{4,10},{-1120,-280,-220,320},true};
    const Layer cover{{5,20},primary,false},left{{6,20},secondary,false};
    const std::vector<Frame> screens{primary,secondary};
    // Recent is visible on the left. The first sibling on the right is covered.
    auto raised=CoveredSiblings(1,screens,{recent,left,same,cover,other,lower});
    Require(raised.size()==1&&raised[0].handle==2);
    raised=CoveredSiblings(2,screens,{other,left,recent});
    Require(raised.size()==1&&raised[0].handle==1);
    Require(CoveredSiblings(1,screens,{recent,other,cover,lower}).empty());
    Require(CoveredSiblings(1,{secondary},{recent,cover,other}).empty());
    Require(CoveredSiblings(1,screens,{cover,other}).empty());
    auto minimized=other;minimized.window.minimized=true;
    auto hiddenCover=cover;hiddenCover.window.minimized=true;
    Require(CoveredSiblings(1,screens,{recent,cover,minimized}).empty());
    Require(CoveredSiblings(1,screens,{recent,hiddenCover,other}).empty());
    const Layer spanning{{7,10},{-100,70,700,470},true};
    Require(CoveredSiblings(1,screens,{recent,left,spanning}).empty());
    raised=CoveredSiblings(1,screens,{recent,cover,spanning});
    Require(raised.size()==1&&raised[0].handle==7);
    const Layer right{{8,20},third,false},thirdWindow{{9,10},{2000,100,2600,400},true};
    raised=CoveredSiblings(1,{primary,secondary,third},{recent,cover,right,other,lower,thirdWindow});
    Require(raised.size()==2&&raised[0].handle==2&&raised[1].handle==9);
}
int main(){try{
    TestMultiMonitor();
    std::cout<<"PASS synthetic single, dual and triple monitor coverage and spanning windows\n";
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
    f.foreground=true;Require(Activate(f,L"x")==Outcome::ActivationRequested&&f.selected==123&&f.candidates.size()==2&&f.candidates.back().handle==456);
    const int restored=f.restored;f.discovery={true,true,{{456,7,false}}};Require(Activate(f,L"x")==Outcome::ActivationRequested&&f.restored==restored&&f.selected==456);
    WindowsPlatform native;Require(native.Resolve(L"relative.exe").status==ResolveStatus::Invalid);Require(native.Resolve(L"C:\\folder\\test.txt").status==ResolveStatus::Invalid);Require(native.Resolve(std::wstring(L"C:\\x\0.exe",9)).status==ResolveStatus::Invalid);
    wchar_t directory[MAX_PATH]{};Require(GetTempPathW(MAX_PATH,directory)>0);const auto file=std::wstring(directory)+L"zbox-switch-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".exe";
    Require(native.Resolve(file).status==ResolveStatus::Missing);HANDLE handle=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);Require(handle!=INVALID_HANDLE_VALUE);CloseHandle(handle);
    const auto target=native.Resolve(file);auto aliasPath=file+L"-alias.exe";
    if(!CreateHardLinkW(aliasPath.c_str(),file.c_str(),nullptr)){
        const auto error=GetLastError();
        DeleteFileW(file.c_str());
        throw std::system_error(static_cast<int>(error),std::system_category(),"CreateHardLinkW");
    }
    const auto aliasTarget=native.Resolve(aliasPath);const bool removedAlias=DeleteFileW(aliasPath.c_str())!=FALSE;const bool removed=DeleteFileW(file.c_str())!=FALSE;Require(removed&&removedAlias&&target.status==ResolveStatus::Ready&&!target.identity.empty()&&aliasTarget.identity==target.identity);
    std::cout<<"PASS decision branches and isolated real executable path resolution; no launch or window activation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
