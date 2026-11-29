#include "switch_core.hpp"
namespace zbox::appswitch {
Outcome Activate(Platform& platform,const std::wstring& path){
    if(platform.Cancelled())return Outcome::Cancelled;
    const auto target=platform.Resolve(path);
    if(target.status==ResolveStatus::Invalid)return Outcome::InvalidPath;
    if(target.status==ResolveStatus::Missing)return Outcome::Missing;
    if(target.status==ResolveStatus::Denied)return Outcome::AccessDenied;
    if(platform.Cancelled())return Outcome::Cancelled;
    const auto found=platform.Discover(target);if(!found.ok)return Outcome::DiscoveryFailed;
    if(platform.Cancelled())return Outcome::Cancelled;
    if(!found.windows.empty()){
        const auto& window=found.windows.front();
        if(window.minimized&&!platform.Restore(window))return Outcome::RestoreFailed;
        if(platform.Cancelled())return Outcome::Cancelled;
        return platform.RequestForeground(window)?Outcome::ActivationRequested:Outcome::ActivationRestricted;
    }
    if(found.running)return Outcome::RunningNoWindow;
    if(found.uncertain)return Outcome::DiscoveryUncertain;
    return platform.Launch(target)?Outcome::Launched:Outcome::LaunchFailed;
}
}
