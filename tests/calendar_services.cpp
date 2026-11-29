#include "web_services.hpp"
#include "host_preferences.hpp"
#include <fstream>
#include <iostream>
#include <wincrypt.h>
using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){try{
    ComApartment apartment;auto root=fs::temp_directory_path()/(L"zbox-calendar-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));fs::create_directories(root);
    std::ofstream(root/L"index.html")<<"<!doctype html>";
    std::string json=R"({"schemaVersion":1,"id":"example.calendar","name":"Calendar","version":"1.0.0","hostProtocol":1,"platforms":["windows-x86_64"],"runtime":"web","entry":"index.html","capabilities":["network.fetch","storage.readText","storage.writeText"],"web":{"networkResources":["https://raw.githubusercontent.com/NateScarlet/holiday-cn/master/{year}.json"],"storageDirectories":["calendar-data"],"storageRoot":"business","window":{"width":640,"height":800,"minimumWidth":640,"minimumHeight":780,"englishTitle":"Zhonghua Calendar","readOnly":true}}})";
    auto parse=[&](const std::string& text){return ReadPluginManifest(text,{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);};auto manifest=parse(json);
    Require(manifest.web->readOnly&&manifest.web->minimumWidth==640,"calendar window metadata");
    for(const auto* url:{"https://raw.githubusercontent.com/NateScarlet/holiday-cn/master/2027.json?x=1","http://raw.githubusercontent.com/NateScarlet/holiday-cn/master/2027.json","https://raw.githubusercontent.com.evil.example/NateScarlet/holiday-cn/master/2027.json","https://raw.githubusercontent.com/NateScarlet/holiday-cn/master/27.json"})Require(!AllowsWebURL(*manifest.web,url),"undeclared request admitted");
    Require(AllowsWebURL(*manifest.web,"https://raw.githubusercontent.com/NateScarlet/holiday-cn/master/2027.json"),"declared year request denied");
    for(const auto& pair:std::vector<std::pair<std::string,std::string>>{{"https://raw.githubusercontent.com","http://raw.githubusercontent.com"},{"\"business\"","\"../outside\""},{"\"readOnly\":true","\"readOnly\":1"}}){auto bad=json;bad.replace(bad.find(pair.first),pair.first.size(),pair.second);bool denied=false;try{parse(bad);}catch(const ManifestError&){denied=true;}Require(denied,"invalid declaration admitted");}
    auto business=root/L"business"/L"example.calendar";webservices::Services services(nullptr,manifest,business,root/L"archive");
    auto call=[&](const std::string& method,const std::string& value){auto d=yyjson_read(value.data(),value.size(),0);Require(d!=nullptr,"test JSON");try{auto result=services.Call(method,yyjson_doc_get_root(d));yyjson_doc_free(d);return result;}catch(...){yyjson_doc_free(d);throw;}};
    Require(call("storage.readText",R"({"path":"calendar-data/2027.json"})")=="null","missing cache");
    call("storage.writeText",R"({"path":"calendar-data/checks.json","text":"{}"})");Require(fs::exists(business/L"calendar-data/checks.json"),"business path differs from declared layout");
    auto encoded=call("transfer.begin",R"({"size":131072})");auto token=encoded.substr(1,encoded.size()-2);
    size_t offset=0;while(offset<131072){auto count=std::min(size_t(24576),size_t(131072)-offset);std::string text(count,'a');DWORD n=0;CryptBinaryToStringA(reinterpret_cast<const BYTE*>(text.data()),static_cast<DWORD>(text.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&n);std::string b64(n,'\0');CryptBinaryToStringA(reinterpret_cast<const BYTE*>(text.data()),static_cast<DWORD>(text.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,b64.data(),&n);b64.resize(n);if(!b64.empty()&&b64.back()==0)b64.pop_back();call("transfer.append","{\"id\":"+webservices::Quote(token)+",\"offset\":"+std::to_string(offset)+",\"data\":"+webservices::Quote(b64)+"}");offset+=count;}
    call("storage.writeText","{\"path\":\"calendar-data/2027.json\",\"transfer\":"+webservices::Quote(token)+"}");Require(fs::file_size(business/L"calendar-data/2027.json")==131072,"chunked bounded cache write");
    for(const auto& path:{"../outside.json","other/2027.json","calendar-data/../../settings.json"}){bool denied=false;try{call("storage.writeText","{\"path\":"+webservices::Quote(path)+",\"text\":\"x\"}");}catch(...){denied=true;}Require(denied,"cache path escaped");}
    bool denied=false;try{call("storage.writeText","{\"path\":\"calendar-data/2027.json\",\"text\":"+webservices::Quote(std::string(131073,'x'))+"}");}catch(...){denied=true;}Require(denied&&fs::file_size(business/L"calendar-data/2027.json")==131072,"failed write damaged old cache");
    SaveLightAppData(root,"example.calendar",{false,8,123});ClearLightAppManagedFiles(root,"example.calendar",{"calendar-data"});Require(!fs::exists(business/L"calendar-data")&&ReadLightAppData(root,"example.calendar").opens==8,"managed cleanup removed statistics");
    std::cout<<"PASS calendar declaration, exact network resources, scoped cache, bounded transfer, failed-write retention and cleanup\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
