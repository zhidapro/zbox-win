#include "host_bootstrap.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <set>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
using Status=BundledUpdateStatus;
void Require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
void Expect(const BundledUpdateResult& item,Status status){
    Require(item.status==status,item.id+" unexpected update result "+std::to_string(static_cast<int>(item.status))+" "+item.error);
}
void SeedData(const fs::path& data,const std::string& id){
    SaveLightAppSettings(data,id,{{"keep",id}});
    SaveLightAppData(data,id,{true,42,12345});
    SaveLightAppDocument(data,id,"upgrade.json","{\"saved\":\""+id+"\"}");
}
void CheckData(const fs::path& data,const std::string& id){
    const auto usage=ReadLightAppData(data,id);
    Require(usage.closeReminder&&usage.opens==42&&usage.visibleMilliseconds==12345,id+" usage or reminder changed");
    Require(ReadLightAppSettings(data,id).at("keep")==id,id+" settings changed");
    Require(ReadLightAppDocument(data,id,"upgrade.json")=="{\"saved\":\""+id+"\"}",id+" document changed");
}
void TestUpgrade(const fs::path& root,const fs::path& oldDir,const fs::path& newDir){
    const auto data=root/L"data",staging=root/L"staging";
    fs::create_directory(data);
    fs::create_directory(staging);
    auto updates=WindowsBundles();
    const std::set<std::string> additions{"official.hot-news","official.timestamp","official.network-assistant","official.prompt-library","official.computer-info"};
    std::set<std::string> missing{"official.computer-info"};
    if(!fs::exists(oldDir/L"official.network-assistant.zbox"))missing=additions;
    if(!fs::exists(oldDir/L"official.sql.zbox"))missing.insert("official.sql");
    Require(updates.size()==24,"expected 24 Windows bundles");
    size_t previousCount=0;
    for(const auto& entry:fs::directory_iterator(oldDir))if(entry.path().extension()==L".zbox")++previousCount;
    Require(previousCount+missing.size()==updates.size(),"previous inventory must be 18, 19 or 23 apps");

    std::vector<BundledUpdate> previous;
    std::map<std::string,std::string> versions,hashes;
    std::set<std::string> disabled{"official.recording"},upgraded;
    if(!missing.contains("official.sql"))disabled.insert("official.sql");
    HostPreferences preferences;
    preferences.theme="dark";
    preferences.showHomeShortcuts=false;
    for(auto& bundle:updates){
        const auto& id=bundle.id;
        const auto oldPath=oldDir/bundle.archive.filename();
        bundle.archive=newDir/bundle.archive.filename();
        Require(fs::exists(oldPath)!=missing.contains(id),id+" unexpected previous inventory");
        Require(bundle.installIfNew==(additions.contains(id)||id=="official.sql"),id+" incorrect introduction policy");
        auto candidate=PreparePluginPackage(bundle.archive,staging,WindowsHost,PackageSource::Bundled);
        const auto& next=candidate.Manifest();
        Require(next.id==id,id+" wrong new package");
        hashes[id]=candidate.Sha256();
        if(missing.contains(id))continue;

        auto old=PreparePluginPackage(oldPath,staging,WindowsHost,PackageSource::Bundled);
        const auto& prior=old.Manifest();
        Require(prior.id==id,id+" wrong previous package");
        const auto comparison=ComparePluginVersions(next.version,prior.version);
        Require(comparison>=0,id+" bundled version regressed");
        if(comparison>0)upgraded.insert(id);
        else if(prior.runtime=="native"&&next.runtime=="native"){
            // Rebuilding an unchanged PE may change its hash. Ship its original release archive.
            bundle.archive=oldPath;
            hashes[id]=old.Sha256();
            std::cout<<"Reuse original native archive "<<id<<" "<<prior.version<<'\n';
        }
        PluginInstaller::Install(old,data,WindowsHost,InstallIntent::Install);
        PluginInstaller::SetEnabled(data,id,!disabled.contains(id));
        SeedData(data,id);
        versions[id]=prior.version;
        previous.push_back({id,oldPath});
        preferences.order.push_back(id);
    }
    Require(previous.size()==previousCount,"previous inventory mismatch");
    std::reverse(preferences.order.begin(),preferences.order.end());
    const auto saved=EncodeHostPreferences(preferences);
    std::ofstream(data/L"preferences.json",std::ios::binary)<<saved;
    const auto verify=[&](const std::set<std::string>& removed){
        Require(EncodeHostPreferences(ReadHostPreferences(data))==saved,"host preferences or custom order changed");
        Require(PluginInstaller::InstalledRecords(data).size()==updates.size()-removed.size(),"installed count");
        for(const auto& bundle:updates){
            const auto& id=bundle.id;
            auto state=PluginInstaller::Read(data,id);
            Require(state&&state->installed==!removed.contains(id),id+" installation state changed");
            Require(state->enabled==(state->installed&&!disabled.contains(id)),id+" enable state changed");
            Require(state->sha256==hashes.at(id),id+" wrong payload");
            CheckData(data,id);
        }
    };

    std::set<std::string> replaced;
    auto first=UpdateInstalledBundles(data,staging,WindowsHost,updates,[&](const std::string& id){replaced.insert(id);});
    Require(first.size()==updates.size(),"missing upgrade results");
    for(const auto& item:first){
        const bool added=missing.contains(item.id);
        Expect(item,added||upgraded.contains(item.id)?Status::Updated:Status::Current);
        Require(added?item.previousVersion.empty():item.previousVersion==versions.at(item.id),item.id+" wrong prior version");
        if(added)SeedData(data,item.id);
        std::cout<<item.id<<": "<<(added?"new":item.previousVersion)<<" -> "<<item.bundledVersion<<'\n';
    }
    Require(replaced==upgraded,"only newer versions may replace installed bundles");
    verify({});

    // Reopen this profile with the previous host's catalog before it updates itself.
    std::map<std::string,std::string> failures;
    const auto visible=InstalledPluginsForHost(data,previous,failures);
    Require(failures.empty()&&visible.size()==previous.size(),"older host registered a newer bundle");
    for(const auto& app:visible){
        Require(versions.contains(app.id),app.id+" should be left for the newer host");
        PluginInstaller::Describe(data,app.id,{previousCount==23?"2.0.2":"1.1.0","windows-x86_64",1});
    }
    Require(InstalledPluginsForHost(data,updates,failures).size()==updates.size()&&failures.empty(),
            "newer host lost a bundle after the older host's update check");
    verify({});

    // Exercise every installIfNew ID, including SQL when upgrading from either release.
    for(const auto& bundle:updates)if(bundle.installIfNew){
        PluginInstaller::SetEnabled(data,bundle.id,false);
        disabled.insert(bundle.id);
    }
    replaced.clear();
    auto repeat=UpdateInstalledBundles(data,staging,WindowsHost,updates,[&](const std::string& id){replaced.insert(id);});
    Require(repeat.size()==updates.size(),"missing repeat results");
    for(const auto& item:repeat)Expect(item,Status::Current);
    Require(replaced.empty(),"unchanged bundles must not be replaced");
    verify({});
    auto downgrade=UpdateInstalledBundles(data,staging,WindowsHost,previous);
    Require(downgrade.size()==previous.size(),"missing downgrade results");
    for(const auto& item:downgrade)
        Expect(item,upgraded.contains(item.id)?Status::NewerInstalled:Status::Current);
    verify({});

    std::set<std::string> removed{"official.json"};
    for(const auto& bundle:updates)if(bundle.installIfNew)removed.insert(bundle.id);
    for(const auto& id:removed)PluginInstaller::Uninstall(data,id);
    auto again=UpdateInstalledBundles(data,staging,WindowsHost,updates);
    Require(again.size()==updates.size(),"missing post-uninstall results");
    for(const auto& item:again)Expect(item,removed.contains(item.id)?Status::NotInstalled:Status::Current);
    verify(removed);
    std::cout<<"PASS "<<previous.size()<<" -> "<<updates.size()<<", "<<missing.size()<<" introduced enabled, "
             <<upgraded.size()<<" upgraded, "<<previous.size()-upgraded.size()<<" unchanged, preferences and data preserved, "
             <<"repeat Current, disabled preserved, no downgrade or reinstall\n";
}
}
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 2;
    try{
        auto root=fs::temp_directory_path()/(L"zbox-web-upgrade-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        Require(fs::create_directory(root),"fixture root");
        struct Cleanup{
            fs::path root;
            ~Cleanup(){
                std::error_code error;
                const auto temp=fs::temp_directory_path(error);
                if(!error&&fs::equivalent(root.parent_path(),temp,error)&&root.filename().wstring().starts_with(L"zbox-web-upgrade-")){
                    fs::remove_all(root,error);
                }
            }
        }cleanup{root};
        TestUpgrade(root,fs::absolute(argv[1]).lexically_normal(),fs::absolute(argv[2]).lexically_normal());
        return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
