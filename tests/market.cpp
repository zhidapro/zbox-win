#include "market.hpp"
#include "host_version.h"
#include "product_catalog.hpp"
#include <windows.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>

using namespace zbox;
using namespace zbox::market;
namespace fs=std::filesystem;
namespace {
void Require(bool ok,const char* what) { if(!ok) throw std::runtime_error(what); }
template<class F> void Reject(F operation,std::string_view reason) {
    try { operation(); }
    catch(const std::exception& e) {
        if(e.what()==reason) return;
        throw std::runtime_error("Expected "+std::string(reason)+", got "+e.what());
    }
    throw std::runtime_error("Expected rejection: "+std::string(reason));
}
struct Fixture {
    fs::path path;
    Fixture():path(fs::temp_directory_path()/(L"zbox-market-"+std::to_wstring(GetCurrentProcessId())+
                                                L"-"+std::to_wstring(GetTickCount64()))) {
        Require(fs::create_directory(path),"test fixture collision");
    }
    ~Fixture() { std::error_code ec; fs::remove_all(path,ec); }
};
std::string Read(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    Require(bool(in),"fixture read");
    return {std::istreambuf_iterator<char>(in),{}};
}
void Write(const fs::path& file,std::string_view data) {
    std::ofstream out(file,std::ios::binary);
    Require(bool(out.write(data.data(),data.size())),"fixture write");
}
}

