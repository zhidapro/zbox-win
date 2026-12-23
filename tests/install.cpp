#include "plugin_install.hpp"
#include "io_path.hpp"
#include "plugin_updates.hpp"
#include "common.hpp"
#include "miniz.h"
#include <fstream>
#include <functional>
#include <iostream>
#include "link_fixtures.hpp"
using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool ok) { if(!ok) throw std::runtime_error("assertion failed"); }
std::string Read(const fs::path& path) { std::ifstream file(path,std::ios::binary); Require(bool(file)); return {std::istreambuf_iterator<char>(file),{}}; }
void Put(std::string& bytes,size_t offset,uint32_t value,size_t width) { for(size_t i=0;i<width;++i) bytes.at(offset+i)=static_cast<char>((value>>(i*8))&255); }
void Write(const fs::path& path,const std::string& bytes) { std::ofstream stream(path,std::ios::binary); Require(bool(stream)); stream.write(bytes.data(),bytes.size()); Require(bool(stream)); }
std::string ObjectID(const fs::path& path) { Handle file(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));BY_HANDLE_FILE_INFORMATION i{};Require(bool(file)&&GetFileInformationByHandle(file.get(),&i));return std::to_string(i.dwVolumeSerialNumber)+":"+std::to_string(i.nFileIndexHigh)+":"+std::to_string(i.nFileIndexLow); }
struct Item { std::string name,data; uint32_t attributes=0100644U<<16; uint16_t flags=0x0800,method=0; };
// Small stored-ZIP fixture builder; independent of miniz's excluded ZIP writer.
std::string Zip(const std::vector<Item>& entries) {
    std::string bytes,central;
    for(const auto& e:entries) {
        auto offset=bytes.size(); auto crc=static_cast<uint32_t>(mz_crc32(0,reinterpret_cast<const unsigned char*>(e.data.data()),e.data.size()));
        std::string local(30,'\0'); Put(local,0,0x04034b50,4); Put(local,4,20,2); Put(local,6,e.flags,2); Put(local,8,e.method,2);
        Put(local,14,crc,4); Put(local,18,static_cast<uint32_t>(e.data.size()),4); Put(local,22,static_cast<uint32_t>(e.data.size()),4); Put(local,26,static_cast<uint32_t>(e.name.size()),2);
        bytes+=local+e.name+e.data;
        std::string header(46,'\0'); Put(header,0,0x02014b50,4); Put(header,4,0x0314,2); Put(header,6,20,2); Put(header,8,e.flags,2); Put(header,10,e.method,2);
        Put(header,16,crc,4); Put(header,20,static_cast<uint32_t>(e.data.size()),4); Put(header,24,static_cast<uint32_t>(e.data.size()),4); Put(header,28,static_cast<uint32_t>(e.name.size()),2); Put(header,38,e.attributes,4); Put(header,42,static_cast<uint32_t>(offset),4);
        central+=header+e.name;
    }
    std::string end(22,'\0'); Put(end,0,0x06054b50,4); Put(end,8,static_cast<uint32_t>(entries.size()),2); Put(end,10,static_cast<uint32_t>(entries.size()),2); Put(end,12,static_cast<uint32_t>(central.size()),4); Put(end,16,static_cast<uint32_t>(bytes.size()),4);
    return bytes+central+end;
}

