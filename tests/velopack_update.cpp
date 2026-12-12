#include "velopack_update.hpp"
#include "host_version.h"
#include <iostream>
using namespace zbox;
void Need(bool b){if(!b)throw std::runtime_error("assertion failed");}
template<class F> void Reject(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}Need(rejected);}
void CheckGiteeSourceArchives(){
    for(const std::string tag:{"0.1.8","v0.1.8"}){
        const std::string repo="https://gitee.com/zhidapro/zbox-win/";
        const auto download=repo+"releases/download/"+tag+"/releases.win.json";
        const auto archive=repo+"archive/refs/tags/"+tag;
        auto listing="{\"tag_name\":\""+tag+"\",\"assets\":[{\"name\":\"releases.win.json\",\"browser_download_url\":\""+download+
            "\"},{\"name\":\""+tag+".zip\",\"browser_download_url\":\""+archive+".zip\"},{\"name\":\""+tag+".tar.gz\",\"browser_download_url\":\""+archive+".tar.gz\"}]}";
        auto release=vupdates::ParseListing(listing,"0.1.7");
        Need(release&&release->version=="0.1.8"&&release->tag==tag);
        Need(release->assets.size()==1&&release->assets.at("releases.win.json")==download);
        auto wrongTag=listing;
        wrongTag.replace(wrongTag.find(download),download.size(),repo+"releases/download/0.1.7/releases.win.json");
        Reject([&]{vupdates::ParseListing(wrongTag,"0.1.7");});
        auto wrongArchive=listing;
        wrongArchive.replace(wrongArchive.find(archive),archive.size(),repo+"archive/refs/tags/0.1.7");
        Reject([&]{vupdates::ParseListing(wrongArchive,"0.1.7");});
    }
}
void CheckFeedNames(const std::string& prefix){
    std::cerr<<"parse listing\n";
    const std::string id=vupdates::PackageID,name=prefix+"-0.1.2-full.nupkg",setup=(prefix==id?id:"zBox")+"-win-Setup.exe",base="https://gitee.com/zhidapro/zbox-win/releases/download/v0.1.2/";
    std::string listing="{\"tag_name\":\"v0.1.2\",\"assets\":[{\"name\":\"releases.win.json\",\"browser_download_url\":\""+base+"releases.win.json\"},{\"name\":\""+name+"\",\"browser_download_url\":\""+base+name+"\"},{\"name\":\""+setup+"\",\"browser_download_url\":\""+base+setup+"\"}]}";
    auto l=vupdates::ParseListing(listing,"0.1.1");Need(l.has_value());Need(!vupdates::ParseListing(listing,"0.1.2"));std::cerr<<"parse feed\n";
    auto full="{\"PackageId\":\""+id+"\",\"Version\":\"0.1.2\",\"Type\":\"Full\",\"FileName\":\""+name+"\",\"SHA1\":\""+std::string(40,'a')+"\",\"SHA256\":\""+std::string(64,'b')+"\",\"Size\":3}";
    auto feed="{\"Assets\":["+full+"]}";
#if ZBOX_REQUIRE_SIGNING
    Reject([&]{vupdates::ParseFeed(feed,*l);});
#else
    Need(vupdates::ParseFeed(feed,*l).fileName==name);
#endif
    auto catalogFeed=[&](const std::string& catalog){
        return "{\"Assets\":[{\"PackageId\":\""+id+"\",\"Version\":\"0.1.2\",\"Type\":\"Catalog\",\"FileName\":\""+catalog+"\",\"SHA256\":\""+std::string(64,'c')+"\",\"Size\":100},"+full+"]}";
    };
    l->assets.emplace(name+".cat",base+name+".cat");
    feed=catalogFeed(name+".cat");
    auto withMinimum=[&](const std::string& minimum){
        auto value=feed;
        value.insert(value.rfind("\"Size\""),"\"MinimumSystemVersion\":\""+minimum+"\",");
        return value;
    };
    Need(vupdates::ParseFeed(withMinimum(ZBOX_MINIMUM_WINDOWS_VERSION),*l).fileName==name);
    Reject([&]{vupdates::ParseFeed(withMinimum("99.0.0"),*l);});
    Reject([&]{vupdates::ParseFeed(withMinimum("invalid"),*l);});
    auto release=vupdates::ParseFeed(feed,*l);
    Need(release.bytes==3&&release.fileName==name&&release.catalogURL==base+name+".cat");
    auto versioned=*l;versioned.assets.erase(setup);
    const auto versionedSetup="zBox-0.1.2-windows-x64-setup.exe";
    if(prefix!=id){
        versioned.assets.emplace("zBox-0.1.3-windows-x64-setup.exe",base+"zBox-0.1.3-windows-x64-setup.exe");
        Reject([&]{vupdates::ParseFeed(feed,versioned);});
        versioned.assets.emplace(versionedSetup,base+versionedSetup);
        Need(vupdates::ParseFeed(feed,versioned).fileName==name);
        versioned.assets.erase(versionedSetup);
        const auto lowercaseSetup="zbox-0.1.2-windows-x64-setup.exe";
        versioned.assets.emplace(lowercaseSetup,base+lowercaseSetup);
        Need(vupdates::ParseFeed(feed,versioned).fileName==name);
    }else{
        versioned.assets.emplace(versionedSetup,base+versionedSetup);
        Reject([&]{vupdates::ParseFeed(feed,versioned);});
    }
    Reject([&]{vupdates::ParseFeed("{\"Assets\":["+full+","+full+"]}",*l);});
    for(auto pair:std::vector<std::pair<std::string,std::string>>{{id,"wrong.app"},{"0.1.2","0.1.1"},{"Full","Delta"},{"\"Size\":3","\"Size\":-1"},{std::string(40,'a'),"bad"},{std::string(64,'b'),std::string(64,'z')}}){auto bad=feed;bad.replace(bad.find(pair.first),pair.first.size(),pair.second);Reject([&]{vupdates::ParseFeed(bad,*l);});}
    const auto otherPrefix=prefix==id?"zBox":id;
    const auto otherCatalog=otherPrefix+"-0.1.2-full.nupkg.cat";
    auto mixed=*l;mixed.assets.emplace(otherCatalog,base+otherCatalog);
    Reject([&]{vupdates::ParseFeed(catalogFeed(otherCatalog),mixed);});
    auto missing=*l;missing.assets.erase(setup);missing.assets.emplace(otherPrefix+"-win-Setup.exe",base+otherPrefix+"-win-Setup.exe");Reject([&]{vupdates::ParseFeed(feed,missing);});
    auto old=*l;old.assets.emplace(prefix+"-0.1.1-full.nupkg",base+"old");Reject([&]{vupdates::ParseFeed(feed,old);});
    auto wrong=listing;wrong.replace(wrong.find("https://gitee.com"),16,"http://evil.test");Reject([&]{vupdates::ParseListing(wrong,"0.1.1");});
}
void CheckMsiAssetNames(){
    const std::string legacy="zBox-0.1.2-windows-x64.msi",lowercase="zbox-0.1.2-windows-x64.msi";
    const std::string base="https://gitee.com/zhidapro/zbox-win/releases/download/0.1.2/";
    const std::string legacyHash(64,'a'),lowercaseHash(64,'b');
    const auto legacySum=legacyHash+"  "+legacy+"\n",lowercaseSum=lowercaseHash+"  "+lowercase+"\n";
    vupdates::Listing listing{"0.1.2","0.1.2",{{lowercase,base+lowercase}}};
    Reject([&]{vupdates::ParseMsiRelease(listing,legacySum);});
    const auto release=vupdates::ParseMsiRelease(listing,lowercaseSum);
    Need(release.url==base+lowercase&&release.sha256==lowercaseHash&&release.version=="0.1.2"&&release.tag=="0.1.2");
    listing.assets.emplace(legacy,base+legacy);
    const auto compatible=vupdates::ParseMsiRelease(listing,legacySum+lowercaseSum);
    Need(compatible.url==base+legacy&&compatible.sha256==legacyHash);
    listing.assets.erase(lowercase);
    Need(vupdates::ParseMsiRelease(listing,legacySum).sha256==legacyHash);
    listing.assets.clear();
    Reject([&]{vupdates::ParseMsiRelease(listing,legacySum+lowercaseSum);});
}
int main(int argc,char** argv){try{
    if(argc==3&&std::string_view(argv[1])=="--live"){
        std::atomic<bool> cancel=false;
        auto release=vupdates::CheckLatest(argv[2],cancel);
        if(release)std::cout<<release->version<<' '<<release->tag<<' '<<release->fileName<<'\n';
        else std::cout<<"No newer release\n";
        return 0;
    }
    CheckGiteeSourceArchives();
    CheckFeedNames("zBox");
    CheckFeedNames("zbox");
    CheckFeedNames(vupdates::PackageID);
    CheckMsiAssetNames();
    std::cerr<<"installation guard\n";Need(!vupdates::Installed());
    std::atomic<bool> cancel=false;std::atomic<unsigned> progress=0;
    Reject([&]{vupdates::Download({}, {}, cancel, progress);});
    Reject([&]{vupdates::Apply({}, {}, {},true);});
    const std::string msi="zBox-0.1.14-windows-x64.msi";
    const auto checksum=std::string(64,'A')+"  "+msi+"\r\n";
    Need(vupdates::ParseMsiChecksum(std::string(64,'b')+"  other.msi\n"+checksum,msi)==std::string(64,'a'));
    Reject([&]{vupdates::ParseMsiChecksum(checksum+checksum,msi);});
    Reject([&]{vupdates::ParseMsiChecksum(std::string(64,'g')+"  "+msi+"\n",msi);});
    Reject([&]{vupdates::ParseMsiChecksum(checksum,msi+".old");});
    std::cout<<"Velopack feed rejection and source-installation checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
