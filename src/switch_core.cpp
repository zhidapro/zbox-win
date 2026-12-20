#include "switch_core.hpp"
#include <algorithm>

namespace zbox::appswitch {
namespace {
Frame Intersection(Frame a,Frame b){
    return {std::max(a.left,b.left),std::max(a.top,b.top),std::min(a.right,b.right),std::min(a.bottom,b.bottom)};
}
std::uint64_t Area(Frame frame){
    if(frame.left>=frame.right||frame.top>=frame.bottom)return 0;
    return std::uint64_t(std::int64_t(frame.right)-frame.left)*std::uint64_t(std::int64_t(frame.bottom)-frame.top);
}
}

std::vector<Window> CoveredSiblings(std::uintptr_t recent,const std::vector<Frame>& screens,const std::vector<Layer>& layers){
    if(screens.size()<2)return {};
    auto display=[&](Frame frame){
        auto best=screens.size();
        std::uint64_t largest=0;
        for(std::size_t i=0;i<screens.size();++i){
            const auto area=Area(Intersection(frame,screens[i]));
            if(area>largest){best=i;largest=area;}
        }
        return best;
    };
    const auto target=std::find_if(layers.begin(),layers.end(),[&](const Layer& l){return l.sameApp&&l.window.handle==recent;});
    if(target==layers.end()||target->window.minimized)return {};
    const auto primary=display(target->frame);
    if(primary==screens.size())return {};

    std::vector<bool> seen(screens.size());
    seen[primary]=true;
    std::vector<Frame> covers;
    std::vector<Window> result;
    for(const auto& layer:layers){
        if(layer.window.minimized)continue;
        if(!layer.sameApp){covers.push_back(layer.frame);continue;}
        const auto index=display(layer.frame);
        if(index==screens.size()||seen[index])continue;
        // The first window owns its display even if uncovered. Leave lower windows alone.
        seen[index]=true;
        const auto portion=Intersection(layer.frame,screens[index]);
        if(std::any_of(covers.begin(),covers.end(),[&](Frame f){return Area(Intersection(portion,f))>0;}))
            result.push_back(layer.window);
    }
    return result;
}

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
        return platform.RequestForeground(found.windows)?Outcome::ActivationRequested:Outcome::ActivationRestricted;
    }
    if(found.running)return Outcome::RunningNoWindow;
    if(found.uncertain)return Outcome::DiscoveryUncertain;
    return platform.Launch(target)?Outcome::Launched:Outcome::LaunchFailed;
}
}
