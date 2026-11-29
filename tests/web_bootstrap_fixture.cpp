// Synthetic pre-ready bootstrap experiment. Not a product Web runner.
#include "../src/plugin_channel.hpp"
#include "../src/ipc.hpp"
#include <array>
#include <iostream>

using namespace zbox;
namespace {
void Require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
ControlMessage ReadOne(HANDLE pipe){
    ControlMessageDecoder decoder;std::array<char,8192> buffer{};
    for(;;){auto n=ControlTransfer(pipe,buffer.data(),static_cast<DWORD>(buffer.size()),false,GetTickCount64()+5000,nullptr);auto messages=decoder.Append({buffer.data(),n});if(!messages.empty()){Require(messages.size()==1,"extra messages");return messages.front();}}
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
    SendControl(pipe.get(),{1,"ready","ready",{}},GetTickCount64()+5000,nullptr);
    try{auto stop=ReadOne(pipe.get());return stop.action=="stop"?0:24;}
    catch(const ControlChannelError& e){return e.code=="peer_eof"?0:23;}
}
struct Process {
    Handle pipe,job,process,thread;
    explicit Process(const std::filesystem::path& executable){
        auto name=RandomPipeName();pipe=CreateServerPipe(name);
        job=Handle(CreateJobObjectW(nullptr,nullptr));Require(bool(job),"job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        Check(SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"job limits");
        auto command=L"\""+executable.wstring()+L"\" --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId());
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
        if(!Argument(L"--zbox-control-pipe").empty())return Child();
        auto executable=ExeDirectory()/L"web-bootstrap-fixture.exe";
        {Process p(executable);Send(p.pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.synthetic-web"},{"entry","index.html"}}});auto ready=ReadOne(p.pipe.get());Require(ready.action=="ready"&&ready.id=="ready","missing ready");Send(p.pipe.get(),{1,"stop","stop",{}});p.Expect(0);}
        {Process p(executable);Send(p.pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.wrong"},{"entry","index.html"}}});p.Expect(20);p.NoReply();}
        {Process p(executable);Send(p.pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.synthetic-web"},{"entry","../index.html"}}});p.Expect(20);p.NoReply();}
        {Process p(executable);std::string bytes(65537,'x');size_t offset=0;while(offset<bytes.size())offset+=ControlTransfer(p.pipe.get(),bytes.data()+offset,static_cast<DWORD>(std::min<size_t>(8192,bytes.size()-offset)),true,GetTickCount64()+5000,nullptr);p.Expect(21);p.NoReply();}
        {Process p(executable);p.pipe.reset();p.Expect(22);}
        {Process p(executable);Send(p.pipe.get(),{1,"stop","stop",{}});p.Expect(0);p.NoReply();}
        std::cout<<"PASS pre-ready bootstrap match, mismatch, oversized, EOF, stop and process reaping\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
