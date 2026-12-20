// Isolated protocol fixture. Real mode only accepts the adjacent owned test EXE.
#include "../src/native_endpoint.hpp"
#include "../src/ipc.hpp"
#include "../src/switch_core.hpp"
#include <iostream>

using namespace zbox;
using namespace zbox::appswitch;

namespace {
constexpr UINT Request=WM_APP+1, ParentClosed=WM_APP+2;
std::unique_ptr<NativeEndpoint> endpoint;
bool enabled=false,realMode=false,throwFixture=false,validateOnly=false,crashFixture=false;

PluginManifest Manifest(){
    PluginManifest m;m.id="example.switch-fixture";m.runtime="native";m.version="1.0.0";
    m.actions={{"open","Settings entry only",{},{},true,false},{"activate","Activate",{{"path",{"",true}}},{{"status",""}},false,false}};
    return m;
}
class FakePlatform final : public Platform {
    std::wstring scenario_;
public:
    explicit FakePlatform(std::wstring scenario):scenario_(std::move(scenario)){}
    bool Cancelled()const override{return scenario_==L"cancel";}
    Target Resolve(const std::wstring&) override{
        if(scenario_==L"missing")return {ResolveStatus::Missing,{},{},{}};
        if(scenario_==L"denied")return {ResolveStatus::Denied,{},{},{}};
        return {ResolveStatus::Ready,L"fixture.exe",L"fixture",L"fixture.exe"};
    }
    Discovery Discover(const Target&) override{return {scenario_!=L"discovery-fail",false,{},false};}
    bool Launch(const Target&) override{return scenario_!=L"launch-fail";}
    bool Restore(const Window&) override{return false;}
    bool RequestForeground(const std::vector<Window>&) override{return false;}
};
const char* Status(Outcome outcome){
    switch(outcome){
    case Outcome::Cancelled:return "cancelled";case Outcome::InvalidPath:return "invalid_path";
    case Outcome::Missing:return "missing";case Outcome::AccessDenied:return "access_denied";
    case Outcome::DiscoveryFailed:return "discovery_failed";case Outcome::DiscoveryUncertain:return "discovery_uncertain";
    case Outcome::LaunchFailed:return "launch_failed";case Outcome::Launched:return "launched";
    case Outcome::RunningNoWindow:return "running_no_window";case Outcome::RestoreFailed:return "restore_failed";
    case Outcome::ActivationRestricted:return "activation_restricted";case Outcome::ActivationRequested:return "activation_requested";
    }
    return "unknown";
}
LRESULT CALLBACK Controller(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==Request){auto request=endpoint->Take(lp);try{
        if(request->action=="context"){
            auto flag=[&](const char* key){auto it=request->values.find(key);return it!=request->values.end()&&it->second=="true";};
            enabled=flag("fixture.enabled");realMode=flag("fixture.real");throwFixture=flag("fixture.throw");validateOnly=flag("fixture.validate");crashFixture=flag("fixture.crash");return 0;
        }
        if(request->action=="prepareClose"){endpoint->PreparedClose(*request,true);return 0;}
        if(request->action=="stop"){if(endpoint->Reply(*request))DestroyWindow(hwnd);return 0;}
        if(request->action=="open"){endpoint->Reject(*request,"settings_entry_only","Open settings in the host.");return 0;}
        if(!enabled){endpoint->Reject(*request,"disabled","Fixture disabled.");return 0;}
        if(crashFixture)ExitProcess(37);
        if(throwFixture)throw std::runtime_error("synthetic exception");
        auto path=request->values.at("path");
        if(validateOnly){
            auto candidate=Wide(path);auto valid=ExeDirectory()/L"switch-owned-target.exe";auto absent=ExeDirectory()/L"missing-owned-target.exe";
            if(candidate.find(L'\0')!=std::wstring::npos||(candidate!=valid.wstring()&&candidate!=absent.wstring())){endpoint->Reject(*request,"invalid_path","Only owned fixture paths are allowed.");return 0;}
            WindowsPlatform platform;auto target=platform.Resolve(candidate);
            if(target.status==ResolveStatus::Ready)endpoint->Reply(*request,{{"status","valid"}});
            else endpoint->Reject(*request,target.status==ResolveStatus::Missing?"missing":target.status==ResolveStatus::Denied?"access_denied":"invalid_path","Owned fixture path unavailable.");
            return 0;
        }
        if(realMode){
            auto target=ExeDirectory()/L"switch-owned-target.exe";auto candidate=Wide(path);
            if(candidate.find(L'\0')!=std::wstring::npos||CompareStringOrdinal(candidate.c_str(),-1,target.c_str(),-1,TRUE)!=CSTR_EQUAL){endpoint->Reject(*request,"invalid_path","Only the owned fixture target is allowed.");return 0;}
            Handle pinned(CreateFileW(target.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));BY_HANDLE_FILE_INFORMATION info{};
            if(!pinned||!GetFileInformationByHandle(pinned.get(),&info)||info.nNumberOfLinks!=1||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))){endpoint->Reject(*request,"fixture_target_unavailable","Owned fixture target is unavailable.");return 0;}
            WindowsPlatform platform;auto result=Activate(platform,candidate);
            if(result==Outcome::Launched||result==Outcome::ActivationRequested)endpoint->Reply(*request,{{"status",Status(result)}});
            else endpoint->Reject(*request,Status(result),"Owned fixture action did not complete.");
            return 0;
        }
        if(path!="launch"&&path!="missing"&&path!="denied"&&path!="cancel"&&path!="discovery-fail"&&path!="launch-fail"){
            endpoint->Reject(*request,"invalid_path","Unknown synthetic target.");return 0;
        }
        FakePlatform platform(Wide(path));auto result=Activate(platform,Wide(path));
        if(result==Outcome::Launched)endpoint->Reply(*request,{{"status",Status(result)}});
        else endpoint->Reject(*request,Status(result),"Synthetic action did not complete.");
    }catch(const std::exception&){endpoint->Reject(*request,"fixture_failure","Synthetic fixture failed.");}return 0;}
    if(msg==ParentClosed){DestroyWindow(hwnd);return 0;}
    if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void Require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
