#include "plugin_channel.hpp"
#include "io_path.hpp"
#include "ipc.hpp"
#include <array>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <thread>
#include <set>
#ifdef ZBOX_CHANNEL_VALIDATION
#include "validation_channel_trace.hpp"
#include <charconv>
#endif

namespace zbox {
ControlChannelError::ControlChannelError(std::string reason,DWORD error)
    :std::runtime_error(reason+(error?" (Win32 "+std::to_string(error)+")":"")),code(std::move(reason)),win32Error(error) {}
namespace {
#ifdef ZBOX_CHANNEL_VALIDATION
validation::Action TraceAction(std::string_view value){if(value=="context")return validation::Action::Context;if(value=="open")return validation::Action::Open;if(value=="capture")return validation::Action::Capture;if(value=="pin.receive")return validation::Action::PinReceive;if(value=="prepareClose")return validation::Action::PrepareClose;if(value=="stop")return validation::Action::Stop;return validation::Action::Other;}
unsigned long long TraceRequest(std::string_view value){if(!value.starts_with("host-"))return 0;value.remove_prefix(5);unsigned long long number=0;auto result=std::from_chars(value.data(),value.data()+value.size(),number);return result.ec==std::errc{}&&result.ptr==value.data()+value.size()?number:0;}
#endif
[[noreturn]] void Fail(const char* code,DWORD error=0){throw ControlChannelError(code,error);}
DWORD Remaining(uint64_t deadline) {
    if(deadline==UINT64_MAX)return INFINITE;
    auto now=GetTickCount64();return deadline>now?static_cast<DWORD>(std::min<uint64_t>(deadline-now,INFINITE-1)):0;
}
uint64_t Deadline(DWORD timeout) { if(!timeout||timeout==INFINITE)Fail("invalid_timeout");return GetTickCount64()+timeout; }
void Complete(HANDLE pipe,OVERLAPPED& operation,HANDLE cancel,uint64_t deadline,DWORD& count) {
    HANDLE waits[]={operation.hEvent,cancel};
    auto wait=WaitForMultipleObjects(cancel?2:1,waits,FALSE,Remaining(deadline));
    if(wait!=WAIT_OBJECT_0) {
        CancelIoEx(pipe,&operation);GetOverlappedResult(pipe,&operation,&count,TRUE);
        Fail(wait==WAIT_TIMEOUT?"timeout":(wait==WAIT_OBJECT_0+1?"cancelled":"wait_failed"));
    }
    if(!GetOverlappedResult(pipe,&operation,&count,FALSE)) {
        auto error=GetLastError();Fail(error==ERROR_BROKEN_PIPE||error==ERROR_PIPE_NOT_CONNECTED?"peer_eof":"io_failed",error);
    }
}
std::wstring Quote(const std::wstring& arg) {
    if(arg.size()>4096||arg.find(L'\0')!=std::wstring::npos)Fail("invalid_argument");
    std::wstring out=L"\"";size_t slashes=0;
    for(wchar_t c:arg){if(c==L'\\'){++slashes;continue;}out.append(c==L'"'?slashes*2+1:slashes,L'\\');slashes=0;out+=c;}
    out.append(slashes*2,L'\\');return out+L'"';
}
void Accept(HANDLE pipe,HANDLE cancel,uint64_t deadline,DWORD pid,HANDLE process,HANDLE job) {
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event)Fail("event_create",GetLastError());
    OVERLAPPED operation{};operation.hEvent=event.get();DWORD count=0;
    if(!ConnectNamedPipe(pipe,&operation)) {
        auto error=GetLastError();
        if(error==ERROR_IO_PENDING)Complete(pipe,operation,cancel,deadline,count);
        else if(error!=ERROR_PIPE_CONNECTED)Fail("connect_failed",error);
    }
    ULONG client=0;BOOL inJob=FALSE;
    if(!GetNamedPipeClientProcessId(pipe,&client)||client!=pid||WaitForSingleObject(process,0)!=WAIT_TIMEOUT||
        !IsProcessInJob(process,job,&inJob)||!inJob)Fail("peer_identity");
}
}
DWORD ControlTransfer(HANDLE pipe,void* bytes,DWORD size,bool write,uint64_t deadline,HANDLE cancel) {
#ifdef ZBOX_CHANNEL_VALIDATION
    try {
#endif
    if(!Remaining(deadline))Fail("timeout");
    if(cancel&&WaitForSingleObject(cancel,0)==WAIT_OBJECT_0)Fail("cancelled");
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event)Fail("event_create",GetLastError());
    OVERLAPPED operation{};operation.hEvent=event.get();DWORD count=0;
    auto ok=write?WriteFile(pipe,bytes,size,&count,&operation):ReadFile(pipe,bytes,size,&count,&operation);
    if(!ok) {
        auto error=GetLastError();
        if(error==ERROR_IO_PENDING)Complete(pipe,operation,cancel,deadline,count);
        else Fail(error==ERROR_BROKEN_PIPE||error==ERROR_PIPE_NOT_CONNECTED||error==ERROR_NO_DATA?"peer_eof":"io_failed",error);
    }
    if(!count)Fail("peer_eof");return count;
#ifdef ZBOX_CHANNEL_VALIDATION
    } catch(const ControlChannelError& error) {
        if(error.code=="peer_eof")validation::RecordEvent(write?validation::Event::TransferWrite:validation::Event::TransferRead,error.win32Error);
        throw;
    }
