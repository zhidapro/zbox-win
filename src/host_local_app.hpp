#pragma once
#include "plugin_manifest.hpp"
#include <algorithm>

// UI-only helpers shared by the preflight page, installed app list and settings.
// Always inspect the admitted manifest. Never infer permissions from page content.
namespace zbox::localApp {
enum Command {
    Back=35000, Choose, Continue, Skip, Open, Settings, Toggle, Uninstall, Permissions,
    Update, Restore, Versions, Reveal, Clear, Export, Grant=35100, Field=35200, Save=35300
};
inline bool Offline(const PluginManifest& app){return app.schemaVersion==3 && app.runtime=="web";}
inline bool Imported(const std::string& id){return !id.starts_with("official.")&&!id.starts_with("dev.");}
inline const PluginManifest::WebLocale& Locale(const PluginManifest& app,bool english){
    static const PluginManifest::WebLocale none;
    auto found=app.locales.find(english?"en":"zh-CN");
    return found==app.locales.end()?none:found->second;
}
inline std::string Name(const PluginManifest& app,bool english){
    const auto& name=Locale(app,english).name;
    return name.empty()?app.name:name;
}
inline std::string Summary(const PluginManifest& app,bool english){
    const auto& summary=Locale(app,english).summary;
    return summary.empty()?app.summary.value_or(""):summary;
}
// The same package remains discoverable after the host language changes.
inline std::string SearchTerms(const PluginManifest& app){
    std::string terms=app.id+"\n"+app.name+"\n"+app.summary.value_or("")+"\n"+app.publisher+"\n本地导入\nLocal import";
    for(bool en:{false,true}){
        const auto& locale=Locale(app,en);
        terms+="\n"+locale.name+"\n"+locale.summary;
    }
    return terms;
}
inline std::string ActionTitle(const PluginManifest& app,const PluginAction& action,bool english){
    const auto& titles=Locale(app,english).actions;
    if(auto it=titles.find(action.id);it!=titles.end())return it->second;
    return english&&action.id=="open"&&action.title=="打开"?"Open":action.title;
}
inline std::string Purpose(const PluginManifest& app,const std::string& key,bool english){
    const auto& translated=Locale(app,english).purposes;
    if(auto entry=translated.find(key);entry!=translated.end())return entry->second;
    if(auto entry=app.purposes.find(key);entry!=app.purposes.end())return entry->second;
    return {};
}
inline std::string StoredValue(const PluginManifest::WebSetting& field,const std::map<std::string,std::string>& settings){
    auto item=settings.find("web."+field.key);
    return item!=settings.end()&&field.Accepts(item->second)?item->second:field.defaultValue;
}
inline bool Contains(const std::vector<std::string>& list,const std::string& key){
    return std::find(list.begin(),list.end(),key)!=list.end();
}
inline std::string Grants(const PluginManifest& app,const std::vector<std::string>& allowed){
    std::string result;
    for(const auto& key:app.capabilities)if(Contains(allowed,key)){
        if(!result.empty())result+=',';
        result+=key;
    }
    return result;
}
struct Changes {std::vector<std::string> added,kept,removed;};
inline Changes CompareLists(const std::vector<std::string>& old,const std::vector<std::string>& next){
    Changes changes;
    for(const auto& key:next)
        (Contains(old,key)?changes.kept:changes.added).push_back(key);
    for(const auto& key:old)
        if(!Contains(next,key))changes.removed.push_back(key);
    return changes;
}
inline Changes Compare(const PluginManifest& old,const PluginManifest& next){
    return CompareLists(old.capabilities,next.capabilities);
}
inline Changes CompareFolders(const PluginManifest& old,const PluginManifest& next){
    static const std::vector<std::string> none;
    return CompareLists(old.web?old.web->storageDirectories:none,next.web?next.web->storageDirectories:none);
}
}
