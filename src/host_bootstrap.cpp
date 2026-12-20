#include "host_bootstrap.hpp"
namespace zbox {
std::vector<BundledUpdate> WindowsBundles(){
    std::vector<BundledUpdate> result;
    const auto add=[&](const char* id,bool introduce=false){
        result.push_back({id,ExeDirectory()/L"Bundled"/(Wide(id)+L".zhplugin"),introduce});
    };
    add("official.colorpicker");
    add("official.recording");
    add("official.recorder");
    add("official.translator");
    add("official.image-workbench");
    add("official.calendar");
    add("official.wechat-editor");
    add("official.reply");
    add("official.screenshot");
    add("official.pin");
    add("official.capture-pin");
    add("official.json");
    add("official.sql",true);
    add("official.diff");
    add("official.switch");
    add("official.layout");
    add("official.clipboard");
    add("official.daily-reminder");
    add("official.input-source");
    // Only introduce absent IDs. Existing records include disabled and uninstalled apps.
    add("official.hot-news",true);
    add("official.timestamp",true);
    add("official.network-assistant",true);
    add("official.prompt-library",true);
    return result;
}
std::optional<HostBootstrapResult> BootstrapHost(const HostInstanceGuard& guard,const std::filesystem::path& local,const std::filesystem::path& staging){
    auto inspection=InspectDataRoot(local);
    if(inspection.formalExists){if(!HasInitializedFormalRoot(local))throw FormalRootError("invalid_formal_marker",inspection.formalRoot);return HostBootstrapResult{inspection.formalRoot,false};}
    std::vector<PreparedPlugin> packages;std::vector<std::reference_wrapper<const PreparedPlugin>> references;
    for(const auto& bundle:WindowsBundles())packages.push_back(PreparePluginPackage(bundle.archive,staging,WindowsHost,PackageSource::Bundled));
    for(const auto& package:packages)references.push_back(std::cref(package));
    auto plan=PlanInitialization(references,WindowsHost);
    if(!ui::ConfirmInitialization(nullptr,plan))return {};
    return HostBootstrapResult{InitializeFormalRoot(guard,local,staging,WindowsHost,references),true};
}
}
