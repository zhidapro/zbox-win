#include "runtime.hpp"
#include "image.hpp"

namespace zbox {
Plugin::~Plugin() { Kill(); }
DWORD Plugin::Pid() const { return process_ && WaitForSingleObject(process_.get(),0) == WAIT_TIMEOUT ? pid_ : 0; }
void Plugin::Start() {
    if (Pid()) return;
    Kill();
    auto name = RandomPipeName(); auto pipe = CreateServerPipe(name);
    job_.reset(CreateJobObjectW(nullptr,nullptr)); Check(static_cast<bool>(job_), "CreateJobObject");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{}; limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    Check(SetInformationJobObject(job_.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)), "Job limits");
    auto path = ExeDirectory() / executable_;
    std::wstring command = L"\"" + path.wstring() + L"\" --pipe \"" + name + L"\"";
    STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION process{};
    Check(CreateProcessW(path.c_str(), command.data(), nullptr,nullptr,FALSE,CREATE_SUSPENDED | CREATE_NO_WINDOW,nullptr,ExeDirectory().c_str(),&startup,&process), "Start plugin");
    process_.reset(process.hProcess); Handle thread(process.hThread); pid_ = process.dwProcessId;
    if (!AssignProcessToJobObject(job_.get(), process_.get())) {
        TerminateProcess(process_.get(), 1); Kill(); throw std::runtime_error("Could not supervise plugin process tree");
    }
    ResumeThread(thread.get());
    try {
        AcceptPipe(pipe.get(),pid_); channel_ = Channel(std::move(pipe));
        auto ready = channel_.Receive(10000);
        if (ready.op != Op::Ready || ready.code != pid_) throw std::runtime_error("Plugin handshake rejected");
    } catch (...) { Kill(); throw; }
}
Message Plugin::Call(Message message, DWORD timeout) {
    Start(); message.request = ++sequence_;
    Message result;
    try {
        channel_.Send(message); result=channel_.Receive(timeout);
        if(result.request!=message.request) throw std::runtime_error("Stale plugin response");
    } catch(...) { Kill(); throw; }
    if (result.op == Op::Error) throw std::runtime_error(Utf8(result.error));
    return result;
}
void Plugin::SendAck(uint64_t request) { Message ack; ack.op=Op::Ack; ack.request=request; channel_.Send(ack); }
void Plugin::Stop() {
    if (Pid()) {
        try { Message exit; exit.op=Op::Exit; Call(exit,2000); } catch (...) {}
        if (WaitForSingleObject(process_.get(),2000) != WAIT_OBJECT_0) TerminateJobObject(job_.get(),1);
    }
    Kill();
}
void Plugin::Kill() {
    job_.reset();
    if (process_) WaitForSingleObject(process_.get(),3000);
    channel_.Reset(); process_.reset(); pid_=0;
}
SharedImage Plugin::TakeImage(const Message& result) {
    if (result.op != Op::Image) throw std::runtime_error("Plugin did not return an image");
    ImageBytes(result.width,result.height);
    HANDLE local{};
    Check(DuplicateHandle(process_.get(),reinterpret_cast<HANDLE>(result.handle),GetCurrentProcess(),&local,FILE_MAP_READ,FALSE,0), "Receive image lease");
    SharedImage image{Handle(local), result.width,result.height};
    auto view = MapViewOfFile(local, FILE_MAP_READ, 0,0,ImageBytes(image.width,image.height));
    Check(view != nullptr,"Validate image mapping size"); UnmapViewOfFile(view);
    SendAck(result.request); return image;
}
Message Plugin::PinImage(const SharedImage& image) {
    Start(); HANDLE remote{};
    Check(DuplicateHandle(GetCurrentProcess(),image.mapping.get(),process_.get(),&remote,FILE_MAP_READ,FALSE,0), "Transfer image lease");
    Message m; m.op=Op::Pin; m.width=image.width; m.height=image.height; m.handle=reinterpret_cast<uint64_t>(remote);
    return Call(m,15000);
}
}
