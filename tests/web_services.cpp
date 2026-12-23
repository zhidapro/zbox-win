#include "web_services.hpp"
#include "web_offline_policy.hpp"
#include "io_path.hpp"
#include <fstream>
#include <iostream>
using namespace zbox;
using namespace zbox::webservices;
namespace fs=std::filesystem;
void Require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void CheckOfflineServices(const fs::path& root){
    PluginManifest app;
    app.schemaVersion=3;app.runtime="web";app.id="com.example.drafts";
    app.capabilities={"storage.readText","storage.writeText","file.export"};
    app.web.emplace();app.web->storageDirectories={"drafts"};app.web->bridgeVersion=1;
    Services service(nullptr,app,root/L"offline",root);
    auto call=[&](const std::string& method,const std::string& json){
        std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> doc(yyjson_read(json.data(),json.size(),0),yyjson_doc_free);
        Require(bool(doc),"offline request JSON");
        return service.Call(method,yyjson_doc_get_root(doc.get()));
    };
    auto reject=[&](const std::string& method,const std::string& json,const std::string& code=""){
        try{call(method,json);}
        catch(const std::exception& error){Require(code.empty()||code==error.what(),"unexpected offline error code");return;}
        throw std::runtime_error("unsafe offline call accepted");
    };
    for(auto name:{"draft.txt","draft.md","数据.csv","a.tsv","a.log","a.JSON","a.PNG","photo.jpeg","photo.jpg","a.webp"})
        Require(ValidOfflineExport(name),"valid offline export");
    for(auto name:{"../draft.txt",".hidden.txt","draft.txt.exe","draft.sql","a.html","a\u202etxt.png","CON.txt","a:b.md"})
        Require(!ValidOfflineExport(name),"invalid offline export");
    const std::string key=R"({"path":"drafts/current.txt"})";
    Require(call("storage.readText",key)=="null","new draft");
    const auto draft=Quote(std::string(128*1024,'a'));
    Require(call("storage.writeText","{\"path\":\"drafts/current.txt\",\"text\":"+draft+"}")=="true","write full draft");
    Require(call("storage.readText",key)==draft,"read full draft");
    reject("storage.writeText","{\"path\":\"drafts/current.txt\",\"text\":"+Quote(std::string(128*1024+1,'b'))+"}");
    Require(call("storage.readText",key)==draft,"oversize preserves existing draft");
    reject("storage.readText",R"({"path":"drafts/../settings.json"})","permission_denied");
    reject("storage.readText",R"({"path":"another/current.txt"})");
    std::string longKey="drafts/.zbox-data/";
    for(int i=0;i<10;++i)longKey+=std::string(94,'x')+"/";
    longKey+=std::string(1024-longKey.size(),'v');
    const auto request="{\"path\":"+Quote(longKey);
    Require(call("storage.writeText",request+",\"text\":\"草稿\"}")=="true","1024-byte storage key");
    Require(call("storage.readText",request+"}")==Quote("草稿"),"long key round trip");
    reject("storage.writeText","{\"path\":"+Quote(longKey+"x")+",\"text\":\"bad\"}","permission_denied");
    Require(call("storage.writeText",request+",\"text\":\"重写\"}")=="true","overwrite long key");
    const auto quotaRoot=root/L"offline"/L"web-storage"/L"drafts";
    const auto filler=IoPath(quotaRoot/L"filler");
    std::ofstream(filler).close();
    fs::resize_file(filler,32*1024*1024-128*1024-6);
    Require(call("storage.writeText",request+",\"text\":\"临界\"}")=="true","replace long key at 32 MiB");
    reject("storage.writeText",request+",\"text\":\"临界!\"}","quota_exceeded");
    Require(call("storage.readText",request+"}")==Quote("临界"),"oversized update preserves old text");
    fs::remove(filler);
    // Use empty files to exercise the real item limit independently of bytes.
    fs::remove_all(IoPath(quotaRoot/L".zbox-data",true));
    for(int i=0;i<4094;++i){
        std::ofstream file(IoPath(quotaRoot/std::to_wstring(i)));
        Require(bool(file),"create storage quota fixture");
    }
    reject("storage.writeText",R"({"path":"drafts/next/new.txt","text":"too many"})","quota_exceeded");
    Require(!fs::exists(IoPath(quotaRoot/L"next")),"rejected write created a directory");
    Require(call("storage.writeText",R"({"path":"drafts/last.txt","text":"ok"})")=="true","item 4096 allowed");
    reject("storage.writeText",R"({"path":"drafts/overflow.txt","text":"too many"})","quota_exceeded");
    Require(call("storage.writeText",R"({"path":"drafts/last.txt","text":"again"})")=="true","overwrite at item limit");
    Require(call("storage.readText",key)==draft,"quota rejection preserves draft");
    fs::remove_all(IoPath(quotaRoot,true));
    reject("file.choose","{}");reject("file.write","{}");reject("archive.location","{}");
    auto token=call("transfer.begin",R"({"size":3})");
    call("transfer.append","{\"id\":"+token+",\"offset\":0,\"data\":\"YWJj\"}");
    reject("transfer.chunk","{\"id\":"+token+",\"offset\":0}");
    service.RevokeTransfers();
    reject("file.save","{\"name\":\"x.txt\",\"transfer\":"+token+"}");
}
int main(){try{
    ComApartment apartment;auto root=fs::temp_directory_path()/(L"zbox-wechat-services-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    fs::create_directories(root);CheckOfflinePolicy();CheckOfflineServices(root);std::ofstream(root/L"index.html")<<"<!doctype html>";
    const std::string web="{\"schemaVersion\":1,\"id\":\"example.web-config\",\"name\":\"Web config\",\"version\":\"1.0.0\",\"hostProtocol\":1,\"platforms\":[\"windows-x86_64\"],\"runtime\":\"web\",\"entry\":\"index.html\",\"capabilities\":[\"archive.manage\"],\"web\":{\"storageDirectories\":[\"preferences\"],\"window\":{\"width\":1360,\"height\":820,\"minimumWidth\":760,\"minimumHeight\":620,\"initialHeightFraction\":0.8}}}";
    auto admitted=ReadPluginManifest(web,{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);Require(admitted.web&&admitted.web->width==1360&&admitted.web->storageDirectories.front()=="preferences","Web configuration admitted");
    auto badWeb=[&](const std::string& from,const std::string& to){auto bad=web;bad.replace(bad.find(from),from.size(),to);bool denied=false;try{ReadPluginManifest(bad,{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);}catch(const ManifestError&){denied=true;}Require(denied,"invalid Web configuration accepted");};badWeb("1360","100");badWeb("0.8","2");badWeb("preferences","../outside");badWeb("archive.manage","network.fetch");
    PluginManifest manifest;manifest.id="dev.archive-test";manifest.web=PluginManifest::Web{};manifest.web->storageDirectories={"preferences"};manifest.capabilities={"archive.manage","clipboard.writeRichText","storage.readText","storage.writeText"};
    auto articles=root/L"articles"/std::wstring(65,L'x');
    Services service(nullptr,manifest,root/L"business",articles);
    auto call=[&](const std::string& method,const std::string& json="{}"){auto doc=yyjson_read(json.data(),json.size(),0);Require(doc!=nullptr,"fixture JSON");try{auto result=service.Call(method,yyjson_doc_get_root(doc));yyjson_doc_free(doc);return result;}catch(...){yyjson_doc_free(doc);throw;}};
    auto field=[](const std::string& json,const char* key){auto doc=yyjson_read(json.data(),json.size(),0);Require(doc!=nullptr,"response JSON");auto value=yyjson_obj_get(yyjson_doc_get_root(doc),key);std::string result=yyjson_is_str(value)?yyjson_get_str(value):"";yyjson_doc_free(doc);return result;};
    auto reject=[&](const std::string& method,const std::string& json){bool rejected=false;try{call(method,json);}catch(...){rejected=true;}Require(rejected,"unsafe service request accepted");};
    const std::string id="10000000-0000-4000-8000-000000000001";
    auto save=[&](const std::string& text,bool draft){auto token=field(service.Insert(Bytes(text.begin(),text.end())),"id");return call("archive.save","{\"id\":"+Quote(id)+",\"title\":\"示例文章\",\"draft\":"+(draft?"true":"false")+",\"files\":{\"draft.md\":"+Quote(token)+",\"original/001.md\":"+Quote(token)+"}}");};
    auto version=save("# 第一版\n\nUTF-8 😀",false);Require(!field(version,"revision").empty(),"save revision");
    auto path=articles/L"zBox-dev.archive-test"/L"documents"/Wide(id);
    auto pointerBefore=[&]{std::ifstream in(IoPath(path/L"current.json"));return std::string(std::istreambuf_iterator<char>(in),{});};auto pointer=pointerBefore();
    reject("archive.save","{\"id\":"+Quote(id)+",\"title\":\"失败\",\"files\":{\"draft.md\":\"missing-transfer\"}}");Require(pointerBefore()==pointer,"failed commit must retain current pointer");
    auto second=save("第二版草稿",true);Require(field(version,"revision")!=field(second,"revision"),"separate revision");
    auto third=save("更新草稿",true);Require(!fs::exists(path/L"revisions"/Wide(field(second,"revision"))),"replace old automatic draft");
    call("archive.checkpoint","{\"id\":"+Quote(id)+"}");
    const auto orphan=path/L"revisions"/L"10000000-0000-4000-8000-000000000002"/L"images";
    fs::create_directories(IoPath(orphan));
    auto versions=call("archive.versions","{\"id\":"+Quote(id)+"}");
    auto parsed=yyjson_read(versions.data(),versions.size(),0);
    Require(yyjson_arr_size(yyjson_doc_get_root(parsed))==2,"checkpoint versions survive a partially removed old draft");
    yyjson_doc_free(parsed);
    Require(fs::is_directory(IoPath(orphan)),"listing does not remove old files");
    call("archive.rename","{\"id\":"+Quote(id)+",\"title\":\"重命名文章\"}");Require(call("archive.list").find("重命名文章")!=std::string::npos,"rename and list");
    auto transfer=call("archive.read","{\"id\":"+Quote(id)+",\"revision\":"+Quote(field(version,"revision"))+",\"path\":\"draft.md\"}");Require(!field(transfer,"id").empty(),"read historical version");
    auto base=field(transfer,"currentRevision");
    Require(field(transfer,"revision")==field(version,"revision")&&!base.empty()&&base!=field(transfer,"revision"),"read pins a specific revision");
    auto replacement=field(service.Insert(Bytes{'n','e','w'}),"id");
    auto request=[&](const std::string& revision,const std::string& keep){
        return "{\"id\":"+Quote(id)+",\"title\":\"重命名文章\",\"draft\":true,\"baseRevision\":"+Quote(revision)+
            ",\"retained\":["+Quote(keep)+"],\"files\":{\"draft.md\":"+Quote(replacement)+"}}";
    };
    auto current=pointerBefore();
    reject("archive.saveReusing",request(field(version,"revision"),"original/001.md"));
    reject("archive.saveReusing",request(base,"original/missing.md"));
    Require(pointerBefore()==current,"missing or stale retained data leaves the current pointer intact");
    auto reused=call("archive.saveReusing",request(base,"original/001.md"));
    auto retained=path/L"revisions"/Wide(field(reused,"revision"))/L"original/001.md";
    std::ifstream retainedBytes(IoPath(retained),std::ios::binary);
    Require(std::string(std::istreambuf_iterator<char>(retainedBytes),{})=="更新草稿","draft retains exact earlier bytes without an upload");
    retainedBytes.close();
    reject("archive.read","{\"id\":"+Quote(id)+",\"path\":\"../outside\"}");reject("archive.save","{\"id\":\"bad\"}");reject("transfer.begin","{\"size\":20971521}");
    auto token=call("transfer.begin","{\"size\":3}");reject("transfer.append","{\"id\":"+token+",\"offset\":1,\"data\":\"YWJj\"}");call("transfer.append","{\"id\":"+token+",\"offset\":0,\"data\":\"YWJj\"}");Require(call("transfer.chunk","{\"id\":"+token+",\"offset\":0}").find("YWJj")!=std::string::npos,"binary chunk round trip");call("transfer.discard","{\"id\":"+token+"}");call("transfer.discard","{\"id\":"+token+"}");
    call("storage.writeText","{\"path\":\"preferences/page-size.txt\",\"text\":\"20\"}");Require(call("storage.readText","{\"path\":\"preferences/page-size.txt\"}")=="\"20\"","page size persistence");reject("storage.writeText","{\"path\":\"other/key\",\"text\":\"bad\"}");
    auto html=ClipboardHTML("<p>中文 😀</p>");auto offset=[&](const char* name){return std::stoul(html.substr(html.find(name)+strlen(name),10));};Require(html.substr(offset("StartFragment:"),offset("EndFragment:")-offset("StartFragment:"))=="<p>中文 😀</p>","CF_HTML UTF-8 fragment byte offsets");Require(offset("EndHTML:")==html.size(),"CF_HTML total bytes");
    auto deny=manifest;deny.capabilities.clear();Services denied(nullptr,deny,root/L"denied",root/L"unused");auto doc=yyjson_read("{}",2,0);bool forbidden=false;try{denied.Call("archive.list",yyjson_doc_get_root(doc));}catch(...){forbidden=true;}yyjson_doc_free(doc);Require(forbidden,"undeclared capability denied");
    Services reopened(nullptr,manifest,root/L"business",articles);doc=yyjson_read("{}",2,0);Require(reopened.Call("archive.list",yyjson_doc_get_root(doc)).find("重命名文章")!=std::string::npos,"restart data");yyjson_doc_free(doc);
    fs::rename(articles/L"zBox-dev.archive-test",articles/L"moved");reject("archive.list","{}");
    std::cout<<"PASS archive commit/rollback, history, checkpoint, title, restart, missing library, path/capability/budget validation, transfer chunks, storage and CF_HTML UTF-8 offsets\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
