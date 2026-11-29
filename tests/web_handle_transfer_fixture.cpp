// Synthetic cross-process read-only handle transfer. Not a product runner.
#include "../src/plugin_channel.hpp"
#include "../src/ipc.hpp"
#include "../src/plugin_install.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <vector>
using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
ControlMessage ReadOne(HANDLE pipe){ControlMessageDecoder decoder;std::array<char,8192> data{};auto deadline=GetTickCount64()+5000;for(;;){auto n=ControlTransfer(pipe,data.data(),static_cast<DWORD>(data.size()),false,deadline,nullptr);auto m=decoder.Append({data.data(),n});if(!m.empty()){Require(m.size()==1,"extra message");return m.front();}}}
void Send(HANDLE pipe,const ControlMessage& m){SendControl(pipe,m,GetTickCount64()+5000,nullptr);}
std::map<std::string,std::string> Identity(HANDLE file){BY_HANDLE_FILE_INFORMATION i{};Check(GetFileInformationByHandle(file,&i),"file identity");return {{"volume",std::to_string(i.dwVolumeSerialNumber)},{"high",std::to_string(i.nFileIndexHigh)},{"low",std::to_string(i.nFileIndexLow)}};}
int Child(){
    auto parent=static_cast<DWORD>(std::stoul(Argument(L"--zbox-parent-pid")));auto pipe=ConnectControlPipe(Argument(L"--zbox-control-pipe"),parent);
    auto bootstrap=ReadOne(pipe.get());if(bootstrap.id!="bootstrap"||bootstrap.action!="bootstrap"||bootstrap.values!=std::map<std::string,std::string>{{"id","example.synthetic-web"},{"entry","index.html"}})return 2;
    auto executable=ExeDirectory()/L"web-handle-transfer.exe";auto cmd=L"\""+executable.wstring()+L"\" --descendant 1";STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};
    Check(CreateProcessW(executable.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,executable.parent_path().c_str(),&startup,&child),"spawn descendant");Handle childProcess(child.hProcess),childThread(child.hThread);
    Send(pipe.get(),{1,"ready","ready",{{"descendant",std::to_string(child.dwProcessId)}}});
    for(;;){auto m=ReadOne(pipe.get());if(m.action=="stop")return 0;if(m.action!="resource.handle"||m.values.size()!=4)return 3;
        auto raw=static_cast<uintptr_t>(std::stoull(m.values.at("handle")));Handle file(reinterpret_cast<HANDLE>(raw));std::string status="invalid_handle";
        if(file&&GetFileType(file.get())==FILE_TYPE_DISK){
            auto expected=m.values;expected.erase("handle");
            if(Identity(file.get())!=expected)status="identity_mismatch";
            else{
                BY_HANDLE_FILE_INFORMATION info{};Check(GetFileInformationByHandle(file.get(),&info),"info");
                if(info.nFileSizeHigh||info.nFileSizeLow>1024*1024)return 4;
                LARGE_INTEGER zero{};Check(SetFilePointerEx(file.get(),zero,nullptr,FILE_BEGIN),"seek");std::vector<char> bytes(info.nFileSizeLow);DWORD count=0;Check(ReadFile(file.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr),"read");
                const std::string marker="JSON\xe5\x8a\xa9\xe6\x89\x8b";bool match=count==bytes.size()&&std::search(bytes.begin(),bytes.end(),marker.begin(),marker.end())!=bytes.end();
                DWORD written=0;char probe='x';BOOL wrote=WriteFile(file.get(),&probe,1,&written,nullptr);status=match&&!wrote&&GetLastError()==ERROR_ACCESS_DENIED?"matched_readonly":"unexpected_access";
            }
        }
        Send(pipe.get(),{1,m.id,"resource.checked",{{"status",status}}});
    }
}
struct Process {
    Handle pipe,job,process,thread;
    explicit Process(const fs::path& exe){auto name=RandomPipeName();pipe=CreateServerPipe(name);job=Handle(CreateJobObjectW(nullptr,nullptr));Require(bool(job),"job");JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;Check(SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"job limits");auto cmd=L"\""+exe.wstring()+L"\" --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId());STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION info{};Check(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,exe.parent_path().c_str(),&startup,&info),"spawn");process=Handle(info.hProcess);thread=Handle(info.hThread);if(!AssignProcessToJobObject(job.get(),process.get())){TerminateProcess(process.get(),1);throw std::runtime_error("assign job");}Require(ResumeThread(thread.get())!=static_cast<DWORD>(-1),"resume");AcceptPipe(pipe.get(),info.dwProcessId);BOOL inJob=FALSE;Check(IsProcessInJob(process.get(),job.get(),&inJob),"job membership");Require(inJob!=FALSE,"wrong job");}
    void Stop(){Send(pipe.get(),{1,"stop","stop",{}});Require(WaitForSingleObject(process.get(),5000)==WAIT_OBJECT_0,"child exit");DWORD code=0;Check(GetExitCodeProcess(process.get(),&code),"exit code");Require(code==0,"child failure");}
};
}
int wmain(){
    try{
        if(Argument(L"--descendant")==L"1"){Sleep(INFINITE);return 0;}
        if(!Argument(L"--zbox-control-pipe").empty())return Child();
        auto directory=ExeDirectory(),exe=directory/L"web-handle-transfer.exe",root=directory/(L"transfer-run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));Require(fs::create_directory(root),"root");
        auto data=root/L"data",staging=root/L"staging";Require(fs::create_directory(data)&&fs::create_directory(staging),"dirs");HostCompatibility host{"0.1.0","windows-x86_64",1};
        auto prepared=PreparePluginPackage(directory/L"fixture-payload"/L"synthetic.zhplugin",staging,host,PackageSource::LocalImport);PluginInstaller::Install(prepared,data,host,InstallIntent::Install);PluginInstaller::SetEnabled(data,"example.synthetic-web",true);
        auto lease=std::make_unique<InstalledPluginLease>(PluginInstaller::AcquireForRun(data,"example.synthetic-web",host));
        auto path=data/L"plugins"/L"example.synthetic-web"/L"current"/L"index.html";Handle original(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));Require(bool(original),"original");auto expected=Identity(original.get());
        auto blocked=[&]{try{PluginInstaller::SetEnabled(data,"example.synthetic-web",false);}catch(const InstallError& e){return e.code=="running_state_requires_close";}return false;};
        {Process child(exe);Send(child.pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.synthetic-web"},{"entry","index.html"}}});auto ready=ReadOne(child.pipe.get());Require(ready.action=="ready","ready");
            DWORD descendantPid=static_cast<DWORD>(std::stoul(ready.values.at("descendant")));Handle descendant(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,descendantPid));Require(bool(descendant),"descendant handle");BOOL inJob=FALSE;Check(IsProcessInJob(descendant.get(),child.job.get(),&inJob),"descendant job");Require(inJob!=FALSE,"descendant outside job");
            auto check=[&](const char* id,bool wrong){HANDLE remote{};Check(DuplicateHandle(GetCurrentProcess(),original.get(),child.process.get(),&remote,0,FALSE,DUPLICATE_SAME_ACCESS),"duplicate read-only handle");auto args=expected;args["handle"]=std::to_string(reinterpret_cast<uintptr_t>(remote));if(wrong)args["low"]=args["low"]=="0"?"1":"0";Send(child.pipe.get(),{1,id,"resource.handle",args});auto reply=ReadOne(child.pipe.get());Require(reply.id==id&&reply.values.at("status")==std::string(wrong?"identity_mismatch":"matched_readonly"),"handle response");};
            check("normal",false);check("wrong-id",true);
            auto bad=expected;bad["handle"]="1";Send(child.pipe.get(),{1,"bad-handle","resource.handle",bad});auto reply=ReadOne(child.pipe.get());Require(reply.values.at("status")=="invalid_handle","invalid handle accepted");
            Require(blocked(),"live lease");child.Stop();Require(WaitForSingleObject(descendant.get(),0)==WAIT_TIMEOUT&&blocked(),"descendant lease");
            child.job.reset();Require(WaitForSingleObject(descendant.get(),5000)==WAIT_OBJECT_0&&blocked(),"descendant cleanup");
        }
        original.reset();lease.reset();Require(!PluginInstaller::SetEnabled(data,"example.synthetic-web",false).enabled,"lease release");
        std::cout<<"PASS real lease, readonly cross-process handle, mismatch, invalid handle and descendant cleanup\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
