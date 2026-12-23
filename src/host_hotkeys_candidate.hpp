#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <optional>
#include <string>

// Bounded transaction engine shared by the product facade and fault fixtures.
namespace zbox::hotkeys::candidate {
enum class Commit { NotCommitted, Committed, Unknown, RuntimeOnly };
inline constexpr std::size_t MaxBindings=512,MaxPending=1024,MaxActionBytes=140;
struct CleanupIssue {int token=0;std::array<char,MaxActionBytes+1> action{};WORD key=0;DWORD error=0;bool attempted=false;};
struct Result {
    Commit commit=Commit::NotCommitted;bool registrationFailed=false,wrongThread=false,busy=false;
    DWORD registrationError=ERROR_SUCCESS;std::size_t pendingCount=0;std::exception_ptr commitError;
    std::array<char,MaxActionBytes+1> failedAction{};WORD failedKey=0;
};
class Api {
public:
    virtual ~Api()=default;
    virtual bool Register(HWND,int,UINT,UINT,DWORD&) noexcept=0;
    virtual bool Unregister(HWND,int,DWORD&) noexcept=0;
};
class HostHotkeys {
    struct Binding {std::array<char,MaxActionBytes+1> action{};int token=0;WORD key=0;bool blocked=false;};
    HWND owner_;DWORD thread_;Api& api_;int next_=100;bool uncertain_=false;
    std::array<Binding,MaxBindings> active_{};std::size_t activeCount_=0;
    std::array<Binding,MaxBindings> nextWorkspace_{},createdWorkspace_{};
    std::array<CleanupIssue,MaxPending> pending_{};std::size_t pendingCount_=0;bool busy_=false;
    bool OnThread()const noexcept;
    void Retire(const Binding&) noexcept;
    void Cleanup() noexcept;
    Result ReconcilePrepared(const std::map<std::string,WORD>& committed);
    Result Report(Commit,bool=false,DWORD=ERROR_SUCCESS,std::exception_ptr={})const;
public:
    explicit HostHotkeys(HWND owner);
    HostHotkeys(HWND owner,Api& api);
    ~HostHotkeys();
    HostHotkeys(const HostHotkeys&)=delete;HostHotkeys& operator=(const HostHotkeys&)=delete;
    Result Apply(const std::map<std::string,WORD>& desired,const std::function<Commit()>& commit={});
    Result ApplyChanges(const std::map<std::string,WORD>& before,const std::map<std::string,WORD>& desired,const std::function<Commit()>& commit);
    static bool ValidChanges(const std::map<std::string,WORD>& before,const std::map<std::string,WORD>& desired);
    Result Reconcile(const std::map<std::string,WORD>& committed);
    Result RecoverFrom(const std::function<std::optional<std::map<std::string,WORD>>()>& readSnapshot);
    Result RetryCleanup();
    // Borrowed only until the next mutation; valid on the owner thread.
    const CleanupIssue* PendingAt(std::size_t index)const noexcept;
    bool IsActive(const std::string& action,WORD key)const noexcept;
    std::string Action(WPARAM token)const;
};
}
