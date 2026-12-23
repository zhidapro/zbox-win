#include "plugin_session.hpp"
#include "image.hpp"

namespace zbox {
InstalledNativeSession::InstalledNativeSession(std::unique_ptr<InstalledPluginLease> lease,std::unique_ptr<NativeSession> channel)
    :lease_(std::move(lease)),channel_(std::move(channel)){}
std::unique_ptr<InstalledNativeSession> InstalledNativeSession::Start(const std::filesystem::path& root,const std::string& id,
    const HostCompatibility& host,const std::map<std::string,std::string>& context,DWORD timeout,const NativeEventHandler& onUsage) {
    auto lease=std::make_unique<InstalledPluginLease>(PluginInstaller::AcquireForRun(root,id,host));
    const bool web=lease->Manifest().runtime=="web";
    std::vector<std::wstring> arguments;
    if(web){
        arguments={L"--zbox-web-root",(root/L"plugins"/Wide(id)/L"current").wstring()};
        if(lease->Manifest().schemaVersion==3)
            arguments.insert(arguments.end(),{L"--zbox-web-source",L"local"});
    }
    auto channel=NativeSession::Start(lease->Manifest(),web?ExeDirectory()/L"zbox-web-container.exe":lease->Executable(),
                                      context,timeout,arguments,onUsage);
    return std::unique_ptr<InstalledNativeSession>(new InstalledNativeSession(std::move(lease),std::move(channel)));
}
NativeCallResult InstalledNativeSession::Call(const std::string& action,const std::map<std::string,std::string>& arguments,bool forAgent,DWORD timeout,const NativeEventHandler& onEvent,bool userForeground) {
    auto reply=channel_->Call(action,arguments,forAgent,timeout,onEvent,userForeground);
    if(action=="open"&&reply.result.ok&&lease_)lease_->MarkOpened();
    return reply;
}
NativeExit InstalledNativeSession::Stop(DWORD timeout) {
    try {auto result=channel_->Stop(timeout);lease_.reset();return result;}
    catch(...) {if(!channel_->Pid())lease_.reset();throw;}
}
void InstalledNativeSession::BeginPrepareClose(DWORD timeout) {channel_->BeginPrepareClose(timeout);}
ClosePreparation InstalledNativeSession::WaitPrepareClose(DWORD timeout) {return channel_->WaitPrepareClose(timeout);}
void InstalledNativeSession::CancelPrepareClose() {channel_->CancelPrepareClose();}
NativeExit InstalledNativeSession::CloseControl(DWORD timeout) {
    try {auto result=channel_->CloseControl(timeout);lease_.reset();return result;}
    catch(...) {if(!channel_->Pid())lease_.reset();throw;}
}
NativeDisableResult InstalledNativeSession::Disable(DWORD timeout) {
    if(!lease_)throw ControlChannelError("session_closed");
    if(!disableStopped_) {
        try {disableExit_=channel_->Stop(timeout);disableStopped_=true;}
        catch(...) {disableStopped_=channel_->Process()==nullptr;throw;}
    }
    auto state=lease_->DisableAfterStop();
    lease_.reset();return {disableExit_,std::move(state)};
}
struct InstalledNativeSupervisor::Entry {
    std::mutex operation;
    std::unique_ptr<InstalledNativeSession> session; // Assigned once, under supervisor mutex.
    HANDLE wait=nullptr;Handle watchedProcess;HWND owner=nullptr;UINT message=0;
    ~Entry(){if(wait)UnregisterWaitEx(wait,INVALID_HANDLE_VALUE);}
};
NativeDisableResult InstalledNativeSession::EndFaultedAndDisable(DWORD timeout) {
    if(!lease_)throw ControlChannelError("session_closed");
    if(!disableStopped_){disableExit_=channel_->EndFaulted(timeout);disableStopped_=true;}
    auto state=lease_->DisableAfterStop();lease_.reset();return {disableExit_,std::move(state)};
}
bool InstalledNativeSession::CollectExited() {
    if(disableStopped_)return false; // A failed disabled-state commit still owns its lease.
    if(!channel_->CollectExited())return false;
    lease_.reset();return true;
}
struct InstalledNativeSupervisor::Access {
    std::shared_ptr<Entry> entry;
    std::unique_lock<std::mutex> lock;
    explicit Access(std::shared_ptr<Entry> value):entry(std::move(value)),lock(entry->operation,std::try_to_lock) {
        if(!lock.owns_lock())throw ControlChannelError("busy");
    }
};
InstalledNativeSupervisor::InstalledNativeSupervisor(std::filesystem::path root,HostCompatibility host)
    :root_(std::move(root)),host_(std::move(host)){}
InstalledNativeSupervisor::~InstalledNativeSupervisor()=default;
std::shared_ptr<InstalledNativeSupervisor::Entry> InstalledNativeSupervisor::Find(const std::string& id) {
    std::lock_guard lock(mutex_);auto found=entries_.find(id);
    if(found==entries_.end())throw ControlChannelError("not_running");
    if(!found->second->session)throw ControlChannelError("session_starting");
    return found->second;
}
InstalledNativeSupervisor::Access InstalledNativeSupervisor::Acquire(const std::string& id) {return Access(Find(id));}
void InstalledNativeSupervisor::Erase(const std::string& id,const std::shared_ptr<Entry>& entry) {
    std::lock_guard lock(mutex_);auto found=entries_.find(id);
    if(found!=entries_.end()&&found->second==entry)entries_.erase(found);
}
DWORD InstalledNativeSupervisor::Start(const std::string& id,const std::map<std::string,std::string>& context,DWORD timeout,const NativeEventHandler& onUsage) {
    auto entry=std::make_shared<Entry>();
    {std::lock_guard lock(mutex_);if(!entries_.emplace(id,entry).second)throw ControlChannelError("already_running");}
    try {
        auto session=InstalledNativeSession::Start(root_,id,host_,context,timeout,onUsage);auto pid=session->Pid();
        {std::lock_guard lock(mutex_);entry->session=std::move(session);}
        return pid;
    } catch(...) {Erase(id,entry);throw;}
}
bool InstalledNativeSupervisor::Contains(const std::string& id) const {std::lock_guard lock(mutex_);return entries_.contains(id);}
DWORD InstalledNativeSupervisor::Pid(const std::string& id){auto access=Acquire(id);return access.entry->session->Pid();}
void InstalledNativeSupervisor::StopForBundledUpdate(const std::string& id){
    auto access=Acquire(id);
    auto& channel=*access.entry->session->channel_;
    channel.EndForUpdate();
    Erase(id,access.entry);
}
void InstalledNativeSupervisor::UpdateContext(const std::string& id,const std::map<std::string,std::string>& values){auto access=Acquire(id);access.entry->session->channel_->UpdateContext(values);}
void InstalledNativeSupervisor::NotifyExit(const std::string& id,HWND owner,UINT message){auto access=Acquire(id);auto& entry=*access.entry;if(entry.wait)return;entry.owner=owner;entry.message=message;HANDLE retained{};Check(DuplicateHandle(GetCurrentProcess(),entry.session->channel_->Process(),GetCurrentProcess(),&retained,SYNCHRONIZE,FALSE,0),"Retain observed process");entry.watchedProcess=Handle(retained);Check(RegisterWaitForSingleObject(&entry.wait,retained,[](PVOID value,BOOLEAN){auto* state=static_cast<Entry*>(value);PostMessageW(state->owner,state->message,0,0);},&entry,INFINITE,WT_EXECUTEONLYONCE),"Watch light-app exit");}
Handle InstalledNativeSupervisor::TakeImage(const std::string& id,uint64_t remote,uint32_t width,uint32_t height){
    auto access=Acquire(id);auto bytes=ImageBytes(width,height);HANDLE local{};
    Check(DuplicateHandle(access.entry->session->channel_->Process(),reinterpret_cast<HANDLE>(remote),GetCurrentProcess(),&local,FILE_MAP_READ,FALSE,0),"Receive image lease");
    Handle mapping(local);auto view=MapViewOfFile(mapping.get(),FILE_MAP_READ,0,0,bytes);Check(view!=nullptr,"Image mapping size");UnmapViewOfFile(view);return mapping;
}
NativeCallResult InstalledNativeSupervisor::Call(const std::string& id,const std::string& action,const std::map<std::string,std::string>& arguments,bool forAgent,DWORD timeout,const NativeEventHandler& onEvent,bool userForeground) {
    auto access=Acquire(id);
    try {return access.entry->session->Call(action,arguments,forAgent,timeout,onEvent,userForeground);}
    catch(const ControlChannelError& error) {
        auto process=access.entry->session->channel_->Process();DWORD exitCode=STILL_ACTIVE;
        if(error.code=="peer_eof"&&access.entry->session->channel_->Failure()=="peer_eof"&&process&&
           WaitForSingleObject(process,0)==WAIT_OBJECT_0&&GetExitCodeProcess(process,&exitCode)&&exitCode==0) {
            // Leave collection to the host UI so its normal statistics cleanup runs.
            throw ControlChannelError("peer_exited_retry");
        }
        throw;
    }
}
void InstalledNativeSupervisor::BeginPrepareClose(const std::string& id,DWORD timeout) {auto access=Acquire(id);access.entry->session->BeginPrepareClose(timeout);}
ClosePreparation InstalledNativeSupervisor::WaitPrepareClose(const std::string& id,DWORD timeout) {auto access=Acquire(id);return access.entry->session->WaitPrepareClose(timeout);}
void InstalledNativeSupervisor::CancelPrepareClose(const std::string& id) {auto entry=Find(id);entry->session->CancelPrepareClose();}
NativeExit InstalledNativeSupervisor::Stop(const std::string& id,DWORD timeout) {
    auto access=Acquire(id);auto result=access.entry->session->Stop(timeout);Erase(id,access.entry);return result;
}
NativeDisableResult InstalledNativeSupervisor::Disable(const std::string& id,DWORD timeout) {
    auto access=Acquire(id);auto result=access.entry->session->Disable(timeout);Erase(id,access.entry);return result;
}
std::optional<InstalledNativeSupervisor::RecoveryPrompt> InstalledNativeSupervisor::PrepareRecovery(const std::string& id) {
    auto access=Acquire(id);auto& session=*access.entry->session;
    auto failure=session.channel_->Failure();
    if(failure.empty()||(!session.channel_->Pid()&&!session.disableStopped_))return std::nullopt;
    return RecoveryPrompt(access.entry,id,std::move(failure));
}
NativeDisableResult InstalledNativeSupervisor::ConfirmEndAndDisable(const RecoveryPrompt& prompt,DWORD timeout) {
    auto entry=prompt.entry_.lock();if(!entry)throw ControlChannelError("stale_recovery");
    Access access(entry);
    {std::lock_guard lock(mutex_);auto found=entries_.find(prompt.id_);
        if(found==entries_.end()||found->second!=entry)throw ControlChannelError("stale_recovery");}
    auto result=entry->session->EndFaultedAndDisable(timeout);Erase(prompt.id_,entry);return result;
}
bool InstalledNativeSupervisor::CollectExited(const std::string& id) {
    auto access=Acquire(id);if(!access.entry->session->CollectExited())return false;
    Erase(id,access.entry);return true;
}
}
