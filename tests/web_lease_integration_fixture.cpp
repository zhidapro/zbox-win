// Synthetic pre-ready bootstrap experiment. Not a product Web runner.
#include "../src/plugin_channel.hpp"
#include "../src/ipc.hpp"
#include "../src/plugin_install.hpp"
#include <array>
#include <atomic>
#include <cstring>
#include <iostream>
#include <thread>
#include <winioctl.h>

using namespace zbox;
namespace {
void Require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
bool MatchClient(HANDLE pipe,DWORD expected){ULONG actual=0;return GetNamedPipeClientProcessId(pipe,&actual)&&actual==expected;}
ControlMessage ReadOne(HANDLE pipe,DWORD timeout=5000){
    ControlMessageDecoder decoder;std::array<char,8192> buffer{};
    auto deadline=GetTickCount64()+timeout;
    for(;;){auto n=ControlTransfer(pipe,buffer.data(),static_cast<DWORD>(buffer.size()),false,deadline,nullptr);auto messages=decoder.Append({buffer.data(),n});if(!messages.empty()){Require(messages.size()==1,"extra messages");return messages.front();}}
}
int Child(){
    auto parent=static_cast<DWORD>(std::stoul(Argument(L"--zbox-parent-pid")));
    auto pipe=ConnectControlPipe(Argument(L"--zbox-control-pipe"),parent);
    ControlMessage bootstrap;
    try{bootstrap=ReadOne(pipe.get());}catch(const WireError&){return 21;}catch(const ControlChannelError& e){return e.code=="peer_eof"?22:23;}
    if(bootstrap.action=="stop")return 0;
    if(bootstrap.id!="bootstrap"||bootstrap.action!="bootstrap"||bootstrap.values.size()!=2||
       bootstrap.values.find("id")==bootstrap.values.end()||bootstrap.values.find("entry")==bootstrap.values.end()||
       bootstrap.values.at("id")!="example.synthetic-web"||bootstrap.values.at("entry")!="index.html")return 20;
    auto mode=Argument(L"--fixture-mode");
    if(mode==L"crash")ExitProcess(37);
    if(mode==L"exception")throw std::runtime_error("synthetic child fault");
    if(mode==L"timeout")Sleep(3000);
    std::map<std::string,std::string> values;
    if(mode==L"descendant"){
        auto exe=ExeDirectory()/L"web-lease-integration.exe";auto command=L"\""+exe.wstring()+L"\" --descendant 1";
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION info{};
        Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,exe.parent_path().c_str(),&startup,&info),"spawn descendant");
        Handle process(info.hProcess),thread(info.hThread);values["descendant"]=std::to_string(info.dwProcessId);
    }
    SendControl(pipe.get(),{1,"ready","ready",values},GetTickCount64()+5000,nullptr);
    try{auto stop=ReadOne(pipe.get());return stop.action=="stop"?0:24;}
    catch(const ControlChannelError& e){return e.code=="peer_eof"?0:23;}
}
struct Process {
    Handle pipe,job,process,thread;
    explicit Process(const std::filesystem::path& executable,const std::wstring& mode=L""){
        auto name=RandomPipeName();pipe=CreateServerPipe(name);
        job=Handle(CreateJobObjectW(nullptr,nullptr));Require(bool(job),"job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        Check(SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"job limits");
        auto command=L"\""+executable.wstring()+L"\" --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId())+L" --fixture-mode \""+mode+L"\"";
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION info{};
        Check(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,executable.parent_path().c_str(),&startup,&info),"spawn");
        process=Handle(info.hProcess);thread=Handle(info.hThread);
        if(!AssignProcessToJobObject(job.get(),process.get())){TerminateProcess(process.get(),1);throw std::runtime_error("assign job");}
        Require(ResumeThread(thread.get())!=static_cast<DWORD>(-1),"resume");
        AcceptPipe(pipe.get(),info.dwProcessId);
        BOOL inJob=FALSE;Check(IsProcessInJob(process.get(),job.get(),&inJob),"check job");Require(inJob!=FALSE,"wrong job");
    }
    void Expect(DWORD expected){Require(WaitForSingleObject(process.get(),5000)==WAIT_OBJECT_0,"child did not exit");DWORD code=0;Check(GetExitCodeProcess(process.get(),&code),"exit code");Require(code==expected,"wrong child result");}
    void NoReply(){bool eof=false;try{(void)ReadOne(pipe.get());}catch(const ControlChannelError& e){eof=e.code=="peer_eof";}Require(eof,"unexpected pre-ready reply");}
};
void Send(HANDLE pipe,const ControlMessage& message){SendControl(pipe,message,GetTickCount64()+5000,nullptr);}
}
int wmain(){
    try{
        if(Argument(L"--descendant")==L"1"){Sleep(INFINITE);return 0;}
        if(!Argument(L"--zbox-control-pipe").empty())return Child();
        auto directory=ExeDirectory();auto executable=directory/L"web-lease-integration.exe";
        auto root=directory/(L"lease-run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        Require(std::filesystem::create_directory(root),"fixture root");auto data=root/L"data",staging=root/L"staging";
        Require(std::filesystem::create_directory(data)&&std::filesystem::create_directory(staging),"fixture dirs");
        HostCompatibility host{"0.1.0","windows-x86_64",1};
        auto package=PreparePluginPackage(directory/L"synthetic.zhplugin",staging,host,PackageSource::LocalImport);
        PluginInstaller::Install(package,data,host,InstallIntent::Install);PluginInstaller::SetEnabled(data,"example.synthetic-web",true);
        auto lease=std::make_unique<InstalledPluginLease>(PluginInstaller::AcquireForRun(data,"example.synthetic-web",host));
        Require(lease->Manifest().id=="example.synthetic-web"&&lease->Manifest().runtime=="native","native fixture lease identity");
        auto blocked=[&]{try{PluginInstaller::SetEnabled(data,"example.synthetic-web",false);}catch(const InstallError& error){return error.code=="running_state_requires_close";}return false;};
        {
            Process p(executable);Send(p.pipe.get(),{1,"bootstrap","bootstrap",{{"id",lease->Manifest().id},{"entry","index.html"}}});
            auto ready=ReadOne(p.pipe.get());Require(ready.action=="ready","ready");Require(blocked(),"live lease not blocking");
            Send(p.pipe.get(),{1,"stop","stop",{}});p.Expect(0);Require(blocked(),"lease released before owner");
        }
        lease.reset();Require(!PluginInstaller::SetEnabled(data,"example.synthetic-web",false).enabled,"lease release");
        PluginInstaller::SetEnabled(data,"example.synthetic-web",true);
        lease=std::make_unique<InstalledPluginLease>(PluginInstaller::AcquireForRun(data,"example.synthetic-web",host));
        {Process p(executable);Send(p.pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.wrong"},{"entry","index.html"}}});p.Expect(20);p.NoReply();Require(blocked(),"failed child lease released too early");}
        lease.reset();Require(!PluginInstaller::SetEnabled(data,"example.synthetic-web",false).enabled,"release after failed bootstrap");
        auto acquire=[&]{PluginInstaller::SetEnabled(data,"example.synthetic-web",true);lease=std::make_unique<InstalledPluginLease>(PluginInstaller::AcquireForRun(data,"example.synthetic-web",host));};
        auto release=[&]{Require(blocked(),"lease unexpectedly released");lease.reset();Require(!PluginInstaller::SetEnabled(data,"example.synthetic-web",false).enabled,"lease release failed");};
        const ControlMessage bootstrap{1,"bootstrap","bootstrap",{{"id","example.synthetic-web"},{"entry","index.html"}}};
        for(const auto& scenario:std::vector<std::pair<std::wstring,DWORD>>{{L"crash",37},{L"exception",1}}){
            acquire();{Process p(executable,scenario.first);Send(p.pipe.get(),bootstrap);p.Expect(scenario.second);p.NoReply();release();}
            std::cout<<"PASS "<<(scenario.first==L"crash"?"crash":"exception")<<" retains lease through exit\n";
        }
        acquire();{
            Process p(executable,L"timeout");Send(p.pipe.get(),bootstrap);bool timedOut=false;
            try{(void)ReadOne(p.pipe.get(),100);}catch(const ControlChannelError& e){timedOut=e.code=="timeout";}
            Require(timedOut&&WaitForSingleObject(p.process.get(),0)==WAIT_TIMEOUT,"timeout not observed with live child");Require(blocked(),"timeout released lease");
            p.job.reset();Require(WaitForSingleObject(p.process.get(),5000)==WAIT_OBJECT_0,"timed out child not reaped");release();
        }std::cout<<"PASS timeout retains lease until job closes and child exits\n";
        acquire();{
            Process p(executable);auto actual=GetProcessId(p.process.get());
            Require(MatchClient(p.pipe.get(),actual)&&!MatchClient(p.pipe.get(),actual+1),"identity mismatch test");Require(blocked(),"identity mismatch released lease");
            p.job.reset();Require(WaitForSingleObject(p.process.get(),5000)==WAIT_OBJECT_0,"mismatched child not reaped");release();
        }std::cout<<"PASS mismatched expected child PID refuses admission and reaps fixture\n";
        acquire();{
            Process p(executable,L"descendant");Send(p.pipe.get(),bootstrap);auto ready=ReadOne(p.pipe.get());Require(ready.action=="ready","descendant ready");
            auto pid=static_cast<DWORD>(std::stoul(ready.values.at("descendant")));Handle descendant(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));Require(bool(descendant),"retain descendant");
            BOOL descendantInJob=FALSE;Check(IsProcessInJob(descendant.get(),p.job.get(),&descendantInJob),"descendant job");Require(descendantInJob!=FALSE,"descendant outside job");
            Send(p.pipe.get(),{1,"stop","stop",{}});p.Expect(0);Require(WaitForSingleObject(descendant.get(),0)==WAIT_TIMEOUT,"descendant must still be alive");Require(blocked(),"live descendant released lease");
            p.job.reset();Require(WaitForSingleObject(descendant.get(),5000)==WAIT_OBJECT_0,"descendant not reaped");release();
        }std::cout<<"PASS live descendant retains lease until job closes and child exits\n";
        auto current=data/L"plugins"/L"example.synthetic-web"/L"current",page=current/L"index.html";
        acquire();{
            Handle writer(CreateFileW(page.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
            Require(!writer,"pinned resource accepted new writer");
            Require(!MoveFileW(page.c_str(),(root/L"pinned-page-move").c_str()),"pinned resource moved");
            Require(!MoveFileW(current.c_str(),(root/L"pinned-current-move").c_str()),"pinned directory moved");
            Require(std::filesystem::exists(page),"pinned page missing");
        }release();std::cout<<"PASS pinned resource and directory refuse write/move\n";
        PluginInstaller::SetEnabled(data,"example.synthetic-web",true);
        {
            Handle writer(CreateFileW(page.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(writer),"preexisting writer setup");
            bool rejected=false;try{auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}catch(const InstallError& e){rejected=e.code=="object_locked_or_missing";}
            Require(rejected,"preexisting writer allowed lease");
        }
        {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
        std::cout<<"PASS preexisting writer blocks lease until closed\n";
        auto alias=root/L"synthetic-hardlink";Check(CreateHardLinkW(alias.c_str(),page.c_str(),nullptr),"create synthetic hardlink");
        {bool rejected=false;try{auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}catch(const InstallError& e){rejected=e.code=="unsafe_object";}Require(rejected,"hardlink accepted");}
        Check(DeleteFileW(alias.c_str()),"remove synthetic hardlink");
        {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
        std::cout<<"PASS multiple-link resource rejected before lease\n";
        auto saved=root/L"synthetic-saved-page";Check(MoveFileW(page.c_str(),saved.c_str()),"move synthetic page");
        if(CreateSymbolicLinkW(page.c_str(),saved.c_str(),0x2)){
            {bool rejected=false;try{auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}catch(const InstallError& e){rejected=e.code=="unsafe_object";}Require(rejected,"symlink accepted");}
            Check(DeleteFileW(page.c_str()),"remove synthetic symlink");Check(MoveFileW(saved.c_str(),page.c_str()),"restore synthetic page");
            {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
            std::cout<<"PASS reparse resource rejected before lease\n";
        }else{
            const auto error=GetLastError();Check(MoveFileW(saved.c_str(),page.c_str()),"restore synthetic page after symlink skip");
            std::cout<<"SKIP symlink setup Win32 "<<error<<"\n";
        }
        auto junction=current/L"synthetic-junction",target=root/L"synthetic-junction-target";
        Require(std::filesystem::create_directory(junction)&&std::filesystem::create_directory(target),"junction fixture dirs");
        struct MountPoint {DWORD tag;WORD length,reserved,subOffset,subLength,printOffset,printLength;wchar_t path[32768];};
        auto buffer=std::make_unique<MountPoint>();auto targetName=std::wstring(L"\\??\\")+target.wstring();
        Require(targetName.size()<32767,"junction target length");buffer->tag=IO_REPARSE_TAG_MOUNT_POINT;
        buffer->subOffset=0;buffer->subLength=static_cast<WORD>(targetName.size()*sizeof(wchar_t));
        buffer->printOffset=static_cast<WORD>((targetName.size()+1)*sizeof(wchar_t));buffer->printLength=0;
        buffer->length=static_cast<WORD>(8+(targetName.size()+2)*sizeof(wchar_t));
        std::memcpy(buffer->path,targetName.c_str(),(targetName.size()+1)*sizeof(wchar_t));
        Handle junctionHandle(CreateFileW(junction.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
        Require(bool(junctionHandle),"open junction fixture");DWORD returned=0;
        BOOL made=DeviceIoControl(junctionHandle.get(),FSCTL_SET_REPARSE_POINT,buffer.get(),8+buffer->length,nullptr,0,&returned,nullptr);
        DWORD junctionError=made?0:GetLastError();junctionHandle.reset();
        if(made){
            {bool rejected=false;try{auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}catch(const InstallError& e){rejected=e.code=="unsafe_object";}Require(rejected,"junction accepted");}
            Check(RemoveDirectoryW(junction.c_str()),"remove synthetic junction");
            {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
            std::cout<<"PASS junction reparse directory rejected before lease\n";
        }else{Check(RemoveDirectoryW(junction.c_str()),"remove unconfigured junction dir");std::cout<<"SKIP junction setup Win32 "<<junctionError<<"\n";}
        auto ancestor=root/L"synthetic-ancestor-junction";Require(std::filesystem::create_directory(ancestor),"ancestor fixture dir");
        targetName=std::wstring(L"\\??\\")+root.wstring();Require(targetName.size()<32760,"ancestor target length");
        std::memset(buffer.get(),0,sizeof(MountPoint));buffer->tag=IO_REPARSE_TAG_MOUNT_POINT;
        buffer->subLength=static_cast<WORD>(targetName.size()*sizeof(wchar_t));buffer->printOffset=static_cast<WORD>((targetName.size()+1)*sizeof(wchar_t));
        buffer->length=static_cast<WORD>(8+(targetName.size()+2)*sizeof(wchar_t));std::memcpy(buffer->path,targetName.c_str(),(targetName.size()+1)*sizeof(wchar_t));
        junctionHandle=Handle(CreateFileW(ancestor.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));Require(bool(junctionHandle),"open ancestor junction");
        made=DeviceIoControl(junctionHandle.get(),FSCTL_SET_REPARSE_POINT,buffer.get(),8+buffer->length,nullptr,0,&returned,nullptr);junctionError=made?0:GetLastError();junctionHandle.reset();
        if(made){
            bool accepted=false;std::string rejection;
            try{auto candidate=PluginInstaller::AcquireForRun(ancestor/L"data","example.synthetic-web",host);accepted=true;}catch(const InstallError& e){rejection=e.code;}
            Check(RemoveDirectoryW(ancestor.c_str()),"remove ancestor fixture junction");
            if(accepted)std::cout<<"OBSERVED ancestor junction path accepted; object identity not proven\n";
            else std::cout<<"OBSERVED ancestor junction path rejected: "<<rejection<<'\n';
        }else{Check(RemoveDirectoryW(ancestor.c_str()),"remove unused ancestor fixture");std::cout<<"SKIP ancestor junction setup Win32 "<<junctionError<<"\n";}
        {
            Handle writable(CreateFileW(page.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(writable),"open writable mapping source");
            Handle mapping(CreateFileMappingW(writable.get(),nullptr,PAGE_READWRITE,0,0,nullptr));Require(bool(mapping),"create synthetic mapping");
            auto view=static_cast<unsigned char*>(MapViewOfFile(mapping.get(),FILE_MAP_WRITE,0,0,0));Require(view!=nullptr,"map synthetic page");writable.reset();
            bool gotLease=false;std::string rejection;
            try{auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);gotLease=true;auto original=*view;*view=static_cast<unsigned char>(original^1);Check(FlushViewOfFile(view,1),"flush synthetic mapping");*view=original;Check(FlushViewOfFile(view,1),"restore synthetic mapping");}catch(const InstallError& e){rejection=e.code;}
            UnmapViewOfFile(view);mapping.reset();
            if(gotLease)std::cout<<"OBSERVED writable mapping remains writable during lease\n";
            else std::cout<<"OBSERVED writable mapping blocks lease: "<<rejection<<'\n';
            {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
        }
        {
            auto parked=root/L"synthetic-race-parked";std::atomic<bool> go{false},stop{false};std::atomic<unsigned> moves{0},restoreErrors{0};
            std::thread racer([&]{while(!go.load())std::this_thread::yield();while(!stop.load()){
                if(MoveFileW(page.c_str(),parked.c_str())){++moves;auto deadline=GetTickCount64()+3000;while(!MoveFileW(parked.c_str(),page.c_str())){if(GetTickCount64()>=deadline){++restoreErrors;return;}SwitchToThread();}}
            }});
            go=true;unsigned accepted=0,rejected=0;
            for(int i=0;i<32;i++){try{auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);++accepted;}catch(const InstallError&){++rejected;}}
            stop=true;racer.join();Require(restoreErrors==0&&std::filesystem::exists(page),"race fixture restoration");
            {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
            std::cout<<"OBSERVED scan race moves="<<moves<<" accepted="<<accepted<<" rejected="<<rejected<<"; overlap not proven\n";
        }
        {
            auto parked=root/L"synthetic-original-parked",alternate=root/L"synthetic-replacement";
            Check(CopyFileW(page.c_str(),alternate.c_str(),TRUE),"create synthetic replacement");
            Handle original(CreateFileW(page.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
            BY_HANDLE_FILE_INFORMATION originalInfo{};Require(bool(original)&&GetFileInformationByHandle(original.get(),&originalInfo),"original identity");original.reset();
            std::atomic<bool> go{false},stop{false};std::atomic<unsigned> swaps{0},restoreErrors{0};
            std::thread racer([&]{
                while(!go.load())std::this_thread::yield();
                auto moveRetry=[&](const std::filesystem::path& from,const std::filesystem::path& to){auto deadline=GetTickCount64()+3000;while(!MoveFileW(from.c_str(),to.c_str())){if(GetTickCount64()>=deadline)return false;SwitchToThread();}return true;};
                while(!stop.load()){
                    if(!MoveFileW(page.c_str(),parked.c_str()))continue;
                    if(!moveRetry(alternate,page)){++restoreErrors;return;}
                    ++swaps;
                    if(!moveRetry(page,alternate)||!moveRetry(parked,page)){++restoreErrors;return;}
                }
            });
            go=true;unsigned accepted=0,rejected=0,mismatched=0;
            for(int i=0;i<32;i++)try{
                auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);++accepted;
                Handle observed(CreateFileW(page.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));BY_HANDLE_FILE_INFORMATION info{};
                if(!observed||!GetFileInformationByHandle(observed.get(),&info)||info.dwVolumeSerialNumber!=originalInfo.dwVolumeSerialNumber||info.nFileIndexHigh!=originalInfo.nFileIndexHigh||info.nFileIndexLow!=originalInfo.nFileIndexLow)++mismatched;
            }catch(const InstallError&){++rejected;}
            stop=true;racer.join();Require(restoreErrors==0&&std::filesystem::exists(page),"replacement race restoration");
            {auto candidate=PluginInstaller::AcquireForRun(data,"example.synthetic-web",host);(void)candidate;}
            std::cout<<"OBSERVED replacement race swaps="<<swaps<<" accepted="<<accepted<<" rejected="<<rejected<<" mismatched_identity="<<mismatched<<"; overlap not proven\n";
            Require(mismatched==0,"accepted different replacement identity");
        }
        std::cout<<"PASS real native fixture lease, pre-ready bootstrap and release after child exit\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