void RawValidation(const std::wstring& executable){
    auto name=RandomPipeName();auto pipe=CreateServerPipe(name);
    auto command=L"\""+executable+L"\" --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};
    Check(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child),"create raw fixture");
    Handle process(child.hProcess),thread(child.hThread);
    struct Cleanup {HANDLE process;~Cleanup(){if(WaitForSingleObject(process,0)==WAIT_TIMEOUT){TerminateProcess(process,71);WaitForSingleObject(process,3000);}}} cleanup{process.get()};
    AcceptPipe(pipe.get(),child.dwProcessId);ControlMessageDecoder decoder;
    auto receive=[&](){char bytes[8192]{};auto count=ControlTransfer(pipe.get(),bytes,sizeof(bytes),false,GetTickCount64()+5000,nullptr);auto messages=decoder.Append({bytes,count});Require(messages.size()==1,"raw reply count");return messages.front();};
    Require(receive().action=="ready","raw ready");
    SendControl(pipe.get(),{1,"pre","activate",{{"path","launch"}}},GetTickCount64()+5000,nullptr);
    auto response=receive();Require(response.id=="pre"&&response.action=="error"&&response.values.at("code")=="context_required","endpoint context validation");
    SendControl(pipe.get(),{1,"ctx","context",{{"fixture.enabled","true"}}},GetTickCount64()+5000,nullptr);
    SendControl(pipe.get(),{1,"missing","activate",{}},GetTickCount64()+5000,nullptr);
    response=receive();Require(response.id=="missing"&&response.action=="error"&&response.values.at("code")=="missing_argument","endpoint missing validation");
    SendControl(pipe.get(),{1,"extra","activate",{{"path","launch"},{"extra","x"}}},GetTickCount64()+5000,nullptr);
    response=receive();Require(response.id=="extra"&&response.action=="error"&&response.values.at("code")=="unknown_argument","endpoint extra validation");
    pipe.reset();Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0,"raw parent EOF");
}
int Child(){
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=Controller;cls.lpszClassName=L"zBox.SwitchFixture.Controller";
    Check(RegisterClassW(&cls)!=0,"register fixture controller");
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);Check(window!=nullptr,"create fixture controller");
    endpoint=std::make_unique<NativeEndpoint>(window,Request,ParentClosed,Manifest());int result=MessageLoop();endpoint.reset();return result;
}
}
int wmain(){try{
    if(NativeEndpoint::Requested())return Child();
    wchar_t path[32768]{};Require(GetModuleFileNameW(nullptr,path,32768)>0,"fixture path");
    RawValidation(path);
    WindowsPlatform actual;auto owned=(ExeDirectory()/L"switch-owned-target.exe").wstring();
    Require(actual.Resolve(owned).status==ResolveStatus::Ready,"owned target resolve");
    Require(actual.Resolve(L"relative.exe").status==ResolveStatus::Invalid,"relative target resolve");
    Require(actual.Resolve((ExeDirectory()/L"missing-owned-target.exe").wstring()).status==ResolveStatus::Missing,"missing target resolve");
    auto manifest=Manifest();
    auto session=NativeSession::Start(manifest,path,{{"fixture.enabled","false"}});
    auto open=session->Call("open").result;Require(!open.ok&&open.code=="settings_entry_only","open incorrectly executed business");
    auto disabled=session->Call("activate",{{"path","launch"}}).result;Require(!disabled.ok&&disabled.code=="disabled","disabled action");
    session->UpdateContext({{"fixture.enabled","true"}});
    bool rejected=false;try{session->Call("activate",{});}catch(const ManifestError&){rejected=true;}Require(rejected,"missing path accepted");
    rejected=false;try{session->Call("activate",{{"path","launch"},{"extra","x"}});}catch(const ManifestError&){rejected=true;}Require(rejected,"extra parameter accepted");
    for(const auto& [pathValue,code]:std::map<std::string,std::string>{{"","invalid_path"},{"missing","missing"},{"denied","access_denied"},{"cancel","cancelled"},{"discovery-fail","discovery_failed"},{"launch-fail","launch_failed"}}){auto result=session->Call("activate",{{"path",pathValue}}).result;Require(!result.ok&&result.code==code,"failure mapping");}
    auto success=session->Call("activate",{{"path","launch"}}).result;Require(success.ok&&success.values.at("status")=="launched","synthetic success");
    session->UpdateContext({{"fixture.enabled","true"},{"fixture.throw","true"}});
    auto exception=session->Call("activate",{{"path","launch"}}).result;Require(!exception.ok&&exception.code=="fixture_failure","exception mapping");
    session->UpdateContext({{"fixture.enabled","true"},{"fixture.validate","true"}});
    auto valid=session->Call("activate",{{"path",Utf8(owned)}}).result;Require(valid.ok&&valid.values.at("status")=="valid","owned executable protocol validation");
    auto missing=session->Call("activate",{{"path",Utf8((ExeDirectory()/L"missing-owned-target.exe").wstring())}}).result;Require(!missing.ok&&missing.code=="missing","missing executable protocol validation");
    session->UpdateContext({{"fixture.enabled","true"},{"fixture.real","true"}});
    for(const auto& bad:std::vector<std::string>{"", "launch", "C:\\Windows\\System32\\notepad.exe",std::string("test\0.exe",9)}){
        auto result=session->Call("activate",{{"path",bad}}).result;Require(!result.ok&&result.code=="invalid_path","real fixture target guard");
    }
    HANDLE duplicate=nullptr;Check(DuplicateHandle(GetCurrentProcess(),session->Process(),GetCurrentProcess(),&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS),"duplicate child process");Handle process(duplicate);
    auto exit=session->CloseControl(3000);Require(!exit.forced&&WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0,"parent EOF did not stop child");
    auto stopped=NativeSession::Start(manifest,path,{{"fixture.enabled","true"}});Require(!stopped->Stop().forced,"stop forced");
    auto crashing=NativeSession::Start(manifest,path,{{"fixture.enabled","true"},{"fixture.crash","true"}});HANDLE crashedHandle=nullptr;
    Check(DuplicateHandle(GetCurrentProcess(),crashing->Process(),GetCurrentProcess(),&crashedHandle,0,FALSE,DUPLICATE_SAME_ACCESS),"duplicate crashed child");Handle crashed(crashedHandle);
    bool fault=false;try{(void)crashing->Call("activate",{{"path","launch"}},false,3000);}catch(const ControlChannelError&){fault=true;}
    Require(fault&&!crashing->Failure().empty(),"child crash not reported as fault");Require(WaitForSingleObject(crashed.get(),3000)==WAIT_OBJECT_0,"crashed child still alive");
    auto recovered=crashing->EndFaulted(3000);Require(!recovered.forced&&recovered.exitCode==37,"crash cleanup/exit code");crashing.reset();
    auto restarted=NativeSession::Start(manifest,path,{{"fixture.enabled","true"}});Require(restarted->Call("activate",{{"path","launch"}}).result.ok,"restart after fault");Require(!restarted->Stop().forced,"restart stop forced");
    std::cout<<"PASS endpoint validation, owned executable validation, failures, crash cleanup, restart, stop and parent EOF\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