#endif
}
void SendControl(HANDLE pipe,const ControlMessage& message,uint64_t deadline,HANDLE cancel) {
    auto bytes=EncodeControlMessage(message);size_t offset=0;
    while(offset<bytes.size())offset+=ControlTransfer(pipe,bytes.data()+offset,static_cast<DWORD>(std::min<size_t>(8192,bytes.size()-offset)),true,deadline,cancel);
}
Handle ConnectControlPipe(const std::wstring& name,DWORD expectedServerPid) {
    if(name.rfind(L"\\\\.\\pipe\\ZhidaPrototype-",0)!=0||!expectedServerPid)Fail("invalid_endpoint");
    Handle pipe(CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
    if(!pipe)Fail("connect_failed",GetLastError());ULONG server=0;
    if(!GetNamedPipeServerProcessId(pipe.get(),&server)||server!=expectedServerPid)Fail("server_identity");return pipe;
}
struct NativeSession::State {
    PluginManifest manifest;
    NativeEventHandler usage;
    Handle job,process,pipe,cancel,executable;
    DWORD pid=0;
    std::thread reader;
    mutable std::mutex mutex;
    std::mutex operation;
    std::condition_variable changed;
    bool ready=false,closing=false,eof=false,stopping=false;
    ClosePreparation preparation=ClosePreparation::NotRequested;
    bool preparing=false;
    std::string failure,expected;
    uint64_t sequence=0,lastSettingsTick=0,lastExecution=0;bool pasteRequested=false;
    std::optional<ControlMessage> reply;
#ifdef ZBOX_CHANNEL_VALIDATION
    validation::Action tracePendingAction=validation::Action::Other;
#endif
    std::vector<ControlMessage> events;
    size_t eventBytes=0;
    std::set<std::string> visibleWindows;
    ~State(){Close();}
    void Fault(const std::string& code) {
        std::lock_guard lock(mutex);if(failure.empty())failure=code;changed.notify_all();
#ifdef ZBOX_CHANNEL_VALIDATION
        validation::RecordEvent(validation::Event::FaultBefore,0,process.get(),(closing?1u:0u)|(stopping?2u:0u)|(!expected.empty()?4u:0u)|(reply?8u:0u)|(manifest.preparesClose.value_or(false)?16u:0u),expected.empty()?validation::Action::Other:tracePendingAction,TraceRequest(expected));
#endif
        // A failed close negotiation is never permission to destroy unsaved work.
        if(job&&((!manifest.preparesClose.value_or(false)&&preparation==ClosePreparation::NotRequested)||stopping)){
#ifdef ZBOX_CHANNEL_VALIDATION
            validation::RecordEvent(validation::Event::TerminateRequested,0,process.get());
#endif
            TerminateJobObject(job.get(),1);
        }
    }
    ClosePreparation ConsumeClose() { // mutex held; only one outstanding close request.
        if(!preparing||!reply)return preparation;
        auto message=std::move(*reply);reply.reset();expected.clear();preparing=false;
        auto allowed=message.values.find("allowed");
        if(message.action!="close.prepared"||allowed==message.values.end()||(allowed->second!="true"&&allowed->second!="false")) {
            failure="invalid_close_reply";Fail("invalid_close_reply");
        }
        if(preparation!=ClosePreparation::Cancelled)
            preparation=allowed->second=="true"?ClosePreparation::Allowed:ClosePreparation::Denied;
        return preparation;
    }
    void AuthorizeStop() {
        std::lock_guard lock(mutex);
        if((manifest.preparesClose.value_or(false)||preparation!=ClosePreparation::NotRequested)&&
            (preparing||preparation!=ClosePreparation::Allowed||!failure.empty()))Fail("close_not_allowed");
        stopping=true; // Cancellation cannot revoke a stop already admitted here.
    }
    void Read() {
        ControlMessageDecoder decoder;std::array<char,8192> buffer{};
        try {
            while(true) {
                auto size=ControlTransfer(pipe.get(),buffer.data(),static_cast<DWORD>(buffer.size()),false,UINT64_MAX,cancel.get());
                auto messages=decoder.Append(std::string_view(buffer.data(),size));
                std::lock_guard lock(mutex);
                for(auto& message:messages) {
                    if(!ready) { if(message.action!="ready")Fail("expected_ready");ready=true;continue; }
                    if(message.action=="usage.performed"){
                        if(!manifest.background||!message.values.empty()||message.id.empty()||message.id.size()>20||message.id.find_first_not_of("0123456789")!=message.id.npos)Fail("invalid_execution_event");
                        uint64_t value=0;for(char c:message.id){if(value>(UINT64_MAX-static_cast<unsigned>(c-'0'))/10)Fail("invalid_execution_event");value=value*10+static_cast<unsigned>(c-'0');}
                        if(!value)Fail("invalid_execution_event");if(value<=lastExecution)continue;lastExecution=value;
                        if(usage)usage(message);continue;
                    }
                    if(message.action=="usage.opened"||message.action=="usage.closed"){
                        if(message.id.empty()||message.id.size()>128||!message.values.empty())Fail("invalid_usage_event");
                        if(message.action=="usage.opened"){
                            if(visibleWindows.size()>=64||!visibleWindows.insert(message.id).second)Fail("usage_window_budget");if(message.id=="main")pasteRequested=false;
                        }else if(!visibleWindows.erase(message.id))Fail("unknown_usage_window");
                        // Observer must be non-blocking; host posts an owned UI message.
                        if(usage)usage(message);continue;
                    }
                    if(message.action=="paste.request"){
                        if(pasteRequested||!message.id.empty()||!message.values.empty()||!visibleWindows.contains("main")||std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"target.paste")==manifest.capabilities.end())Fail("invalid_paste_event");
                        pasteRequested=true;if(usage)usage(message);continue;
                    }
                    if(message.action=="settings.patch"){
                        if(!message.id.empty()||message.values.empty()||message.values.size()>16||!visibleWindows.contains("main")||std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"settings.write")==manifest.capabilities.end())Fail("invalid_settings_patch");
                        for(const auto& [key,value]:message.values)if(key.empty()||key.size()>64||value.size()>256)Fail("invalid_settings_patch");
                        if(usage)usage(message);continue;
                    }
                    if(message.action=="settings.open"){
                        // The pin app counts each image and its empty window under separate usage IDs.
                        const bool visiblePin=manifest.id=="official.pin"&&!visibleWindows.empty();
                        if(!message.id.empty()||!message.values.empty()||(!visibleWindows.contains("main")&&!visiblePin&&(!manifest.background||expected.empty())))Fail("invalid_settings_event");
                        // Same authenticated session observer; this is not a usage event.
                        auto tick=GetTickCount64();if(!lastSettingsTick||tick-lastSettingsTick>=250){lastSettingsTick=tick;if(usage)usage(message);}continue;
                    }
                    if(expected.empty()||message.id!=expected)Fail("unexpected_reply");
                    if(reply)Fail("duplicate_reply");
                    if(!stopping&&!preparing&&(message.action=="overlay.ready"||message.action=="pin.request")) {
                        auto bytes=EncodeControlMessage(message).size();
                        if(events.size()>=32||bytes>262144-eventBytes)Fail("event_budget");
                        eventBytes+=bytes;events.push_back(std::move(message));
                    } else reply=std::move(message);
                }
                changed.notify_all();
            }
        } catch(const ControlChannelError& error) {
            if(error.code=="peer_eof") {
#ifdef ZBOX_CHANNEL_VALIDATION
                validation::RecordEvent(validation::Event::ReaderEof,error.win32Error,process.get());
#endif
                try {decoder.Finish();}catch(const WireError& e){Fault(e.code);return;}
                bool unexpected=false;
                // A consumed stop reply clears expected before the process exits.
                // EOF in that interval is normal; EOF before its reply is not.
                {std::lock_guard lock(mutex);eof=true;unexpected=!closing&&!reply&&!(stopping&&expected.empty());changed.notify_all();}
                if(unexpected)Fault("peer_eof");
            } else {
                bool intentional=false;{std::lock_guard lock(mutex);intentional=closing&&error.code=="cancelled";}
                if(!intentional)Fault(error.code);
            }
        } catch(const WireError& error){Fault(error.code);}
        catch(...){Fault("reader_failed");}
    }
    void ClosePipe() {
        {std::lock_guard lock(mutex);closing=true;changed.notify_all();}
        if(cancel)SetEvent(cancel.get());
        if(reader.joinable())reader.join();
        pipe.reset();
    }
    void Close() {ClosePipe();job.reset();if(process)WaitForSingleObject(process.get(),3000);
#ifdef ZBOX_CHANNEL_VALIDATION
        if(process)validation::RecordEvent(validation::Event::ProcessClose,0,process.get());
#endif
        process.reset();executable.reset();}
    std::string NextID() {
        if(sequence==UINT64_MAX)Fail("request_id_exhausted");
        return "host-"+std::to_string(++sequence);
    }
    ControlMessage Request(ControlMessage message,uint64_t deadline,bool stop=false,const NativeEventHandler& onEvent={}) {
#ifdef ZBOX_CHANNEL_VALIDATION
        validation::RecordEvent(validation::Event::RequestAttempt,0,process.get(),0,TraceAction(message.action),TraceRequest(message.id));
#endif
        {
            std::lock_guard lock(mutex);
            if(!failure.empty())throw ControlChannelError(failure);
            if(eof||closing)Fail("session_closed");
            expected=message.id;reply.reset();events.clear();eventBytes=0;stopping=stop;
#ifdef ZBOX_CHANNEL_VALIDATION
            tracePendingAction=TraceAction(message.action);
#endif
        }
        try {
            SendControl(pipe.get(),message,deadline==UINT64_MAX?Deadline(5000):deadline,cancel.get());
            std::unique_lock lock(mutex);
            size_t delivered=0;
            for(;;) {
                if(!changed.wait_for(lock,std::chrono::milliseconds(Remaining(deadline)),[&]{return reply.has_value()||!failure.empty()||eof||closing||(onEvent&&delivered<events.size());}))Fail("timeout");
                if(!failure.empty())throw ControlChannelError(failure);
                if(onEvent&&delivered<events.size()) {
                    auto event=events[delivered++];lock.unlock();
                    try {onEvent(event);}catch(...) {Fault("event_handler_failed");Fail("event_handler_failed");}
                    lock.lock();if(!Remaining(deadline))Fail("timeout");continue;
                }
                if(!reply)Fail("peer_eof");
                auto result=std::move(*reply);reply.reset();expected.clear();return result;
            }
        } catch(...) {Fault("request_failed");throw;}
    }
    NativeExit FinishExit(uint64_t deadline) {
        bool forced=WaitForSingleObject(process.get(),Remaining(deadline))!=WAIT_OBJECT_0;
        if(forced){TerminateJobObject(job.get(),1);if(WaitForSingleObject(process.get(),3000)!=WAIT_OBJECT_0)Fail("reap_timeout");}
        DWORD code=0;if(!GetExitCodeProcess(process.get(),&code))Fail("exit_code",GetLastError());
        Close();return {code,forced};
    }
};
NativeSession::NativeSession(std::unique_ptr<State> state):state_(std::move(state)){}
NativeSession::~NativeSession()=default;
void NativeSession::UpdateContext(const std::map<std::string,std::string>& values,DWORD timeout){
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    {std::lock_guard lock(state_->mutex);if(!state_->failure.empty())throw ControlChannelError(state_->failure);if(state_->closing||state_->eof)Fail("session_closed");if(state_->preparing)Fail("busy");}
#ifdef ZBOX_CHANNEL_VALIDATION
    auto id=state_->NextID();
    validation::RecordEvent(validation::Event::ContextAttempt,0,state_->process.get(),0,validation::Action::Context,TraceRequest(id));
    SendControl(state_->pipe.get(),{1,id,"context",values},Deadline(timeout),state_->cancel.get());
#else
    SendControl(state_->pipe.get(),{1,state_->NextID(),"context",values},Deadline(timeout),state_->cancel.get());
#endif
}
std::unique_ptr<NativeSession> NativeSession::Start(const PluginManifest& manifest,const std::filesystem::path& path,
    const std::map<std::string,std::string>& context,DWORD timeout,const std::vector<std::wstring>& arguments,const NativeEventHandler& onUsage) {
    auto deadline=Deadline(timeout);
    if((manifest.runtime!="native"&&manifest.runtime!="web")||manifest.hostProtocol!=1)Fail("not_native");
    if(!path.is_absolute()||path!=path.lexically_normal()||path.extension()!=L".exe"||arguments.size()>32)Fail("invalid_executable");
    ControlMessage contextMessage{1,"context","context",context};
    if(manifest.id=="official.pin")contextMessage.values["pinWindowSettings"]="true";
    EncodeControlMessage(contextMessage);
    auto state=std::make_unique<State>();state->manifest=manifest;state->usage=onUsage;
    state->cancel=Handle(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!state->cancel)Fail("event_create",GetLastError());
    state->executable=Handle(CreateFileW(IoPath(path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if(!state->executable||!GetFileInformationByHandle(state->executable.get(),&info)||info.nNumberOfLinks!=1||
        (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE)))Fail("invalid_executable");
    auto workingDirectory=path.parent_path();workingDirectory.make_preferred();
    Handle originalDirectory,shortDirectory;
    if(workingDirectory.native().size()>=248){
        originalDirectory=Handle(CreateFileW(IoPath(workingDirectory).c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION original{};
        if(!originalDirectory||!GetFileInformationByHandle(originalDirectory.get(),&original)||!(original.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(original.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))Fail("working_directory_too_long");
        std::wstring shortName(32768,L'\0');auto length=GetShortPathNameW(IoPath(workingDirectory).c_str(),shortName.data(),static_cast<DWORD>(shortName.size()));
        if(!length||length>=shortName.size())Fail("working_directory_too_long");shortName.resize(length);
        if(shortName.starts_with(L"\\\\?\\"))shortName.erase(0,4);
        if(shortName.size()>=248||shortName.size()<3||shortName[1]!=L':'||shortName[2]!=L'\\')Fail("working_directory_too_long");
        shortDirectory=Handle(CreateFileW(shortName.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION shortened{};
        if(!shortDirectory||!GetFileInformationByHandle(shortDirectory.get(),&shortened)||!(shortened.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(shortened.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||original.dwVolumeSerialNumber!=shortened.dwVolumeSerialNumber||original.nFileIndexHigh!=shortened.nFileIndexHigh||original.nFileIndexLow!=shortened.nFileIndexLow)Fail("working_directory_too_long");
        workingDirectory=std::move(shortName);
    }
    auto name=RandomPipeName();state->pipe=CreateServerPipe(name);
    state->job=Handle(CreateJobObjectW(nullptr,nullptr));if(!state->job)Fail("job_create",GetLastError());
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    // Explicitly launched user apps must outlive their launcher. Other descendants remain owned.
    if(std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"app.activate")!=manifest.capabilities.end())limits.BasicLimitInformation.LimitFlags|=JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    if(!SetInformationJobObject(state->job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)))Fail("job_limits",GetLastError());
    SIZE_T bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&bytes);std::vector<unsigned char> storage(bytes);
    auto attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(attributes,1,0,&bytes))Fail("process_attributes",GetLastError());
    struct Cleanup {LPPROC_THREAD_ATTRIBUTE_LIST value;~Cleanup(){DeleteProcThreadAttributeList(value);}} cleanup{attributes};
    HANDLE job=state->job.get();
    if(!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,&job,sizeof(job),nullptr,nullptr))Fail("job_attribute",GetLastError());
    std::wstring command=Quote(path.wstring())+L" --zbox-control-pipe "+Quote(name)+L" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId());
    for(const auto& argument:arguments){if(argument==L"--zbox-control-pipe"||argument==L"--zbox-parent-pid")Fail("reserved_argument");command+=L" "+Quote(argument);}
    if(command.size()>=32767)Fail("command_too_long");
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=attributes;PROCESS_INFORMATION process{};
    // Bad images must return a loader error instead of an unbounded OS dialog.
    // Limit this to the launching thread and restore the caller's error mode.
    DWORD previousMode=0;
    if(!SetThreadErrorMode(GetThreadErrorMode()|SEM_FAILCRITICALERRORS,&previousMode))Fail("error_mode",GetLastError());
    struct RestoreMode {DWORD value;~RestoreMode(){SetThreadErrorMode(value,nullptr);}} restoreMode{previousMode};
    if(!CreateProcessW(IoPath(path).c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
        nullptr,workingDirectory.c_str(),&startup.StartupInfo,&process))Fail("process_create",GetLastError());
    state->process=Handle(process.hProcess);Handle thread(process.hThread);state->pid=process.dwProcessId;
    Accept(state->pipe.get(),state->cancel.get(),deadline,state->pid,state->process.get(),state->job.get());
    state->reader=std::thread([pointer=state.get()]{pointer->Read();});
    {
        std::unique_lock lock(state->mutex);
        if(!state->changed.wait_for(lock,std::chrono::milliseconds(Remaining(deadline)),[&]{return state->ready||!state->failure.empty()||state->eof;}))Fail("ready_timeout");
        if(!state->failure.empty())throw ControlChannelError(state->failure);
        if(!state->ready)Fail("peer_eof");
    }
    // The context message is one-way.
    SendControl(state->pipe.get(),contextMessage,deadline,state->cancel.get());
    return std::unique_ptr<NativeSession>(new NativeSession(std::move(state)));
}
NativeCallResult NativeSession::Call(const std::string& action,const std::map<std::string,std::string>& arguments,bool forAgent,DWORD timeout,const NativeEventHandler& onEvent,bool userForeground) {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    auto declared=std::find_if(state_->manifest.actions.begin(),state_->manifest.actions.end(),[&](const auto& item){return item.id==action;});
    bool interactive=timeout==INFINITE&&!forAgent&&declared!=state_->manifest.actions.end()&&declared->requiresUI;
    auto deadline=interactive?UINT64_MAX:Deadline(timeout);PluginInvocation request{1,state_->NextID(),state_->manifest.id,action,arguments};
    auto message=NativeActionMessage(request,state_->manifest,forAgent);
    {
        std::lock_guard lock(state_->mutex);
        if(state_->preparing)Fail("close_pending");
        // Any new business action invalidates a previously granted close decision.
        if(state_->preparation==ClosePreparation::Allowed)state_->preparation=ClosePreparation::Denied;
    }
    // A user-opened Web window must be able to rise above the host on reuse.
    // Background and agent actions never receive this foreground grant.
    if(!forAgent&&state_->manifest.runtime=="web"&&action=="open"&&declared!=state_->manifest.actions.end()&&declared->requiresUI)
        AllowSetForegroundWindow(state_->pid);
        if(userForeground){if(forAgent||std::find(state_->manifest.capabilities.begin(),state_->manifest.capabilities.end(),"app.activate")==state_->manifest.capabilities.end())Fail("foreground_not_allowed");if(!state_->process||WaitForSingleObject(state_->process.get(),0)!=WAIT_TIMEOUT||!AllowSetForegroundWindow(state_->pid))throw ControlChannelError("foreground_restricted");}
    try {
        auto response=state_->Request(std::move(message),deadline,false,onEvent);
        auto result=NativeActionReply(response,state_->manifest,request);
        std::lock_guard lock(state_->mutex);return {std::move(result),std::move(state_->events)};
    } catch(...) {state_->Fault("call_failed");throw;}
}
void NativeSession::BeginPrepareClose(DWORD timeout) {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    auto deadline=Deadline(timeout);ControlMessage message{1,state_->NextID(),"prepareClose",{}};
#ifdef ZBOX_CHANNEL_VALIDATION
    validation::RecordEvent(validation::Event::RequestAttempt,0,state_->process.get(),0,validation::Action::PrepareClose,TraceRequest(message.id));
#endif
    {
        std::lock_guard lock(state_->mutex);
        if(!state_->failure.empty())throw ControlChannelError(state_->failure);
        if(state_->eof||state_->closing||!state_->process)Fail("session_closed");
        if(state_->preparation==ClosePreparation::Cancelled)state_->ConsumeClose();
        if(state_->preparing)Fail("close_pending");
        state_->preparation=ClosePreparation::Pending;state_->preparing=true;state_->stopping=false;
        state_->expected=message.id;state_->reply.reset();state_->events.clear();state_->eventBytes=0;
#ifdef ZBOX_CHANNEL_VALIDATION
        state_->tracePendingAction=validation::Action::PrepareClose;
#endif
    }
    try {SendControl(state_->pipe.get(),message,deadline,state_->cancel.get());}
    catch(...) {state_->Fault("close_send_failed");throw;}
}
ClosePreparation NativeSession::WaitPrepareClose(DWORD timeout) {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    auto deadline=timeout==INFINITE?UINT64_MAX:Deadline(timeout);std::unique_lock lock(state_->mutex);
    if(state_->preparation==ClosePreparation::NotRequested)Fail("close_not_started");
    state_->changed.wait_for(lock,std::chrono::milliseconds(Remaining(deadline)),[&]{
        return state_->reply.has_value()||!state_->failure.empty()||state_->eof||state_->closing||
            state_->preparation==ClosePreparation::Cancelled||!state_->preparing;
    });
    if(!state_->failure.empty())throw ControlChannelError(state_->failure);
    if(state_->reply)return state_->ConsumeClose();
    if(state_->eof||state_->closing)Fail("peer_eof");
    return state_->preparation;
}
void NativeSession::CancelPrepareClose() {
    std::lock_guard lock(state_->mutex);
    if(state_->stopping||state_->closing)Fail("close_in_progress");
    if(state_->preparation==ClosePreparation::NotRequested)Fail("close_not_started");
    state_->preparation=ClosePreparation::Cancelled;state_->changed.notify_all();
}
NativeExit NativeSession::Stop(DWORD timeout) {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    if(!state_->process)return {};
    auto deadline=Deadline(timeout);
    state_->AuthorizeStop();
    try {auto reply=state_->Request({1,state_->NextID(),"stop",{}},deadline,true);if(reply.action!="ok"&&reply.action!="stopped")Fail("invalid_stop_reply");}
    catch(...){state_->Close();throw;}
    return state_->FinishExit(deadline);
}
NativeExit NativeSession::CloseControl(DWORD timeout) {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    if(!state_->process)return {};auto deadline=Deadline(timeout);state_->AuthorizeStop();state_->ClosePipe();return state_->FinishExit(deadline);
}
void NativeSession::EndForUpdate() {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    if(!state_->process)return;
    state_->ClosePipe();
    state_->FinishExit(Deadline(1000));
}
DWORD NativeSession::Pid() const {return state_->process&&WaitForSingleObject(state_->process.get(),0)==WAIT_TIMEOUT?state_->pid:0;}
NativeExit NativeSession::EndFaulted(DWORD timeout) {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    auto deadline=Deadline(timeout);
    {std::lock_guard lock(state_->mutex);if(state_->failure.empty())Fail("not_faulted");}
    if(!state_->process)Fail("session_closed");
    bool forced=WaitForSingleObject(state_->process.get(),0)!=WAIT_OBJECT_0;
    if(forced&&!TerminateJobObject(state_->job.get(),1))Fail("terminate_failed",GetLastError());
    if(WaitForSingleObject(state_->process.get(),Remaining(deadline))!=WAIT_OBJECT_0)Fail("reap_timeout");
    DWORD code=0;if(!GetExitCodeProcess(state_->process.get(),&code))Fail("exit_code",GetLastError());
    state_->Close();return {code,forced};
}
bool NativeSession::CollectExited() {
    std::unique_lock operation(state_->operation,std::try_to_lock);if(!operation.owns_lock())Fail("busy");
    if(!state_->process)return true;
    auto wait=WaitForSingleObject(state_->process.get(),0);
    if(wait==WAIT_TIMEOUT)return false;
    if(wait!=WAIT_OBJECT_0)Fail("process_wait",GetLastError());
    state_->Close();return true;
}
HANDLE NativeSession::Process() const {return state_->process.get();}
std::string NativeSession::Failure() const {std::lock_guard lock(state_->mutex);return state_->failure;}
}
