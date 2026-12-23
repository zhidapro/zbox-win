#include "host_local_app.hpp"
#include "web_offline.hpp"
#include <iostream>
#include <stdexcept>

using namespace zbox;

static void Expect(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
}
int main(){
    PluginManifest app;
    app.id="example.local";
    app.runtime="web";
    app.schemaVersion=3;
    app.name="草稿";
    app.summary="本地编辑";
    app.purposes={{"storage.writeText","保存草稿"}};
    app.capabilities={"settings.read","storage.writeText"};
    app.web.emplace();
    app.web->bridgeVersion=1;
    auto& en=app.locales["en"];
    en.name="Drafts";
    en.purposes["storage.writeText"]="Save drafts";
    using namespace localApp;
    Expect(Offline(app)&&Name(app,true)=="Drafts"&&Name(app,false)=="草稿","localized app title");
    Expect(Summary(app,true)=="本地编辑","fallback when a translation is absent");
    en.summary="Take notes offline";
    en.actions["open"]="Write";
    app.locales["zh-CN"].name="离线编辑器";
    app.publisher="Example Studio";
    auto terms=SearchTerms(app);
    for(const auto* word:{"example.local","草稿","离线编辑器","Drafts","本地编辑","Take notes offline","Example Studio","本地导入","Local import"})
        Expect(terms.find(word)!=std::string::npos,"local app search terms");
    Expect(Imported(app.id)&&!Imported("official.json")&&!Imported("dev.preview"),"publisher badges");
    PluginAction open{"open","编辑"};
    Expect(ActionTitle(app,open,true)=="Write"&&ActionTitle(app,open,false)=="编辑","localized action title");
    Expect(Purpose(app,"storage.writeText",true)=="Save drafts","localized purpose");
    Expect(Purpose(app,"storage.writeText",false)=="保存草稿","default purpose");
    auto next=app;
    next.capabilities={"settings.read","clipboard.writeText"};
    auto diff=Compare(app,next);
    Expect(diff.added==std::vector<std::string>{"clipboard.writeText"},"added permission");
    Expect(diff.kept==std::vector<std::string>{"settings.read"},"retained permission");
    Expect(diff.removed==std::vector<std::string>{"storage.writeText"},"removed permission");
    app.web->storageDirectories={"drafts","notes"};
    next.web->storageDirectories={"notes","documents"};
    auto folders=CompareFolders(app,next);
    Expect(folders.added==std::vector<std::string>{"documents"}&&folders.kept==std::vector<std::string>{"notes"}&&
        folders.removed==std::vector<std::string>{"drafts"},"preview must explain changed storage access");
    offline::Policy policy;
    auto update=Grants(next,app.capabilities);
    Expect(update=="settings.read","host must never grant new or removed permissions");
    policy.Refresh(next,{{"localWebGrants",update}},{"settings.read"});
    Expect(policy.Active()&&policy.Allows("settings.read")&&!policy.Allows("clipboard.writeText"),"runtime permissions");
    policy.Refresh(next,{{"localWebGrants",update}},{});
    Expect(!policy.Active()&&policy.Grants().empty(),"stale host context cannot override revoked grants");
    policy.Refresh(next,{{"localWebGrants",Grants(next,{})}},{});
    Expect(policy.Active()&&policy.Grants().empty(),"revoked all permissions");
    policy.Refresh(next,{},{});
    Expect(!policy.Active(),"missing host context");
    app.schemaVersion=2;
    Expect(!Offline(app),"legacy install route");
    std::cout<<"local Web host checks passed\n";
}
