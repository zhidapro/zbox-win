#include "plugin_channel.hpp"
#include "ipc.hpp"
#include <aclapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <sstream>
#include <atomic>
#include <thread>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
int passed=0,failed=0;
void Require(bool value,const char* what){if(!value)throw std::runtime_error(what);}
template<class F> void Test(const char* name,F action) {
    std::cout<<"RUN "<<name<<std::endl;
    try {action();++passed;std::cout<<"PASS "<<name<<'\n';}
    catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}
}
template<class F> void Reject(const std::string& expected,F action) {
    try {action();}catch(const ControlChannelError& e){Require(e.code==expected,("expected "+expected+", got "+e.code).c_str());return;}
    catch(const WireError& e){Require(e.code==expected,("expected "+expected+", got "+e.code).c_str());return;}
    throw std::runtime_error("expected rejection: "+expected);
}
PluginManifest Manifest() {
    PluginManifest m;m.id="example.channel";m.runtime="native";m.version="1.0.0";
    m.actions={{"open","Open",{},{},true,false},{"echo","Echo",{{"text",{"",true}}},{{"text",""}},false,true}};return m;
}
Handle Retain(HANDLE process) {HANDLE copy=nullptr;Check(DuplicateHandle(GetCurrentProcess(),process,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS),"retain process");return Handle(copy);}
void Exited(HANDLE process) {Require(WaitForSingleObject(process,3000)==WAIT_OBJECT_0,"child still alive");}
DWORD Handles() {DWORD count=0;Check(GetProcessHandleCount(GetCurrentProcess(),&count),"handles");return count;}
DWORD Threads() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0));THREADENTRY32 entry{sizeof(entry)};DWORD count=0;
    Check(Thread32First(snapshot.get(),&entry),"thread snapshot");
    do {if(entry.th32OwnerProcessID==GetCurrentProcessId())++count;}while(Thread32Next(snapshot.get(),&entry));return count;
}
SIZE_T PrivateBytes() {PROCESS_MEMORY_COUNTERS_EX info{};info.cb=sizeof(info);Check(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info),sizeof(info)),"memory");return info.PrivateUsage;}
void WaitFile(const fs::path& path) {auto deadline=GetTickCount64()+5000;while(!fs::exists(path)&&GetTickCount64()<deadline)Sleep(10);Require(fs::exists(path),"marker timeout");}
struct Child {
    Handle process;
    ~Child(){if(process&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT){TerminateProcess(process.get(),71);WaitForSingleObject(process.get(),3000);}}
};
}
int wmain(int argc,wchar_t** argv) {
    std::cout<<std::unitbuf;
    if(argc>=4&&std::wstring(argv[1])==L"--broker") {
        try {auto session=NativeSession::Start(Manifest(),argv[2],{{"language","zh-CN"}});std::ofstream(fs::path(argv[3]))<<session->Pid();Sleep(INFINITE);}
        catch(...){return 2;}
    }
    if(argc!=3)return 2;
    const fs::path peer=fs::absolute(argv[1]),root=fs::temp_directory_path()/(L"zbox-channel-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    fs::create_directory(root);auto manifest=Manifest();
    auto start=[&](const std::wstring& mode=L"normal",DWORD timeout=3000,const std::vector<std::wstring>& extra=std::vector<std::wstring>{}) {
        std::vector<std::wstring> arguments{L"--test-mode",mode};arguments.insert(arguments.end(),extra.begin(),extra.end());
        return NativeSession::Start(manifest,peer,{{"language","zh-CN"}},timeout,arguments);
    };
    Test("clipboard paste event is capability-bound and visible",[&]{auto m=manifest;m.capabilities.push_back("target.paste");int paste=0;auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"paste-valid"},[&](const ControlMessage& e){if(e.action=="paste.request")++paste;});Require(s->Call("open").result.ok&&paste==1,"paste delivery");s->Stop();});
    for(const auto* mode:{L"paste-hidden",L"paste-id",L"paste-payload",L"paste-repeat"})Test("invalid clipboard paste event rejected",[&]{auto m=manifest;m.capabilities.push_back("target.paste");auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",mode});Reject("invalid_paste_event",[&]{s->Call("open");});});
    Test("undeclared clipboard paste event rejected",[&]{auto s=start(L"paste-valid");Reject("invalid_paste_event",[&]{s->Call("open");});});
    Test("Web settings event is bound to visible authenticated session",[&]{auto m=manifest;m.runtime="web";int settings=0;auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"settings-valid"},[&](const ControlMessage& e){if(e.action=="settings.open")++settings;});Require(s->Call("open").result.ok&&settings==1,"settings observer delivery");s->Stop();});
    for(const auto* mode:{L"settings-id",L"settings-payload",L"settings-hidden"})Test("malformed Web settings event rejected",[&]{auto m=manifest;m.runtime="web";auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",mode});Reject("invalid_settings_event",[&]{s->Call("open");});});
    Test("native visible session can open host settings",[&]{int settings=0;auto s=NativeSession::Start(manifest,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"settings-valid"},[&](const ControlMessage& e){if(e.action=="settings.open")++settings;});Require(s->Call("open").result.ok&&settings==1,"native settings delivery");s->Stop();});
    Test("visible pinned image can open its host settings",[&]{
        auto m=manifest;m.id="official.pin";
        int settings=0;
        auto session=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"settings-pin"},[&](const ControlMessage& e){if(e.action=="settings.open")++settings;});
        Require(session->Call("open").result.ok&&settings==1,"pin settings delivery");session->Stop();
        session=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"settings-hidden"});
        Reject("invalid_settings_event",[&]{session->Call("open");});
        auto other=start(L"settings-pin");Reject("invalid_settings_event",[&]{other->Call("open");});
    });
    Test("settings patch is capability-bound and visible",[&]{auto m=manifest;m.capabilities.push_back("settings.write");int received=0;auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"patch-valid"},[&](const ControlMessage&e){if(e.action=="settings.patch"&&e.values.at("backgroundReminders")=="true")++received;});Require(s->Call("open").result.ok&&received==1,"settings patch delivery");s->Stop();});
    for(const auto* mode:{L"patch-hidden",L"patch-id",L"patch-large",L"patch-empty"})Test("invalid settings patch rejected",[&]{auto m=manifest;m.capabilities.push_back("settings.write");auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",mode});Reject("invalid_settings_patch",[&]{s->Call("open");});});
    Test("undeclared settings patch rejected",[&]{auto s=start(L"patch-valid");Reject("invalid_settings_patch",[&]{s->Call("open");});});
    Test("hidden native session cannot open settings",[&]{auto s=start(L"settings-hidden");Reject("invalid_settings_event",[&]{s->Call("open");});});
    Test("long executable starts and stops the controlled peer",[&]{
        auto directory=root/std::wstring(220,L'x');
        auto extended=[](fs::path path){return fs::path(L"\\\\?\\"+path.make_preferred().wstring());};
        Require(fs::create_directory(extended(directory)),"create long fixture");
        struct Cleanup{fs::path path;~Cleanup(){std::error_code e;fs::remove_all(path,e);if(e)std::cerr<<"long fixture cleanup failed "<<e.value()<<'\n';}}cleanup{extended(directory)};
        auto executable=directory/L"controlled-peer.exe";
        Require(executable.native().size()>260,"fixture executable is not long");
        Require(CopyFileW(extended(peer).c_str(),extended(executable).c_str(),TRUE),"copy controlled peer");
        auto session=NativeSession::Start(manifest,executable,{{"language","zh-CN"}},3000,{L"--test-mode",L"normal"});
        auto process=Retain(session->Process());Require(session->Call("open").result.ok,"long peer action");auto exit=session->Stop();Require(!exit.forced&&exit.exitCode==0,"long peer cooperative stop");Exited(process.get());
    });
    Test("long working directory without a short name fails without starting peer",[&]{
        auto directory=root/std::wstring(240,L'y');
        auto extended=[](fs::path path){return fs::path(L"\\\\?\\"+path.make_preferred().wstring());};
        Require(fs::create_directory(extended(directory)),"create long fixture");
        struct Cleanup{fs::path path;~Cleanup(){std::error_code e;fs::remove_all(path,e);if(e)std::cerr<<"long fixture cleanup failed "<<e.value()<<'\n';}}cleanup{extended(directory)};
        auto executable=directory/L"controlled-peer.exe";
        Require(CopyFileW(extended(peer).c_str(),extended(executable).c_str(),TRUE),"copy controlled peer");
        Handle dir(CreateFileW(extended(directory).c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        Require(bool(dir)&&SetFileShortNameW(dir.get(),L""),"remove fixture short name");dir.reset();
        auto marker=root/L"long-no-alias.pid";
        Reject("working_directory_too_long",[&]{NativeSession::Start(manifest,executable,{{"language","zh-CN"}},3000,{L"--test-mode",L"normal",L"--test-pid-file",marker.wstring()});});
        Require(!fs::exists(marker),"peer must not start");
    });
    Test("explicit recovery rejects a healthy session without stopping it",[&]{auto s=start();auto process=Retain(s->Process());Reject("not_faulted",[&]{s->EndFaulted();});Require(WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT,"healthy process kept");Require(s->Call("open").result.ok,"healthy action works");s->Stop();});
    Test("protected pipe DACL only trusts current user and exact container when restricted",[&]{
        auto pipe=CreateServerPipe(RandomPipeName());PSECURITY_DESCRIPTOR descriptor=nullptr;PACL dacl=nullptr;
        Require(GetSecurityInfo(pipe.get(),SE_KERNEL_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&dacl,nullptr,&descriptor)==ERROR_SUCCESS,"get DACL");
        struct Free {PSECURITY_DESCRIPTOR p;~Free(){LocalFree(p);}} free{descriptor};
        HANDLE rawToken=nullptr;Check(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&rawToken),"token");Handle token(rawToken);
        DWORD restricted=0,returned=0;
        Check(GetTokenInformation(token.get(),TokenIsAppContainer,&restricted,sizeof(restricted),&returned),"container flag");
        Require(dacl&&dacl->AceCount==(restricted?2:1),"exact ACE count");
        void* raw=nullptr;Check(GetAce(dacl,0,&raw),"ACE");
        auto ace=static_cast<ACCESS_ALLOWED_ACE*>(raw);Require(ace->Header.AceType==ACCESS_ALLOWED_ACE_TYPE,"allow ACE");
        SECURITY_DESCRIPTOR_CONTROL control{};DWORD revision=0;Check(GetSecurityDescriptorControl(descriptor,&control,&revision),"DACL control");Require((control&SE_DACL_PROTECTED)!=0,"protected DACL");
        DWORD bytes=0;GetTokenInformation(token.get(),TokenUser,nullptr,0,&bytes);std::vector<BYTE> info(bytes);Check(GetTokenInformation(token.get(),TokenUser,info.data(),bytes,&bytes),"user SID");
        Require(EqualSid(&ace->SidStart,reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid)!=0,"current user SID");
        if(restricted){
            GetTokenInformation(token.get(),TokenAppContainerSid,nullptr,0,&bytes);
            info.resize(bytes);
            Check(GetTokenInformation(token.get(),TokenAppContainerSid,info.data(),bytes,&bytes),"container SID");
            Check(GetAce(dacl,1,&raw),"container ACE");
            auto second=static_cast<ACCESS_ALLOWED_ACE*>(raw);
            Require(second->Header.AceType==ACCESS_ALLOWED_ACE_TYPE&&!(second->Mask&(WRITE_DAC|WRITE_OWNER|GENERIC_ALL)),"restricted allow ACE");
            Require(EqualSid(&second->SidStart,reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(info.data())->TokenAppContainer)!=0,"current container SID");
        }
    });
    Test("ready context open echo stop",[&]{auto s=start();auto p=Retain(s->Process());Require(s->Call("open").result.ok,"open");auto r=s->Call("echo",{{"text","中文\n\"value\""}},true);Require(r.result.values.at("text")=="中文\n\"value\"","echo");auto exit=s->Stop();Require(!exit.forced&&exit.exitCode==0,"cooperative stop exit");Exited(p.get());});
    Test("usage lifecycle is bounded and unknown closes are rejected",[&]{for(const auto& [mode,code]:std::vector<std::pair<std::wstring,std::string>>{{L"usage-flood","usage_window_budget"},{L"usage-unknown-close","unknown_usage_window"}}){auto s=start(mode);Reject(code,[&]{s->Call("open");});}});
    Test("clean parent pipe EOF",[&]{auto s=start();auto p=Retain(s->Process());auto exit=s->CloseControl();Require(!exit.forced&&exit.exitCode==0,"EOF exit");Exited(p.get());});
    Test("interactive response wait accepts user time but rejects unbounded headless calls",[&]{auto s=start();Reject("invalid_timeout",[&]{s->Call("echo",{{"text","x"}},true,INFINITE);});Require(s->Call("open",{},false,INFINITE).result.ok,"interactive action");s->BeginPrepareClose();Require(s->WaitPrepareClose(INFINITE)==ClosePreparation::Allowed,"interactive close wait");s->Stop();});
    Test("ordinary request timeout destroys a pending close peer reproduction",[&]{
        // Synthetic declaration only: never route reserved close control through Call in production.
        auto m=manifest;m.actions.push_back({"prepareClose","Fixture",{},{{"allowed",""}},true,false});
        auto marker=root/L"old-close-wait.marker";
        auto s=NativeSession::Start(m,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"close-silent",L"--test-marker",marker.wstring()});
        auto p=Retain(s->Process());Reject("timeout",[&]{s->Call("prepareClose",{},false,300);});
        Require(fs::exists(marker),"peer reached close wait");Exited(p.get());
    });
    Test("one-byte fragmented reply",[&]{auto s=start(L"split");Require(s->Call("echo",{{"text","中文 split"}},true).result.values.at("text")=="中文 split","split");s->CloseControl();});
    Test("close denial keeps draft and permits a fresh negotiation",[&]{
        auto s=start(L"close-deny-first");auto p=Retain(s->Process());s->BeginPrepareClose();
        Require(s->WaitPrepareClose()==ClosePreparation::Denied,"denied");
        Reject("close_not_allowed",[&]{s->Stop();});Reject("close_not_allowed",[&]{s->CloseControl();});
        Require(WaitForSingleObject(p.get(),0)==WAIT_TIMEOUT,"denial killed peer");
        Require(s->Call("echo",{{"text","read"}}).result.values.at("text")=="draft:未保存内容","draft lost");
        s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"retry allowed");
        Require(!s->Stop().forced,"cooperative close");Exited(p.get());
    });
    Test("close timeout is pending without a failure or process destruction",[&]{
        auto s=start(L"close-silent");s->BeginPrepareClose();
        Require(s->WaitPrepareClose(20)==ClosePreparation::Pending&&s->Failure().empty()&&s->Pid()!=0,"timeout destroyed wait");
        Reject("close_pending",[&]{s->BeginPrepareClose();});Reject("close_pending",[&]{s->Call("open");});
        Reject("close_not_allowed",[&]{s->Stop();});Reject("close_not_allowed",[&]{s->CloseControl();});
        s->CancelPrepareClose();Require(s->WaitPrepareClose(20)==ClosePreparation::Cancelled&&s->Pid()!=0,"cancel destroyed peer");
        Reject("close_pending",[&]{s->BeginPrepareClose();});
        // End fixture ownership explicitly; not a user cancellation path.
    });
    Test("cancel interrupts another thread waiting without closing channel",[&]{
        auto s=start(L"close-silent");s->BeginPrepareClose();auto deadline=GetTickCount64()+1000;
        auto wait=std::async(std::launch::async,[&]{
            // Call below also uses try_to_lock. If its probe wins the mutex,
            // retry the local busy rejection rather than losing the waiter.
            while(true){try{return s->WaitPrepareClose(5000);}catch(const ControlChannelError& e){if(e.code!="busy"||GetTickCount64()>=deadline)throw;Sleep(1);}}
        });
        struct CancelWait {NativeSession* session;~CancelWait(){try{session->CancelPrepareClose();}catch(...){}}} cleanup{s.get()};
        bool waiting=false;
        do {try{s->Call("open");}catch(const ControlChannelError& e){Require(e.code=="busy"||e.code=="close_pending","wait probe");waiting=e.code=="busy";}if(!waiting)Sleep(1);}while(!waiting&&GetTickCount64()<deadline);
        // Cancel even if setup failed, so unwinding cannot strand an active wait.
        auto began=GetTickCount64();s->CancelPrepareClose();auto result=wait.get();
        Require(waiting,"wait owns operation before cancellation");
        Require(result==ClosePreparation::Cancelled,"cancel wakes wait");
        Require(GetTickCount64()-began<1000&&s->Pid()!=0&&s->Failure().empty(),"bounded safe cancel");
    });
    Test("cancelled late allow cannot authorize stop or satisfy the next request",[&]{
        auto s=start(L"close-slow");s->BeginPrepareClose();Require(s->WaitPrepareClose(10)==ClosePreparation::Pending,"pending");
        s->CancelPrepareClose();Sleep(400);Require(s->WaitPrepareClose()==ClosePreparation::Cancelled,"late grant ignored");
        Reject("close_not_allowed",[&]{s->Stop();});
        Require(s->Call("echo",{{"text","read"}}).result.values.at("text")=="draft:未保存内容","draft after cancellation");
        s->BeginPrepareClose();Require(s->WaitPrepareClose(10)==ClosePreparation::Pending,"old grant did not complete new close");
        Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"fresh grant");s->Stop();
    });
    Test("cancel after grant revokes permission",[&]{auto s=start();s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"allow");s->CancelPrepareClose();Reject("close_not_allowed",[&]{s->Stop();});s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"new allow");s->CloseControl();});
    Test("business action invalidates an old close grant",[&]{auto s=start();s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"allow");s->Call("open");Reject("close_not_allowed",[&]{s->Stop();});s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"new allow");s->Stop();});
    for(const auto& [mode,code]:std::vector<std::pair<std::wstring,std::string>>{{L"close-invalid","invalid_close_reply"},{L"close-missing","invalid_close_reply"},{L"close-wrong-action","invalid_close_reply"},{L"close-wrong-id","unexpected_reply"},{L"close-json","invalid_json"},{L"close-eof","peer_eof"}})
        Test(Utf8(mode).c_str(),[&]{auto s=start(mode);auto p=Retain(s->Process());s->BeginPrepareClose();Reject(code,[&]{s->WaitPrepareClose();});Require(WaitForSingleObject(p.get(),0)==WAIT_TIMEOUT,"fault killed unconsenting peer");Reject("close_not_allowed",[&]{s->Stop();});Reject("close_not_allowed",[&]{s->CloseControl();});});
    Test("duplicate close reply faults without killing peer",[&]{
        auto s=start(L"close-duplicate");auto p=Retain(s->Process());s->BeginPrepareClose();
        try {Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"first complete reply");}catch(const ControlChannelError& e){Require(e.code=="duplicate_reply"||e.code=="unexpected_reply","duplicate failure");}
        auto deadline=GetTickCount64()+2000;while(s->Failure().empty()&&GetTickCount64()<deadline)Sleep(5);
        Require(s->Failure()=="duplicate_reply"||s->Failure()=="unexpected_reply","split or coalesced duplicate");
        Require(WaitForSingleObject(p.get(),0)==WAIT_TIMEOUT,"duplicate killed peer");Reject("close_not_allowed",[&]{s->Stop();});s.reset();Exited(p.get());
    });
    Test("cancellation cannot revoke a stop already sent after permission",[&]{
        auto marker=root/L"close-stop.marker";auto s=start(L"close-stop-slow",3000,{L"--test-marker",marker.wstring()});
        s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"allow");
        auto stop=std::async(std::launch::async,[&]{return s->Stop();});DWORD phase=0;auto deadline=GetTickCount64()+2000;
        do {std::ifstream(marker)>>phase;if(phase!=99)Sleep(1);}while(phase!=99&&GetTickCount64()<deadline);
        Require(phase==99,"peer observed authorized stop");Reject("close_in_progress",[&]{s->CancelPrepareClose();});Require(!stop.get().forced,"authorized stop completed");
    });
    Test("late duplicate after allow revokes safe close path",[&]{auto s=start(L"close-late-duplicate");s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"first allow");auto deadline=GetTickCount64()+2000;while(s->Failure().empty()&&GetTickCount64()<deadline)Sleep(5);Require(s->Failure()=="unexpected_reply"&&s->Pid()!=0,"late duplicate retained peer");Reject("close_not_allowed",[&]{s->Stop();});});
    Test("peer self exit is a fault not close permission",[&]{auto s=start(L"close-exit");auto p=Retain(s->Process());s->BeginPrepareClose();Reject("peer_eof",[&]{s->WaitPrepareClose();});Exited(p.get());});
    Test("close API local misuse leaves normal session usable",[&]{auto s=start();Reject("close_not_started",[&]{s->WaitPrepareClose();});Reject("close_not_started",[&]{s->CancelPrepareClose();});Reject("invalid_timeout",[&]{s->BeginPrepareClose(0);});Require(s->Call("open").result.ok,"local validation");s->Stop();});
    Test("30 negotiated denial and retry cycles retain no handles",[&]{
        {auto warm=start(L"close-deny-first");warm->BeginPrepareClose();warm->WaitPrepareClose();warm->BeginPrepareClose();warm->WaitPrepareClose();warm->Stop();}
        auto handles=Handles(),threads=Threads();auto memory=PrivateBytes();auto began=GetTickCount64();
        for(int i=0;i<30;++i){auto s=start(L"close-deny-first");s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Denied,"cycle denial");s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"cycle grant");Require(!s->Stop().forced,"cycle stop");s.reset();Require(Handles()==handles,"close cycle handle growth");std::cout<<"CLOSE_SAMPLE round="<<i+1<<" handles="<<Handles()<<" threads="<<Threads()<<" private_bytes="<<PrivateBytes()<<'\n';}
        std::cout<<"CLOSE_CYCLES count=30 handles_before="<<handles<<" handles_after="<<Handles()<<" threads_before="<<threads<<" threads_after="<<Threads()<<" private_bytes_before="<<memory<<" private_bytes_after="<<PrivateBytes()<<" elapsed_ms="<<GetTickCount64()-began<<'\n';
    });
    Test("large round trip across pipe buffers",[&]{auto s=start();auto text=std::string(60000,'a');Require(s->Call("echo",{{"text",text}},true).result.values.at("text")==text,"large reply");s->CloseControl();});
    for(const auto& mode:{L"error",L"cancelled"})Test(Utf8(mode).c_str(),[&]{auto s=start(mode);auto r=s->Call("echo",{{"text","x"}},true);Require(!r.result.ok&&r.result.code=="test_failure","action failure");Require(s->Call("open").result.code=="test_failure","failure leaves session usable");s->CloseControl();});
    Test("intermediate events then final result",[&]{auto s=start(L"events");auto r=s->Call("echo",{{"text","x"}},true);Require(r.result.ok&&r.events.size()==2,"events are not terminal");s->CloseControl();});
    Test("collected-only events cannot release a peer waiting on host reproduction",[&]{auto gate=root/L"collected-event.gate";auto s=start(L"event-gated",3000,{L"--test-event-gate",gate.wstring()});auto p=Retain(s->Process());Reject("timeout",[&]{s->Call("open",{},false,200);});Require(!fs::exists(gate),"host did not receive an early callback");Exited(p.get());});
    Test("event callback on caller outside locks releases waiting peer",[&]{
        auto gate=root/L"immediate-event.gate";auto s=start(L"event-gated",3000,{L"--test-event-gate",gate.wstring()});auto caller=GetCurrentThreadId();unsigned count=0;
        auto result=s->Call("open",{},false,2000,[&](const ControlMessage& event){Require(GetCurrentThreadId()==caller&&event.action=="overlay.ready"&&s->Failure().empty(),"callback thread and unlocked state");Reject("busy",[&]{s->Call("open");});++count;std::ofstream(gate)<<"ready";});
        Require(result.result.ok&&result.events.size()==1&&count==1,"event was immediate exactly once");s->Stop();
    });
    Test("ordered callbacks retain the same event history in result",[&]{auto s=start(L"event-ordered");std::vector<std::string> seen;auto result=s->Call("open",{},false,2000,[&](const ControlMessage& event){seen.push_back(event.values.at("state"));});Require(seen==std::vector<std::string>{"first","second"}&&result.events.size()==2&&result.events[0].action=="overlay.ready"&&result.events[1].action=="pin.request","event order");s->Stop();});
    Test("events are delivered even when final response never arrives",[&]{auto s=start(L"events-only");unsigned count=0;Reject("timeout",[&]{s->Call("open",{},false,200,[&](const ControlMessage&){++count;});});Require(count==2,"not deferred until final result");});
    Test("throwing event handler faults but retains a protected child",[&]{auto close=manifest;close.preparesClose=true;auto s=NativeSession::Start(close,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"events"});auto p=Retain(s->Process());Reject("event_handler_failed",[&]{s->Call("open",{},false,2000,[](const ControlMessage&){throw std::runtime_error("fixture callback");});});Require(s->Failure()=="event_handler_failed"&&WaitForSingleObject(p.get(),0)==WAIT_TIMEOUT,"callback fault preserves owner");Reject("close_not_allowed",[&]{s->Stop();});s.reset();Exited(p.get());});
    Test("slow callback timeout is detected on return without pretending preemption",[&]{
        auto s=start(L"events");Handle entered(CreateEventW(nullptr,TRUE,FALSE,nullptr)),release(CreateEventW(nullptr,TRUE,FALSE,nullptr)),returned(CreateEventW(nullptr,TRUE,FALSE,nullptr));Require(entered&&release&&returned,"create callback synchronization events");
        std::atomic<unsigned> entries=0,exits=0;std::atomic<ULONGLONG> enteredAt=0,exitedAt=0;std::string outcome;ULONGLONG returnedAt=0;auto began=GetTickCount64();
        std::jthread worker([&]{try{s->Call("open",{},false,2000,[&](const ControlMessage&){++entries;enteredAt=GetTickCount64();SetEvent(entered.get());if(WaitForSingleObject(release.get(),5000)!=WAIT_OBJECT_0)throw std::runtime_error("callback gate timeout");exitedAt=GetTickCount64();++exits;});outcome="success";}catch(const ControlChannelError& e){outcome=e.code;}catch(...){outcome="unexpected";}returnedAt=GetTickCount64();SetEvent(returned.get());});
        struct Release {HANDLE event;~Release(){SetEvent(event);}} releaseOnExit{release.get()};
        Require(WaitForSingleObject(entered.get(),3000)==WAIT_OBJECT_0,"fixture callback did not enter");Require(enteredAt.load()<began+2000,"fixture callback entered too late");
        Require(WaitForSingleObject(returned.get(),2100)==WAIT_TIMEOUT,"callback was preempted before gate release");auto releasedAt=GetTickCount64();SetEvent(release.get());Require(WaitForSingleObject(returned.get(),5000)==WAIT_OBJECT_0,"worker did not finish after release");worker.join();
        std::cout<<"CALLBACK_TIMING begin="<<began<<" entered="<<enteredAt<<" released="<<releasedAt<<" exited="<<exitedAt<<" returned="<<returnedAt<<" result="<<outcome<<'\n';
        Require(entries==1&&exits==1&&outcome=="timeout"&&exitedAt>=releasedAt&&returnedAt>=exitedAt,"callback completion and timeout ordering");
    });
    Test("timeout may precede the first callback",[&]{
        auto gate=root/L"callback-before.gate",marker=root/L"callback-before.marker";auto guarded=manifest;guarded.preparesClose=true;
        auto s=NativeSession::Start(guarded,peer,{{"language","zh-CN"}},3000,{L"--test-mode",L"callback-before-gate",L"--test-marker",marker.wstring(),L"--test-event-gate",gate.wstring()});
        Handle returned(CreateEventW(nullptr,TRUE,FALSE,nullptr));Require(bool(returned),"create pre-event completion event");std::atomic<unsigned> callbacks=0;std::string outcome;auto began=GetTickCount64();ULONGLONG returnedAt=0;
        std::jthread worker([&]{try{s->Call("open",{},false,2000,[&](const ControlMessage&){++callbacks;});outcome="success";}catch(const ControlChannelError& e){outcome=e.code;}catch(...){outcome="unexpected";}returnedAt=GetTickCount64();SetEvent(returned.get());});
        WaitFile(marker);auto markerAt=GetTickCount64();Require(markerAt<began+2000,"fixture request marker arrived too late");Require(WaitForSingleObject(returned.get(),5000)==WAIT_OBJECT_0,"pre-event call did not time out");worker.join();
        Require(outcome=="timeout"&&callbacks==0&&!fs::exists(gate),"timeout before callback ordering");{std::ofstream releaseFile(gate);Require(bool(releaseFile),"release peer gate");releaseFile<<"release";}
        auto deadline=GetTickCount64()+5000;int markerValue=0;while(GetTickCount64()<deadline){std::ifstream input(marker);if(input>>markerValue&&markerValue==2)break;Sleep(1);}Require(markerValue==2,"peer did not send the gated event");
        std::cout<<"BEFORE_CALLBACK_TIMING begin="<<began<<" marker="<<markerAt<<" returned="<<returnedAt<<" callback_count="<<callbacks<<" result="<<outcome<<" peer_sent_after_gate=1\n";
    });
    for(const auto& mode:{L"flood",L"byte-flood"})Test(("callback retains event budget "+Utf8(mode)).c_str(),[&]{auto s=start(mode);unsigned count=0;Reject("event_budget",[&]{s->Call("open",{},false,2000,[&](const ControlMessage&){++count;});});Require(count<=32,"delivery cannot bypass budget");});
    const std::vector<std::pair<std::wstring,std::string>> failures={{L"wrong-id","unexpected_reply"},{L"partial","incomplete_frame"},{L"oversized","oversized"},{L"bad-json","invalid_json"},{L"bad-utf8","invalid_utf8"},{L"wrong-version","incompatible_protocol"},{L"bad-output","undeclared_output"},{L"crash","peer_eof"},{L"silent","timeout"},{L"events-only","timeout"},{L"flood","event_budget"},{L"byte-flood","event_budget"}};
    for(const auto& [mode,code]:failures)Test(Utf8(mode).c_str(),[&]{auto s=start(mode);auto p=Retain(s->Process());Reject(code,[&]{s->Call("echo",{{"text","x"}},true,300);});s.reset();Exited(p.get());});
    Test("coalesced duplicate final reply",[&]{auto s=start(L"duplicate");auto p=Retain(s->Process());try{s->Call("open");}catch(const ControlChannelError& e){Require(e.code=="duplicate_reply"||e.code=="unexpected_reply","duplicate code");}Exited(p.get());Require(!s->Failure().empty(),"duplicate faults channel");});
    Test("late duplicate cannot complete next request",[&]{auto s=start(L"delayed-duplicate");auto p=Retain(s->Process());s->Call("open");Reject("unexpected_reply",[&]{s->Call("open");});Exited(p.get());});
    Test("overlapped blocked write deadline",[&]{auto s=start(L"no-read");auto p=Retain(s->Process());auto began=GetTickCount64();Reject("timeout",[&]{s->Call("echo",{{"text",std::string(60000,'x')}},true,200);});Require(GetTickCount64()-began<2000,"bounded write cancellation");s.reset();Exited(p.get());});
    for(const auto& [mode,code]:std::vector<std::pair<std::wstring,std::string>>{{L"no-connect","timeout"},{L"no-ready","ready_timeout"},{L"wrong-ready","expected_ready"},{L"rogue","peer_identity"}})Test(Utf8(mode).c_str(),[&]{
        auto pidfile=root/(mode+L".pid");Reject(code,[&]{start(mode,1000,{L"--test-pid-file",pidfile.wstring()});});
        DWORD pid=0;std::ifstream(pidfile)>>pid;Require(pid!=0,"failed startup actually spawned");Handle p(OpenProcess(SYNCHRONIZE,FALSE,pid));if(p)Exited(p.get());else Require(GetLastError()==ERROR_INVALID_PARAMETER,"startup process query");
    });
    Test("client verifies server PID",[&]{auto name=RandomPipeName();auto pipe=CreateServerPipe(name);Reject("server_identity",[&]{ConnectControlPipe(name,GetCurrentProcessId()+1);});});
    Test("stop acknowledgement without exit forces owned job",[&]{auto s=start(L"no-exit");auto p=Retain(s->Process());auto exit=s->Stop(200);Require(exit.forced,"forced stop");Exited(p.get());});
    Test("missing stop acknowledgement reaps owned child",[&]{auto s=start(L"ignore-stop");auto p=Retain(s->Process());Reject("timeout",[&]{s->Stop(200);});Exited(p.get());});
    Test("destructor reaps owned child",[&]{auto s=start();auto p=Retain(s->Process());s.reset();Exited(p.get());});
    Test("unrelated inheritable handle is not inherited",[&]{
        SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,TRUE};
        Handle event(CreateEventW(&attributes,TRUE,FALSE,nullptr));
        Require(static_cast<bool>(event),"probe event");
        auto s=start();
        Require(s->Call("open").result.ok,"peer ready");
        // An inherited handle has the same value in both processes. A peer can
        // independently reuse that value, so compare identities without signaling it.
        HANDLE raw=nullptr;
        if(DuplicateHandle(s->Process(),event.get(),GetCurrentProcess(),&raw,0,FALSE,DUPLICATE_SAME_ACCESS)){
            Handle other(raw);
            Require(!CompareObjectHandles(other.get(),event.get()),"probe must not be inherited");
        }else Require(GetLastError()==ERROR_INVALID_HANDLE,"inspect child handle slot");
        s->CloseControl();
    });
    Test("parallel call returns busy with no queue",[&]{auto marker=root/L"busy.marker";auto s=start(L"slow",3000,{L"--test-marker",marker.wstring()});auto first=std::async(std::launch::async,[&]{return s->Call("open");});WaitFile(marker);Reject("busy",[&]{s->Call("open");});Require(first.get().result.ok,"first call completes");s->CloseControl();});
    Test("rejected declaration does not execute or poison session",[&]{auto s=start();bool rejected=false;try{s->Call("undeclared");}catch(const ManifestError&){rejected=true;}Require(rejected,"undeclared action");Require(s->Call("open").result.ok,"usable after local rejection");s->CloseControl();});
    Test("argument quoting survives spaces quotes trailing slash",[&]{auto pidfile=root/L"with space.pid";auto s=start(L"normal",3000,{L"--unused",L"space \"quoted\" trailing\\",L"--test-pid-file",pidfile.wstring()});DWORD pid=0;std::ifstream(pidfile)>>pid;Require(pid==s->Pid(),"argument boundary");s->CloseControl();});
    Test("reserved endpoint argument rejected",[&]{Reject("reserved_argument",[&]{start(L"normal",3000,{L"--zbox-parent-pid",L"1"});});});
    Test("relative executable rejected",[&]{Reject("invalid_executable",[&]{NativeSession::Start(manifest,L"relative.exe");});});
    Test("missing executable rejected",[&]{Reject("invalid_executable",[&]{NativeSession::Start(manifest,root/L"absent.exe");});});
    Test("invalid image returns without loader dialog and restores error mode",[&]{auto path=root/L"invalid.exe";std::ofstream(path)<<"not executable";DWORD previous=0;Check(SetThreadErrorMode(0,&previous),"default error mode");struct Restore{DWORD value;~Restore(){SetThreadErrorMode(value,nullptr);}} restore{previous};auto began=GetTickCount64();Reject("process_create",[&]{NativeSession::Start(manifest,path);});Require(GetThreadErrorMode()==0,"restore launching thread mode");Require(GetTickCount64()-began<2000,"bounded loader failure");});
    Test("Web container uses the shared process channel",[&]{auto web=manifest;web.runtime="web";auto session=NativeSession::Start(web,peer,{{"language","zh-CN"}});session->Stop();});
    Test("declared close protection starts before the first business call",[&]{
        auto close=manifest;close.preparesClose=true;auto s=NativeSession::Start(close,peer,{{"language","zh-CN"}});
        Reject("close_not_allowed",[&]{s->Stop();});Reject("close_not_allowed",[&]{s->CloseControl();});
        Require(s->Call("open").result.ok,"ordinary business remains usable");s->BeginPrepareClose();Require(s->WaitPrepareClose()==ClosePreparation::Allowed,"permission");s->Stop();
        Reject("invalid_executable",[&]{NativeSession::Start(close,root/L"missing.exe");});
    });
    for(const auto& [mode,code]:std::vector<std::pair<std::wstring,std::string>>{{L"silent","timeout"},{L"bad-json","invalid_json"},{L"wrong-id","unexpected_reply"}})
        Test(("declared protection first action "+Utf8(mode)).c_str(),[&]{auto close=manifest;close.preparesClose=true;auto s=NativeSession::Start(close,peer,{{"language","zh-CN"}},3000,{L"--test-mode",mode});auto p=Retain(s->Process());Reject(code,[&]{s->Call("open",{},false,200);});Require(WaitForSingleObject(p.get(),0)==WAIT_TIMEOUT,"unconsenting process killed");Reject("close_not_allowed",[&]{s->Stop();});s.reset();Exited(p.get());});
    Test("declared protected startup failure still reaps unready child",[&]{auto close=manifest;close.preparesClose=true;auto marker=root/L"protected-start.pid";Reject("ready_timeout",[&]{NativeSession::Start(close,peer,{{"language","zh-CN"}},500,{L"--test-mode",L"no-ready",L"--test-pid-file",marker.wstring()});});DWORD pid=0;std::ifstream(marker)>>pid;Require(pid!=0,"child spawned");Handle p(OpenProcess(SYNCHRONIZE,FALSE,pid));if(p)Exited(p.get());else Require(GetLastError()==ERROR_INVALID_PARAMETER,"startup reaped");});
    Test("parent process crash kills child via noninherited job",[&]{
        auto pidfile=root/L"broker.pid";auto exe=fs::absolute(argv[0]);auto command=L"\""+exe.wstring()+L"\" --broker \""+peer.wstring()+L"\" \""+pidfile.wstring()+L"\"";
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process),"broker");Child broker{Handle(process.hProcess)};Handle thread(process.hThread);
        WaitFile(pidfile);DWORD pid=0;auto deadline=GetTickCount64()+1000;do{std::ifstream(pidfile)>>pid;if(!pid)Sleep(10);}while(!pid&&GetTickCount64()<deadline);
        Handle child(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));Require(static_cast<bool>(child),"broker child live");Require(WaitForSingleObject(child.get(),0)==WAIT_TIMEOUT,"child starts alive");Check(TerminateProcess(broker.process.get(),73),"simulate broker crash");Exited(broker.process.get());Exited(child.get());
    });
    Test("30 warm process lifecycle samples",[&]{
        for(int i=0;i<3;++i){auto s=start();s->Call("open");s->Stop();}
        std::ofstream output{fs::path(argv[2])};auto handles=Handles(),threads=Threads();auto memory=PrivateBytes();
        output<<"{\"configuration\":\"Release\",\"scenario\":\"isolated native test peer\",\"full_p0_protocol\":false,\"warmups\":3,\"handles_before\":"<<handles<<",\"threads_before\":"<<threads<<",\"private_bytes_before\":"<<memory<<",\"samples\":[";
        using Clock=std::chrono::steady_clock;auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};
        for(int i=0;i<30;++i){auto a=Clock::now();auto s=start();auto b=Clock::now();auto p=Retain(s->Process());Require(s->Call("open").result.ok,"sample open");auto c=Clock::now();auto exit=s->Stop();auto d=Clock::now();Require(!exit.forced&&exit.exitCode==0,"sample stop");Exited(p.get());p.reset();s.reset();auto current=Handles();Require(current<=handles,"handle growth");Require(Threads()<=threads,"thread growth");if(i)output<<',';output<<"{\"round\":"<<i+1<<",\"start_ms\":"<<ms(a,b)<<",\"call_ms\":"<<ms(b,c)<<",\"stop_ms\":"<<ms(c,d)<<",\"handles_after\":"<<current<<",\"private_bytes_after\":"<<PrivateBytes()<<'}';}
        output<<"],\"handles_after\":"<<Handles()<<",\"threads_after\":"<<Threads()<<",\"private_bytes_after\":"<<PrivateBytes()<<"}\n";
    });
    // Only the unique directory created by this test is removed.
    fs::remove_all(root);std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
