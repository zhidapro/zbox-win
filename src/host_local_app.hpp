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
inline Changes Compare(const PluginManifest& old,const PluginManifest& next){
    Changes changes;
    for(const auto& key:next.capabilities)
        (Contains(old.capabilities,key)?changes.kept:changes.added).push_back(key);
    for(const auto& key:old.capabilities)
        if(!Contains(next.capabilities,key))changes.removed.push_back(key);
    return changes;
}
}
