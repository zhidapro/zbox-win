#pragma once
#include "web_offline.hpp"

inline void CheckOfflinePolicy(){
    using namespace zbox;
    auto check=[](bool ok){if(!ok)throw std::runtime_error("offline policy regression");};
    auto reject=[&](auto operation,const char* code){
        try{operation();}catch(const std::exception& e){check(e.what()==std::string(code));return;}
        throw std::runtime_error("unsafe offline request was allowed");
    };
    PluginManifest app;
    app.id="com.example.drafts";app.runtime="web";app.schemaVersion=3;
    app.web.emplace();app.web->bridgeVersion=1;
    app.capabilities={"settings.open","settings.read","storage.readText","storage.writeText","clipboard.writeText","file.export"};
    std::set<std::string> installed(app.capabilities.begin(),app.capabilities.end());
    offline::Policy session;
    check(!session.Refresh(app,{},installed)&&!session.Active());
    reject([&]{session.Authorize("settings.read",true,1);},"permission_revoked");
    auto refresh=[&](std::string grants){return session.Refresh(app,{{"localWebGrants",grants}},installed);};
    check(refresh("")&&session.Active()&&session.Grants().empty());
    session.Authorize("lifecycle.ready",false,1);
    session.Authorize("capabilities.get",false,1);
    reject([&]{session.Authorize("storage.readText",true,10);},"permission_denied");
    check(refresh("clipboard.writeText,storage.readText,settings.open,file.export"));
    check(!refresh("file.export,settings.open,clipboard.writeText,storage.readText"));
    session.Authorize("storage.readText",false,100);
    reject([&]{session.Authorize("storage.writeText",true,100);},"permission_denied");
    for(auto method:{"network.fetch","network.request","clipboard.readText","archive.list","file.choose","file.write",
                     "transfer.chunk","settings.write","news.fetch","links.open","window.close"})
        reject([&]{session.Authorize(method,true,100);},"unsupported_capability");
    reject([&]{session.Authorize("settings.open",true,100);},"permission_denied");
    session.Activate(true,100);
    session.Authorize("clipboard.writeText",true,1100);
    reject([&]{session.Authorize("settings.open",true,1101);},"permission_denied");
    session.Activate(true,1200);
    reject([&]{session.Authorize("settings.open",true,2201);},"permission_denied");
    session.Activate(true,2300);
    reject([&]{session.Authorize("clipboard.writeText",false,2301);},"permission_denied");
    session.Activate(true,2400);session.Blur();
    reject([&]{session.Authorize("clipboard.writeText",true,2401);},"permission_denied");
    session.Activate(true,2500);
    session.Authorize("transfer.begin",true,2500);
    session.Authorize("transfer.append",true,3500);
    session.Authorize("file.save",true,7500);
    session.Activate(true,8000);
    reject([&]{session.Authorize("file.save",true,13001);},"permission_denied");
    session.Activate(true,14000);
    check(refresh("settings.open"));
    reject([&]{session.Authorize("settings.open",true,14001);},"permission_denied");
    reject([&]{session.Authorize("transfer.append",true,14001);},"permission_denied");
    check(refresh("settings.open,clipboard.readText")&&!session.Active()&&session.Grants().empty());
    session.Authorize("lifecycle.setDirty",false,15000);
    check(refresh("storage.readText")&&session.Active());
    for(int i=0;i<160;++i)session.Authorize("storage.readText",false,16000);
    reject([&]{session.Authorize("storage.readText",false,16999);},"busy");
    session.Authorize("storage.readText",false,17000);
    check(!session.Refresh(app,{{"localWebGrants","storage.readText"}},installed));
    check(refresh("storage.readText,storage.readText")&&!session.Active());
    installed.erase("file.export");
    check(!refresh("file.export")&&!session.Active());
    app.id="official.json";check(!refresh("storage.readText")&&!session.Active());
    const std::wstring entry=L"https://zbox.localhost/pages/index%23main.html";
    for(auto suffix:{L"",L"#section",L"?draft=1#section",L"#/edit?item=2"})
        check(offline::IsEntrySource(entry+suffix,entry));
    for(auto source:{entry+L".js#section",entry+L"/other#section",std::wstring(L"https://zbox.localhost.invalid/pages/index%23main.html"),
                     std::wstring(L"https://zbox.localhost/other.html?next=")+entry})
        check(!offline::IsEntrySource(source,entry));
    auto encoded=offline::EncodePath("资源/hello world%1.mjs");
    check(offline::DecodePath(encoded+"?v=2#part")=="资源/hello world%1.mjs");
    offline::ResourceIndex index;
    const std::string decomposed="scripts/cafe\u0301.js",composed="scripts/caf\u00e9.js";
    index.Add(decomposed,42);
    const auto& script=index.Get(offline::DecodePath("scripts/caf%C3%A9.js?v=2"));
    check(script.name==decomposed&&script.length==42);
    reject([&]{index.Add(composed,17);},"package_changed");
    reject([&]{index.Get("Scripts/caf\u00e9.js");},"invalid_path");
    reject([&]{index.Get("scripts/cafe.js");},"invalid_path");
    index.Add("caf\u00e9/style.css",27);
    check(index.Get("cafe\u0301/style.css").name=="caf\u00e9/style.css");
    for(auto invalid:{"%","%FF%","a%2Fb.css","a%5cb.css","a%00b","%zz"})
        reject([&]{offline::DecodePath(invalid);},"invalid_path");
}
