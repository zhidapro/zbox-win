#include "velopack_update.hpp"
#include "host_version.h"
#include "plugin_manifest.hpp"
#include <Velopack.hpp>
#include <yyjson.h>
#include <wincrypt.h>
#include <mscat.h>
#include <wintrust.h>
#include <softpub.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <bcrypt.h>
#include <fstream>
#include <array>
#include <regex>
#include <set>
#include <sstream>

namespace zbox::vupdates {
namespace {
void Need(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
struct Json {yyjson_doc* doc;explicit Json(const std::string& text):doc(yyjson_read(text.data(),text.size(),0)){Need(doc,"invalid_update_json");}~Json(){yyjson_doc_free(doc);}yyjson_val* root(){return yyjson_doc_get_root(doc);}};
std::string Str(yyjson_val* obj,const char* key){auto v=yyjson_obj_get(obj,key);Need(yyjson_is_str(v),"missing_update_field");return {yyjson_get_str(v),yyjson_get_len(v)};}
bool Version(const std::string& v){static const std::regex pattern("(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)");return std::regex_match(v,pattern);}
const std::string Repository="https://gitee.com/zhidapro/zbox-win/";
std::string Hash(const std::filesystem::path& path,LPCWSTR algorithm,size_t length){
    BCRYPT_ALG_HANDLE alg{};Need(BCryptOpenAlgorithmProvider(&alg,algorithm,nullptr,0)==0,"update_hash_failed");
    struct A{BCRYPT_ALG_HANDLE h;~A(){BCryptCloseAlgorithmProvider(h,0);}}a{alg};BCRYPT_HASH_HANDLE hash{};Need(BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)==0,"update_hash_failed");
    struct H{BCRYPT_HASH_HANDLE h;~H(){BCryptDestroyHash(h);}}h{hash};std::ifstream in(path,std::ios::binary);std::array<char,65536> buffer{};
    while(in){in.read(buffer.data(),buffer.size());Need(BCryptHashData(hash,reinterpret_cast<PUCHAR>(buffer.data()),static_cast<ULONG>(in.gcount()),0)==0,"update_hash_failed");}Need(in.eof(),"update_read_failed");
    std::vector<unsigned char> bytes(length);Need(BCryptFinishHash(hash,bytes.data(),static_cast<ULONG>(length),0)==0,"update_hash_failed");std::string hex;for(auto b:bytes){hex+="0123456789abcdef"[b>>4];hex+="0123456789abcdef"[b&15];}return hex;
}
void Signature(const std::filesystem::path& path){
    WINTRUST_FILE_INFO file{sizeof(file)};file.pcwszFilePath=path.c_str();WINTRUST_DATA data{sizeof(data)};data.dwUIChoice=WTD_UI_NONE;data.fdwRevocationChecks=WTD_REVOKE_WHOLECHAIN;data.dwUnionChoice=WTD_CHOICE_FILE;data.pFile=&file;data.dwStateAction=WTD_STATEACTION_VERIFY;
    GUID policy=WINTRUST_ACTION_GENERIC_VERIFY_V2;auto status=WinVerifyTrust(nullptr,&policy,&data);
    bool publisher=false;if(status==ERROR_SUCCESS){auto provider=WTHelperProvDataFromStateData(data.hWVTStateData);auto signer=provider?WTHelperGetProvSignerFromChain(provider,0,FALSE,0):nullptr;auto cert=signer?WTHelperGetProvCertFromChain(signer,0):nullptr;if(cert){wchar_t name[1024]{};CertGetNameStringW(cert->pCert,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,nullptr,name,1024);publisher=Utf8(name)==ZBOX_PUBLISHER;}}
    data.dwStateAction=WTD_STATEACTION_CLOSE;WinVerifyTrust(nullptr,&policy,&data);Need(status==ERROR_SUCCESS&&publisher,"update_publisher_signature_failed");
}
void Verify(const std::filesystem::path& path,const Release& release){
    updates::VerifyFile(path,release);Need(Hash(path,BCRYPT_SHA1_ALGORITHM,20)==release.sha1,"update_sha1_mismatch");
#if ZBOX_REQUIRE_SIGNING
    auto catalog=path.parent_path()/Wide(release.fileName+".cat");
    Need(std::filesystem::file_size(catalog)==release.catalogBytes&&Hash(catalog,BCRYPT_SHA256_ALGORITHM,32)==release.catalogHash,"update_catalog_hash_mismatch");
    Signature(catalog);
    HCATADMIN admin{};Need(CryptCATAdminAcquireContext2(&admin,nullptr,BCRYPT_SHA256_ALGORITHM,nullptr,0)!=FALSE,"update_catalog_context_failed");
    struct C{HCATADMIN h;~C(){CryptCATAdminReleaseContext(h,0);}}c{admin};
    Handle member(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));Need(bool(member),"update_catalog_file_failed");
    DWORD length=32;std::array<unsigned char,32> hash{};Need(CryptCATAdminCalcHashFromFileHandle2(admin,member.get(),&length,hash.data(),0)!=FALSE&&length==hash.size(),"update_catalog_hash_failed");
    std::wstring tag;for(auto b:hash){tag+=L"0123456789ABCDEF"[b>>4];tag+=L"0123456789ABCDEF"[b&15];}
    WINTRUST_CATALOG_INFO info{sizeof(info)};info.pcwszCatalogFilePath=catalog.c_str();info.pcwszMemberTag=tag.c_str();info.pcwszMemberFilePath=path.c_str();info.hMemberFile=member.get();info.pbCalculatedFileHash=hash.data();info.cbCalculatedFileHash=length;info.hCatAdmin=admin;
    WINTRUST_DATA data{sizeof(data)};data.dwUIChoice=WTD_UI_NONE;data.fdwRevocationChecks=WTD_REVOKE_WHOLECHAIN;data.dwUnionChoice=WTD_CHOICE_CATALOG;data.pCatalog=&info;data.dwStateAction=WTD_STATEACTION_VERIFY;GUID policy=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    auto status=WinVerifyTrust(nullptr,&policy,&data);data.dwStateAction=WTD_STATEACTION_CLOSE;WinVerifyTrust(nullptr,&policy,&data);Need(status==ERROR_SUCCESS,"update_catalog_membership_failed");
#endif
}
Velopack::VelopackAsset Asset(const Release& r,const std::string& localName){return {PackageID,r.version,"Full",localName,r.sha1,r.sha256,r.bytes,"",""};}
updates::MsiScope RegisteredMsi(const std::filesystem::path& root){
    if(!std::filesystem::is_regular_file(root/L".msi-installed"))return updates::MsiScope::None;
    constexpr auto key=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MSI:com.zhidapro.zBox";
    for(auto hive:{HKEY_LOCAL_MACHINE,HKEY_CURRENT_USER}){
        wchar_t location[32768]{};DWORD bytes=sizeof(location);
        if(RegGetValueW(hive,key,L"InstallLocation",RRF_RT_REG_SZ,nullptr,location,&bytes)!=ERROR_SUCCESS)continue;
        auto registered=std::filesystem::path(location).lexically_normal();
        if(!registered.has_filename())registered=registered.parent_path();
        std::error_code ec;
        if(std::filesystem::equivalent(root,registered,ec))
            return hive==HKEY_LOCAL_MACHINE?updates::MsiScope::Machine:updates::MsiScope::User;
    }
    return updates::MsiScope::None;
}
bool DefaultUserInstall(const std::filesystem::path& root){
    PWSTR local{};
    if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return false;
    auto expected=std::filesystem::path(local)/Wide(PackageID);
    CoTaskMemFree(local);
    std::error_code ec;
    return std::filesystem::equivalent(root,expected,ec);
}
}

