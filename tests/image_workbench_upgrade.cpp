#include "host_bootstrap.hpp"
#include <fstream>
#include <iostream>
using namespace zbox;
namespace fs=std::filesystem;
void Require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int wmain(int argc,wchar_t** argv){try{
    if(argc!=2)throw std::runtime_error("Previous delivered Bundled directory required");
    auto root=fs::temp_directory_path()/(L"zbox-image-upgrade-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())),data=root/L"data",staging=root/L"staging";
    fs::create_directories(data);fs::create_directories(staging);
    for(const auto* id:{"official.json","official.diff"}){
        auto old=PreparePluginPackage(fs::path(argv[1])/(Wide(id)+L".zhplugin"),staging,WindowsHost,PackageSource::Bundled);
        PluginInstaller::Install(old,data,WindowsHost,InstallIntent::Install);PluginInstaller::SetEnabled(data,id,std::string_view(id)=="official.json");
        fs::create_directories(data/L"business"/Wide(id));std::ofstream(data/L"business"/Wide(id)/L"sentinel.txt")<<"keep";
    }
    auto image=PreparePluginPackage(ExeDirectory()/L"Bundled/official.image-workbench.zhplugin",staging,WindowsHost,PackageSource::Bundled);
    PluginInstaller::Install(image,data,WindowsHost,InstallIntent::Install);PluginInstaller::Uninstall(data,"official.image-workbench");
    auto results=UpdateInstalledBundles(data,staging,WindowsHost,WindowsBundles());
    for(const auto& result:results)Require(result.status!=BundledUpdateStatus::Failed&&result.status!=BundledUpdateStatus::CleanupPending,"automatic update failed");
    for(const auto* id:{"official.json","official.diff"}){
        auto state=PluginInstaller::Read(data,id);Require(state&&state->installed,"lost installed app");Require(state->enabled==(std::string_view(id)=="official.json"),"enabled state changed");
        auto current=PreparePluginPackage(ExeDirectory()/L"Bundled"/(Wide(id)+L".zhplugin"),staging,WindowsHost,PackageSource::Bundled);
        Require(state->version==current.Manifest().version,"bundle did not update");Require(fs::exists(data/L"business"/Wide(id)/L"sentinel.txt"),"business data lost");
    }
    Require(!PluginInstaller::Read(data,"official.image-workbench")->installed,"restored uninstalled app");
    auto again=UpdateInstalledBundles(data,staging,WindowsHost,WindowsBundles());for(const auto& result:again)Require(result.status!=BundledUpdateStatus::Updated,"success still marked pending");
    std::cout<<"PASS actual previous JSON/Diff packages -> current bundles; enabled/disabled state, business data, uninstalled image app and no pending update retained\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
