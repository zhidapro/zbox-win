#include "plugin_updates.hpp"
#include "host_preferences.hpp"
#include <iostream>
using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){if(argc!=3)return 2;try{
    auto root=fs::temp_directory_path()/(L"zbox-screenshot-upgrade-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));Require(fs::create_directory(root),"fixture root");
    struct Cleanup{fs::path root;~Cleanup(){if(root.parent_path()==fs::temp_directory_path()&&root.filename().wstring().starts_with(L"zbox-screenshot-upgrade-")){std::error_code error;fs::remove_all(root,error);}}}cleanup{root};
    auto data=root/L"data",staging=root/L"staging";fs::create_directory(data);fs::create_directory(staging);HostCompatibility host{"0.1.0","windows-x86_64",1};std::vector<BundledUpdate> updates,previous;
    for(auto id:{"official.screenshot","official.capture-pin","official.pin"}){auto old=fs::path(argv[1])/(std::string(id)+".zhplugin");auto package=PreparePluginPackage(old,staging,host,PackageSource::Bundled);PluginInstaller::Install(package,data,host,InstallIntent::Install);PluginInstaller::SetEnabled(data,id,std::string(id)!="official.pin");SaveLightAppSettings(data,id,{{"keep","unchanged"}});SaveLightAppData(data,id,{false,42,12345});updates.push_back({id,fs::path(argv[2])/(std::string(id)+".zhplugin")});previous.push_back({id,old});}
    auto result=UpdateInstalledBundles(data,staging,host,updates);for(auto& item:result){Require((item.status==BundledUpdateStatus::Updated||item.status==BundledUpdateStatus::Current),item.error.c_str());auto state=PluginInstaller::Read(data,item.id);Require(state&&state->enabled==(item.id!="official.pin"),"enable state preserved");Require(ReadLightAppSettings(data,item.id).at("keep")=="unchanged"&&ReadLightAppData(data,item.id).opens==42,"business data preserved");std::cout<<item.id<<": "<<item.previousVersion<<" -> "<<item.bundledVersion<<'\n';}
    for(auto& item:UpdateInstalledBundles(data,staging,host,updates))Require(item.status==BundledUpdateStatus::Current,"no pending update after success");
    for(auto& item:UpdateInstalledBundles(data,staging,host,previous))Require((item.status==BundledUpdateStatus::NewerInstalled||item.status==BundledUpdateStatus::Current),"no downgrade");
    PluginInstaller::Uninstall(data,"official.pin");auto again=UpdateInstalledBundles(data,staging,host,updates);Require(again[2].status==BundledUpdateStatus::NotInstalled,"uninstalled item remains absent");
    std::cout<<"PASS real previous bundles upgraded, data/enabled state preserved, repeat is Current, downgrade refused, uninstall preserved\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