void Startup(){Velopack::VelopackApp::Build().SetAutoApplyOnStartup(false).Run();}
bool Installed(){
    auto dir=ExeDirectory();
    if(dir.filename()!=L"current"||!std::filesystem::is_regular_file(dir/L"sq.version")||!std::filesystem::is_regular_file(dir.parent_path()/L"Update.exe"))return false;
    try{
        const auto root=dir.parent_path();
        if(std::filesystem::exists(root/L".portable"))return false;
        if(std::filesystem::exists(root/L".msi-installed"))return RegisteredMsi(root)!=updates::MsiScope::None;
        if(!DefaultUserInstall(root))return false;
        Velopack::UpdateManager manager(Utf8(dir.wstring()));
        return !manager.IsPortable()&&manager.GetAppId()==PackageID;
    }catch(...){return false;}
}
void RepairOwnedShortcuts(){
    const auto dir=ExeDirectory(),root=dir.parent_path();
    if(!Installed()||!DefaultUserInstall(root))return;
    auto host=root/L"ZBox.exe";
    if(!std::filesystem::is_regular_file(host))host=dir/L"ZBox.exe";
    for(auto folder:{FOLDERID_Desktop,FOLDERID_Programs}){
        PWSTR raw{};if(FAILED(SHGetKnownFolderPath(folder,0,nullptr,&raw)))continue;
        auto path=std::filesystem::path(raw)/L"ZBox.lnk";CoTaskMemFree(raw);
        WIN32_FIND_DATAW data{};
        auto found=FindFirstFileW(path.c_str(),&data);if(found==INVALID_HANDLE_VALUE)continue;
        FindClose(found);
        Microsoft::WRL::ComPtr<IShellLinkW> link;Microsoft::WRL::ComPtr<IPersistFile> file;
        if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))||FAILED(link.As(&file))||FAILED(file->Load(path.c_str(),STGM_READWRITE)))continue;
        wchar_t target[32768]{};if(FAILED(link->GetPath(target,32768,nullptr,SLGP_RAWPATH)))continue;
        const auto actual=std::filesystem::path(target).lexically_normal();
        const auto parent=actual.parent_path(),name=actual.filename();
        if(_wcsicmp(parent.c_str(),root.c_str())&&_wcsicmp(parent.c_str(),dir.c_str()))continue;
        if(_wcsicmp(name.c_str(),L"ZBox.exe")&&_wcsicmp(name.c_str(),L"zbox-host.exe")&&_wcsicmp(name.c_str(),L"zhida-host.exe"))continue;
        if(actual!=host&&(FAILED(link->SetPath(host.c_str()))||FAILED(file->Save(path.c_str(),TRUE))))continue;
        if(path.filename()!=data.cFileName){
            file.Reset();link.Reset();
            MoveFileExW((path.parent_path()/data.cFileName).c_str(),path.c_str(),0);
        }
    }
}
static std::optional<Listing> ParseListingValue(yyjson_val* obj,const std::string& current){
    Need(yyjson_is_obj(obj),"invalid_release");if(yyjson_is_true(yyjson_obj_get(obj,"draft"))||yyjson_is_true(yyjson_obj_get(obj,"prerelease")))return {};
    Listing result;result.tag=Str(obj,"tag_name");result.version=result.tag.starts_with('v')?result.tag.substr(1):result.tag;
    if(!Version(result.version)||ComparePluginVersions(result.version,current)<=0)return {};
    auto assets=yyjson_obj_get(obj,"assets");if(yyjson_is_obj(assets))assets=yyjson_obj_get(assets,"links");Need(yyjson_is_arr(assets),"missing_release_assets");
    const auto archiveBase=Repository+"archive/refs/tags/"+result.tag;
    size_t i,n;yyjson_val* item;yyjson_arr_foreach(assets,i,n,item){
        auto name=Str(item,"name"),url=Str(item,"browser_download_url");
        // Gitee includes generated source archives alongside uploaded release attachments.
        if((name==result.tag+".zip"&&url==archiveBase+".zip")||
           (name==result.tag+".tar.gz"&&url==archiveBase+".tar.gz"))continue;
        Need(result.assets.emplace(name,url).second,"duplicate_release_attachment");
    }
    if(!result.assets.contains("releases.win.json"))return {};
    const auto downloadBase=Repository+"releases/download/"+result.tag+"/";
    for(const auto& [name,url]:result.assets){Need(name.find_first_of("/\\") == name.npos&&name!="."&&name!="..","invalid_attachment_name");Need(url==downloadBase+name,"invalid_attachment_url");}
    return result;
}
std::optional<Listing> ParseListing(const std::string& text,const std::string& current){Json json(text);return ParseListingValue(json.root(),current);}
Release ParseFeed(const std::string& text,const Listing& listing){
    Json json(text);auto assets=yyjson_obj_get(json.root(),"Assets");Need(yyjson_is_arr(assets),"invalid_release_feed");Release result;unsigned full=0;std::set<std::string> seen;
    const auto suffix="-"+listing.version+"-full.nupkg";
    const auto brandedFull="zBox"+suffix,lowercaseFull="zbox"+suffix,legacyFull=PackageID+suffix;
    std::string catalogName;
    size_t i,n;yyjson_val* item;yyjson_arr_foreach(assets,i,n,item){
        Need(Str(item,"PackageId")==PackageID,"update_wrong_package");Need(Str(item,"Version")==listing.version,"update_version_mismatch");auto type=Str(item,"Type"),name=Str(item,"FileName");Need(seen.insert(name).second,"duplicate_feed_asset");Need(type!="Delta","delta_updates_disabled");Need(listing.assets.contains(name),"update_attachment_missing");
        if(type=="Catalog"){
            Need(catalogName.empty()&&(name==brandedFull+".cat"||name==lowercaseFull+".cat"||name==legacyFull+".cat"),"invalid_update_catalog");
            catalogName=name;result.catalogURL=listing.assets.at(name);result.catalogHash=Str(item,"SHA256");for(auto& c:result.catalogHash)c=static_cast<char>(tolower(static_cast<unsigned char>(c)));
            auto size=yyjson_obj_get(item,"Size");Need(yyjson_is_uint(size),"invalid_catalog_size");result.catalogBytes=yyjson_get_uint(size);Need(result.catalogBytes>0&&result.catalogBytes<=1024*1024&&result.catalogHash.size()==64&&result.catalogHash.find_first_not_of("0123456789abcdef")==result.catalogHash.npos,"invalid_update_catalog");continue;
        }
        Need(type=="Full","unexpected_feed_asset_type");
        if(yyjson_obj_get(item,"MinimumSystemVersion"))
            Need(updates::WindowsMeetsMinimum(Str(item,"MinimumSystemVersion")),"update_requires_newer_windows");
        Need(++full==1,"multiple_full_packages");result.version=listing.version;result.tag=listing.tag;result.fileName=name;
        Need(name==brandedFull||name==lowercaseFull||name==legacyFull,"update_filename_mismatch");result.url=listing.assets.at(name);result.sha256=Str(item,"SHA256");result.sha1=Str(item,"SHA1");
        for(auto* hash:{&result.sha256,&result.sha1}){for(auto& c:*hash)c=static_cast<char>(tolower(static_cast<unsigned char>(c)));Need(hash->find_first_not_of("0123456789abcdef")==hash->npos,"invalid_update_hash");}
        Need(result.sha256.size()==64&&result.sha1.size()==40,"invalid_update_hash");auto size=yyjson_obj_get(item,"Size");Need(yyjson_is_uint(size),"invalid_update_size");result.bytes=yyjson_get_uint(size);Need(result.bytes>0&&result.bytes<=2ull*1024*1024*1024,"invalid_update_size");
    }
#if ZBOX_REQUIRE_SIGNING
    Need(!result.catalogURL.empty(),"signed_update_catalog_required");
#endif
    Need(full==1,"missing_full_package");
    Need(catalogName.empty()||catalogName==result.fileName+".cat","invalid_update_catalog");
    const bool branded=result.fileName!=legacyFull;
    const auto setupPrefix=branded?"zBox":PackageID;
    const auto previousSetup=std::string(setupPrefix)+"-win-Setup.exe";
    const auto setupSuffix="-"+listing.version+"-windows-x64-setup.exe";
    Need(listing.assets.contains(previousSetup)||
        (branded&&(listing.assets.contains("zBox"+setupSuffix)||listing.assets.contains("zbox"+setupSuffix))),"missing_setup");
    for(const auto& [name,url]:listing.assets)if(name.ends_with(".nupkg"))Need(name==result.fileName,"extra_update_package");
    return result;
}
std::string ParseMsiChecksum(const std::string& text,const std::string& fileName){
    std::istringstream lines(text);
    std::string line,digest;
    while(std::getline(lines,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(line.size()<66||line.substr(64,2)!="  "||line.substr(66)!=fileName)continue;
        Need(digest.empty(),"duplicate_update_msi_checksum");
        digest=line.substr(0,64);
        for(auto& c:digest)c=static_cast<char>(tolower(static_cast<unsigned char>(c)));
        Need(digest.find_first_not_of("0123456789abcdef")==digest.npos,"invalid_update_msi_checksum");
    }
    Need(!digest.empty(),"missing_update_msi_checksum");
    return digest;
}
updates::Release ParseMsiRelease(const Listing& listing,const std::string& checksums){
    const auto suffix="-"+listing.version+"-windows-x64.msi";
    auto asset=listing.assets.find("zBox"+suffix);
    if(asset==listing.assets.end())asset=listing.assets.find("zbox"+suffix);
    Need(asset!=listing.assets.end(),"update_msi_not_published");
    return {listing.version,asset->second,ParseMsiChecksum(checksums,asset->first),0,listing.tag};
}
std::optional<Release> CheckLatest(const std::string& current,std::atomic<bool>& cancel){
    std::optional<Listing> selected;
    for(unsigned page=1;page<=100;++page){
        auto text=updates::FetchNetwork("https://gitee.com/api/v5/repos/zhidapro/zbox-win/releases?per_page=100&page="+std::to_string(page),4*1024*1024,nullptr,&cancel);Json json(text);Need(yyjson_is_arr(json.root()),"invalid_release_list");
        size_t i,n;yyjson_val* item;yyjson_arr_foreach(json.root(),i,n,item){
            auto tag=Str(item,"tag_name");auto version=tag.starts_with('v')?tag.substr(1):tag;if(!Version(version)||ComparePluginVersions(version,current)<=0||yyjson_is_true(yyjson_obj_get(item,"draft"))||yyjson_is_true(yyjson_obj_get(item,"prerelease")))continue;
            auto listing=ParseListingValue(item,current);
            if(listing&&(!selected||ComparePluginVersions(listing->version,selected->version)>0))selected=std::move(listing);
        }
        if(yyjson_arr_size(json.root())<100){
            if(!selected)return {};
            auto release=ParseFeed(updates::FetchNetwork(selected->assets.at("releases.win.json"),1024*1024,nullptr,&cancel),*selected);
            if(Installed()&&RegisteredMsi(ExeDirectory().parent_path())!=updates::MsiScope::None){
                const auto sums=selected->assets.find("SHA256SUMS.txt");
                Need(sums!=selected->assets.end(),"update_msi_not_published");
                const auto checksum=updates::FetchNetwork(sums->second,64*1024,nullptr,&cancel);
                release.msi=ParseMsiRelease(*selected,checksum);
            }
            return release;
        }
    }throw std::runtime_error("update_release_history_limit");
}
std::filesystem::path Download(const Release& r,const std::filesystem::path& root,std::atomic<bool>& cancel,std::atomic<unsigned>& progress){
    Need(Installed(),"online_update_requires_installation");auto dir=root/L"updates"/Wide(r.version);std::filesystem::create_directories(dir);
    const bool msi=RegisteredMsi(ExeDirectory().parent_path())!=updates::MsiScope::None;
    Need(msi==r.msi.has_value(),"update_installation_changed");
    if(msi){
        const auto file=dir/Wide("zBox-"+r.version+"-windows-x64.msi");
        auto partial=file;partial.replace_extension(L".partial.msi");
        constexpr uint64_t limit=1024ull*1024*1024;
        auto verify=[&](const auto& path){
            auto package=*r.msi;
            package.bytes=std::filesystem::file_size(path);
            Need(package.bytes>0&&package.bytes<=limit,"invalid_update_msi_size");
            updates::VerifyMsi(path,package);
#if ZBOX_REQUIRE_SIGNING
            Signature(path);
#endif
        };
        Need(!cancel,"update_cancelled");
        if(std::filesystem::exists(file)){
            try{verify(file);Need(!cancel,"update_cancelled");progress=100;return file;}
            catch(...){if(cancel)throw;std::filesystem::remove(file);}
        }
        try{
            std::ofstream out(partial,std::ios::binary|std::ios::trunc);
            Need(bool(out),"update_write_failed");
            updates::FetchNetwork(r.msi->url,limit,&out,&cancel,&progress,false);
            out.close();Need(bool(out),"update_write_failed");
            Need(!cancel,"update_cancelled");verify(partial);Need(!cancel,"update_cancelled");
            std::filesystem::rename(partial,file);progress=100;return file;
        }catch(...){std::error_code ec;std::filesystem::remove(partial,ec);throw;}
    }
    auto file=dir/Wide(r.fileName),partial=file;partial+=L".partial";
#if ZBOX_REQUIRE_SIGNING
    auto catalog=dir/Wide(r.fileName+".cat"),catalogPartial=dir/Wide(r.fileName+".cat.partial");
    try{std::ofstream out(catalogPartial,std::ios::binary|std::ios::trunc);Need(bool(out),"update_write_failed");updates::FetchNetwork(r.catalogURL,r.catalogBytes,&out,&cancel);out.close();Need(Hash(catalogPartial,BCRYPT_SHA256_ALGORITHM,32)==r.catalogHash,"update_catalog_hash_mismatch");Signature(catalogPartial);std::filesystem::copy_file(catalogPartial,catalog,std::filesystem::copy_options::overwrite_existing);std::filesystem::remove(catalogPartial);}catch(...){std::error_code ec;std::filesystem::remove(catalogPartial,ec);throw;}
#endif
    Need(!cancel,"update_cancelled");if(std::filesystem::exists(file)){try{Verify(file,r);Need(!cancel,"update_cancelled");return file;}catch(...){if(cancel)throw;std::filesystem::remove(file);}}
    try{for(unsigned attempt=0;;++attempt){try{std::ofstream out(partial,std::ios::binary|std::ios::trunc);Need(bool(out),"update_write_failed");updates::FetchNetwork(r.url,r.bytes,&out,&cancel,&progress);out.close();break;}catch(const std::exception& e){if(cancel||attempt>=1||std::string(e.what()).find("network")==std::string::npos)throw;}}
        Need(!cancel,"update_cancelled");Verify(partial,r);Need(!cancel,"update_cancelled");std::filesystem::rename(partial,file);return file;
    }catch(...){std::error_code ec;std::filesystem::remove(partial,ec);throw;}
}
void Apply(const std::filesystem::path& file,const Release& r,const std::filesystem::path& errorFile,const std::atomic<bool>& background){
    Need(Installed(),"online_update_requires_installation");Need(ComparePluginVersions(r.version,ZBOX_HOST_VERSION)>0,"update_downgrade_denied");
    const auto scope=RegisteredMsi(ExeDirectory().parent_path());
    Need((scope!=updates::MsiScope::None)==r.msi.has_value(),"update_installation_changed");
    if(r.msi){
        auto package=*r.msi;package.bytes=std::filesystem::file_size(file);
        updates::VerifyMsi(file,package);
#if ZBOX_REQUIRE_SIGNING
        Signature(file);
#endif
        updates::LaunchInstaller(file,package,errorFile,scope,background);
        return;
    }
    Verify(file,r);
#if ZBOX_REQUIRE_SIGNING
    Signature(ExeDirectory().parent_path()/L"Update.exe");
#endif
    // Keep the SDK's package-ID filename in its local cache.
    const auto localName=std::string(PackageID)+"-"+r.version+"-full.nupkg";
    auto packages=ExeDirectory().parent_path()/L"packages";std::filesystem::create_directories(packages);auto target=packages/Wide(localName);std::filesystem::copy_file(file,target,std::filesystem::copy_options::overwrite_existing);
#if ZBOX_REQUIRE_SIGNING
    std::filesystem::copy_file(file.parent_path()/Wide(r.fileName+".cat"),packages/Wide(r.fileName+".cat"),std::filesystem::copy_options::overwrite_existing);
#endif
    Verify(target,r);
    Velopack::UpdateManager manager(Utf8(file.parent_path().wstring()));manager.WaitExitThenApplyUpdates(Asset(r,localName),background,true);
}
}
