#pragma once
#include "plugin_install.hpp"
#include "plugin_channel.hpp"
#include <mutex>

namespace zbox {
struct NativeDisableResult {
    std::optional<NativeExit> exit; // Unknown when retry follows a failed, already-reaped stop.
    InstalledPlugin state;
};
// Installed native entry point. No caller-supplied executable or launch arguments.
// Blocking, single-caller owner except CancelPrepareClose; never destroy while
// another thread is waiting. NativeSession enforces one in-flight operation.
class InstalledNativeSession {
    friend class InstalledNativeSupervisor;
    std::unique_ptr<InstalledPluginLease> lease_;
    std::unique_ptr<NativeSession> channel_; // Destroy child before releasing lease.
    std::optional<NativeExit> disableExit_;
    bool disableStopped_=false;
    InstalledNativeSession(std::unique_ptr<InstalledPluginLease>,std::unique_ptr<NativeSession>);
    NativeDisableResult EndFaultedAndDisable(DWORD timeout);
    bool CollectExited();
public:
    static std::unique_ptr<InstalledNativeSession> Start(const std::filesystem::path& root,const std::string& id,
        const HostCompatibility&,const std::map<std::string,std::string>& context={},DWORD timeout=5000,const NativeEventHandler& onUsage={});
    NativeCallResult Call(const std::string& action,const std::map<std::string,std::string>& arguments={},bool forAgent=false,DWORD timeout=5000,const NativeEventHandler& onEvent={},bool userForeground=false);
    void BeginPrepareClose(DWORD timeout=2000);
    ClosePreparation WaitPrepareClose(DWORD timeout=2000);
    void CancelPrepareClose();
    NativeExit Stop(DWORD timeout=2000);
    NativeExit CloseControl(DWORD timeout=2000);
    // Retains ownership on failure. Declared close protection requires an Allowed
    // result first; callers can retry without a restart/update gap.
    NativeDisableResult Disable(DWORD timeout=2000);
    DWORD Pid() const{return channel_->Pid();}
};
// Host-lifetime owner. Operation callbacks never receive session ownership.
// Different IDs operate independently; one operation per ID except cancellation.
// Destruction is host teardown, not cancellation; finish all calls before it.
class InstalledNativeSupervisor {
    struct Entry;
    struct Access;
    std::filesystem::path root_;
    HostCompatibility host_;
    mutable std::mutex mutex_;
    std::map<std::string,std::shared_ptr<Entry>> entries_;
    std::shared_ptr<Entry> Find(const std::string&);
    Access Acquire(const std::string&);
    void Erase(const std::string&,const std::shared_ptr<Entry>&);
public:
    // Opaque identity, not a PID or ID-only command. Does not extend process life.
    class RecoveryPrompt {
        friend class InstalledNativeSupervisor;
        std::weak_ptr<Entry> entry_;
        std::string id_,failure_;
        RecoveryPrompt(const std::shared_ptr<Entry>& entry,std::string id,std::string failure)
            :entry_(entry),id_(std::move(id)),failure_(std::move(failure)){}
    public:
        const std::string& Id() const {return id_;}
        const std::string& Failure() const {return failure_;}
    };
    InstalledNativeSupervisor(std::filesystem::path root,HostCompatibility host);
    ~InstalledNativeSupervisor();
    DWORD Start(const std::string& id,const std::map<std::string,std::string>& context={},DWORD timeout=5000,const NativeEventHandler& onUsage={});
    bool Contains(const std::string& id) const; // Includes an in-progress start.
    DWORD Pid(const std::string& id);
    void StopForBundledUpdate(const std::string& id);
    NativeCallResult Call(const std::string& id,const std::string& action,const std::map<std::string,std::string>& arguments={},bool forAgent=false,DWORD timeout=5000,const NativeEventHandler& onEvent={},bool userForeground=false);
    void BeginPrepareClose(const std::string& id,DWORD timeout=2000);
    ClosePreparation WaitPrepareClose(const std::string& id,DWORD timeout=2000);
    void CancelPrepareClose(const std::string& id);
    NativeExit Stop(const std::string& id,DWORD timeout=2000);
    NativeDisableResult Disable(const std::string& id,DWORD timeout=2000);
    std::optional<RecoveryPrompt> PrepareRecovery(const std::string& id);
    // Invoke only for the explicit destructive button. Keep needs no API call.
    // Failed state commit retains this same prompt/lease for a safe retry.
    NativeDisableResult ConfirmEndAndDisable(const RecoveryPrompt&,DWORD timeout=2000);
    // Observation only: never disables/restarts, and preserves an unfinished
    // explicit Disable transaction. Call from the runtime's process-exit handling.
    bool CollectExited(const std::string& id);
    void UpdateContext(const std::string& id,const std::map<std::string,std::string>&);
    // Existing screenshot shared-image adapter, restricted to the owned session.
    Handle TakeImage(const std::string& id,uint64_t remote,uint32_t width,uint32_t height);
    void NotifyExit(const std::string& id,HWND owner,UINT message);
};
}
