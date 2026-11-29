#include "host_update.hpp"
#include "plugin_manifest.hpp"
#include <winhttp.h>
#include <bcrypt.h>
#include <msiquery.h>
#include <yyjson.h>
#include <fstream>
#include <array>
#include <functional>
#include <chrono>
namespace zbox::updates {
namespace {
void Need(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
struct Internet {HINTERNET h;~Internet(){if(h)WinHttpCloseHandle(h);}operator HINTERNET()const{return h;}};
struct Json {yyjson_doc* doc;Json(const std::string& s):doc(yyjson_read(s.data(),s.size(),0)){Need(doc,"invalid_update_json");}~Json(){yyjson_doc_free(doc);}yyjson_val* root(){return yyjson_doc_get_root(doc);}};
std::string Str(yyjson_val* v,const char* key){auto s=yyjson_obj_get(v,key);Need(yyjson_is_str(s),"missing_update_field");return {yyjson_get_str(s),yyjson_get_len(s)};}
void URL(const std::string& url){Need(url.starts_with("https://gitee.com/")||url.starts_with("https://foruda.gitee.com/"),"update_address_denied");Need(url.find('#')==url.npos&&url.find('\r')==url.npos&&url.find('\n')==url.npos,"invalid_update_url");}
// Redirects are inspected before following, including the Gitee attachment CDN.
std::string Fetch(std::string url,uint64_t limit,std::ofstream* file=nullptr,std::atomic<bool>* cancel=nullptr,std::atomic<unsigned>* progress=nullptr,bool exactSize=true){
    auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(30);
    Internet session{WinHttpOpen(L"zbox Windows updater",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)};Need(session.h,"update_network_open_failed");WinHttpSetTimeouts(session,5000,10000,10000,10000);
    for(int hop=0;hop<6;++hop){
        Need(!cancel||!cancel->load(),"update_cancelled");URL(url);auto wide=Wide(url);URL_COMPONENTS c{sizeof(c)};c.dwHostNameLength=c.dwUrlPathLength=c.dwExtraInfoLength=DWORD(-1);Need(WinHttpCrackUrl(wide.c_str(),0,0,&c),"invalid_update_url");
        std::wstring host(c.lpszHostName,c.dwHostNameLength),path(c.lpszUrlPath,c.dwUrlPathLength);if(c.dwExtraInfoLength)path.append(c.lpszExtraInfo,c.dwExtraInfoLength);
        Internet connection{WinHttpConnect(session,host.c_str(),c.nPort,0)};Need(connection.h,"update_connect_failed");Internet request{WinHttpOpenRequest(connection,L"GET",path.c_str(),nullptr,nullptr,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};Need(request.h,"update_request_failed");DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;Need(WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)),"update_request_failed");
        Need(WinHttpSendRequest(request,nullptr,0,nullptr,0,0,0)&&WinHttpReceiveResponse(request,nullptr),"update_network_failed");DWORD status=0,n=sizeof(status);Need(WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&n,nullptr),"update_http_failed");
        if(status>=300&&status<400){wchar_t target[8192]{};n=sizeof(target);Need(WinHttpQueryHeaders(request,WINHTTP_QUERY_LOCATION,nullptr,target,&n,nullptr),"update_redirect_failed");url=Utf8(target);if(url.starts_with('/'))url="https://"+Utf8(host)+url;continue;}
        Need(status==200,("update_http_"+std::to_string(status)).c_str());std::string result;uint64_t total=0;char buffer[65536];DWORD count=0;
        DWORD contentLength=0;n=sizeof(contentLength);
        const bool hasLength=!exactSize&&WinHttpQueryHeaders(request,WINHTTP_QUERY_CONTENT_LENGTH|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&contentLength,&n,nullptr)&&contentLength;
        const auto expected=hasLength?std::min<uint64_t>(limit,contentLength):limit;
        if(progress&&!exactSize&&!hasLength){progress->store(UnknownProgress);progress=nullptr;}
        do {Need(!cancel||!cancel->load(),"update_cancelled");Need(std::chrono::steady_clock::now()<deadline,"update_timeout");Need(WinHttpReadData(request,buffer,sizeof(buffer),&count),"update_download_failed");total+=count;Need(total<=expected,"update_size_exceeded");if(file){file->write(buffer,count);Need(bool(*file),"update_write_failed");}else result.append(buffer,count);if(progress)progress->store(static_cast<unsigned>(total*100/expected));}while(count);
        if(file&&exactSize)Need(total==limit,"update_size_mismatch");return result;
    }throw std::runtime_error("update_redirect_limit");
}
}
std::string FetchNetwork(std::string url,uint64_t limit,std::ofstream* file,std::atomic<bool>* cancel,std::atomic<unsigned>* progress,bool exactSize){return Fetch(std::move(url),limit,file,cancel,progress,exactSize);}
bool WindowsMeetsMinimum(const std::string& minimum){
    using RtlVersion=LONG(WINAPI*)(OSVERSIONINFOW*);
    auto rtl=reinterpret_cast<RtlVersion>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    OSVERSIONINFOW os{sizeof(os)};Need(rtl&&rtl(&os)==0,"update_system_unknown");
    auto version=std::to_string(os.dwMajorVersion)+"."+std::to_string(os.dwMinorVersion)+"."+std::to_string(os.dwBuildNumber);
    return ComparePluginVersions(version,minimum)>=0;
}
Release ParseManifest(const std::string& text,const std::string& tag){
    Json json(text);auto root=json.root();Need(yyjson_is_obj(root),"invalid_update_manifest");Release r;r.version=Str(root,"version");Need(ComparePluginVersions(r.version,tag.starts_with('v')?tag.substr(1):tag)==0,"update_version_mismatch");Need(Str(root,"platform")=="windows-x86_64","update_wrong_platform");
    Need(WindowsMeetsMinimum(Str(root,"minimumSystemVersion")),"update_requires_newer_windows");
    r.url=Str(root,"url");URL(r.url);std::string prefix="https://gitee.com/zhidapro/zbox-win/releases/download/";auto name="/zBox-"+r.version+"-windows-x64-setup.exe";Need(r.url==prefix+tag+name,"update_installer_url_mismatch");r.sha256=Str(root,"sha256");Need(r.sha256.size()==64&&r.sha256.find_first_not_of("0123456789abcdef")==std::string::npos,"invalid_update_hash");auto size=yyjson_obj_get(root,"bytes");Need(yyjson_is_uint(size),"invalid_update_size");r.bytes=yyjson_get_uint(size);Need(r.bytes>0&&r.bytes<=1024ull*1024*1024,"invalid_update_size");return r;
}
static std::optional<Release> ParseListing(yyjson_val* root,const std::string& current,std::string& manifestURL){
    Need(yyjson_is_obj(root),"invalid_release");if(yyjson_is_true(yyjson_obj_get(root,"prerelease"))||yyjson_is_true(yyjson_obj_get(root,"draft")))return {};auto tag=Str(root,"tag_name");auto version=tag.starts_with('v')?tag.substr(1):tag;if(ComparePluginVersions(version,current)<=0)return {};
    auto assets=yyjson_obj_get(root,"assets");if(yyjson_is_obj(assets))assets=yyjson_obj_get(assets,"links");Need(yyjson_is_arr(assets),"missing_release_assets");size_t i,n,count=0;yyjson_val* item;yyjson_arr_foreach(assets,i,n,item){auto name=yyjson_obj_get(item,"name");if(yyjson_is_str(name)&&std::string_view(yyjson_get_str(name))=="zbox-update-windows.json"){manifestURL=Str(item,"browser_download_url");Need(manifestURL=="https://gitee.com/zhidapro/zbox-win/releases/download/"+tag+"/zbox-update-windows.json","invalid_manifest_url");++count;}}
    // Only releases with the Windows manifest are update candidates.
    if(count==0)return {};Need(count==1,"duplicate_windows_manifest");Release r;r.version=version;r.tag=tag;return r;
}
std::optional<Release> ParseRelease(const std::string& text,const std::string& current,std::string& manifestURL){Json json(text);return ParseListing(json.root(),current,manifestURL);}
std::optional<Release> CheckLatest(const std::string& current){
    for(unsigned page=1;page<=10;++page){
        auto text=Fetch("https://gitee.com/api/v5/repos/zhidapro/zbox-win/releases?per_page=100&page="+std::to_string(page),4*1024*1024);
        Json json(text);auto root=json.root();Need(yyjson_is_arr(root),"invalid_release_list");
        size_t i,n;yyjson_val* item;std::optional<Release> selected;std::string selectedURL;
        yyjson_arr_foreach(root,i,n,item){
            if(yyjson_is_true(yyjson_obj_get(item,"prerelease"))||yyjson_is_true(yyjson_obj_get(item,"draft")))continue;
            auto tag=Str(item,"tag_name");auto version=tag.starts_with('v')?tag.substr(1):tag;
            try{if(ComparePluginVersions(version,current)<=0)continue;}catch(const ManifestError&){continue;}
            std::string url;auto candidate=ParseListing(item,current,url);
            if(candidate&&(!selected||ComparePluginVersions(candidate->version,selected->version)>0)){selected=candidate;selectedURL=url;}
        }
        if(selected)return ParseManifest(Fetch(selectedURL,65536),selected->tag);
        if(yyjson_arr_size(root)<100)return {};
    }
    throw std::runtime_error("update_release_history_limit");
}
void VerifyFile(const std::filesystem::path& file,const Release& release){
    Need(std::filesystem::file_size(file)==release.bytes,"update_size_mismatch");BCRYPT_ALG_HANDLE alg{};Need(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,"update_hash_failed");struct A{BCRYPT_ALG_HANDLE a;~A(){BCryptCloseAlgorithmProvider(a,0);}}a{alg};BCRYPT_HASH_HANDLE hash{};Need(BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)==0,"update_hash_failed");struct H{BCRYPT_HASH_HANDLE h;~H(){BCryptDestroyHash(h);}}h{hash};std::ifstream in(file,std::ios::binary);std::array<char,65536> buffer{};while(in){in.read(buffer.data(),buffer.size());Need(BCryptHashData(hash,reinterpret_cast<PUCHAR>(buffer.data()),static_cast<ULONG>(in.gcount()),0)==0,"update_hash_failed");}Need(in.eof(),"update_read_failed");unsigned char digest[32];Need(BCryptFinishHash(hash,digest,32,0)==0,"update_hash_failed");std::string hex;for(auto b:digest){hex+="0123456789abcdef"[b>>4];hex+="0123456789abcdef"[b&15];}Need(hex==release.sha256,"update_hash_mismatch");
}
std::filesystem::path Download(const Release& r,const std::filesystem::path& root,std::atomic<bool>& cancel,std::atomic<unsigned>& progress){
    auto dir=root/L"updates"/(L"download-"+std::to_wstring(GetTickCount64()));std::filesystem::create_directories(dir);auto file=dir/L"setup.exe";try{std::ofstream out(file,std::ios::binary);Need(bool(out),"update_write_failed");Fetch(r.url,r.bytes,&out,&cancel,&progress);out.close();VerifyFile(file,r);Need(!cancel.load(),"update_cancelled");return file;}catch(...){std::error_code ec;std::filesystem::remove(file,ec);std::filesystem::remove(dir,ec);throw;}
}
void VerifyMsi(const std::filesystem::path& installer,const Release& release){
    VerifyFile(installer,release);
    MSIHANDLE database=0;
    Need(MsiOpenDatabaseW(installer.c_str(),MSIDBOPEN_READONLY,&database)==ERROR_SUCCESS,"invalid_update_msi");
    PMSIHANDLE db(database);
    auto query=[&](LPCWSTR sql){
        MSIHANDLE view=0;
        Need(MsiDatabaseOpenViewW(db,sql,&view)==ERROR_SUCCESS,"invalid_update_msi");
        return view;
    };
    auto value=[](MSIHANDLE record){
        wchar_t result[256]{};DWORD length=ARRAYSIZE(result);
        Need(MsiRecordGetStringW(record,1,result,&length)==ERROR_SUCCESS,"invalid_update_msi");
        return std::wstring(result,length);
    };
    auto property=[&](const wchar_t* key){
        const auto sql=std::wstring(L"SELECT `Value` FROM `Property` WHERE `Property`='")+key+L"'";
        PMSIHANDLE view(query(sql.c_str()));MSIHANDLE record=0;
        Need(MsiViewExecute(view,0)==ERROR_SUCCESS&&MsiViewFetch(view,&record)==ERROR_SUCCESS,"invalid_update_msi");
        PMSIHANDLE row(record);return value(row);
    };
    Need(property(L"ProductName")==L"zBox"&&property(L"RustAppVersion")==Wide(release.version)&&
         property(L"UpgradeCode")==L"{FBDFB917-DF1D-5BD8-AC84-C46857A941BF}","update_msi_identity_mismatch");
    PMSIHANDLE media(query(L"SELECT `Cabinet` FROM `Media`"));
    Need(MsiViewExecute(media,0)==ERROR_SUCCESS,"invalid_update_msi");
    MSIHANDLE record=0;
    auto result=MsiViewFetch(media,&record);
    Need(result==ERROR_SUCCESS,"invalid_update_msi");
    while(result==ERROR_SUCCESS){
        PMSIHANDLE row(record);
        Need(value(row).starts_with(L'#'),"update_msi_external_cabinet");
        result=MsiViewFetch(media,&record);
    }
    Need(result==ERROR_NO_MORE_ITEMS,"invalid_update_msi");
}
void LaunchInstaller(const std::filesystem::path& installer,const Release& release,const std::filesystem::path& errorFile,MsiScope scope,const std::atomic<bool>& background){
    VerifyFile(installer,release);
    auto helper=installer.parent_path()/L"updater.exe";std::filesystem::copy_file(ExeDirectory()/L"zbox-updater.exe",helper,std::filesystem::copy_options::overwrite_existing);
    std::wstring cmd=L"\""+helper.wstring()+L"\" --pid "+std::to_wstring(GetCurrentProcessId())+L" --installer \""+installer.wstring()+L"\" --directory \""+ExeDirectory().wstring()+L"\"";cmd+=L" --sha256 "+Wide(release.sha256)+L" --bytes "+std::to_wstring(release.bytes)+L" --error-file \""+errorFile.wstring()+L"\"";
    if(scope!=MsiScope::None)cmd+=std::wstring(L" --version ")+Wide(release.version)+L" --msi "+(scope==MsiScope::Machine?L"machine":L"user");
    if(background)cmd+=L" --background 1";
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};Check(CreateProcessW(helper.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,helper.parent_path().c_str(),&si,&pi),"update_helper_start_failed");CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
}
}
