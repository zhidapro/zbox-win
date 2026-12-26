#include "plugin_manifest.hpp"
#include "yyjson.h"
#include <windows.h>
#include "link_fixtures.hpp"
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
std::string Read(const fs::path& path) {
    std::ifstream stream(path,std::ios::binary);
    if(!stream) throw std::runtime_error("fixture missing");
    return {std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>()};
}
std::string Replace(std::string text, const std::string& from, const std::string& to) {
    auto position=text.find(from); if(position==std::string::npos) throw std::runtime_error("mutation did not match fixture");
    text.replace(position,from.size(),to); return text;
}
void Require(bool condition) { if(!condition) throw std::runtime_error("assertion failed"); }
void Reject(const std::string& field, const std::function<void()>& action, const std::string& code={}) {
    try { action(); } catch(const ManifestError& error) {
        if(error.field==field&&(code.empty()||error.code==code)) return;
        throw std::runtime_error("wrong rejection: "+std::string(error.what())+" expected "+field+" "+code);
    }
    throw std::runtime_error("unsafe input accepted");
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) { std::cerr<<"fixture directory required\n"; return 2; }
    int passed=0,failed=0;
    auto test=[&](const std::string& name, const std::function<void()>& action) {
        try { action(); ++passed; std::cout<<"PASS "<<name<<'\n'; }
        catch(const std::exception& error) { ++failed; std::cerr<<"FAIL "<<name<<": "<<error.what()<<'\n'; }
    };
    try {
        const fs::path fixtures=argv[1];
        const auto sandbox=fs::temp_directory_path()/(L"zbox-manifest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        Require(fs::create_directory(sandbox));
        struct Cleanup { fs::path path; ~Cleanup() {
            // Remove this test's junction without traversing its destination.
            RemoveDirectoryW((path/L"package/linked").c_str());
            std::error_code error; fs::remove_all(path,error);
        } } cleanup{sandbox};
        const auto root=sandbox/L"package"; fs::create_directories(root/L"bin");
        std::ofstream(root/L"bin/tool.exe",std::ios::binary)<<"non-executable fixture; never launched";
        fs::copy_file(fixtures/L"../../../resources/brand.png",root/L"icon.png");
        const auto native=Read(fixtures/L"native.json"), legacy=Read(fixtures/L"legacy.json");
        const HostCompatibility host{"0.1.0","windows-x86_64",1};
        auto parse=[&](std::string_view json) { return ReadPluginManifest(json,host,PackageSource::LocalImport,root); };
        test("schema 2 native declarations and appearance icons",[&]{ auto m=parse(native); Require(m.id=="example.echo"&&m.version=="1.2.3"&&m.actions.size()==2&&m.actions[1].input.at("text").required&&m.actions[1].output.at("text")=="原样返回"&&m.appearanceIcons.size()==1); });
        test("schema 1 legacy range and open defaults",[&]{ auto m=parse(legacy); Require(!m.minimumHostVersion&&!m.maximumHostVersion&&!m.icon&&m.actions.size()==1&&m.actions[0].id=="open"&&m.actions[0].requiresUI&&!m.actions[0].agentCallable); });
        for(const auto& file:{L"screenshot.json",L"pin.json"}) test(std::string("actual Windows prototype rejected: ")+fs::path(file).string(),[&]{
            auto prototype=Read(fixtures/L"../../../plugins"/file);
            Reject("$.target",[&]{ ReadPluginManifest(prototype,host,PackageSource::Bundled,root); },"unsupported_field");
        });
        test("native screenshot text and network capabilities",[&]{auto m=parse(Replace(native,"[\"screen.capture\"]","[\"screen.capture\",\"clipboard.writeText\",\"network.request\"]"));Require(m.capabilities.size()==3);});
        test("native recording capabilities",[&]{auto m=parse(Replace(native,"[\"screen.capture\"]","[\"screen.capture\",\"audio.capture\",\"camera.capture\",\"keyboard.observe\"]"));Require(m.capabilities.size()==4);});
        auto casesText=Read(fixtures/L"rejected.json");
        std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> cases(yyjson_read(casesText.data(),casesText.size(),0),yyjson_doc_free);
        Require(cases!=nullptr); size_t i,count; yyjson_val* value;
        yyjson_arr_foreach(yyjson_doc_get_root(cases.get()),i,count,value) {
            auto get=[&](const char* key) { auto v=yyjson_obj_get(value,key); Require(yyjson_is_str(v)); return std::string(yyjson_get_str(v),yyjson_get_len(v)); };
            auto name=get("name"), field=get("field"), from=get("from"), to=get("to");
            test(name,[&]{ Reject(field,[&]{ parse(Replace(native,from,to)); }); });
        }
        for(const auto& version: {"0.1.0","0.2.0","0.1.999"}) test(std::string("inclusive range ")+version,[&]{ ReadPluginManifest(native,{version,host.platform,1},PackageSource::LocalImport,root); });
        test("host below range",[&]{ Reject("$.minimumHostVersion",[&]{ ReadPluginManifest(native,{"0.0.9",host.platform,1},PackageSource::LocalImport,root); },"host_too_old"); });
        test("host above range",[&]{ Reject("$.maximumHostVersion",[&]{ ReadPluginManifest(native,{"0.2.1",host.platform,1},PackageSource::LocalImport,root); },"host_too_new"); });
        test("equal range accepted",[&]{ parse(Replace(native,"0.2.0","0.1.0")); });
        test("no range retains protocol-only compatibility",[&]{ ReadPluginManifest(legacy,{"999.0.0",host.platform,1},PackageSource::LocalImport,root); });
        test("invalid host version",[&]{ Reject("host.version",[&]{ ReadPluginManifest(legacy,{"0.1",host.platform,1},PackageSource::LocalImport,root); }); });
        test("unimplemented host protocol",[&]{ Reject("$.hostProtocol",[&]{ ReadPluginManifest(legacy,{host.version,host.platform,2},PackageSource::LocalImport,root); }); });
        test("unimplemented host architecture",[&]{ Reject("host.platform",[&]{ ReadPluginManifest(legacy,{host.version,"windows-arm64",1},PackageSource::LocalImport,root); }); });
        for(const auto& id:{"official.echo","dev.echo"}) test(std::string("trusted bundled namespace ")+id,[&]{ ReadPluginManifest(Replace(native,"example.echo",id),host,PackageSource::Bundled,root); });
        for(const auto& id:{"Example.echo","example..echo","example","example.echo-"}) test(std::string("invalid ID ")+id,[&]{ Reject("$.id",[&]{ parse(Replace(native,"example.echo",id)); }); });
        for(const auto& version:{"1.2","1.2.3.4","-1.2.3","1.2.+3","1.2.3+build","9223372036854775808.0.0"}) test(std::string("invalid version ")+version,[&]{ Reject("$.version",[&]{ parse(Replace(native,"1.2.3",version)); }); });
        test("large signed 64-bit component retained",[&]{ auto m=parse(Replace(native,"1.2.3","9223372036854775807.0.0")); Require(m.version=="9223372036854775807.0.0"); });
        test("unknown root field rejected",[&]{ Reject("$.prototype",[&]{ parse(Replace(native,"\"schemaVersion\": 2","\"schemaVersion\": 2,\"prototype\":true")); }); });
        test("unsupported schema",[&]{ Reject("$.schemaVersion",[&]{ parse(Replace(native,"\"schemaVersion\": 2","\"schemaVersion\": 4")); }); });
        const auto offline=Read(fixtures/L"offline.json");
        std::ofstream(root/L"index.html")<<"<!doctype html><title>Offline</title>";
        auto localWeb=[&](std::string_view bytes,const std::string& version="1.1.2"){
            return ReadPluginManifest(bytes,{version,"windows-x86_64",1},PackageSource::LocalImport,root);
        };
        test("offline v3 effective Windows range replaces both default bounds",[&]{
            auto app=localWeb(offline);
            Require(app.schemaVersion==3&&app.publisher=="Example"&&app.dataVersion==1&&app.web->bridgeVersion==1);
            Require(app.minimumHostVersion=="1.1.2"&&!app.maximumHostVersion&&app.actions.at(0).id=="open");
            auto mac=ReadPluginManifest(offline,{"2.0.5","macos",1},PackageSource::LocalImport,root);
            Require(mac.minimumHostVersion=="2.0.5"&&mac.maximumHostVersion=="2.9.0");
            Require(app.locales.at("en").name=="Draft"&&app.locales.at("en").actions.at("open")=="Open");
            Require(app.purposes.at("storage.writeText")=="Save drafts"&&app.web->storageDirectories.at(0)=="drafts");
            localWeb(offline,"3.0.0");
            Reject("$.platformVersions.windows-x86_64.minimumHostVersion",[&]{localWeb(offline,"1.1.1");},"host_too_old");
            const auto bounded=Replace(offline,R"("1.1.2")",R"("1.1.2","maximumHostVersion":"1.1.2")");
            localWeb(bounded);
            Reject("$.platformVersions.windows-x86_64.maximumHostVersion",[&]{localWeb(bounded,"1.1.3");},"host_too_new");
            auto win=Replace(offline,R"("macos",)","");
            localWeb(win);
            auto defaults=Replace(win,R"("platformVersions": {"windows-x86_64":{"minimumHostVersion":"1.1.2"}},)","");
            Reject("$.minimumHostVersion",[&]{localWeb(defaults);},"host_too_old");
            localWeb(Replace(defaults,"2.0.5","1.1.2"));
        });
        test("offline v3 rejects invalid Windows components before install",[&]{
            Reject("$.id",[&]{localWeb(Replace(offline,"example.offline","con.offline"));},"unsafe_path");
            localWeb(Replace(offline,"drafts\"]",std::string(255,'a')+"\"]"));
            Reject("$.web.storageDirectories",[&]{localWeb(Replace(offline,"drafts\"]",std::string(256,'a')+"\"]"));},"unsafe_path");
        });
        test("offline v3 typed preferences",[&]{
            auto fields=localWeb(offline).settings;
            Require(fields.size()==4&&fields[0].defaultValue=="true"&&!fields[0].Accepts("1"));
            Require(fields[1].Accepts("")&&!fields[1].Accepts(std::string(1025,'x')));
            Require(fields[2].Accepts("12")&&fields[2].Accepts("28")&&!fields[2].Accepts("29")&&!fields[2].Accepts("012"));
            Require(fields[3].Accepts("Mono")&&!fields[3].Accepts("Hidden"));
        });
        test("offline v3 does not extend catalog or legacy admission",[&]{
            Reject("$.schemaVersion",[&]{ReadPluginManifest(offline,{"1.1.2","windows-x86_64",1},PackageSource::Bundled,root);});
            Reject("$.publisher",[&]{localWeb(Replace(offline,"schemaVersion\": 3","schemaVersion\": 2"));});
        });
        struct Change {const char* before; const char* after; const char* field;};
        for(auto change:{
            Change{"example.offline","official.fake","$.id"},Change{"example.offline","dev.fake","$.id"},
            Change{"\"web\",","\"native\",","$.runtime"},
            Change{"\"macos\",\"windows-x86_64\"","\"macos\"","$.platforms"},
            Change{"\"macos\"","\"windows-x86_64\"","$.platforms"},
            Change{"\"macos\"","\"linux\"","$.platforms"},
            Change{"2.0.5","2.0.4","$.minimumHostVersion"},
            Change{"1.1.2","1.1.1","$.platformVersions.windows-x86_64.minimumHostVersion"},
            Change{"\"windows-x86_64\":","\"undeclared\":","$.platformVersions.undeclared"},
            Change{"\"minimumHostVersion\":\"1.1.2\"","\"maximumHostVersion\":\"1.1.2\"","$.platformVersions.windows-x86_64.minimumHostVersion"},
            Change{"\"1.1.2\"","\"1.1.2\",\"maximumHostVersion\":\"1.1.1\"","$.platformVersions.windows-x86_64.maximumHostVersion"},
            Change{"\"1.1.2\"","\"1.1.2\",\"maximumHostVersion\":false","$.platformVersions.windows-x86_64.maximumHostVersion"},
            Change{"\"1.1.2\"","\"1.1.2\",\"hostProtocol\":1","$.platformVersions.windows-x86_64.hostProtocol"},
            Change{"\"windows-x86_64\":","\"macos\":{\"minimumHostVersion\":\"2.0.4\"},\"windows-x86_64\":","$.platformVersions.macos.minimumHostVersion"},
            Change{"\"name\":\"Example\"","\"name\":\"Example\",\"verified\":true","$.publisher.verified"},
            Change{"\"Example\"","\"\\u202eExample\"","$.publisher.name"},
            Change{"\"bridgeVersion\": 1","\"bridgeVersion\": 2","$.web.bridgeVersion"},
            Change{"\"bridgeVersion\": 1","\"bridgeVersion\": 1,\"networkResources\":[]","$.web.networkResources"},
            Change{"\"bridgeVersion\": 1","\"bridgeVersion\": 1,\"storageRoot\":null","$.web.storageRoot"},
            Change{"\"settings.read\"","\"network.request\"","$.capabilities[0]"},
            Change{"\"settings.read\"","\"clipboard.readText\"","$.capabilities[0]"},
            Change{"\"settings.read\":\"Read preferences\",","","$.purposes"},
            Change{"[\"drafts\"]","[]","$.web.storageDirectories"},
            Change{"[\"drafts\"]","[\"drafts\",\"Drafts\"]","$.web.storageDirectories"},
            Change{"[\"drafts\"]","[\"Settings.JSON\"]","$.web.storageDirectories"},
            Change{"\"width\":760","\"width\":420","$.web.window"},
            Change{"\"window\",","\"settings\",","$.integration.home"},
            Change{"\"default\":true","\"default\":\"true\"","$.integration.settings[0].default"},
            Change{"\"default\":16","\"default\":32","$.integration.settings[2].default"},
            Change{"\"Mono\"","\"System\"","$.integration.settings[3].options"},
            Change{"\"count\":\"Show count\"","\"ghost\":\"Show count\"","$.integration.locales.en.settings.ghost"},
            Change{"\"open\":\"Open\"","\"unknown\":\"Open\"","$.integration.locales.en.actions.unknown"},
            Change{"\"hostProtocol\": 1","\"hostProtocol\": 1,\"dataVersion\":0","$.dataVersion"},
            Change{"\"hostProtocol\": 1",R"("hostProtocol":1,"actions":[{"id":"open","title":"Open","input":{},"output":{},"requiresUI":true,"agentCallable":true}])","$.actions[0].agentCallable"}
        })test("offline v3 rejects "+std::string(change.field),[&]{
            Reject(change.field,[&]{localWeb(Replace(offline,change.before,change.after));});
        });
        test("integer does not accept boolean",[&]{ Reject("$.schemaVersion",[&]{ parse(Replace(native,"\"schemaVersion\": 2","\"schemaVersion\": true")); }); });
        test("duplicate escaped root key rejected",[&]{ Reject("$.id",[&]{ parse(Replace(native,"\"id\": \"example.echo\"","\"id\": \"example.echo\",\"\\u0069d\":\"other.echo\"")); },"duplicate_key"); });
        test("duplicate nested key rejected",[&]{ Reject("$.actions[1].input.text.required",[&]{ parse(Replace(native,"\"required\":true","\"required\":true,\"required\":false")); },"duplicate_key"); });
        test("schema 2 missing icon",[&]{ Reject("$.icon",[&]{ parse(Replace(native,"\"icon\": \"icon.png\",","")); }); });
        test("schema 2 missing hoverIcon",[&]{ Reject("$.hoverIcon",[&]{ parse(Replace(native,"\"hoverIcon\": \"icon.png\",","")); }); });
        test("missing open",[&]{ Reject("$.actions",[&]{ parse(Replace(native,"\"id\":\"open\"","\"id\":\"show\"")); },"missing_open"); });
        test("native lowerCamelCase action compatibility",[&]{auto value=Replace(native,"\"actions\": [","\"actions\": [{\"id\":\"reminders.pauseToday\",\"title\":\"Pause\",\"input\":{},\"output\":{},\"requiresUI\":false,\"agentCallable\":false},");auto m=parse(value);Require(m.actions[0].id=="reminders.pauseToday");Reject("$.actions[0].id",[&]{parse(Replace(value,"reminders.pauseToday","reminders.pause/Today"));},"invalid_id");});
        test("open cannot declare input",[&]{ Reject("$.actions[0].input",[&]{ parse(Replace(native,"\"input\":{}","\"input\":{\"text\":{\"description\":\"value\",\"required\":false}}")); }); });
        test("empty actions is not a legacy default",[&]{ Reject("$.actions",[&]{ parse(Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"actions\":[]")); }); });
        test("null optional actions preserves Swift default",[&]{ Require(parse(Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"actions\":null")).actions.size()==1); });
        test("Web requires an HTML entry",[&]{ Reject("$.entry",[&]{ parse(Replace(legacy,"\"native\"","\"web\"")); },"web_html_required"); });
        test("Web headless declaration is invalid",[&]{ Reject("$.actions[1].requiresUI",[&]{ parse(Replace(native,"\"native\"","\"web\"")); },"web_requires_ui"); });
        test("unsupported web configuration",[&]{Reject("$.web",[&]{parse(Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"web\":{}"));},"unsupported_configuration");});
        test("background requires a declared non-UI action",[&]{Reject("$.background.action",[&]{parse(Replace(native,"\"capabilities\": [\"screen.capture\"]","\"capabilities\": [\"window.arrange\"],\"background\":{\"action\":\"open\",\"enabledSetting\":\"hoverEnabled\"}"));},"invalid_background_action");});
        test("settings-driven native background declaration",[&]{auto value=Replace(native,"\"capabilities\": [\"screen.capture\"]","\"capabilities\": [\"window.arrange\"],\"background\":{\"action\":\"listen\",\"enabledSetting\":\"hoverEnabled\"}");value=Replace(value,"\"actions\": [","\"actions\": [{\"id\":\"listen\",\"title\":\"Listen\",\"input\":{},\"output\":{},\"requiresUI\":false,\"agentCallable\":false},");auto m=parse(value);Require(m.background&&m.background->action=="listen"&&m.background->enabledSetting=="hoverEnabled");Reject("$.background.action",[&]{parse(Replace(value,"\"requiresUI\":false,\"agentCallable\":false","\"requiresUI\":false,\"agentCallable\":true"));},"invalid_background_action");});
        test("true close declaration retained",[&]{auto m=parse(Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"preparesClose\":true"));Require(m.preparesClose.value_or(false));});
        test("close declaration must be boolean",[&]{Reject("$.preparesClose",[&]{parse(Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"preparesClose\":\"true\""));});});
        test("false close declaration retained",[&]{ auto m=parse(Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"preparesClose\":false")); Require(m.preparesClose.has_value()&&!*m.preparesClose); });
        for(const auto& path:{"bin/./tool.exe","bin//tool.exe","bin/NuL.txt","bin/CON .exe","bin/COM¹.exe","bin/LPT9.exe","bin/CONIN$.exe","bin/a?.exe"}) test(std::string("unsafe Windows path ")+path,[&]{ Reject("$.entry",[&]{ parse(Replace(native,"bin/tool.exe",path)); },"unsafe_path"); });
        test("relative root rejected",[&]{ Reject("root",[&]{ ReadPluginManifest(native,host,PackageSource::LocalImport,L"relative"); }); });
        test("reparse entry and icons rejected",[&]{
            fs::create_directory(sandbox/L"outside"); fs::copy_file(root/L"bin/tool.exe",sandbox/L"outside/tool.exe"); fs::copy_file(root/L"icon.png",sandbox/L"outside/icon.png");
            zbox::test::CreateDirectoryJunction(root/L"linked",sandbox/L"outside");
            Reject("$.entry",[&]{ parse(Replace(native,"bin/tool.exe","linked/tool.exe")); },"reparse_point");
            Reject("$.icon",[&]{ parse(Replace(native,"\"icon\": \"icon.png\"","\"icon\": \"linked/icon.png\"")); },"reparse_point");
            Reject("root",[&]{ ReadPluginManifest(native,host,PackageSource::LocalImport,root/L"linked"); },"reparse_point");
            Require(RemoveDirectoryW((root/L"linked").c_str())!=0);
        });
        test("icon over 1 MiB rejected",[&]{ fs::copy_file(root/L"icon.png",root/L"large.png"); fs::resize_file(root/L"large.png",1024*1024+1); Reject("$.icon",[&]{ parse(Replace(native,"\"icon\": \"icon.png\"","\"icon\": \"large.png\"")); },"invalid_icon"); });
        test("appearance icon traversal rejected",[&]{ Reject("$.appearanceIcons.clear-sky.icon",[&]{ parse(Replace(native,"\"icon\":\"icon.png\"","\"icon\":\"../icon.png\"")); }); });
        test("action count 64 accepted and 65 rejected",[&]{
            std::string actions="[{\"id\":\"open\",\"title\":\"Open\",\"input\":{},\"output\":{},\"requiresUI\":true,\"agentCallable\":false}";
            for(int index=1;index<=64;++index) {
                actions+=",{\"id\":\"action-"+std::to_string(index)+"\",\"title\":\"Action\",\"input\":{},\"output\":{},\"requiresUI\":false,\"agentCallable\":false}";
                auto json=Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"actions\":"+actions+"]");
                if(index==63) Require(parse(json).actions.size()==64);
                if(index==64) Reject("$.actions",[&]{ parse(json); });
            }
        });
        test("input count 64 accepted and 65 rejected",[&]{
            std::string input="{";
            for(int index=0;index<=64;++index) {
                if(index) input+=",";
                input+="\"key-"+std::to_string(index)+"\":{\"description\":\"Value\",\"required\":false}";
                auto json=Replace(native,"{\"text\":{\"description\":\"输入\",\"required\":true}}",input+"}");
                if(index==63) Require(parse(json).actions[1].input.size()==64);
                if(index==64) Reject("$.actions[1].input",[&]{ parse(json); },"too_many_parameters");
            }
        });
        test("duplicate capabilities rejected",[&]{ Reject("$.capabilities",[&]{ parse(Replace(native,"[\"screen.capture\"]","[\"screen.capture\",\"screen.capture\"]")); }); });
        test("computer snapshot is private to the official computer info app",[&]{
            const auto web=Replace(Read(fixtures/L"../web-manifest/valid.json"),"clipboard.writeText","computer.snapshot");
            Reject("$.capabilities[0]",[&]{parse(web);},"unsupported_capability");
            Reject("$.capabilities[0]",[&]{ReadPluginManifest(Replace(web,"example.web","official.network-assistant"),host,PackageSource::Bundled,root);},"unsupported_capability");
        });
        test("appearance count 8 accepted and 9 rejected",[&]{
            std::string icons="{";
            for(int index=0;index<9;++index) {
                if(index) icons+=",";
                icons+="\"skin-"+std::to_string(index)+"\":{\"icon\":\"icon.png\",\"hoverIcon\":\"icon.png\"}";
                auto json=Replace(legacy,"\"capabilities\": []","\"capabilities\": [],\"appearanceIcons\":"+icons+"}");
                if(index==7) Require(parse(json).appearanceIcons.size()==8);
                if(index==8) Reject("$.appearanceIcons",[&]{ parse(json); },"too_many_appearances");
            }
        });
        test("invalid maximum version cannot bypass range",[&]{ Reject("$.maximumHostVersion",[&]{ parse(Replace(native,"0.2.0","0.2")); }); });
        test("schema 1 still requires package protocol",[&]{ Reject("$.hostProtocol",[&]{ parse(Replace(legacy,"\"hostProtocol\": 1,","")); }); });
        test("blank Unicode name rejected",[&]{ Reject("$.name",[&]{ parse(Replace(native,"原生清单夹具","　")); }); });
        test("native scripts are not admitted",[&]{ fs::copy_file(root/L"bin/tool.exe",root/L"bin/tool.ps1"); Reject("$.entry",[&]{ parse(Replace(native,"bin/tool.exe","bin/tool.ps1")); },"native_exe_required"); });
        test("JSON bounds and strict encoding",[&]{
            Reject("$",[&]{ parse(std::string(65537,' ')); },"manifest_size");
            for(const auto& invalid:{std::string("{} trailing"),std::string("{\"id\":\"\xFF\"}"),std::string("{\"id\":\"\\ud800\"}"),std::string("{/*comment*/}"),std::string("{\"id\":1,}"),std::string(40,'[')+"0"+std::string(40,']')}) {
                try { parse(invalid); throw std::runtime_error("invalid JSON accepted"); } catch(const ManifestError& error) { Require(error.code=="invalid_json"&&error.field.starts_with("$@byte")); }
            }
        });
        const auto manifest=parse(native);
        const PluginInvocation request{1,"request-1",manifest.id,"echo",{{"text","你好"}}};
        test("declared agent invocation",[&]{ ValidatePluginInvocation(manifest,request,true); });
        test("required empty string remains valid",[&]{ auto r=request; r.arguments["text"]=""; ValidatePluginInvocation(manifest,r,true); });
        test("missing required argument",[&]{ auto r=request; r.arguments.clear(); Reject("request.arguments.text",[&]{ ValidatePluginInvocation(manifest,r,false); }); });
        test("unknown argument",[&]{ auto r=request; r.arguments["other"]="x"; Reject("request.arguments.other",[&]{ ValidatePluginInvocation(manifest,r,false); }); });
        test("undeclared action",[&]{ auto r=request; r.action="stop"; Reject("request.action",[&]{ ValidatePluginInvocation(manifest,r,false); }); });
        test("agent denial and human open",[&]{ auto r=request; r.action="open"; r.arguments.clear(); Reject("request.action",[&]{ ValidatePluginInvocation(manifest,r,true); },"not_agent_callable"); ValidatePluginInvocation(manifest,r,false); });
        test("invocation protocol mismatch",[&]{ auto r=request; r.protocolVersion=2; Reject("request.protocolVersion",[&]{ ValidatePluginInvocation(manifest,r,false); }); });
        test("invocation identity mismatch",[&]{ auto r=request; r.pluginID="example.other"; Reject("request.pluginID",[&]{ ValidatePluginInvocation(manifest,r,false); }); });
        test("request ID UTF-8 byte boundary",[&]{ auto r=request; r.requestID=std::string(128,'x'); ValidatePluginInvocation(manifest,r,false); r.requestID+='x'; Reject("request.requestID",[&]{ ValidatePluginInvocation(manifest,r,false); }); r.requestID=""; Reject("request.requestID",[&]{ ValidatePluginInvocation(manifest,r,false); }); });
        test("fixture payload remains untouched",[&]{ Require(Read(root/L"bin/tool.exe")=="non-executable fixture; never launched"); });
    } catch(const std::exception& error) { std::cerr<<"fixture setup failed: "<<error.what()<<'\n'; return 2; }
    std::cout<<passed<<" passed, "<<failed<<" failed\n"; return failed?1:0;
}
