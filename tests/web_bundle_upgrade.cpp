#include <algorithm>
#include "plugin_updates.hpp"
#include "host_version.h"
#include "host_preferences.hpp"
#include <iostream>
using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){if(argc!=3)return 2;try{
    auto root=fs::temp_directory_path()/(L"zbox-web-upgrade-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));Require(fs::create_directory(root),"fixture root");
    struct Cleanup{fs::path root;~Cleanup(){if(root.parent_path()==fs::temp_directory_path()&&root.filename().wstring().starts_with(L"zbox-web-upgrade-")){std::error_code error;fs::remove_all(root,error);}}}cleanup{root};
    auto data=root/L"data",staging=root/L"staging";fs::create_directory(data);fs::create_directory(staging);HostCompatibility host{ZBOX_HOST_VERSION,"windows-x86_64",1};std::vector<BundledUpdate> updates,previous;
    for(const auto& file:fs::directory_iterator(argv[1])){
        if(file.path().extension()!=L".zhplugin")continue;
        auto old=PreparePluginPackage(file.path(),staging,host,PackageSource::Bundled);
        const auto& id=old.Manifest().id;
        PluginInstaller::Install(old,data,host,InstallIntent::Install);
        const bool enabled=id!="official.recording";
        PluginInstaller::SetEnabled(data,id,enabled);
        // Unchanged apps use the previous release payload, including its original PE binaries.
        const bool modified=id=="official.json"||id=="official.wechat-editor"||id=="official.recording"||id=="official.pin";
        SaveLightAppSettings(data,id,{{"keep","unchanged"}});
        SaveLightAppData(data,id,{false,42,12345});
        updates.push_back({id,modified?fs::path(argv[2])/file.path().filename():file.path()});
        previous.push_back({id,file.path()});
    }
    auto result=UpdateInstalledBundles(data,staging,host,updates);
    for(auto& item:result){
        Require(item.status==BundledUpdateStatus::Updated||item.status==BundledUpdateStatus::Current,item.error.c_str());
        auto state=PluginInstaller::Read(data,item.id);
        Require(state&&state->enabled==(item.id!="official.recording"),"enable state preserved");
        Require(ReadLightAppSettings(data,item.id).at("keep")=="unchanged"&&ReadLightAppData(data,item.id).opens==42,"business data preserved");
        std::cout<<item.id<<": "<<item.previousVersion<<" -> "<<item.bundledVersion<<'\n';
    }
    const BundledUpdate sql{"official.sql",fs::path(argv[2])/L"official.sql.zhplugin",true};
    auto added=UpdateInstalledBundles(data,staging,host,{sql});
    Require(added[0].status==BundledUpdateStatus::Updated&&PluginInstaller::Read(data,sql.id)->enabled,"new SQL app available on upgrade");
    Require(PluginInstaller::InstalledRecords(data).size()==updates.size()+1,"previous inventory plus SQL");
    PluginInstaller::SetEnabled(data,sql.id,false);
    Require(UpdateInstalledBundles(data,staging,host,{sql})[0].status==BundledUpdateStatus::Current&&!PluginInstaller::Read(data,sql.id)->enabled,"SQL disabled state preserved");
    PluginInstaller::Uninstall(data,sql.id);
    Require(UpdateInstalledBundles(data,staging,host,{sql})[0].status==BundledUpdateStatus::NotInstalled,"SQL uninstall preserved");
    for(auto& item:UpdateInstalledBundles(data,staging,host,updates))Require(item.status==BundledUpdateStatus::Current,"no pending update after success");
    for(auto& item:UpdateInstalledBundles(data,staging,host,previous))Require((item.status==BundledUpdateStatus::NewerInstalled||item.status==BundledUpdateStatus::Current),"no downgrade");
    PluginInstaller::Uninstall(data,"official.json");auto again=UpdateInstalledBundles(data,staging,host,updates);Require(std::any_of(again.begin(),again.end(),[](const auto& item){return item.id=="official.json"&&item.status==BundledUpdateStatus::NotInstalled;}),"uninstalled item remains absent");
    std::cout<<"PASS real previous bundles upgraded, data/enabled state preserved, repeat is Current, downgrade refused, uninstall preserved\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
