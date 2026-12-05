#include "host_bootstrap.hpp"
namespace zbox {
std::vector<BundledUpdate> WindowsBundles(){std::vector<BundledUpdate> result;for(const auto* id:{"official.colorpicker","official.recording","official.recorder","official.translator","official.image-workbench","official.calendar","official.wechat-editor","official.reply","official.screenshot","official.pin","official.capture-pin","official.json","official.sql","official.diff","official.switch","official.layout","official.clipboard","official.daily-reminder","official.input-source"})result.push_back({id,ExeDirectory()/L"Bundled"/(Wide(id)+L".zhplugin"),std::string_view(id)=="official.sql"});return result;}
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
