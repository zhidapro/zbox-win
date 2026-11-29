// Controlled filesystem identity experiment; not a product Web resource loader.
#include "../src/plugin_channel.hpp"
#include "../src/ipc.hpp"
#include "../src/plugin_install.hpp"
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <winioctl.h>
using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
ControlMessage ReadOne(HANDLE pipe){ControlMessageDecoder decoder;std::array<char,8192> buffer{};auto deadline=GetTickCount64()+5000;for(;;){auto n=ControlTransfer(pipe,buffer.data(),static_cast<DWORD>(buffer.size()),false,deadline,nullptr);auto messages=decoder.Append({buffer.data(),n});if(!messages.empty()){Require(messages.size()==1,"extra messages");return messages.front();}}}
void Send(HANDLE pipe,const ControlMessage& message){SendControl(pipe,message,GetTickCount64()+5000,nullptr);}
bool Junction(const fs::path& junction,const fs::path& target){
    struct Mount {DWORD tag;WORD length,reserved,subOffset,subLength,printOffset,printLength;wchar_t path[32768];};
    auto buffer=std::make_unique<Mount>();auto name=std::wstring(L"\\??\\")+target.wstring();Require(name.size()<32760,"target too long");
    buffer->tag=IO_REPARSE_TAG_MOUNT_POINT;buffer->subLength=static_cast<WORD>(name.size()*sizeof(wchar_t));
    buffer->printOffset=static_cast<WORD>((name.size()+1)*sizeof(wchar_t));buffer->length=static_cast<WORD>(8+(name.size()+2)*sizeof(wchar_t));
    std::memcpy(buffer->path,name.c_str(),(name.size()+1)*sizeof(wchar_t));
    Handle handle(CreateFileW(junction.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));Require(bool(handle),"junction open");
    DWORD bytes=0;return DeviceIoControl(handle.get(),FSCTL_SET_REPARSE_POINT,buffer.get(),8+buffer->length,nullptr,0,&bytes,nullptr)!=FALSE;
}
std::map<std::string,std::string> Identity(HANDLE file){BY_HANDLE_FILE_INFORMATION info{};Check(GetFileInformationByHandle(file,&info),"file identity");return {{"volume",std::to_string(info.dwVolumeSerialNumber)},{"high",std::to_string(info.nFileIndexHigh)},{"low",std::to_string(info.nFileIndexLow)}};}
int Child(){
    auto parent=static_cast<DWORD>(std::stoul(Argument(L"--zbox-parent-pid")));auto pipe=ConnectControlPipe(Argument(L"--zbox-control-pipe"),parent);
    auto boot=ReadOne(pipe.get());if(boot.action!="bootstrap"||boot.id!="bootstrap"||boot.values!=std::map<std::string,std::string>{{"id","example.synthetic-web"},{"entry","index.html"}})return 2;
    Send(pipe.get(),{1,"ready","ready",{}});
    for(;;){auto request=ReadOne(pipe.get());if(request.action=="stop")return 0;
        if(request.action!="resource.check"||request.values.size()!=4)return 3;
        auto path=Wide(request.values.at("path"));if(path.size()>4096)return 4;
        Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        std::string status="open_failed";
        if(file){
            BY_HANDLE_FILE_INFORMATION info{};Check(GetFileInformationByHandle(file.get(),&info),"child file info");
            auto actual=Identity(file.get());auto expected=request.values;expected.erase("path");
            if((info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE))||info.nNumberOfLinks!=1||actual!=expected)status="identity_mismatch";
            else {std::array<char,128> bytes{};DWORD count=0;Check(ReadFile(file.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr),"read synthetic resource");status=std::string_view(bytes.data(),count)=="<p>synthetic fixture</p>"?"matched":"unexpected_content";}
        }
        Send(pipe.get(),{1,request.id,"resource.checked",{{"status",status}}});
    }
}
struct Process {
    Handle pipe,job,process,thread;
    explicit Process(const fs::path& exe){auto name=RandomPipeName();pipe=CreateServerPipe(name);job=Handle(CreateJobObjectW(nullptr,nullptr));Require(bool(job),"job");JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;Check(SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"job limits");
        auto cmd=L"\""+exe.wstring()+L"\" --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId());STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION info{};Check(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,exe.parent_path().c_str(),&startup,&info),"spawn");process=Handle(info.hProcess);thread=Handle(info.hThread);if(!AssignProcessToJobObject(job.get(),process.get())){TerminateProcess(process.get(),1);throw std::runtime_error("assign job");}Require(ResumeThread(thread.get())!=static_cast<DWORD>(-1),"resume");AcceptPipe(pipe.get(),info.dwProcessId);BOOL inJob=FALSE;Check(IsProcessInJob(process.get(),job.get(),&inJob),"job membership");Require(inJob!=FALSE,"wrong job");}
    void Stop(){Send(pipe.get(),{1,"stop","stop",{}});Require(WaitForSingleObject(process.get(),5000)==WAIT_OBJECT_0,"child not exited");DWORD code=0;Check(GetExitCodeProcess(process.get(),&code),"exit code");Require(code==0,"child exit failure");}
};
}
int wmain(){
    try{
        if(!Argument(L"--zbox-control-pipe").empty())return Child();
        auto directory=ExeDirectory(),exe=directory/L"web-resource-identity.exe",root=directory/(L"resource-run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        Require(fs::create_directory(root),"root");auto data=root/L"data",staging=root/L"staging",decoy=root/L"decoy",alias=root/L"alias";
        Require(fs::create_directory(data)&&fs::create_directory(staging)&&fs::create_directory(decoy)&&fs::create_directory(alias),"directories");
        HostCompatibility host{"0.1.0","windows-x86_64",1};auto package=PreparePluginPackage(directory/L"synthetic.zhplugin",staging,host,PackageSource::LocalImport);
        PluginInstaller::Install(package,data,host,InstallIntent::Install);PluginInstaller::SetEnabled(data,"example.synthetic-web",true);
        auto pageRelative=fs::path(L"data/plugins/example.synthetic-web/current/index.html");auto decoyPage=decoy/pageRelative;fs::create_directories(decoyPage.parent_path());{std::ofstream output(decoyPage,std::ios::binary);output<<"synthetic decoy";Require(bool(output),"decoy");}
        if(!Junction(alias,root)){auto error=GetLastError();Check(RemoveDirectoryW(alias.c_str()),"remove unused alias");std::cout<<"SKIP junction setup Win32 "<<error<<'\n';return 0;}
        auto lease=std::make_unique<InstalledPluginLease>(PluginInstaller::AcquireForRun(alias/L"data","example.synthetic-web",host));
        Handle original(CreateFileW((root/pageRelative).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));Require(bool(original),"open original");auto expected=Identity(original.get());original.reset();
        auto blocked=[&]{try{PluginInstaller::SetEnabled(data,"example.synthetic-web",false);}catch(const InstallError& e){return e.code=="running_state_requires_close";}return false;};
        {Process child(exe);Send(child.pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.synthetic-web"},{"entry","index.html"}}});Require(ReadOne(child.pipe.get()).action=="ready","ready");
            auto request=expected;request["path"]=Utf8((alias/pageRelative).wstring());Send(child.pipe.get(),{1,"normal","resource.check",request});auto result=ReadOne(child.pipe.get());Require(result.id=="normal"&&result.values.at("status")=="matched","original identity read");Require(blocked(),"live lease missing");
            if(RemoveDirectoryW(alias.c_str())){
                Require(fs::create_directory(alias),"recreate alias");
                if(Junction(alias,decoy)){
                    Send(child.pipe.get(),{1,"redirect","resource.check",request});result=ReadOne(child.pipe.get());Require(result.id=="redirect"&&result.values.at("status")=="identity_mismatch","redirect not detected");
                    auto originalRequest=expected;originalRequest["path"]=Utf8((root/pageRelative).wstring());Send(child.pipe.get(),{1,"original","resource.check",originalRequest});result=ReadOne(child.pipe.get());Require(result.id=="original"&&result.values.at("status")=="matched","original no longer matched");
                    std::cout<<"PASS redirected ancestor produced different identity and read was denied\n";
                }else std::cout<<"SKIP redirect junction setup Win32 "<<GetLastError()<<'\n';
                Check(RemoveDirectoryW(alias.c_str()),"remove synthetic redirect");
            }else std::cout<<"SKIP ancestor junction removal Win32 "<<GetLastError()<<'\n';
            Require(blocked(),"lease missing after redirect");child.Stop();Require(blocked(),"lease released before process owner");
        }
        lease.reset();Require(!PluginInstaller::SetEnabled(data,"example.synthetic-web",false).enabled,"release lease");
        std::cout<<"PASS original identity read and real lease held through child exit\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
