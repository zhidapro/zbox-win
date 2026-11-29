#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <map>

namespace zbox::appswitch {
enum class Outcome { Cancelled, InvalidPath, Missing, AccessDenied, DiscoveryFailed, DiscoveryUncertain, LaunchFailed, Launched, RunningNoWindow, RestoreFailed, ActivationRestricted, ActivationRequested };
enum class ResolveStatus { Ready, Missing, Denied, Invalid };
struct Target { ResolveStatus status=ResolveStatus::Invalid; std::wstring executable; std::wstring identity; std::wstring imageName; std::wstring appID,arguments,directory; };
struct Window { std::uintptr_t handle=0; std::uint32_t process=0; bool minimized=false; };
struct Discovery { bool ok=false; bool running=false; std::vector<Window> windows; bool uncertain=false; };
// Native operations are injected so the decision logic can be tested without
// starting processes, enumerating user windows or changing foreground focus.
class Platform {
public:
    virtual ~Platform()=default;
    virtual bool Cancelled()const{return false;}
    virtual Target Resolve(const std::wstring& path)=0;
    virtual Discovery Discover(const Target& target)=0;
    virtual bool Launch(const Target& target)=0;
    virtual bool Restore(const Window& window)=0;
    virtual bool RequestForeground(const Window& window)=0;
};
Outcome Activate(Platform& platform,const std::wstring& path);
bool CouldBeTargetImage(const std::wstring& observed,const Target& target);
// Implemented with documented Win32 APIs; construction has no side effects.
class WindowsPlatform final : public Platform {
    std::map<std::uintptr_t,std::pair<std::uint32_t,std::uint64_t>> recent_;
    std::uint64_t sequence_=0;
public:
    void RememberForeground(std::uintptr_t window);
    Target Resolve(const std::wstring& path) override;
    Discovery Discover(const Target& target) override;
    bool Launch(const Target& target) override;
    bool Restore(const Window& window) override;
    bool RequestForeground(const Window& window) override;
};
}
