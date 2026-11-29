#include "host_update.hpp"
#include "host_version.h"
#include "plugin_manifest.hpp"
#include <iostream>
#include <fstream>
using namespace zbox;
void Need(bool b){if(!b)throw std::runtime_error("assertion failed");}
template<class F> void Reject(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}Need(rejected);}
int main(){try{
    auto manifest=std::string(R"({"version":"99.0.0","platform":"windows-x86_64","minimumSystemVersion":")" ZBOX_MINIMUM_WINDOWS_VERSION R"(","url":"https://gitee.com/zhidapro/zbox-win/releases/download/99.0.0/zBox-99.0.0-windows-x64-setup.exe","sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","bytes":3})");
    auto release=updates::ParseManifest(manifest,"99.0.0");Need(release.bytes==3);
    Reject([&]{updates::ParseManifest(manifest,"99.0.1");});
    auto replace=[&](std::string from,std::string to){auto s=manifest;auto at=s.find(from);Need(at!=s.npos);s.replace(at,from.size(),to);return s;};
    for(auto s:{replace("windows-x86_64","macos-universal"),replace("https://gitee.com","http://gitee.com"),replace(ZBOX_MINIMUM_WINDOWS_VERSION,"99.0.0"),replace("\"bytes\":3","\"bytes\":-1"),replace("ba7816bf","Ba7816bf"),replace("/99.0.0/","/99.0.1/"),replace("\"bytes\":3","\"bytes\":3.5")})Reject([&]{updates::ParseManifest(s,"99.0.0");});
    Need(updates::ParseManifest(replace("/99.0.0/","/v99.0.0/"),"v99.0.0").bytes==3);
    Reject([&]{updates::ParseManifest(replace("/99.0.0/","/v99.0.0/"),"99.0.0");});
    // A valid Windows payload must still be rejected when hosted by the old/shared repository.
    Reject([&]{updates::ParseManifest(replace("zhidapro/zbox-win","jiamu5000/zbox"),"99.0.0");});
    Reject([&]{updates::ParseManifest(replace("zhidapro/zbox-win","zhidapro/zbox-windows"),"99.0.0");});
    std::string url;auto listing=std::string(R"({"tag_name":"v99.0.0","assets":[{"name":"zbox-update-windows.json","browser_download_url":"https://gitee.com/zhidapro/zbox-win/releases/download/v99.0.0/zbox-update-windows.json"}]})");
    Need(updates::ParseRelease(listing,"0.1.0",url).has_value());Need(!updates::ParseRelease(listing,"99.0.0",url));
    for(const auto* repository:{"jiamu5000/zbox","zhidapro/zbox-windows"}){
        auto other=listing;auto offset=other.find("zhidapro/zbox-win");Need(offset!=other.npos);other.replace(offset,std::string("zhidapro/zbox-win").size(),repository);
        Reject([&]{updates::ParseRelease(other,"0.1.0",url);});
    }
    Need(!updates::ParseRelease(R"({"tag_name":"99.0.0","assets":[]})","0.1.0",url));
    Need(!updates::ParseRelease(R"({"tag_name":"99.0.0","prerelease":true})","0.1.0",url));
    auto duplicate=listing;auto asset=listing.substr(listing.find("{\"name"));asset.resize(asset.size()-2);duplicate.insert(duplicate.size()-2,","+asset);Reject([&]{updates::ParseRelease(duplicate,"0.1.0",url);});
    auto path=std::filesystem::temp_directory_path()/(L"zbox-update-test-"+std::to_wstring(GetCurrentProcessId()));std::ofstream(path,std::ios::binary)<<"abc";updates::VerifyFile(path,release);release.sha256[0]='0';Reject([&]{updates::VerifyFile(path,release);});release.bytes=2;Reject([&]{updates::VerifyFile(path,release);});std::filesystem::remove(path);
    Need(ComparePluginVersions("0.1.10","0.1.9")>0);std::cout<<"host update checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