const HostCompatibility host{"0.1.0","windows-x86_64",1};
constexpr const char* appID="example.install";
std::string Manifest(const std::string& version,const std::string& id=appID) {
    return "{\"schemaVersion\":1,\"id\":\""+id+"\",\"name\":\"安装事务夹具\",\"version\":\""+version+
        "\",\"hostProtocol\":1,\"platforms\":[\"windows-x86_64\"],\"runtime\":\"native\",\"entry\":\"bin/tool.exe\",\"capabilities\":[]}";
}
void RemoveTestTree(const fs::path& root) {
    auto attributes=GetFileAttributesW(root.c_str()); if(attributes==INVALID_FILE_ATTRIBUTES) return;
    if(attributes&FILE_ATTRIBUTE_DIRECTORY) {
        if(!(attributes&FILE_ATTRIBUTE_REPARSE_POINT)) for(const auto& item:fs::directory_iterator(root)) RemoveTestTree(item.path());
        Require(RemoveDirectoryW(root.c_str())!=0);
    } else Require(DeleteFileW(root.c_str())!=0);
}
struct Fixture {
    fs::path root,staging,data,archive,current,record,tx;
    bool owns=true;
    explicit Fixture(fs::path existing={}) {
        static unsigned counter=0;
        root=existing.empty()?fs::temp_directory_path()/(L"zbox-install-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++counter)):existing;
        owns=existing.empty(); staging=root/L"staging"; data=root/L"data"; archive=root/L"input.zbox";
        current=data/L"plugins"/appID/L"current";record=current.parent_path()/L"record.json";tx=data/L"plugins"/L".transactions"/appID;
        if(owns) {
            Require(fs::create_directory(root));fs::create_directory(staging);fs::create_directory(data);
            fs::create_directories(data/L"business"/appID);Write(data/L"business"/appID/L"sentinel","business unchanged\0bytes");
            Write(root/L"original.txt","user original");
        }
    }
    ~Fixture(){if(owns)try{RemoveTestTree(root);}catch(...){std::cerr<<"cleanup retained test root\n";}}
    PreparedPlugin Prepare(std::string version="1.0.0",PackageSource source=PackageSource::LocalImport,std::string id=appID) {
        Write(archive,Zip({{"manifest.json",Manifest(version,id)},{"bin/tool.exe","synthetic non-executable "+version},{"资料.txt","fixture content"}}));
        return PreparePluginPackage(archive,staging,host,source);
    }
    void Initial(bool enabled=false,PackageSource source=PackageSource::LocalImport) {
        auto prepared=Prepare("1.0.0",source); PluginInstaller::Install(prepared,data,host,InstallIntent::Install);
        if(enabled)PluginInstaller::SetEnabled(data,appID,true);
    }
    void Intact() { Require(Read(data/L"business"/appID/L"sentinel")=="business unchanged"&&Read(root/L"original.txt")=="user original"); }
    void Version(const std::string& version,bool enabled=false) {
        auto state=PluginInstaller::Read(data,appID);Require(state&&state->version==version&&state->enabled==enabled&&state->installed);
        Require(Read(current/L"bin/tool.exe")=="synthetic non-executable "+version);Require(!fs::exists(tx));Intact();
    }
};
template<class F> void Reject(F action,const std::string& code) {
    try{action();}catch(const InstallError& e){if(e.code!=code)throw std::runtime_error("expected "+code+", got "+e.code);return;}
    throw std::runtime_error("expected rejection "+code);
}
#ifdef ZBOX_INSTALL_TESTING
void CrashChild(const fs::path& root,const std::string& point,bool recovery=false,bool enabled=false,bool uninstall=false) {
    wchar_t executable[32768]{};Require(GetModuleFileNameW(nullptr,executable,32768)!=0);
    auto command=L"\""+std::wstring(executable)+(recovery?L"\" --recover \"":enabled?L"\" --enable \"":uninstall?L"\" --uninstall \"":L"\" --crash \"")+root.wstring()+L"\" "+fs::path(point).wstring();
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
    Require(CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)!=0);
    Handle child(process.hProcess),thread(process.hThread);Require(WaitForSingleObject(child.get(),30000)==WAIT_OBJECT_0);
    DWORD code=0;Require(GetExitCodeProcess(child.get(),&code)&&code==73);
}
#endif
}
int wmain(int argc,wchar_t** argv) {
#ifdef ZBOX_INSTALL_TESTING
    if(argc==4&&(std::wstring(argv[1])==L"--crash"||std::wstring(argv[1])==L"--recover"||std::wstring(argv[1])==L"--enable"||std::wstring(argv[1])==L"--uninstall")) {
        try {
        Fixture f(argv[2]);auto target=fs::path(argv[3]).string();
        SetInstallTestHook([&](const char* point){if(target==point)ExitProcess(73);});
        if(std::wstring(argv[1])==L"--recover"){PluginInstaller::Recover(f.data,appID);return 74;}
        if(std::wstring(argv[1])==L"--enable"){PluginInstaller::SetEnabled(f.data,appID,true);return 74;}
        if(std::wstring(argv[1])==L"--uninstall"){PluginInstaller::Uninstall(f.data,appID);return 74;}
        auto installed=PluginInstaller::Read(f.data,appID);
        auto prepared=f.Prepare("2.0.0",installed->source);
        PluginInstaller::Install(prepared,f.data,host,InstallIntent::Update);return 74;
        } catch(const std::exception& error){std::cerr<<"crash fixture failed before hook: "<<error.what()<<'\n';return 75;}
    }
#else
    (void)argc;(void)argv;
#endif
    int passed=0,failed=0;
    auto test=[&](const std::string& name,const std::function<void()>& action){
        try{action();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cerr<<"FAIL "<<name<<": "<<e.what()<<'\n';}
#ifdef ZBOX_INSTALL_TESTING
        SetInstallTestHook({});
#endif
    };
    if(argc==2)test("offline Web inventory keeps the full 1024-byte package path budget", [&]{
        Fixture f;
        const auto source=fs::path(argv[1]);
        const auto icon=Read(source/L"resources/brand.png");
        const auto manifest=Read(source/L"tests/fixtures/manifest/offline.json");
        const HostCompatibility target{"1.1.2","windows-x86_64",1};
        const std::string id="example.offline";
        std::string name="current/"; // Authored directory, distinct from the host's own prefix.
        for(int i=0;i<4;++i)name+=std::string(250,'a')+"/";
        name+="boundary.txt";
        Require(name.size()==1024);
        auto stage=[&](const std::string& asset){
            Write(f.archive,Zip({{"manifest.json",manifest},{"icon.png",icon},{"index.html","<html></html>"},{asset,"asset"}}));
            return PreparePluginPackage(f.archive,f.staging,target,PackageSource::LocalImport);
        };
        try { stage("x"+name); throw std::runtime_error("oversized package path admitted"); }
        catch(const ManifestError& error){ Require(error.code=="unsafe_path"); }
        auto package=stage(name);
        PluginInstaller::Install(package,f.data,target,InstallIntent::InstallEnabled);
        Require(Read(IoPath(f.data/L"plugins"/id/L"current"/name))=="asset");
        {auto lease=PluginInstaller::AcquireForRun(f.data,id,target);Require(lease.Manifest().id==id);}
        PluginInstaller::SetEnabled(f.data,id,false);
        Require(!PluginInstaller::Read(f.data,id)->enabled);
        PluginInstaller::Uninstall(f.data,id);
        Require(!fs::exists(f.data/L"plugins"/L".transactions"/id));
        f.Intact();
    });
    if(argc==2)test("offline Web transactions pin the reviewed ZIP and preserve grants and rollback", [&]{
        Fixture f;
        const auto source=fs::path(argv[1]);
        const auto icon=Read(source/L"resources/brand.png");
        const std::string id="example.offline";
        const auto installed=f.data/L"plugins"/id;
        const HostCompatibility target{"1.1.2","windows-x86_64",1};
        auto prepare=[&](std::string version,std::string directories=""){
            auto json=Read(source/L"tests/fixtures/manifest/offline.json");
            json.replace(json.find("1.0.0"),5,version);
            if(!directories.empty()){
                json.replace(json.find(R"(["drafts"])"),10,directories);
                json.insert(json.find(R"("settings.read")"),R"("file.export","storage.readText",)");
                json.insert(json.find(R"("settings.read":)"),R"("file.export":"Save","storage.readText":"Read",)");
            }
            Write(f.archive,Zip({{"manifest.json",json},{"icon.png",icon},{"index.html","<html></html>"}}));
            return PreparePluginPackage(f.archive,f.staging,target,PackageSource::LocalImport);
        };
        auto first=prepare("1.0.0");
        auto second=prepare("1.1.0"); // Replaces the source before the user confirms.
        {
            Fixture legacy;
            auto native=legacy.Prepare("0.9.0",PackageSource::LocalImport,id);
            PluginInstaller::Install(native,legacy.data,target,InstallIntent::InstallEnabled);
            Reject([&]{PluginInstaller::Install(first,legacy.data,target,InstallIntent::Update);},"source_mismatch");
            Require(PluginInstaller::Read(legacy.data,id)->runtime=="native");
        }
        auto state=PluginInstaller::Install(first,f.data,target,InstallIntent::InstallEnabled);
        Require(state.grants.size()==2&&state.previousVersion.empty());
        Require(PluginArchiveSha256(installed/L"active.zbox")==first.Sha256());
        Reject([&]{PluginInstaller::SetGrants(f.data,id,{"file.export"});},"invalid_grants");
        Reject([&]{PluginInstaller::SetGrants(f.data,id,{"settings.read","settings.read"});},"invalid_grants");
        PluginInstaller::SetGrants(f.data,id,{"settings.read"});
        {auto lease=PluginInstaller::AcquireForRun(f.data,id,target);
         Reject([&]{PluginInstaller::SetGrants(f.data,id,{});},"running_state_requires_close");}
        Require(!PluginInstaller::Read(f.data,id)->opened);
        Write(installed/L"opened",""); // The real open signal is tested in web-session.
        PluginInstaller::SetEnabled(f.data,id,false);
        state=PluginInstaller::Install(second,f.data,target,InstallIntent::Update);
        Require(!state.enabled&&state.grants==std::vector<std::string>{"settings.read"});
        Require(state.previousVersion=="1.0.0"&&!state.opened);
        auto third=prepare("1.2.0");
        PluginInstaller::Install(third,f.data,target,InstallIntent::Update);
        Reject([&]{PluginInstaller::Install(second,f.data,target,InstallIntent::Rollback);},"rollback_unavailable");
        auto restore=PluginInstaller::PrepareRollback(f.data,id,f.staging,target);
        Require(restore.Sha256()==first.Sha256());
        PluginInstaller::SetGrants(f.data,id,{});
        state=PluginInstaller::Install(restore,f.data,target,InstallIntent::Rollback);
        Require(!state.enabled&&state.grants.empty()&&state.previousVersion.empty()&&state.version=="1.0.0");
        Require(state.opened&&PluginInstaller::Read(f.data,id)->opened);
        Reject([&]{PluginInstaller::Install(second,f.data,target,InstallIntent::Update);},"version_not_newer");
        Require(!fs::exists(installed/L"previous.zbox"));
        Require(state.highestSha256==third.Sha256());
        Require(PluginInstaller::Read(f.data,id)->highestSha256==third.Sha256());
        Reject([&]{PluginInstaller::ReviewLocal(f.data,first);},"same_package");
        auto conflict=prepare("1.2.0",R"(["drafts","different"])");
        Reject([&]{PluginInstaller::ReviewLocal(f.data,conflict);},"version_conflict");
        Reject([&]{PluginInstaller::Install(conflict,f.data,target,InstallIntent::Update);},"version_conflict");
        // Old rollback receipts lack evidence for the higher version; do not
        // infer it from the low version's digest or an incoming archive.
        const auto receipt=installed/L"record.json";
        const auto bytes=Read(receipt);
        const std::string hashField=",\"highestSha256\":\""+third.Sha256()+"\"";
        auto legacy=bytes;
        legacy.erase(legacy.find(hashField),hashField.size());
        Write(receipt,legacy);
        Reject([&]{PluginInstaller::ReviewLocal(f.data,third);},"version_conflict");
        Write(receipt,bytes);
        Require(PluginInstaller::ReviewLocal(f.data,third)->highestSha256==third.Sha256());
        state=PluginInstaller::Install(third,f.data,target,InstallIntent::Update);
        Require(!state.enabled&&state.version=="1.2.0"&&state.previousVersion=="1.0.0");
        auto next=prepare("1.3.0",R"(["drafts","notes"])");
        state=PluginInstaller::Install(next,f.data,target,InstallIntent::Update);
        Require(state.previousVersion=="1.0.0"&&state.previousSha256==first.Sha256()&&state.grants.empty());
        const auto all=next.Manifest().capabilities;
        PluginInstaller::SetGrants(f.data,id,all);
        Write(installed/L"opened","");
        auto reordered=prepare("1.4.0",R"(["notes","drafts"])");
        state=PluginInstaller::Install(reordered,f.data,target,InstallIntent::Update);
        Require(state.grants==std::vector<std::string>{"storage.readText","settings.read","storage.writeText"});
        state=PluginInstaller::SetGrants(f.data,id,all);
        auto changed=prepare("1.5.0",R"(["private"])");
        const auto preview=PluginInstaller::OfflineGrants(changed.Manifest(),&state);
        state=PluginInstaller::Install(changed,f.data,target,InstallIntent::Update);
        Require(state.grants==preview&&preview==std::vector<std::string>{"settings.read"});
        PluginInstaller::SetGrants(f.data,id,all);
        auto backup=PluginInstaller::PrepareRollback(f.data,id,f.staging,target);
        state=PluginInstaller::Install(backup,f.data,target,InstallIntent::Rollback);
        Require(state.grants==preview&&state.version=="1.3.0");
        // Only the original archive can repair an installed generation.
        Write(installed/L"current/index.html","damaged");
        Reject([&]{PluginInstaller::Read(f.data,id);},"tree_changed");
        Reject([&]{PluginInstaller::ReviewLocal(f.data,changed);},"tree_changed");
        auto repair=PluginInstaller::ReviewLocal(f.data,next);
        Require(repair&&repair->needsRepair&&repair->grants==preview);
        Write(installed/L"current/foreign.txt","preserve");
        Reject([&]{PluginInstaller::Install(next,f.data,target,InstallIntent::Repair);},"unknown_content");
        Require(Read(installed/L"current/foreign.txt")=="preserve");
        fs::remove(installed/L"current/foreign.txt");
        state=PluginInstaller::Install(next,f.data,target,InstallIntent::Repair);
        Require(state.opened&&!state.enabled&&state.grants==preview&&state.highestSha256==changed.Sha256());
        Require(Read(installed/L"current/index.html")=="<html></html>");
        Reject([&]{PluginInstaller::Install(next,f.data,target,InstallIntent::Repair);},"repair_unavailable");
        state=PluginInstaller::Install(prepare("1.6.0"),f.data,target,InstallIntent::Update);
        Require(state.previousVersion=="1.3.0");
        for(auto name:{L"previous.zbox",L"active.zbox"}){
            auto path=installed/name;
            fs::rename(path,f.root/name);
            Require(fs::create_directory(path));
            Write(path/L"unknown.txt","preserve");
            Reject([&]{PluginInstaller::Uninstall(f.data,id);},"invalid_archive");
            Require(Read(path/L"unknown.txt")=="preserve");
            fs::remove(path/L"unknown.txt");fs::remove(path);
            fs::rename(f.root/name,path);
        }
        fs::remove(installed/L"current/manifest.json");
        auto latest=prepare("1.6.0");
        state=PluginInstaller::Install(latest,f.data,target,InstallIntent::Repair);
        Require(state.previousVersion=="1.3.0"&&PluginInstaller::PrepareRollback(f.data,id,f.staging,target).Sha256()==next.Sha256());
        fs::remove(installed/L"previous.zbox");
        Require(PluginInstaller::Read(f.data,id)->previousVersion.empty());
        Reject([&]{PluginInstaller::PrepareRollback(f.data,id,f.staging,target);},"rollback_unavailable");
        PluginInstaller::Uninstall(f.data,id);
        Require(!fs::exists(installed/L"active.zbox")&&PluginInstaller::Read(f.data,id)->grants.empty());
        PluginInstaller::Install(latest,f.data,target,InstallIntent::InstallEnabled);
        Write(installed/L"opened","");
        PluginInstaller::Install(prepare("1.7.0"),f.data,target,InstallIntent::Update);
        PluginInstaller::Install(latest,f.data,target,InstallIntent::Rollback);
        PluginInstaller::Uninstall(f.data,id);
        Reject([&]{PluginInstaller::Install(latest,f.data,target,InstallIntent::InstallEnabled);},"version_not_newer");
        state=PluginInstaller::Install(prepare("1.7.0"),f.data,target,InstallIntent::InstallEnabled);
        Require(state.version=="1.7.0"&&state.enabled);
        f.Intact();
    });
    test("first install is disabled and keeps original prepared ownership",[]{Fixture f;auto p=f.Prepare();auto original=p.Root();auto r=PluginInstaller::Install(p,f.data,host,InstallIntent::Install);Require(!r.enabled&&fs::exists(original));f.Version("1.0.0");p.Discard();Require(!fs::exists(original));f.Version("1.0.0");});
    test("update preserves enabled and business data",[]{Fixture f;f.Initial(true);auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);f.Version("2.0.0",true);});
    test("update preserves disabled",[]{Fixture f;f.Initial();auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);f.Version("2.0.0");});
    test("bundled automatic update",[]{Fixture f;f.Initial(true,PackageSource::Bundled);auto p=f.Prepare("2.0.0",PackageSource::Bundled);PluginInstaller::Install(p,f.data,host,InstallIntent::AutomaticUpdate);f.Version("2.0.0",true);});
    for(std::string minimum:{"1.1.0","1.1.2"})test("host update ignores a newer build's hot news, minimum "+minimum,[=]{
        Fixture f;
        f.Initial(false,PackageSource::LocalImport);
        const std::string id="official.hot-news";
        const HostCompatibility newer{"1.1.2","windows-x86_64",1};
        const HostCompatibility older{"1.1.0","windows-x86_64",1};
        // The preview declared 1.1.0 even though that release did not know news.fetch.
        const auto manifest=R"({"schemaVersion":1,"id":"official.hot-news","name":"热点新闻","version":"1.2.0",)"
            R"("hostProtocol":1,"minimumHostVersion":")"+minimum+R"(","platforms":["windows-x86_64"],)"
            R"("runtime":"web","entry":"index.html","capabilities":["settings.read","settings.open","news.fetch","links.open"]})";
        Write(f.archive,Zip({{"manifest.json",manifest},{"index.html","fixture"}}));
        auto package=PreparePluginPackage(f.archive,f.staging,newer,PackageSource::Bundled);
        PluginInstaller::Install(package,f.data,newer,InstallIntent::Install);
        PluginInstaller::SetEnabled(f.data,id,true);
        if(minimum==newer.version){
            try{PluginInstaller::Describe(f.data,id,older);throw std::runtime_error("older host accepted future app");}
            catch(const ManifestError& error){Require(error.code=="host_too_old");}
        }
        auto thirdParty=manifest;
        thirdParty.replace(thirdParty.find(id),id.size(),appID);
        try{ReadPluginManifest(thirdParty,newer,PackageSource::LocalImport,package.Root());throw std::runtime_error("private capability accepted");}
        catch(const ManifestError& error){Require(error.code=="unsupported_capability"&&error.field=="$.capabilities[2]");}
        std::map<std::string,std::string> failures;
        const auto oldApps=InstalledPluginsForHost(f.data,{},failures);
        Require(failures.empty()&&oldApps.size()==1&&oldApps.front().id==appID&&!oldApps.front().enabled);
        for(const auto& app:oldApps)PluginInstaller::Describe(f.data,app.id,older);
        const auto newApps=InstalledPluginsForHost(f.data,{{id,f.archive}},failures);
        Require(failures.empty()&&newApps.size()==2);
        Require(PluginInstaller::Describe(f.data,id,newer).capabilities.at(2)=="news.fetch");
        auto preserved=PluginInstaller::Read(f.data,id);
        Require(preserved&&preserved->enabled&&preserved->sha256==package.Sha256());
        f.Version("1.0.0",false);
    });
    for(auto version:{"0.9.0","1.0.0"}) test(std::string("no downgrade or same-version replacement ")+version,[=]{Fixture f;f.Initial();auto p=f.Prepare(version);Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);},"version_not_newer");f.Version("1.0.0");});
    test("numeric semver comparison",[]{Require(ComparePluginVersions("2.10.0","2.9.9")>0&&ComparePluginVersions("10.0.0","2.0.0")>0);});
    test("uninstall removes registered payload and preserves data usage and tombstone",[]{Fixture f;f.Initial(true);Write(f.data/L"usage-statistics.json","usage sentinel");auto state=PluginInstaller::Uninstall(f.data,appID);Require(!state.installed&&!state.enabled&&!fs::exists(f.current)&&fs::exists(f.record));Require(!PluginInstaller::Read(f.data,appID)->installed&&Read(f.data/L"usage-statistics.json")=="usage sentinel");f.Intact();});
    test("repeated uninstall does not rewrite tombstone",[]{Fixture f;f.Initial();PluginInstaller::Uninstall(f.data,appID);auto identity=ObjectID(f.record);PluginInstaller::Uninstall(f.data,appID);Require(ObjectID(f.record)==identity);f.Intact();});
    test("actual uninstalled record prevents automatic restore and explicit reinstall stays disabled",[]{Fixture f;f.Initial(true,PackageSource::Bundled);PluginInstaller::Uninstall(f.data,appID);auto p=f.Prepare("2.0.0",PackageSource::Bundled);Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::AutomaticUpdate);},"not_installed");PluginInstaller::Install(p,f.data,host,InstallIntent::Install);f.Version("2.0.0",false);});
    test("uninstall refuses active run lease without changing state",[]{Fixture f;f.Initial(true);auto lease=PluginInstaller::AcquireForRun(f.data,appID,host);auto before=Read(f.record);Reject([&]{PluginInstaller::Uninstall(f.data,appID);},"running_uninstall_requires_close");Require(Read(f.record)==before&&fs::exists(f.current));f.Intact();});
    test("uninstall refuses foreign payload content and keeps it",[]{Fixture f;f.Initial();Write(f.current/L"foreign.txt","keep");Reject([&]{PluginInstaller::Uninstall(f.data,appID);},"tree_changed");Require(Read(f.current/L"foreign.txt")=="keep");f.Intact();});
    test("uninstall missing item does not fabricate a tombstone",[]{Fixture f;Reject([&]{PluginInstaller::Uninstall(f.data,appID);},"not_installed");Require(!fs::exists(f.record));f.Intact();});
    for(bool enabled:{false,true})test("bundle coordinator preserves enabled state and is idempotent",[=]{Fixture f;f.Initial(enabled,PackageSource::Bundled);auto p=f.Prepare("2.0.0",PackageSource::Bundled);auto results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results.size()==1&&results[0].status==BundledUpdateStatus::Updated);f.Version("2.0.0",enabled);results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::Current);f.Version("2.0.0",enabled);});
    test("bundle coordinator skips absent and third-party without opening archive",[]{Fixture f;f.Initial();auto results=UpdateInstalledBundles(f.data,f.staging,host,{{"example.absent",f.root/L"missing.zbox"},{appID,f.root/L"missing.zbox"}});Require(results[0].status==BundledUpdateStatus::NotInstalled&&results[1].status==BundledUpdateStatus::ThirdParty);f.Version("1.0.0");});
    test("matching hash cannot admit a different package extension",[]{
        Fixture f;f.Initial(false,PackageSource::Bundled);
        const auto renamed=f.root/L"matching.zip";
        fs::copy_file(f.archive,renamed);
        const auto result=UpdateInstalledBundles(f.data,f.staging,host,{{appID,renamed}}).front();
        Require(result.status==BundledUpdateStatus::Failed&&result.error=="invalid_package_extension");
        f.Version("1.0.0",false);
    });
    test("matching bundled archive does not create or require staging",[]{
        Fixture f;f.Initial(false,PackageSource::Bundled);
        const auto unavailable=f.root/L"unused-staging";
        const auto result=UpdateInstalledBundles(f.data,unavailable,host,{{appID,f.archive}}).front();
        Require(result.status==BundledUpdateStatus::Current&&result.bundledVersion=="1.0.0"&&!fs::exists(unavailable));
    });
    test("bundle coordinator does not restore uninstall or downgrade higher version",[]{Fixture f;f.Initial(false,PackageSource::Bundled);auto p=f.Prepare("0.9.0",PackageSource::Bundled);auto results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::NewerInstalled);f.Version("1.0.0");PluginInstaller::Uninstall(f.data,appID);results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::NotInstalled&&!fs::exists(f.current));f.Intact();});
    test("bundle coordinator rejects different content at same version",[]{Fixture f;f.Initial(false,PackageSource::Bundled);Write(f.archive,Zip({{"manifest.json",Manifest("1.0.0")},{"bin/tool.exe","different"}}));auto results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::Failed&&results[0].error=="same_version_payload_changed");f.Version("1.0.0");});
    test("bundle coordinator does not close active app",[]{Fixture f;f.Initial(true,PackageSource::Bundled);auto p=f.Prepare("2.0.0",PackageSource::Bundled);auto lease=PluginInstaller::AcquireForRun(f.data,appID,host);auto results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::Failed&&results[0].error=="running_update_requires_close");f.Version("1.0.0",true);});
    test("bundle coordinator rejects duplicate identities before mutation",[]{Fixture f;f.Initial(false,PackageSource::Bundled);auto p=f.Prepare("2.0.0",PackageSource::Bundled);try{UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive},{appID,f.archive}});}catch(const std::invalid_argument&){f.Version("1.0.0");return;}throw std::runtime_error("accepted duplicates");});
    test("bundle failure does not prevent another item update",[]{Fixture f;f.Initial(false,PackageSource::Bundled);auto second=f.Prepare("1.0.0",PackageSource::Bundled,"example.other");PluginInstaller::Install(second,f.data,host,InstallIntent::Install);auto p=f.Prepare("2.0.0",PackageSource::Bundled);auto results=UpdateInstalledBundles(f.data,f.staging,host,{{"example.other",f.root/L"missing.zbox"},{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::Failed&&results[1].status==BundledUpdateStatus::Updated);f.Version("2.0.0");Require(PluginInstaller::Read(f.data,"example.other")->version=="1.0.0");});
    test("bundle archive identity must match catalog item",[]{Fixture f;f.Initial(false,PackageSource::Bundled);auto p=f.Prepare("2.0.0",PackageSource::Bundled,"example.other");auto results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});Require(results[0].status==BundledUpdateStatus::Failed&&results[0].error=="bundle_identity_mismatch");f.Version("1.0.0");});
    for(auto intent:{InstallIntent::Update,InstallIntent::AutomaticUpdate}) test("update cannot restore absent item",[=]{Fixture f;auto p=f.Prepare();Reject([&]{PluginInstaller::Install(p,f.data,host,intent);},"not_installed");Require(!PluginInstaller::Read(f.data,appID));f.Intact();});
    test("bundled cannot replace local import",[]{Fixture f;f.Initial();auto p=f.Prepare("2.0.0",PackageSource::Bundled);Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::AutomaticUpdate);},"source_mismatch");f.Version("1.0.0");});
    test("local cannot replace bundled",[]{Fixture f;f.Initial(false,PackageSource::Bundled);auto p=f.Prepare("2.0.0");Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);},"source_mismatch");f.Version("1.0.0");});
    test("automatic update cannot update local third-party item",[]{Fixture f;f.Initial();auto p=f.Prepare("2.0.0");Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::AutomaticUpdate);},"automatic_requires_bundled");f.Version("1.0.0");});
    test("running update refuses before mutation",[]{Fixture f;f.Initial();auto p=f.Prepare("2.0.0");Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update,true);},"running_update_requires_close");f.Version("1.0.0");});
    test("record snapshot alone does not reserve a running generation",[]{Fixture f;f.Initial(true);auto snapshot=PluginInstaller::Read(f.data,appID);auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update,false);Require(snapshot->version=="1.0.0");f.Version("2.0.0",true);});
    test("compatibility checked again at install",[]{Fixture f;f.Initial();auto p=f.Prepare("2.0.0");try{PluginInstaller::Install(p,f.data,{"0.1.0","windows-arm64",1},InstallIntent::Update);throw std::runtime_error("accepted");}catch(const ManifestError&){}f.Version("1.0.0");});
    test("discarded prepared object cannot install",[]{Fixture f;auto p=f.Prepare();p.Discard();try{PluginInstaller::Install(p,f.data,host,InstallIntent::Install);throw std::runtime_error("accepted");}catch(const PackageError& e){Require(e.code=="prepared_consumed");}Require(!fs::exists(f.tx));});
    test("unknown payload file stops update and is retained",[]{Fixture f;f.Initial();Write(f.current/L"foreign.txt","keep");auto p=f.Prepare("2.0.0");Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);},"tree_changed");Require(Read(f.current/L"foreign.txt")=="keep");});
    test("same bytes replaced with another file identity rejected",[]{Fixture f;f.Initial();auto path=f.current/L"bin/tool.exe";auto text=Read(path);fs::rename(path,f.root/L"old-object");Write(path,text);Reject([&]{PluginInstaller::Read(f.data,appID);},"tree_changed");});
    test("modified payload content rejected",[]{Fixture f;f.Initial();Write(f.current/L"bin/tool.exe","modified");Reject([&]{PluginInstaller::Read(f.data,appID);},"tree_changed");});
    test("hardlinked installed payload rejected",[]{Fixture f;f.Initial();zbox::test::CreateFileHardLink(f.root/L"linked.exe",f.current/L"bin/tool.exe");Reject([&]{PluginInstaller::Read(f.data,appID);},"unsafe_object");});
    test("junction plugins root rejected without touching target",[]{Fixture f;auto other=f.root/L"other";fs::create_directory(other);zbox::test::CreateDirectoryJunction(f.data/L"plugins",other);Reject([&]{PluginInstaller::Read(f.data,appID);},"unsafe_object");Require(fs::is_empty(other));});
    test("junction generation rejected",[]{Fixture f;f.Initial();auto generation=f.current.parent_path();fs::rename(generation,f.root/L"outside");zbox::test::CreateDirectoryJunction(generation,f.root/L"outside");Reject([&]{PluginInstaller::Read(f.data,appID);},"unsafe_object");Require(fs::exists(f.root/L"outside"/L"current"));});
    test("installer lock refuses concurrent writer",[]{Fixture f;Handle lock(CreateFileW((f.data/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));Require(bool(lock));Reject([&]{PluginInstaller::Read(f.data,appID);},"installer_busy");});
    test("invalid recovery id cannot escape root",[]{Fixture f;Reject([&]{PluginInstaller::Recover(f.data,"../business");},"invalid_id");f.Intact();});
    test("corrupt registration retained",[]{Fixture f;f.Initial();Write(f.record,"{broken");Reject([&]{PluginInstaller::Read(f.data,appID);},"invalid_metadata");Require(Read(f.record)=="{broken");});
    test("in-place enabled write interrupted after truncation leaves unreadable registration",[]{Fixture f;f.Initial();auto original=Read(f.record);Write(f.record,"{\"schema\":1,\"enabled\":");Reject([&]{PluginInstaller::Read(f.data,appID);},"invalid_metadata");Require(Read(f.record)!=original&&Read(f.current/L"bin/tool.exe")=="synthetic non-executable 1.0.0");f.Intact();});
    test("explicit enabled state preserves payload identity and other fields",[]{Fixture f;f.Initial();auto before=Read(f.record),file=ObjectID(f.current/L"bin/tool.exe"),directory=ObjectID(f.current);auto state=PluginInstaller::SetEnabled(f.data,appID,true);Require(state.enabled&&state.version=="1.0.0"&&state.installed);f.Version("1.0.0",true);PluginInstaller::SetEnabled(f.data,appID,false);Require(Read(f.record)==before&&ObjectID(f.current/L"bin/tool.exe")==file&&ObjectID(f.current)==directory);f.Version("1.0.0");});
    test("same enabled value is idempotent without replacing registration",[]{Fixture f;f.Initial();auto identity=ObjectID(f.record),bytes=Read(f.record);Require(!PluginInstaller::SetEnabled(f.data,appID,false).enabled);Require(ObjectID(f.record)==identity&&Read(f.record)==bytes&&!fs::exists(f.tx));});
    test("state change cannot install absent item",[]{Fixture f;for(bool enabled:{false,true})Reject([&]{PluginInstaller::SetEnabled(f.data,appID,enabled);},"not_installed");Require(!PluginInstaller::Read(f.data,appID));f.Intact();});
    test("state change cannot revive uninstalled tombstone",[]{Fixture f;f.Initial();RemoveTestTree(f.current);auto json=Read(f.record);json.replace(json.find("\"installed\":true"),16,"\"installed\":false");json.resize(json.find("\"files\":"));json+="\"files\":[]}";Write(f.record,json);for(bool enabled:{false,true})Reject([&]{PluginInstaller::SetEnabled(f.data,appID,enabled);},"not_installed");Require(Read(f.record)==json&&!fs::exists(f.current));});
    test("state validation refuses corrupt and changed content without transaction",[]{Fixture f;f.Initial();auto record=Read(f.record);Write(f.current/L"bin/tool.exe","changed");Reject([&]{PluginInstaller::SetEnabled(f.data,appID,true);},"tree_changed");Require(Read(f.record)==record&&!fs::exists(f.tx));});
    test("active lease rejects state change and no-op before any recovery",[]{Fixture f;f.Initial(true);auto lease=PluginInstaller::AcquireForRun(f.data,appID,host);auto record=Read(f.record);fs::create_directory(f.tx);Write(f.tx/L"journal.json","broken");for(bool enabled:{false,true})Reject([&]{PluginInstaller::SetEnabled(f.data,appID,enabled);},"running_state_requires_close");Require(Read(f.record)==record&&Read(f.tx/L"journal.json")=="broken");});
    test("state write rename failure preserves old record and allows retry",[]{Fixture f;f.Initial();auto old=Read(f.record);Handle lock(CreateFileW(f.record.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(lock));Reject([&]{PluginInstaller::SetEnabled(f.data,appID,true);},"state_replace_failed");Require(Read(f.record)==old&&!fs::exists(f.tx));lock.reset();PluginInstaller::SetEnabled(f.data,appID,true);f.Version("1.0.0",true);});
    test("state change respects global installer lock",[]{Fixture f;f.Initial();auto old=Read(f.record);Handle lock(CreateFileW((f.data/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));Require(bool(lock));Reject([&]{PluginInstaller::SetEnabled(f.data,appID,true);},"installer_busy");Require(Read(f.record)==old&&!fs::exists(f.tx));});
    test("30 enable disable cycles preserve handles and payload",[]{Fixture f;f.Initial();auto before=Read(f.record),file=ObjectID(f.current/L"bin/tool.exe");DWORD initial=0,after=0;Require(GetProcessHandleCount(GetCurrentProcess(),&initial));auto begin=GetTickCount64();for(int i=0;i<30;++i){PluginInstaller::SetEnabled(f.data,appID,true);PluginInstaller::SetEnabled(f.data,appID,false);Require(GetProcessHandleCount(GetCurrentProcess(),&after)&&after==initial);}Require(Read(f.record)==before&&ObjectID(f.current/L"bin/tool.exe")==file);std::cout<<"STATE_CYCLES count=30 handles_before="<<initial<<" handles_after="<<after<<" elapsed_ms="<<GetTickCount64()-begin<<'\n';});
    test("registration version must match payload manifest",[]{Fixture f;f.Initial();auto text=Read(f.record);auto p=text.find("1.0.0");Require(p!=std::string::npos);text.replace(p,5,"0.1.0");Write(f.record,text);Reject([&]{PluginInstaller::Read(f.data,appID);},"record_manifest_mismatch");});
    test("tombstone not automatically restored and explicit reinstall disabled",[]{Fixture f;f.Initial();RemoveTestTree(f.current);auto json=Read(f.record);auto p=json.find("\"installed\":true");json.replace(p,16,"\"installed\":false");p=json.find("\"files\":");json.resize(p);json+="\"files\":[]}";Write(f.record,json);auto prepared=f.Prepare("2.0.0");Reject([&]{PluginInstaller::Install(prepared,f.data,host,InstallIntent::AutomaticUpdate);},"not_installed");PluginInstaller::Install(prepared,f.data,host,InstallIntent::Install);f.Version("2.0.0");});
    test("other light app registration unchanged",[]{Fixture f;f.Initial();auto other=f.Prepare("1.0.0",PackageSource::LocalImport,"example.other");PluginInstaller::Install(other,f.data,host,InstallIntent::Install);auto before=Read(f.data/L"plugins/example.other/record.json");auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);Require(before==Read(f.data/L"plugins/example.other/record.json"));f.Version("2.0.0");});
    test("registration hardlink rejected",[]{Fixture f;f.Initial();zbox::test::CreateFileHardLink(f.root/L"record-link",f.record);Reject([&]{PluginInstaller::Read(f.data,appID);},"unsafe_object");});
    test("unexpected generation sibling is retained",[]{Fixture f;f.Initial();Write(f.record.parent_path()/L"foreign.txt","keep");Reject([&]{PluginInstaller::Read(f.data,appID);},"unknown_content");Require(Read(f.record.parent_path()/L"foreign.txt")=="keep");});
    test("nonexistent trusted root is not implicitly created",[]{Fixture f;Reject([&]{PluginInstaller::Read(f.root/L"missing",appID);},"object_locked_or_missing");Require(!fs::exists(f.root/L"missing"));});
    DWORD temporaryVolume=0,buildVolume=0;
    Require(GetVolumeInformationW(fs::temp_directory_path().root_path().c_str(),nullptr,0,&temporaryVolume,nullptr,nullptr,nullptr,0)!=0);
    Require(GetVolumeInformationW(fs::current_path().root_path().c_str(),nullptr,0,&buildVolume,nullptr,nullptr,nullptr,0)!=0);
    if(temporaryVolume!=buildVolume) test("real cross-volume prepared package is refused",[]{
        Fixture f;auto other=fs::current_path()/(L"install-volume-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));Require(fs::create_directory(other));
        struct Cleanup{fs::path path;~Cleanup(){try{RemoveTestTree(path);}catch(...){}}} cleanup{other};
        auto archive=other/L"input.zbox";Write(archive,Zip({{"manifest.json",Manifest("1.0.0")},{"bin/tool.exe","fixture"}}));
        auto prepared=PreparePluginPackage(archive,other,host,PackageSource::LocalImport);
        try{PluginInstaller::Install(prepared,f.data,host,InstallIntent::Install);throw std::runtime_error("accepted cross volume");}catch(const PackageError& e){Require(e.code=="cross_volume");}
        Require(!fs::exists(f.tx)&&!fs::exists(f.current)&&fs::exists(prepared.Root()));f.Intact();
    });
    else std::cout<<"SKIP cross-volume: build and TEMP use the same volume\n";
#ifdef ZBOX_INSTALL_TESTING
    for(const auto& point:{"state_record_write","state_prepared","state_journal_write","state_journaled","state_before_replace"})test(std::string("state exception before commit at ")+point,[&]{Fixture f;f.Initial();auto old=Read(f.record);bool fired=false;SetInstallTestHook([&](const char* at){if(std::string(at)==point){fired=true;throw std::runtime_error("injected state failure");}});try{PluginInstaller::SetEnabled(f.data,appID,true);}catch(const std::exception&){}SetInstallTestHook({});Require(fired&&Read(f.record)==old&&!fs::exists(f.tx));f.Version("1.0.0");});
    for(const auto& point:{"state_replaced","state_cleanup"})test(std::string("state exception after commit at ")+point,[&]{Fixture f;f.Initial();SetInstallTestHook([&](const char* at){if(std::string(at)==point)throw std::runtime_error("injected state failure");});Reject([&]{PluginInstaller::SetEnabled(f.data,appID,true);},"committed_cleanup_pending");SetInstallTestHook({});Require(PluginInstaller::Read(f.data,appID)->enabled);f.Version("1.0.0",true);});
    for(const auto& point:{"state_journal_write","state_journaled","state_before_replace","state_replaced","state_cleanup"})test(std::string("state process crash and recovery at ")+point,[&]{Fixture f;f.Initial();auto file=ObjectID(f.current/L"bin/tool.exe");CrashChild(f.root,point,false,true);PluginInstaller::Recover(f.data,appID);bool committed=std::string(point)=="state_replaced"||std::string(point)=="state_cleanup";f.Version("1.0.0",committed);Require(ObjectID(f.current/L"bin/tool.exe")==file);PluginInstaller::Recover(f.data,appID);});
    for(const auto& point:{"state_record_write","state_prepared"})test(std::string("state pre-journal crash preserves valid old and evidence at ")+point,[&]{Fixture f;f.Initial();auto old=Read(f.record);CrashChild(f.root,point,false,true);Reject([&]{PluginInstaller::Recover(f.data,appID);},"preparation_incomplete");Require(Read(f.record)==old&&fs::exists(f.tx/L"next"));});
    test("state rollback cleanup can restart after candidate deletion",[]{Fixture f;f.Initial();CrashChild(f.root,"state_journaled",false,true);CrashChild(f.root,"cleanup_entry",true);PluginInstaller::Recover(f.data,appID);f.Version("1.0.0");});
    test("state committed cleanup can restart",[]{Fixture f;f.Initial();CrashChild(f.root,"state_replaced",false,true);CrashChild(f.root,"state_cleanup",true);PluginInstaller::Recover(f.data,appID);f.Version("1.0.0",true);});
    test("state unknown candidate content is retained",[]{Fixture f;f.Initial();auto old=Read(f.record);CrashChild(f.root,"state_journaled",false,true);Write(f.tx/L"next","foreign");Reject([&]{PluginInstaller::Recover(f.data,appID);},"tree_changed");Require(Read(f.record)==old&&Read(f.tx/L"next")=="foreign");});
    test("state unknown transaction file is retained",[]{Fixture f;f.Initial();CrashChild(f.root,"state_replaced",false,true);Write(f.tx/L"foreign","keep");Reject([&]{PluginInstaller::Recover(f.data,appID);},"unknown_transaction_content");Require(Read(f.tx/L"foreign")=="keep");});
    test("state corrupt journal cannot authorize cleanup",[]{Fixture f;f.Initial();CrashChild(f.root,"state_journaled",false,true);Write(f.tx/L"journal.json","{partial");Reject([&]{PluginInstaller::Recover(f.data,appID);},"invalid_metadata");Require(fs::exists(f.tx/L"next"));});
    test("state recovery refuses changed surviving record",[]{Fixture f;f.Initial();CrashChild(f.root,"state_replaced",false,true);Write(f.record,"foreign");Reject([&]{PluginInstaller::Recover(f.data,appID);},"tree_changed");Require(Read(f.record)=="foreign"&&fs::exists(f.tx/L"journal.json"));});
    test("pending state transaction recovers before later package update",[]{Fixture f;f.Initial();CrashChild(f.root,"state_replaced",false,true);auto p=f.Prepare("2.0.0");PluginInstaller::Install(p,f.data,host,InstallIntent::Update);f.Version("2.0.0",true);});
    const std::vector<std::string> rollback={"before_copy","copied","before_record","record_write","recorded","before_journal","journal_write","journaled","before_old_move","old_moved","before_new_move","new_moved","before_commit"};
    for(const auto& point:rollback)test("uninstall exception rolls back at "+point,[&]{Fixture f;f.Initial(true);auto old=Read(f.record);bool fired=false;SetInstallTestHook([&](const char* at){if(!fired&&point==at){fired=true;throw std::runtime_error("injected uninstall failure");}});try{PluginInstaller::Uninstall(f.data,appID);}catch(const std::exception&){}SetInstallTestHook({});Require(fired&&Read(f.record)==old);f.Version("1.0.0",true);});
    for(const auto& point:{"journaled","old_moved","new_moved","before_commit","commit_write","committed","cleanup"})test(std::string("uninstall process crash recovery at ")+point,[&]{Fixture f;f.Initial(true);CrashChild(f.root,point,false,false,true);PluginInstaller::Recover(f.data,appID);bool committed=std::string(point)=="commit_write"||std::string(point)=="committed"||std::string(point)=="cleanup";if(committed){auto state=PluginInstaller::Read(f.data,appID);Require(state&&!state->installed&&!state->enabled&&!fs::exists(f.current));f.Intact();}else f.Version("1.0.0",true);PluginInstaller::Recover(f.data,appID);});
    for(const auto& point:rollback) test("exception rollback at "+point,[&]{Fixture f;f.Initial(true);auto old=Read(f.record);auto p=f.Prepare("2.0.0");bool fired=false;SetInstallTestHook([&](const char* at){if(!fired&&point==at){fired=true;throw std::runtime_error("injected");}});try{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);}catch(const std::exception&){}SetInstallTestHook({});Require(fired&&Read(f.record)==old);f.Version("1.0.0",true);});
    for(const auto& point:{"commit_write","committed","cleanup"}) test(std::string("postcommit retains new pair at ")+point,[&]{Fixture f;f.Initial(true);auto p=f.Prepare("2.0.0");SetInstallTestHook([&](const char* at){if(std::string(at)==point)throw std::runtime_error("injected");});Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);},"committed_cleanup_pending");SetInstallTestHook({});PluginInstaller::Recover(f.data,appID);f.Version("2.0.0",true);});
    for(const auto& point:{"journaled","before_old_move","old_moved","before_new_move","new_moved","before_commit","commit_write","committed","cleanup"}) test(std::string("process restart recovery at ")+point,[&]{Fixture f;f.Initial(true);CrashChild(f.root,point);PluginInstaller::Recover(f.data,appID);bool committed=std::string(point)=="commit_write"||std::string(point)=="committed"||std::string(point)=="cleanup";f.Version(committed?"2.0.0":"1.0.0",true);PluginInstaller::Recover(f.data,appID);});
    for(const auto& point:{"copied","record_write","before_journal"}) test(std::string("unjournaled crash preserves old and staged evidence ")+point,[&]{Fixture f;f.Initial();auto old=Read(f.record);CrashChild(f.root,point);Reject([&]{PluginInstaller::Recover(f.data,appID);},"preparation_incomplete");Require(Read(f.record)==old&&fs::exists(f.tx/L"next"));f.Intact();});
    test("unexpected transaction file prevents destructive recovery",[]{Fixture f;f.Initial();CrashChild(f.root,"new_moved");Write(f.tx/L"foreign.txt","do not delete");Reject([&]{PluginInstaller::Recover(f.data,appID);},"unknown_transaction_content");Require(Read(f.tx/L"foreign.txt")=="do not delete"&&fs::exists(f.tx/L"old"));f.Intact();});
    test("unknown file in committed backup is retained",[]{Fixture f;f.Initial();CrashChild(f.root,"committed");Write(f.tx/L"old/current/foreign.txt","keep");Reject([&]{PluginInstaller::Recover(f.data,appID);},"unknown_content");Require(Read(f.tx/L"old/current/foreign.txt")=="keep"&&fs::exists(f.current));});
    test("changed recovery payload blocks rollback and preserves old",[]{Fixture f;f.Initial();CrashChild(f.root,"new_moved");Write(f.current/L"bin/tool.exe","tampered");Reject([&]{PluginInstaller::Recover(f.data,appID);},"tree_changed");Require(fs::exists(f.tx/L"old"));});
    for(const auto* scenario:{"newer","same","tampered"})test(std::string("superseded bundled transaction: ")+scenario,[=]{
        const std::string mode=scenario;
        Fixture f,newer;
        f.Initial(true,PackageSource::Bundled);
        CrashChild(f.root,"old_moved");
        const std::string version=mode=="same"?"2.0.0":"3.0.0";
        auto package=newer.Prepare(version,PackageSource::Bundled);
        PluginInstaller::Install(package,newer.data,host,InstallIntent::Install);
        PluginInstaller::SetEnabled(newer.data,appID,true);
        fs::rename(newer.record.parent_path(),f.record.parent_path());
        const auto journal=Read(f.tx/L"journal.json"),active=Read(f.record);
        const auto archivedID=ObjectID(f.tx);
        if(mode!="newer"){
            if(mode=="tampered")Write(f.tx/L"next/current/bin/tool.exe","tampered");
            Reject([&]{PluginInstaller::Read(f.data,appID);},"tree_changed");
            Require(Read(f.record)==active&&Read(f.tx/L"journal.json")==journal&&ObjectID(f.tx)==archivedID);
            f.Intact();
            return;
        }
        auto update=f.Prepare("4.0.0",PackageSource::Bundled);
        auto results=UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}});
        if(results[0].status!=BundledUpdateStatus::Updated)throw std::runtime_error(results[0].error);
        f.Version("4.0.0",true);
        auto archives=fs::directory_iterator(f.data/L"retired-plugin-transactions");
        const auto path=archives->path();
        Require(++archives==fs::directory_iterator{}&&ObjectID(path)==archivedID);
        Require(Read(path/L"journal.json")==journal&&Read(path/L"old/current/bin/tool.exe")=="synthetic non-executable 1.0.0");
        Require(Read(path/L"next/current/bin/tool.exe")=="synthetic non-executable 2.0.0");
        Require(UpdateInstalledBundles(f.data,f.staging,host,{{appID,f.archive}})[0].status==BundledUpdateStatus::Current);
    });
    test("running update cannot enter pending recovery",[]{Fixture f;f.Initial();CrashChild(f.root,"new_moved");auto json=Read(f.record);auto p=f.Prepare("3.0.0");Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update,true);},"running_update_requires_close");Require(Read(f.record)==json&&fs::exists(f.tx/L"old"));});
    test("first install rollback removes registration too",[]{Fixture f;auto p=f.Prepare();SetInstallTestHook([](const char* at){if(std::string(at)=="new_moved")throw std::runtime_error("injected");});try{PluginInstaller::Install(p,f.data,host,InstallIntent::Install);}catch(const std::exception&){}SetInstallTestHook({});Require(!PluginInstaller::Read(f.data,appID)&&!fs::exists(f.tx));f.Intact();});
    for(const auto& point:{"rollback_new","rollback_old","cleanup_entry","cleanup"}) test(std::string("restart during rollback is idempotent at ")+point,[&]{Fixture f;f.Initial(true);CrashChild(f.root,"new_moved");CrashChild(f.root,point,true);PluginInstaller::Recover(f.data,appID);f.Version("1.0.0",true);});
    test("restart during committed backup cleanup is idempotent",[]{Fixture f;f.Initial(true);CrashChild(f.root,"committed");CrashChild(f.root,"cleanup_entry",true);PluginInstaller::Recover(f.data,appID);f.Version("2.0.0",true);});
    test("truncated journal is preserved with both generations",[]{Fixture f;f.Initial();CrashChild(f.root,"new_moved");Write(f.tx/L"journal.json","{truncated");Reject([&]{PluginInstaller::Recover(f.data,appID);},"invalid_metadata");Require(fs::exists(f.tx/L"old")&&fs::exists(f.current));});
    test("journal traversal path rejected before mutation",[]{Fixture f;f.Initial();CrashChild(f.root,"new_moved");auto journal=Read(f.tx/L"journal.json");auto p=journal.find("\"path\":\"\"");Require(p!=std::string::npos);journal.replace(p,9,"\"path\":\"../escape\"");Write(f.tx/L"journal.json",journal);try{PluginInstaller::Recover(f.data,appID);throw std::runtime_error("accepted");}catch(const ManifestError&){}Require(fs::exists(f.tx/L"old"));});
    test("before-journal unknown content is not deleted",[]{Fixture f;f.Initial();auto p=f.Prepare("2.0.0");SetInstallTestHook([&](const char* at){if(std::string(at)=="copied"){Write(f.tx/L"next/foreign.txt","keep");throw std::runtime_error("injected");}});Reject([&]{PluginInstaller::Install(p,f.data,host,InstallIntent::Update);},"unknown_content");SetInstallTestHook({});Require(Read(f.tx/L"next/foreign.txt")=="keep"&&Read(f.current/L"bin/tool.exe")=="synthetic non-executable 1.0.0");});
#endif
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}

