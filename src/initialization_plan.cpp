#include "initialization_plan.hpp"
#include <algorithm>

namespace zbox {
InitializationPlan PlanInitialization(const std::vector<std::reference_wrapper<const PreparedPlugin>>& payloads,const HostCompatibility& host){
    InitializationPlan plan{};
    ComparePluginVersions(host.version,host.version);
    std::vector<std::string> initialIDs={"official.screenshot","official.pin","official.capture-pin"};
    for(const auto& payload:payloads){
        const auto& id=payload.get().Manifest().id;
        if(id.starts_with("official.")&&std::find(initialIDs.begin(),initialIDs.end(),id)==initialIDs.end())
            initialIDs.push_back(id);
    }
    for(const auto& id:initialIDs){
        InitialAppIntent app;app.id=id;
        const PreparedPlugin* found=nullptr;
        for(const auto& p:payloads)if(p.get().Manifest().id==app.id){if(found)throw std::invalid_argument("duplicate_initial_payload");found=&p.get();}
        if(found){auto& m=found->Manifest();bool compatible=(m.runtime=="native"||m.runtime=="web")&&m.hostProtocol==host.protocol&&host.platform=="windows-x86_64"&&std::find(m.platforms.begin(),m.platforms.end(),host.platform)!=m.platforms.end();
            compatible=compatible&&(!m.minimumHostVersion||ComparePluginVersions(host.version,*m.minimumHostVersion)>=0)&&(!m.maximumHostVersion||ComparePluginVersions(host.version,*m.maximumHostVersion)<=0);
            app.payload=compatible?PayloadReadiness::Compatible:PayloadReadiness::Incompatible;
        }
        plan.apps.push_back(std::move(app));
    }
    return plan;
}
}
