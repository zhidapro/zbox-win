#include "plugin_session.hpp"
#include "plugin_updates.hpp"
#include "recovery_controller.hpp"
#include "miniz.h"
#include "link_fixtures.hpp"
#include <barrier>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
const HostCompatibility host{"0.1.0","windows-x86_64",1};
const std::string id="example.session";
void Require(bool ok,const char* what="assertion failed"){if(!ok)throw std::runtime_error(what);}
std::string Read(const fs::path& path){std::ifstream in(path,std::ios::binary);Require(bool(in));return {std::istreambuf_iterator<char>(in),{}};}
void Write(const fs::path& path,const std::string& text){std::ofstream out(path,std::ios::binary);out.write(text.data(),text.size());Require(bool(out));}
void Put(std::string& s,size_t at,uint32_t v,size_t count){for(size_t i=0;i<count;++i)s.at(at+i)=static_cast<char>((v>>(8*i))&255);}
std::string Zip(const std::vector<std::pair<std::string,std::string>>& files){
    std::string data,central;
    for(const auto& [name,bytes]:files){auto crc=static_cast<uint32_t>(mz_crc32(0,reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size()));auto offset=data.size();std::string local(30,'\0');Put(local,0,0x04034b50,4);Put(local,4,20,2);Put(local,14,crc,4);Put(local,18,static_cast<uint32_t>(bytes.size()),4);Put(local,22,static_cast<uint32_t>(bytes.size()),4);Put(local,26,static_cast<uint32_t>(name.size()),2);data+=local+name+bytes;
        std::string header(46,'\0');Put(header,0,0x02014b50,4);Put(header,4,0x0314,2);Put(header,6,20,2);Put(header,16,crc,4);Put(header,20,static_cast<uint32_t>(bytes.size()),4);Put(header,24,static_cast<uint32_t>(bytes.size()),4);Put(header,28,static_cast<uint32_t>(name.size()),2);Put(header,42,static_cast<uint32_t>(offset),4);central+=header+name;}
    std::string end(22,'\0');Put(end,0,0x06054b50,4);Put(end,8,static_cast<uint32_t>(files.size()),2);Put(end,10,static_cast<uint32_t>(files.size()),2);Put(end,12,static_cast<uint32_t>(central.size()),4);Put(end,16,static_cast<uint32_t>(data.size()),4);return data+central+end;
}
std::string Manifest(const std::string& version,const std::string& app=id){return "{\"schemaVersion\":1,\"id\":\""+app+"\",\"name\":\"session fixture\",\"version\":\""+version+"\",\"hostProtocol\":1,\"platforms\":[\"windows-x86_64\"],\"runtime\":\"native\",\"entry\":\"bin/tool.exe\",\"capabilities\":[]}";}
template<class F>void Reject(const char* code,F work){try{work();}catch(const InstallError& e){Require(e.code==code,(std::string(code)+" expected; "+e.code).c_str());return;}throw std::runtime_error(std::string("expected ")+code);}
template<class F>void ChannelReject(const char* code,F work){try{work();}catch(const ControlChannelError& e){Require(e.code==code,(std::string(code)+" expected; "+e.code).c_str());return;}throw std::runtime_error(std::string("expected ")+code);}
struct Fixture {
    fs::path root,data,staging;std::string peer;bool preparesClose=false;
    explicit Fixture(const fs::path& executable):peer(Read(executable)) {
        static unsigned number=0;root=fs::temp_directory_path()/(L"zbox-session-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++number));
        Require(fs::create_directory(root));data=root/L"data";staging=root/L"staging";fs::create_directory(data);fs::create_directory(staging);fs::create_directories(data/L"business"/id);Write(data/L"business"/id/L"sentinel","user data");
    }
    ~Fixture(){try{fs::remove_all(root);}catch(...){std::cerr<<"test directory retained: "<<root<<'\n';}}
    fs::path Record(const std::string& app=id)const{return data/L"plugins"/app/L"record.json";}
    fs::path Current()const{return data/L"plugins"/id/L"current";}
    PreparedPlugin Prepare(const std::string& version="1.0.0",const std::string& app=id){auto archive=root/L"input.zhplugin";auto manifest=Manifest(version,app);if(preparesClose)manifest.insert(1,"\"preparesClose\":true,");Write(archive,Zip({{"manifest.json",manifest},{"bin/tool.exe",peer}}));return PreparePluginPackage(archive,staging,host,PackageSource::LocalImport);}
    void Enable(const std::string& app=id){PluginInstaller::SetEnabled(data,app,true);}
    void Install(bool enabled=true,const std::string& app=id){auto p=Prepare("1.0.0",app);PluginInstaller::Install(p,data,host,InstallIntent::Install);if(enabled)Enable(app);}
    std::unique_ptr<InstalledNativeSession> Start(const std::string& app=id){return InstalledNativeSession::Start(data,app,host,{{"language","zh-CN"}});}
    void Intact(){Require(Read(data/L"business"/id/L"sentinel")=="user data");}
};
struct OwnedProcess{Handle process;~OwnedProcess(){if(process&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT){TerminateProcess(process.get(),73);WaitForSingleObject(process.get(),3000);}}};
DWORD Handles(){DWORD count=0;Check(GetProcessHandleCount(GetCurrentProcess(),&count),"handles");return count;}
bool confirmRecovery=false;
BOOL CALLBACK RecoveryButton(HWND window,LPARAM){wchar_t name[100]{};GetClassNameW(window,name,100);if(std::wstring(name)==ui::RecoveryWindowClass){PostMessageW(window,WM_COMMAND,MAKEWPARAM(confirmRecovery?IDOK:IDCANCEL,BN_CLICKED),0);return FALSE;}return TRUE;}
void CALLBACK RecoveryTimer(HWND,UINT,UINT_PTR,DWORD){EnumThreadWindows(GetCurrentThreadId(),RecoveryButton,0);}
}
int wmain(int argc,wchar_t** argv){
    std::cout<<std::unitbuf;
    if(argc==4&&std::wstring(argv[1])==L"--hold"){
        try{auto session=InstalledNativeSession::Start(argv[2],id,host,{{"language","zh-CN"}});Write(argv[3],std::to_string(session->Pid()));Sleep(INFINITE);}catch(...){return 2;}
    }
    if(argc!=3)return 2;int passed=0,failed=0;
    auto test=[&](const char* name,auto action){std::cout<<"RUN "<<name<<'\n';try{Fixture f(argv[1]);action(f);f.Intact();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
    test("absent installation cannot launch",[](Fixture& f){Reject("not_installed",[&]{f.Start();});});
    test("bundled update replaces a running close-protected peer once",[](Fixture& f){
        f.preparesClose=true;
        f.Prepare();
        auto archive=f.root/L"input.zhplugin";
        auto old=PreparePluginPackage(archive,f.staging,host,PackageSource::Bundled);
        PluginInstaller::Install(old,f.data,host,InstallIntent::Install);f.Enable();
        InstalledNativeSupervisor supervisor(f.data,host);
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-deny"}});
        Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));
        int stops=0;
        auto update=[&]{return UpdateInstalledBundles(f.data,f.staging,host,{{id,archive}},[&](const auto& app){
            ++stops;supervisor.StopForBundledUpdate(app);
        }).front();};
        Require(update().status==BundledUpdateStatus::Current&&stops==0);
        f.Prepare("2.0.0");
        Require(update().status==BundledUpdateStatus::Updated&&stops==1);
        Require(WaitForSingleObject(process.get(),0)==WAIT_OBJECT_0&&PluginInstaller::Read(f.data,id)->enabled);
        supervisor.Start(id,{{"language","zh-CN"}});
        Require(supervisor.Call(id,"open").result.ok&&update().status==BundledUpdateStatus::Current&&stops==1);
    });
    test("ID-only delayed disable targets a replacement session reproduction",[](Fixture& f){
        f.Install();InstalledNativeSupervisor supervisor(f.data,host);supervisor.Start(id,{{"language","zh-CN"}});
        auto delayed=[&]{return supervisor.Disable(id);};supervisor.Stop(id);
        auto replacement=supervisor.Start(id,{{"language","zh-CN"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,replacement));
        Require(!delayed().state.enabled&&WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0);
    });
    test("natural peer exit holds lease until observed collection and preserves enabled",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto before=Read(f.Record());
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-exit"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));supervisor.BeginPrepareClose(id);ChannelReject("peer_eof",[&]{supervisor.WaitPrepareClose(id);});Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0);
        Reject("already_running",[&]{f.Start();});Require(Read(f.Record())==before&&supervisor.Contains(id));
        Require(supervisor.CollectExited(id)&&!supervisor.Contains(id)&&Read(f.Record())==before);ChannelReject("not_running",[&]{supervisor.CollectExited(id);});
        auto restarted=f.Start();restarted->BeginPrepareClose();Require(restarted->WaitPrepareClose()==ClosePreparation::Allowed);restarted->Stop();
    });
    test("natural EOF before process exit blocks immediate reuse but permits restart after collection",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto before=Read(f.Record());auto gate=f.root/L"natural-eof";
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-natural-gated"},{"test.eventGate",Utf8(gate.wstring())}});Handle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));Require(bool(process),"retain fixture peer");Require(supervisor.Call(id,"open").result.ok,"first open works");
        Write(fs::path(gate.wstring()+L".close"),"close");auto closed=fs::path(gate.wstring()+L".closed");auto deadline=GetTickCount64()+3000;while(!fs::exists(closed)&&GetTickCount64()<deadline)Sleep(1);Require(fs::exists(closed),"fixture closed pipe");
        std::optional<InstalledNativeSupervisor::RecoveryPrompt> prompt;deadline=GetTickCount64()+3000;while(!prompt&&GetTickCount64()<deadline){prompt=supervisor.PrepareRecovery(id);if(!prompt)Sleep(1);}Require(bool(prompt),"EOF fault recorded while peer remains alive");
        Require(WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT,"fixture peer still alive after EOF");Require(!supervisor.CollectExited(id)&&supervisor.Contains(id),"live peer remains registered");ChannelReject("peer_eof",[&]{supervisor.Call(id,"open");});Require(WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT&&Read(f.Record())==before,"rejected reuse keeps live peer and registration");
        std::cout<<"NATURAL_EOF pipe_closed=1 peer_alive=1 collect_exited=0 immediate_open=peer_eof registration_preserved=1\n";
        Write(fs::path(gate.wstring()+L".exit"),"exit");Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0,"fixture peer exits normally");
        ChannelReject("peer_exited_retry",[&]{supervisor.Call(id,"open");});Require(supervisor.Contains(id)&&Read(f.Record())==before,"faulted exited session remains for UI collection");Require(supervisor.CollectExited(id)&&!supervisor.Contains(id)&&Read(f.Record())==before,"UI collection preserves registration");
        auto replacement=supervisor.Start(id,{{"language","zh-CN"}});Require(replacement!=0&&replacement!=pid&&supervisor.Call(id,"open").result.ok,"explicit restart after exit works");supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Allowed,"replacement close consent");supervisor.Stop(id);
        std::cout<<"NATURAL_EOF peer_exited=1 collected=1 restart_open=success confirmed_stop=success registration_preserved=1\n";
    });
    test("abnormal peer exit keeps original failure instead of reporting a clean retry",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto before=Read(f.Record());
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-crash"}});Handle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));Require(bool(process),"retain crash peer");
        ChannelReject("peer_eof",[&]{supervisor.Call(id,"open");});Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0,"crashed peer exits");DWORD code{};Require(GetExitCodeProcess(process.get(),&code)&&code==37,"fixture crash exit code");
        ChannelReject("peer_eof",[&]{supervisor.Call(id,"open");});Require(supervisor.Contains(id)&&Read(f.Record())==before,"abnormal exit retains original failure and registration");Require(supervisor.CollectExited(id),"ordinary exited-session collection");
    });
    test("simultaneous retry and exit collection never repeats an action",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto before=Read(f.Record());auto gate=f.root/L"natural-race";
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-natural-gated"},{"test.eventGate",Utf8(gate.wstring())}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(bool(process),"retain race peer");Require(supervisor.Call(id,"open").result.ok,"initial action");
        Write(fs::path(gate.wstring()+L".close"),"close");auto closed=fs::path(gate.wstring()+L".closed");auto deadline=GetTickCount64()+3000;while(!fs::exists(closed)&&GetTickCount64()<deadline)Sleep(1);Require(fs::exists(closed),"race fixture closed pipe");
        std::optional<InstalledNativeSupervisor::RecoveryPrompt> prompt;deadline=GetTickCount64()+3000;while(!prompt&&GetTickCount64()<deadline){prompt=supervisor.PrepareRecovery(id);if(!prompt)Sleep(1);}Require(bool(prompt),"race fault recorded");Write(fs::path(gate.wstring()+L".exit"),"exit");Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0,"race peer exited");
        std::barrier ready(2);auto call=std::async(std::launch::async,[&]{ready.arrive_and_wait();try{supervisor.Call(id,"open");return std::string("unexpected_success");}catch(const ControlChannelError& e){return e.code;}});auto collect=std::async(std::launch::async,[&]{ready.arrive_and_wait();try{return supervisor.CollectExited(id)?std::string("collected"):std::string("unexpected_live");}catch(const ControlChannelError& e){return e.code;}});
        auto callResult=call.get(),collectResult=collect.get();Require((callResult=="peer_exited_retry"||callResult=="not_running"||callResult=="busy")&&(collectResult=="collected"||collectResult=="not_running"||collectResult=="busy"),"race returned unexpected result");if(supervisor.Contains(id))Require(supervisor.CollectExited(id),"UI collection after race");Require(!supervisor.Contains(id)&&Read(f.Record())==before,"race preserves registration and does not restart");
        supervisor.Start(id,{{"language","zh-CN"}});Require(supervisor.Call(id,"open").result.ok,"explicit retry after race");supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Allowed,"race replacement close consent");supervisor.Stop(id);
    });
    test("collecting a live healthy or faulted session never releases it",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto before=Read(f.Record());
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(!supervisor.CollectExited(id));ChannelReject("invalid_json",[&]{supervisor.Call(id,"open");});
        Require(!supervisor.CollectExited(id)&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT&&Read(f.Record())==before);Reject("already_running",[&]{f.Start();});auto prompt=supervisor.PrepareRecovery(id);Require(bool(prompt));supervisor.ConfirmEndAndDisable(*prompt);
    });
    test("faulted peer self-exit collection invalidates old confirmation",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto gate=f.root/L"exit.gate";
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json-exit-gated"},{"test.eventGate",Utf8(gate.wstring())}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));ChannelReject("invalid_json",[&]{supervisor.Call(id,"open");});auto prompt=supervisor.PrepareRecovery(id);Require(bool(prompt));
        Write(gate,"exit");Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0);Require(supervisor.CollectExited(id)&&PluginInstaller::Read(f.data,id)->enabled);
        auto replacement=supervisor.Start(id,{{"language","zh-CN"}});Handle fresh(OpenProcess(SYNCHRONIZE,FALSE,replacement));ChannelReject("stale_recovery",[&]{supervisor.ConfirmEndAndDisable(*prompt);});Require(WaitForSingleObject(fresh.get(),0)==WAIT_TIMEOUT);
        supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Allowed);supervisor.Stop(id);
    });
    test("native recovery controller Keep and explicit button reach correct runtime path",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));
        ChannelReject("invalid_json",[&]{supervisor.Call(id,"open");});auto before=Read(f.Record());
        confirmRecovery=false;auto timer=SetTimer(nullptr,0,30,RecoveryTimer);Require(timer!=0);auto kept=AskRecovery(supervisor,id,nullptr,L"合成轻应用");KillTimer(nullptr,timer);
        Require(!kept&&Read(f.Record())==before&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT);
        confirmRecovery=true;timer=SetTimer(nullptr,0,30,RecoveryTimer);Require(timer!=0);auto confirmation=AskRecovery(supervisor,id,nullptr,L"合成轻应用");KillTimer(nullptr,timer);Require(bool(confirmation));
        Handle lock(CreateFileW((f.data/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(lock));
        auto failed=std::async(std::launch::async,[&]{return CompleteRecovery(supervisor,*confirmation);}).get();Require(failed.status==RecoveryStatus::StateNotSaved&&failed.error=="installer_busy"&&WaitForSingleObject(process.get(),0)==WAIT_OBJECT_0&&Read(f.Record())==before);lock.reset();
        Require(!supervisor.CollectExited(id)&&supervisor.Contains(id));Reject("already_running",[&]{f.Start();});
        auto done=std::async(std::launch::async,[&]{return CompleteRecovery(supervisor,*confirmation);}).get();Require(done.status==RecoveryStatus::Disabled&&!supervisor.Contains(id));
        auto stale=CompleteRecovery(supervisor,*confirmation);Require(stale.status==RecoveryStatus::Failed&&stale.error=="stale_recovery");
    });
    test("fault recovery keeps ownership until explicit confirmation and preserves data",[](Fixture& f){
        f.preparesClose=true;f.Install();f.Install(true,"example.other");InstalledNativeSupervisor supervisor(f.data,host);
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));
        Require(!supervisor.PrepareRecovery(id));auto before=Read(f.Record());ChannelReject("invalid_json",[&]{supervisor.Call(id,"open");});
        auto prompt=supervisor.PrepareRecovery(id);Require(prompt&&prompt->Id()==id&&!prompt->Failure().empty());
        Require(Read(f.Record())==before&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT);Reject("already_running",[&]{f.Start();});
        supervisor.Start("example.other",{{"language","zh-CN"}});Require(supervisor.Call("example.other","open").result.ok);
        auto result=supervisor.ConfirmEndAndDisable(*prompt);Require(result.exit&&result.exit->forced&&!result.state.enabled&&!supervisor.Contains(id));
        Require(WaitForSingleObject(process.get(),0)==WAIT_OBJECT_0&&fs::exists(f.Current()/L"bin/tool.exe"));
        f.Enable();auto replacement=supervisor.Start(id,{{"language","zh-CN"}});Handle fresh(OpenProcess(SYNCHRONIZE,FALSE,replacement));
        ChannelReject("stale_recovery",[&]{supervisor.ConfirmEndAndDisable(*prompt);});Require(WaitForSingleObject(fresh.get(),0)==WAIT_TIMEOUT&&PluginInstaller::Read(f.data,id)->enabled);
        for(const auto& app:{id,std::string("example.other")}){supervisor.BeginPrepareClose(app);Require(supervisor.WaitPrepareClose(app)==ClosePreparation::Allowed);supervisor.Disable(app);}
    });
    test("fault recovery state commit failure retains same ticket for retry",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-silent"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));
        ChannelReject("timeout",[&]{supervisor.Call(id,"open",{},false,200);});auto prompt=supervisor.PrepareRecovery(id);Require(bool(prompt));auto before=Read(f.Record());
        Handle lock(CreateFileW((f.data/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(lock));
        Reject("installer_busy",[&]{supervisor.ConfirmEndAndDisable(*prompt);});Require(WaitForSingleObject(process.get(),0)==WAIT_OBJECT_0&&Read(f.Record())==before&&supervisor.Contains(id));lock.reset();
        Reject("already_running",[&]{f.Start();});Require(bool(supervisor.PrepareRecovery(id)));auto result=supervisor.ConfirmEndAndDisable(*prompt);Require(result.exit&&result.exit->forced&&!result.state.enabled);
        ChannelReject("stale_recovery",[&]{supervisor.ConfirmEndAndDisable(*prompt);});
    });
    test("normal denied and cancelled close never offer fault recovery",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-deny"}});
        supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Denied&&!supervisor.PrepareRecovery(id));
        supervisor.BeginPrepareClose(id);supervisor.CancelPrepareClose(id);Require(!supervisor.PrepareRecovery(id));
    });
    test("recovery prompt cannot target another supervisor with the same ID",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor first(f.data,host),other(f.data,host);first.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});
        ChannelReject("invalid_json",[&]{first.Call(id,"open");});auto prompt=first.PrepareRecovery(id);Require(bool(prompt));
        ChannelReject("stale_recovery",[&]{other.ConfirmEndAndDisable(*prompt);});Require(first.Contains(id));first.ConfirmEndAndDisable(*prompt);
    });
    test("30 fault recovery cycles release process handles and keep saved data",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);
        auto cycle=[&]{supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});ChannelReject("invalid_json",[&]{supervisor.Call(id,"open");});auto prompt=supervisor.PrepareRecovery(id);Require(bool(prompt));supervisor.ConfirmEndAndDisable(*prompt);f.Enable();};
        for(int i=0;i<3;++i)cycle();auto before=Handles();auto began=GetTickCount64();for(int i=0;i<30;++i){cycle();Require(Handles()==before,"recovery handle growth");f.Intact();}
        std::cout<<"RECOVERY_CYCLES count=30 handles_before="<<before<<" handles_after="<<Handles()<<" elapsed_ms="<<GetTickCount64()-began<<'\n';
    });
    test("local owner unwinding after denial still destroys process reproduction",[](Fixture& f){
        f.preparesClose=true;f.Install();Handle process;
        auto callback=[&]{auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior","close-deny"}});process=Handle(OpenProcess(SYNCHRONIZE,FALSE,s->Pid()));Require(bool(process));s->BeginPrepareClose();return s->WaitPrepareClose()==ClosePreparation::Allowed;};
        Require(!callback());Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0,"local owner really ended");Require(PluginInstaller::Read(f.data,id)->enabled);
    });
    test("supervisor retains denied callback session until successful disable",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);
        auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-deny-first"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(bool(process));auto before=Read(f.Record());
        auto callback=[&]{supervisor.BeginPrepareClose(id);if(supervisor.WaitPrepareClose(id)!=ClosePreparation::Allowed)return false;supervisor.Disable(id);return true;};
        Require(!callback()&&supervisor.Contains(id)&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT&&Read(f.Record())==before);
        ChannelReject("already_running",[&]{supervisor.Start(id);});Reject("already_running",[&]{f.Start();});Require(supervisor.Call(id,"open").result.ok);
        Require(callback()&&!supervisor.Contains(id)&&!PluginInstaller::Read(f.data,id)->enabled);Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0);
    });
    test("supervisor retains failed action callback and does not release qualification",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto before=Read(f.Record());auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));
        auto callback=[&]{try{supervisor.Call(id,"open");return true;}catch(const ControlChannelError& error){Require(error.code=="invalid_json");return false;}};
        Require(!callback()&&supervisor.Contains(id)&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT&&Read(f.Record())==before);ChannelReject("close_not_allowed",[&]{supervisor.Disable(id);});Reject("already_running",[&]{f.Start();});
    });
    test("supervisor concurrent cancellation keeps silent owner and other ID independent",[](Fixture& f){
        f.preparesClose=true;f.Install();f.Install(true,"example.other");InstalledNativeSupervisor supervisor(f.data,host);auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-silent"}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));supervisor.BeginPrepareClose(id);
        auto waiting=std::async(std::launch::async,[&]{auto until=GetTickCount64()+1000;for(;;){try{return supervisor.WaitPrepareClose(id,5000);}catch(const ControlChannelError& e){if(e.code!="busy"||GetTickCount64()>=until)throw;Sleep(1);}}});bool busy=false;auto deadline=GetTickCount64()+1000;
        do {try{supervisor.Call(id,"open");}catch(const ControlChannelError& e){Require(e.code=="busy"||e.code=="close_pending");busy=e.code=="busy";}if(!busy)Sleep(1);}while(!busy&&GetTickCount64()<deadline);if(!busy&&waiting.wait_for(std::chrono::milliseconds(0))==std::future_status::ready)waiting.get();Require(busy,"waiter did not acquire operation lock");
        supervisor.Start("example.other",{{"language","zh-CN"}});Require(supervisor.Call("example.other","open").result.ok);supervisor.BeginPrepareClose("example.other");Require(supervisor.WaitPrepareClose("example.other")==ClosePreparation::Allowed);supervisor.Disable("example.other");
        supervisor.CancelPrepareClose(id);Require(waiting.get()==ClosePreparation::Cancelled&&supervisor.Contains(id)&&!supervisor.Contains("example.other")&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT);ChannelReject("close_not_allowed",[&]{supervisor.Stop(id);});Require(PluginInstaller::Read(f.data,id)->enabled);
    });
    test("supervisor failed startup clears entry and permits installed update retry",[](Fixture& f){
        auto valid=f.peer;f.peer="invalid image";f.Install();InstalledNativeSupervisor supervisor(f.data,host);ChannelReject("process_create",[&]{supervisor.Start(id,{{"language","zh-CN"}});});Require(!supervisor.Contains(id));
        f.peer=valid;auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);supervisor.Start(id,{{"language","zh-CN"}});Require(!supervisor.Stop(id).forced&&!supervisor.Contains(id));
    });
    test("supervisor failed state commit retains entry for disable retry",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);supervisor.Start(id,{{"language","zh-CN"}});supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Allowed);
        Handle lock(CreateFileW((f.data/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(lock));Reject("installer_busy",[&]{supervisor.Disable(id);});Require(supervisor.Contains(id));lock.reset();Reject("already_running",[&]{f.Start();});Require(!supervisor.Disable(id).state.enabled&&!supervisor.Contains(id));
    });
    test("supervisor absent and disabled entries do not create phantom sessions",[](Fixture& f){InstalledNativeSupervisor supervisor(f.data,host);Reject("not_installed",[&]{supervisor.Start(id);});Require(!supervisor.Contains(id));ChannelReject("not_running",[&]{supervisor.Call(id,"open");});f.Install(false);Reject("disabled",[&]{supervisor.Start(id);});Require(!supervisor.Contains(id));});
    test("supervisor forwards immediate events without blocking a different ID",[](Fixture& f){
        f.preparesClose=true;f.Install();f.Install(true,"example.other");InstalledNativeSupervisor supervisor(f.data,host);auto gate=f.root/L"event.gate";
        supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-event-gated"},{"test.eventGate",Utf8(gate.wstring())}});supervisor.Start("example.other",{{"language","zh-CN"}});unsigned count=0;
        auto result=supervisor.Call(id,"open",{},false,2000,[&](const ControlMessage& event){Require(event.action=="overlay.ready"&&supervisor.Contains(id));ChannelReject("busy",[&]{supervisor.Call(id,"open");});Require(supervisor.Call("example.other","open").result.ok);++count;Write(gate,"ready");});Require(result.result.ok&&count==1&&result.events.size()==1);
        for(const auto& app:{id,std::string("example.other")}){supervisor.BeginPrepareClose(app);Require(supervisor.WaitPrepareClose(app)==ClosePreparation::Allowed);supervisor.Disable(app);}
    });
    test("supervisor event callback error retains session and installed state",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto gate=f.root/L"unused.gate",before=f.Record();auto bytes=Read(before);auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-event-gated"},{"test.eventGate",Utf8(gate.wstring())}});Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));
        ChannelReject("event_handler_failed",[&]{supervisor.Call(id,"open",{},false,2000,[](const ControlMessage&){throw std::runtime_error("fixture callback");});});Require(supervisor.Contains(id)&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT&&Read(before)==bytes);ChannelReject("close_not_allowed",[&]{supervisor.Disable(id);});Reject("already_running",[&]{f.Start();});
    });
    test("supervisor simultaneous same ID starts admit only one owner",[](Fixture& f){
        f.Install();InstalledNativeSupervisor supervisor(f.data,host);std::barrier gate(2);auto start=[&]{gate.arrive_and_wait();try{return supervisor.Start(id,{{"language","zh-CN"}});}catch(const ControlChannelError& e){Require(e.code=="already_running");return DWORD{0};}};auto a=std::async(std::launch::async,start),b=std::async(std::launch::async,start);Require(bool(a.get())!=bool(b.get()));Require(supervisor.Call(id,"open").result.ok);supervisor.Stop(id);
    });
    test("supervisor teardown reaps retained faulted child",[](Fixture& f){
        f.preparesClose=true;f.Install();Handle process;{InstalledNativeSupervisor supervisor(f.data,host);auto pid=supervisor.Start(id,{{"language","zh-CN"},{"test.closeBehavior","close-action-json"}});process=Handle(OpenProcess(SYNCHRONIZE,FALSE,pid));ChannelReject("invalid_json",[&]{supervisor.Call(id,"open");});Require(supervisor.Contains(id)&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT);}Require(WaitForSingleObject(process.get(),3000)==WAIT_OBJECT_0);auto s=f.Start();s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);s->Stop();
    });
    test("30 supervisor protected lifecycle cycles release entries and handles",[](Fixture& f){
        f.preparesClose=true;f.Install();InstalledNativeSupervisor supervisor(f.data,host);auto cycle=[&]{supervisor.Start(id,{{"language","zh-CN"}});supervisor.BeginPrepareClose(id);Require(supervisor.WaitPrepareClose(id)==ClosePreparation::Allowed);Require(!supervisor.Stop(id).forced&&!supervisor.Contains(id));};for(int i=0;i<3;++i)cycle();auto before=Handles();auto began=GetTickCount64();for(int i=0;i<30;++i){cycle();Require(Handles()==before,"supervisor handle growth");}std::cout<<"SUPERVISOR_CYCLES count=30 handles_before="<<before<<" handles_after="<<Handles()<<" elapsed_ms="<<GetTickCount64()-began<<'\n';
    });
    test("installation stays disabled and cannot launch",[](Fixture& f){f.Install(false);Reject("disabled",[&]{f.Start();});Require(!PluginInstaller::Read(f.data,id)->enabled);});
    test("declared protected install stays disabled then requires permission",[](Fixture& f){f.preparesClose=true;f.Install(false);Reject("disabled",[&]{f.Start();});f.Enable();auto s=f.Start();ChannelReject("close_not_allowed",[&]{s->Disable();});Require(s->Pid()!=0&&PluginInstaller::Read(f.data,id)->enabled);s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);Require(!s->Disable().state.enabled);});
    for(const auto& scenario:{"close-action-silent","close-action-json"})test(scenario,[&](Fixture& f){f.preparesClose=true;f.Install();auto before=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior",scenario}});ChannelReject(std::string(scenario)=="close-action-silent"?"timeout":"invalid_json",[&]{s->Call("open",{},false,200);});Require(s->Pid()!=0&&Read(f.Record())==before);ChannelReject("close_not_allowed",[&]{s->Disable();});Reject("already_running",[&]{f.Start();});auto update=f.Prepare("2.0.0");Reject("running_update_requires_close",[&]{PluginInstaller::Install(update,f.data,host,InstallIntent::Update);});});
    test("declared protection denial cancel and retry preserve registration",[](Fixture& f){f.preparesClose=true;f.Install();auto before=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior","close-deny-first"}});s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Denied);ChannelReject("close_not_allowed",[&]{s->Disable();});s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);s->CancelPrepareClose();ChannelReject("close_not_allowed",[&]{s->Disable();});Require(Read(f.Record())==before&&s->Call("open").result.ok);s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);Require(!s->Disable().state.enabled);});
    test("explicit enable open stop disable leaves data intact",[](Fixture& f){f.Install(false);f.Enable();auto s=f.Start();Require(s->Call("open").result.ok);s->Stop();PluginInstaller::SetEnabled(f.data,id,false);Reject("disabled",[&]{f.Start();});Require(!PluginInstaller::Read(f.data,id)->enabled);});
    test("separate stop and state change permit an intervening owner",[](Fixture& f){f.Install();auto s=f.Start();s->Stop();auto next=f.Start();Reject("running_state_requires_close",[&]{PluginInstaller::SetEnabled(f.data,id,false);});Require(next->Call("open").result.ok&&PluginInstaller::Read(f.data,id)->enabled);next->Stop();});
    test("continuous disable persists state only after cooperative exit",[](Fixture& f){f.Install();auto s=f.Start();auto result=s->Disable();Require(!result.state.enabled&&result.exit&&!result.exit->forced&&result.exit->exitCode==0&&s->Pid()==0);Reject("disabled",[&]{f.Start();});f.Enable();auto next=f.Start();next->Stop();});
    test("close denial preserves enabled data and lease then retry disables",[](Fixture& f){
        f.Install();auto bytes=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior","close-deny-first"}});
        s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Denied);
        ChannelReject("close_not_allowed",[&]{s->Disable();});ChannelReject("close_not_allowed",[&]{s->CloseControl();});
        Require(s->Pid()!=0&&Read(f.Record())==bytes&&s->Call("open").result.ok);Reject("already_running",[&]{f.Start();});
        s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);auto result=s->Disable();Require(!result.state.enabled&&result.exit&&!result.exit->forced);Reject("disabled",[&]{f.Start();});
    });
    test("cancelled silent close retains lease and enabled while other IDs operate",[](Fixture& f){
        f.Install();auto bytes=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior","close-silent"}});
        s->BeginPrepareClose();Require(s->WaitPrepareClose(20)==ClosePreparation::Pending);s->CancelPrepareClose();Require(s->WaitPrepareClose(20)==ClosePreparation::Cancelled);
        ChannelReject("close_not_allowed",[&]{s->Disable();});ChannelReject("close_not_allowed",[&]{s->Stop();});
        Require(s->Pid()!=0&&Read(f.Record())==bytes);Reject("already_running",[&]{f.Start();});Reject("running_state_requires_close",[&]{PluginInstaller::SetEnabled(f.data,id,false);});
        auto update=f.Prepare("2.0.0");Reject("running_update_requires_close",[&]{PluginInstaller::Install(update,f.data,host,InstallIntent::Update);});update.Discard();
        f.Install(true,"example.other");auto other=f.Start("example.other");Require(other->Call("open").result.ok);other->Disable();
    });
    test("late allowed after cancellation does not persist disabled",[](Fixture& f){
        f.Install();auto bytes=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior","close-slow"}});
        s->BeginPrepareClose();s->CancelPrepareClose();Sleep(400);Require(s->WaitPrepareClose()==ClosePreparation::Cancelled);
        ChannelReject("close_not_allowed",[&]{s->Disable();});Require(s->Pid()!=0&&Read(f.Record())==bytes);Reject("already_running",[&]{f.Start();});
        s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);Require(!s->Disable().state.enabled);
    });
    test("close protocol fault retains live process registration and ownership",[](Fixture& f){
        f.Install();auto bytes=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.closeBehavior","close-json"}});
        s->BeginPrepareClose();ChannelReject("invalid_json",[&]{s->WaitPrepareClose();});ChannelReject("close_not_allowed",[&]{s->Disable();});
        Require(s->Pid()!=0&&Read(f.Record())==bytes);Reject("already_running",[&]{f.Start();});Reject("running_state_requires_close",[&]{PluginInstaller::SetEnabled(f.data,id,false);});
    });
    test("business after a close grant requires new permission before disable",[](Fixture& f){
        f.Install();auto s=f.Start();s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);s->Call("open");ChannelReject("close_not_allowed",[&]{s->Disable();});
        Require(s->Pid()!=0&&PluginInstaller::Read(f.data,id)->enabled);s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed);Require(!s->Disable().state.enabled);
    });
    test("failed state lock keeps ownership after exit and allows retry",[](Fixture& f){f.Install();auto s=f.Start();auto bytes=Read(f.Record());Handle lock(CreateFileW((f.data/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(lock));Reject("installer_busy",[&]{s->Disable();});Require(s->Pid()==0&&Read(f.Record())==bytes);lock.reset();Reject("already_running",[&]{f.Start();});Reject("running_state_requires_close",[&]{PluginInstaller::SetEnabled(f.data,id,false);});auto prepared=f.Prepare("2.0.0");Reject("running_update_requires_close",[&]{PluginInstaller::Install(prepared,f.data,host,InstallIntent::Update,false);});auto result=s->Disable();Require(!result.state.enabled&&result.exit&&!result.exit->forced&&result.exit->exitCode==0);});
    test("record replacement failure keeps lease for continuous disable retry",[](Fixture& f){f.Install();auto s=f.Start();auto bytes=Read(f.Record());Handle reader(CreateFileW(f.Record().c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(reader));Reject("state_replace_failed",[&]{s->Disable();});Require(s->Pid()==0&&Read(f.Record())==bytes);reader.reset();Reject("already_running",[&]{f.Start();});Require(!s->Disable().state.enabled);});
    test("continuous disable cannot reuse ownership released by ordinary stop",[](Fixture& f){f.Install();auto s=f.Start();s->Stop();bool rejected=false;try{s->Disable();}catch(const ControlChannelError& error){Require(error.code=="session_closed");rejected=true;}Require(rejected&&PluginInstaller::Read(f.data,id)->enabled);});
    test("stop timeout does not persist disabled and retains retry ownership",[](Fixture& f){f.Install();auto bytes=Read(f.Record());auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.stopBehavior","ignore-stop"}});bool rejected=false;try{s->Disable(100);}catch(const ControlChannelError& error){Require(error.code=="timeout");rejected=true;}Require(rejected&&s->Pid()==0&&Read(f.Record())==bytes);Reject("already_running",[&]{f.Start();});auto retried=s->Disable();Require(!retried.state.enabled&&!retried.exit);});
    test("forced exit is reported by continuous disable",[](Fixture& f){f.Install();auto s=InstalledNativeSession::Start(f.data,id,host,{{"language","zh-CN"},{"test.stopBehavior","no-exit"}});auto result=s->Disable(100);Require(result.exit&&result.exit->forced&&!result.state.enabled&&s->Pid()==0);});
    test("active session refuses state mutation and no-op without killing child",[](Fixture& f){f.Install();auto s=f.Start();auto record=Read(f.Record());for(bool enabled:{false,true})Reject("running_state_requires_close",[&]{PluginInstaller::SetEnabled(f.data,id,enabled);});Require(Read(f.Record())==record&&s->Pid()!=0&&s->Call("open").result.ok);s->Stop();PluginInstaller::SetEnabled(f.data,id,false);});
    test("enable state on other ID is independent of active session",[](Fixture& f){f.Install();f.Install(false,"example.other");auto s=f.Start();PluginInstaller::SetEnabled(f.data,"example.other",true);Require(PluginInstaller::Read(f.data,"example.other")->enabled);Require(s->Call("open").result.ok);s->Stop();});
    test("disable racing launch never leaves disabled live session",[](Fixture& f){f.Install();std::barrier gate(2);auto launch=std::async(std::launch::async,[&]{gate.arrive_and_wait();try{return f.Start();}catch(const InstallError& e){Require(e.code=="installer_busy"||e.code=="disabled");return std::unique_ptr<InstalledNativeSession>{};}});auto disable=std::async(std::launch::async,[&]{gate.arrive_and_wait();try{PluginInstaller::SetEnabled(f.data,id,false);return true;}catch(const InstallError& e){Require(e.code=="installer_busy"||e.code=="running_state_requires_close");return false;}});auto s=launch.get();auto disabled=disable.get();Require(s||disabled);Require(PluginInstaller::Read(f.data,id)->enabled==!disabled);if(s){Require(!disabled&&s->Call("open").result.ok);s->Stop();}});
    test("installed native open and cooperative stop",[](Fixture& f){f.Install();auto s=f.Start();Require(s->Pid()!=0&&s->Call("open").result.ok);auto exit=s->Stop();Require(!exit.forced&&exit.exitCode==0);});
    test("same ID lease refuses duplicate without launching",[](Fixture& f){f.Install();auto s=f.Start();Reject("already_running",[&]{f.Start();});Require(s->Call("open").result.ok);s->Stop();auto retry=f.Start();retry->Stop();});
    test("runtime lease refuses update even with running=false",[](Fixture& f){f.Install();auto s=f.Start();auto p=f.Prepare("2.0.0");auto record=Read(f.Record());Reject("running_update_requires_close",[&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update,false);});Require(record==Read(f.Record()));Require(!fs::exists(f.data/L"plugins/.transactions"/id));Require(PluginInstaller::Read(f.data,id)->version=="1.0.0");s->Stop();PluginInstaller::Install(p,f.data,host,InstallIntent::Update,false);Require(PluginInstaller::Read(f.data,id)->version=="2.0.0");auto retry=f.Start();retry->Stop();});
    test("validation lease blocks replacement before process creation",[](Fixture& f){f.Install();auto lease=PluginInstaller::AcquireForRun(f.data,id,host);auto p=f.Prepare("2.0.0");Reject("running_update_requires_close",[&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);});Require(lease.Manifest().version=="1.0.0");Require(!MoveFileExW(f.Current().c_str(),(f.root/L"moved").c_str(),0));Handle writer(CreateFileW(lease.Executable().c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));Require(!writer);});
    test("different IDs can run while another ID updates",[](Fixture& f){f.Install();f.Install(true,"example.other");auto first=f.Start();auto other=f.Start("example.other");Require(first->Call("open").result.ok&&other->Call("open").result.ok);other->Stop();auto p=f.Prepare("2.0.0","example.other");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);Require(first->Call("open").result.ok);first->Stop();});
    test("EOF and destructor release running lease",[](Fixture& f){f.Install();{auto s=f.Start();Require(!s->CloseControl().forced);}auto s=f.Start();s.reset();auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);});
    test("startup error releases pinned generation and lease",[](Fixture& f){f.peer="not executable";f.Install();for(int i=0;i<2;++i){bool failedStart=false;try{f.Start();}catch(const ControlChannelError& e){Require(e.code=="process_create");failedStart=true;}Require(failedStart);}auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);});
    test("host compatibility is checked before process creation",[](Fixture& f){f.Install();bool rejected=false;try{InstalledNativeSession::Start(f.data,id,{"0.1.0","windows-arm64",1});}catch(const ManifestError&){rejected=true;}Require(rejected);auto s=f.Start();s->Stop();});
    test("changed payload and manifest identity are rejected",[](Fixture& f){f.Install();Write(f.Current()/L"bin/tool.exe","modified");Reject("tree_changed",[&]{f.Start();});Require(Read(f.Current()/L"bin/tool.exe")=="modified");});
    test("corrupt record is retained",[](Fixture& f){f.Install();Write(f.Record(),"broken");Reject("invalid_metadata",[&]{f.Start();});Require(Read(f.Record())=="broken");});
    test("nonempty run-lock file is rejected without truncation",[](Fixture& f){f.Install();auto lock=f.data/L"plugins/.runs"/(id+".lock");Write(lock,"foreign");Reject("invalid_run_lock",[&]{f.Start();});Require(Read(lock)=="foreign");});
    test("hardlinked run-lock file is rejected",[](Fixture& f){f.Install();auto lock=f.data/L"plugins/.runs"/(id+".lock");zbox::test::CreateFileHardLink(f.root/L"alias.lock",lock);Reject("unsafe_object",[&]{f.Start();});});
    test("uninstalled tombstone does not launch or restore payload",[](Fixture& f){f.Install(false);fs::remove_all(f.Current());auto value=Read(f.Record());value.replace(value.find("\"installed\":true"),16,"\"installed\":false");value.resize(value.find("\"files\":"));value+="\"files\":[]}";Write(f.Record(),value);Reject("not_installed",[&]{f.Start();});Require(!fs::exists(f.Current()));});
    test("unfinished preparation blocks launch and preserves evidence",[](Fixture& f){f.Install();auto tx=f.data/L"plugins/.transactions"/id;fs::create_directories(tx/L"next");Write(tx/L"next/evidence","keep");Reject("preparation_incomplete",[&]{f.Start();});Require(Read(tx/L"next/evidence")=="keep");});
    test("running lease rejects recovery before mutation",[](Fixture& f){f.Install();auto s=f.Start();auto tx=f.data/L"plugins/.transactions"/id;fs::create_directories(tx);Write(tx/L"journal.json","broken");Reject("running_update_requires_close",[&]{PluginInstaller::Recover(f.data,id);});Reject("running_update_requires_close",[&]{PluginInstaller::Read(f.data,id);});Require(Read(tx/L"journal.json")=="broken");s->Stop();});
    test("two simultaneous starts admit at most one",[](Fixture& f){f.Install();std::barrier gate(2);auto run=[&]{gate.arrive_and_wait();try{return f.Start();}catch(const InstallError& e){Require(e.code=="installer_busy"||e.code=="already_running");return std::unique_ptr<InstalledNativeSession>{};}};auto a=std::async(std::launch::async,run),b=std::async(std::launch::async,run);auto first=a.get(),second=b.get();Require(bool(first)!=bool(second));auto& active=first?first:second;Require(active->Call("open").result.ok);active->Stop();});
    test("concurrent update and launch preserve one stable generation",[](Fixture& f){f.Install();auto p=f.Prepare("2.0.0");std::barrier gate(2);auto launch=std::async(std::launch::async,[&]{gate.arrive_and_wait();try{return f.Start();}catch(const InstallError& e){Require(e.code=="installer_busy");return std::unique_ptr<InstalledNativeSession>{};}});auto update=std::async(std::launch::async,[&]{gate.arrive_and_wait();try{PluginInstaller::Install(p,f.data,host,InstallIntent::Update,false);return true;}catch(const InstallError& e){Require(e.code=="installer_busy"||e.code=="running_update_requires_close");return false;}});auto s=launch.get();auto updated=update.get();Require(s||updated);if(!s)s=f.Start();Require(s->Call("open").result.ok);Require(PluginInstaller::Read(f.data,id)->version==(updated?"2.0.0":"1.0.0"));s->Stop();});
    test("parent crash releases child and installation lease",[&](Fixture& f){f.Install();auto file=f.root/L"child.pid";auto exe=fs::absolute(argv[0]);auto command=L"\""+exe.wstring()+L"\" --hold \""+f.data.wstring()+L"\" \""+file.wstring()+L"\"";STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION p{};Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&p),"hold child");OwnedProcess owner{Handle(p.hProcess)};Handle thread(p.hThread);DWORD pid=0;auto deadline=GetTickCount64()+5000;do{if(fs::exists(file)){std::ifstream input(file);input>>pid;}if(!pid)Sleep(10);}while(!pid&&GetTickCount64()<deadline);Require(pid!=0);Handle child(OpenProcess(SYNCHRONIZE,FALSE,pid));Require(bool(child));Reject("already_running",[&]{f.Start();});auto blocked=f.Prepare("2.0.0");Reject("running_update_requires_close",[&]{PluginInstaller::Install(blocked,f.data,host,InstallIntent::Update,false);});blocked.Discard();Check(TerminateProcess(owner.process.get(),73),"parent crash");Require(WaitForSingleObject(owner.process.get(),3000)==WAIT_OBJECT_0&&WaitForSingleObject(child.get(),3000)==WAIT_OBJECT_0);auto prepared=f.Prepare("2.0.0");PluginInstaller::Install(prepared,f.data,host,InstallIntent::Update);auto s=f.Start();s->Stop();});
    test("30 paired direct versus admitted lifecycle samples",[&](Fixture& f){f.Install();auto manifest=ReadPluginManifest(Read(f.Current()/L"manifest.json"),host,PackageSource::LocalImport,f.Current());auto exe=f.Current()/L"bin/tool.exe";auto direct=[&]{return NativeSession::Start(manifest,exe,{{"language","zh-CN"}});};for(int i=0;i<3;++i){auto d=direct();d->Stop();auto s=f.Start();s->Stop();}std::ofstream output{fs::path(argv[2])};auto before=Handles();output<<"{\"configuration\":\"Release\",\"full_p0_protocol\":false,\"warmups\":3,\"handles_before\":"<<before<<",\"samples\":[";using Clock=std::chrono::steady_clock;auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};for(int i=0;i<30;++i){auto a=Clock::now();auto d=direct();auto b=Clock::now();d->Call("open");auto de=d->Stop();d.reset();auto c=Clock::now();auto s=f.Start();auto e=Clock::now();s->Call("open");auto se=s->Stop();auto end=Clock::now();s.reset();Require(!de.forced&&!se.forced&&de.exitCode==0&&se.exitCode==0);if(Handles()!=before)std::cout<<"HANDLE_DELTA round="<<i<<" before="<<before<<" after="<<Handles()<<std::endl;Require(Handles()<=before,"handle growth");if(i)output<<',';output<<"{\"round\":"<<i+1<<",\"direct_start_ms\":"<<ms(a,b)<<",\"admitted_start_ms\":"<<ms(c,e)<<",\"admitted_call_stop_ms\":"<<ms(e,end)<<",\"handles_after\":"<<Handles()<<'}';}output<<"],\"handles_after\":"<<Handles()<<"}\n";});
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