int wmain(int argc,wchar_t** argv) try {
    Require(argc==2,"usage: market <Market directory>");
    Fixture fixture;
    fs::path market=fs::absolute(argv[1]);
    auto root=fixture.path/L"profile";
    auto staging=fixture.path/L"staging";
    auto mirror=fixture.path/L"mirror";
    for(const auto& dir:{root,staging,mirror}) fs::create_directory(dir);
    const HostCompatibility host{ZBOX_HOST_VERSION,"windows-x86_64",1};
    std::atomic_bool cancel{false};
    Store store(root,host,market);
    auto start=std::chrono::steady_clock::now();
    auto snapshot=store.Load();
    auto loaded=std::chrono::steady_clock::now();
    Require(snapshot.serial>0 && snapshot.IsCurrent() && snapshot.releases.size()==Catalog.size(),"offline catalog");
    Require(store.Refresh(cancel).serial==snapshot.serial,"signed mirror");
    Require(!fs::exists(root/L"plugins"),"no install on refresh");
    std::set<std::string> defaults;
    size_t recommended=0;
    uint64_t bytes=0;
    for(auto& app:Catalog) {
        const auto& r=snapshot.releases.at(app.id);
        Require(r.version==app.bundledVersion && r.runtime==app.runtime && r.bytes>0 &&
                !r.permissions.empty() && !r.englishPermissions.empty() && !r.notes.empty() &&
                r.compatibilityIssue.empty(),"catalog metadata");
        if(r.preselected) {
            Require(r.recommended,"preselected apps must be recommended");
            defaults.insert(r.id);
        }
        recommended+=r.recommended;
        bytes+=r.bytes;
        unsigned previous=0;
        auto package=store.Prepare(app.id,staging,cancel,[&](unsigned value) {
            Require(previous<=value && value<=100,"download progress");
            previous=value;
        });
        Require(previous==100 && package.Sha256()==r.sha256 && package.Manifest().id==app.id &&
                package.Manifest().version==r.version,"signed package");
        package.Discard();
    }
    auto prepared=std::chrono::steady_clock::now();
    Require(recommended==9 && defaults==std::set<std::string>{
        "official.screenshot","official.recording","official.clipboard"},"recommended set");
    Require(fs::is_empty(staging),"successful temporary cleanup");
    size_t images=0;
    for(const auto& [id,release]:snapshot.releases) {
        if(release.screenshotSha256.empty()) continue;
        auto path=store.Screenshot(id,cancel);
        Require(release.screenshotWidth<=1280 && release.screenshotHeight<=1280 &&
                PluginArchiveSha256(path)==release.screenshotSha256,"screenshot");
        ++images;
    }
    Require(images>0,"missing previews");
    Reject([&]{store.Screenshot("official.unknown",cancel);},"screenshot_unavailable");
    Reject([&]{store.Prepare("official.unknown",staging,cancel);},"catalog_unavailable");
    Reject([&]{store.Prepare("dev.example",staging,cancel);},"catalog_unavailable");
    Store other(root,{"1.0.0","windows-arm64",1},market);
    Reject([&]{other.Prepare("official.json",staging,cancel);},"incompatible_platform");
    Store old(root,{"0.0.1","windows-x86_64",1},market);
    Reject([&]{old.Prepare("official.timestamp",staging,cancel);},"host_too_old");
    Store protocol(root,{ZBOX_HOST_VERSION,"windows-x86_64",2},market);
    Reject([&]{protocol.Prepare("official.json",staging,cancel);},"incompatible_protocol");
    cancel=true;
    Reject([&]{store.Refresh(cancel);},"cancelled");
    cancel=false;
    Reject([&]{store.Prepare("official.recording",staging,cancel,[&](unsigned p){cancel=p>0;});},"cancelled");
    cancel=false;

    Store faulty(root,host,mirror);
    const auto& release=snapshot.releases.at("official.json");
    auto cached=faulty.Screenshot(release.id,cancel);
    Require(fs::exists(cached),"offline screenshot cache");
    auto image=Read(cached);
    image.back()^=1;
    Write(cached,image);
    auto preview=mirror/"screenshots"/release.id/(release.version+".png");
    fs::create_directories(preview.parent_path());
    Write(preview,image);
    Reject([&]{faulty.Screenshot(release.id,cancel);},"screenshot_mismatch");
    Require(PluginArchiveSha256(store.Screenshot(release.id,cancel))==release.screenshotSha256,"preview retry");
    auto relative=fs::path("packages")/release.id/(release.version+".zbox");
    auto archive=Read(market/relative);
    fs::create_directories((mirror/relative).parent_path());
    Write(mirror/relative,archive+"x");
    Reject([&]{faulty.Prepare(release.id,staging,cancel);},"download_size");
    Write(mirror/relative,std::string_view(archive).substr(1));
    Reject([&]{faulty.Prepare(release.id,staging,cancel);},"download_size");
    archive.back()^=1;
    Write(mirror/relative,archive);
    Reject([&]{faulty.Prepare(release.id,staging,cancel);},"package_mismatch");
    Require(fs::is_empty(staging),"cancel/error temporary cleanup");

    auto envelope=Read(market/L"catalog.json");
    auto marker=envelope.find("\"signature\":\"");
    Require(marker!=std::string::npos,"missing signature");
    auto& first=envelope.at(marker+13);
    first=first=='A'?'B':'A';
    Write(mirror/L"catalog.json",envelope);
    Reject([&]{faulty.Refresh(cancel);},"catalog_signature");
    fs::create_directory(root/L"market");
    Write(root/L"market"/L"catalog.json",envelope);
    Require(Store(root,host,market).Load().serial==snapshot.serial,"invalid cache fallback");
    Write(mirror/L"catalog.json",R"({"payload":"e30=","payload":"e30=","signature":"e30="})");
    Reject([&]{faulty.Refresh(cancel);},"catalog_invalid");
    Write(mirror/L"catalog.json",std::string(2*1024*1024+1,'x'));
    Reject([&]{faulty.Refresh(cancel);},"download_size");
    Require(faulty.Load().serial==snapshot.serial,"preserve previous snapshot");
    Require(!fs::exists(root/L"plugins"),"prepare never installs");
    using Milliseconds=std::chrono::duration<double,std::milli>;
    std::cout<<"Signed catalog "<<snapshot.serial<<", apps="<<snapshot.releases.size()<<", previews="<<images
             <<", bytes="<<bytes<<", offline load ms="<<Milliseconds(loaded-start).count()
             <<", local refresh + prepare/verify/discard all ms="<<Milliseconds(prepared-loaded).count()<<'\n';
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"Market test failure: "<<e.what()<<'\n';
    return 1;
}
