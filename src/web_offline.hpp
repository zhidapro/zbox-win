#pragma once
#include "plugin_manifest.hpp"
#include <windows.h>
#include <algorithm>
#include <set>

namespace zbox::offline {
// The control pipe is the only source of grants. A page can ask for a subset
// of them, but it cannot grant one by changing the method or message type.
class Policy {
    struct Budget {
        uint64_t start=0;
        unsigned count=0;
        bool Take(uint64_t now,unsigned maximum) {
            if(now-start>=1000){start=now;count=0;}
            return count++<maximum;
        }
    } requests,chunks;
    std::optional<uint64_t> gesture;
    std::set<std::string> grants;
    bool active=false;
public:
    void Blur(){gesture.reset();}
    bool Active() const{return active;}
    bool Allows(const std::string& name) const{return active&&grants.contains(name);}
    const std::set<std::string>& Grants() const{return grants;}
    bool Refresh(const PluginManifest& app,const std::map<std::string,std::string>& context,
                 const std::set<std::string>& installed){
        auto source=context.find("localWebGrants");
        bool valid=source!=context.end()&&app.schemaVersion==3&&app.runtime=="web"&&
            app.web&&app.web->bridgeVersion==1&&!app.id.starts_with("official.")&&!app.id.starts_with("dev.");
        std::set<std::string> next;
        if(valid&&!source->second.empty()){
            std::string_view list=source->second;
            for(;;){
                const auto end=list.find(',');
                std::string name(list.substr(0,end));
                if(!installed.contains(name)||std::find(app.capabilities.begin(),app.capabilities.end(),name)==app.capabilities.end()||
                   !next.insert(name).second){valid=false;break;}
                if(end==list.npos)break;
                list.remove_prefix(end+1);
            }
        }
        if(!valid)next.clear();
        if(next==grants&&valid==active)return false;
        grants=std::move(next);active=valid;Blur();return true;
    }
    void Activate(bool foreground,uint64_t now){if(active&&foreground)gesture=now;}
    // All windows share a monotonic clock (GetTickCount64). Each activation
    // authorizes at most one foreground operation, even for direct IPC calls.
    void Authorize(const std::string& method,bool foreground,uint64_t now){
        if(method=="lifecycle.setDirty")return;
        if(!active)throw std::runtime_error("permission_revoked");
        std::string required;
        if(method=="transfer.begin"||method=="transfer.append"||method=="transfer.discard"||method=="file.save")
            required="file.export";
        else if(method=="settings.read"||method=="settings.open"||method=="storage.readText"||
                method=="storage.writeText"||method=="clipboard.writeText")required=method;
        else if(method!="capabilities.get"&&method!="lifecycle.ready"&&method!="action.result")
            throw std::runtime_error("unsupported_capability");
        if(!required.empty()&&!Allows(required))throw std::runtime_error("permission_denied");
        if(method=="clipboard.writeText"||method=="settings.open"||method=="file.save"){
            auto previous=gesture;Blur();
            if(!foreground||!previous||now<*previous||now-*previous>(method=="file.save"?5000:1000))
                throw std::runtime_error("permission_denied");
        }
        if(!(method=="transfer.append"?chunks.Take(now,1024):requests.Take(now,160)))throw std::runtime_error("busy");
    }
};

// A hash route or history.replaceState can change the URL of the existing
// document without a navigation. The full origin and entry path stay pinned.
inline bool IsEntrySource(std::wstring_view source,std::wstring_view entry){
    return !entry.empty()&&source.substr(0,source.find_first_of(L"?#"))==entry;
}

// Mac archives can store a decomposed filename while HTML refers to its
// composed spelling. Normalize only the lookup key, never the path on disk.
class ResourceIndex {
public:
    struct Resource {std::string name;size_t length;};
private:
    std::map<std::wstring,Resource> entries;
    static std::wstring Key(const std::string& name){
        const auto path=ValidatePluginRelativePath(name,"resource");
        const auto& text=path.native();
        if(std::all_of(text.begin(),text.end(),[](wchar_t c){return c<128;}))return text;
        const auto size=static_cast<int>(text.size());
        const int capacity=NormalizeString(NormalizationC,text.data(),size,nullptr,0);
        if(capacity<=0)throw std::runtime_error("invalid_path");
        std::wstring key(capacity,L'\0');
        const int count=NormalizeString(NormalizationC,text.data(),size,key.data(),capacity);
        if(count<=0)throw std::runtime_error("invalid_path");
        key.resize(count);
        return key;
    }
public:
    void Add(const std::string& name,size_t length){
        if(!entries.emplace(Key(name),Resource{name,length}).second)
            throw std::runtime_error("package_changed");
    }
    const Resource& Get(const std::string& name)const{
        auto it=entries.find(Key(name));
        if(it==entries.end())throw std::runtime_error("invalid_path");
        return it->second;
    }
};

inline std::string EncodePath(std::string_view path){
    constexpr char hex[]="0123456789ABCDEF";
    std::string out;
    for(unsigned char c:path){
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||std::string_view("/-_.~").find(c)!=path.npos)
            out+=static_cast<char>(c);
        else{out+='%';out+=hex[c>>4];out+=hex[c&15];}
    }
    return out;
}
// Decode exactly once. ValidatePluginRelativePath checks the resulting Windows
// components before the caller looks up the exact, case-sensitive inventory key.
inline std::string DecodePath(std::string_view url){
    auto nibble=[](char c){
        if(c>='0'&&c<='9')return c-'0';
        if(c>='A'&&c<='F')return c-'A'+10;
        if(c>='a'&&c<='f')return c-'a'+10;
        throw std::runtime_error("invalid_path");
    };
    std::string out;
    url=url.substr(0,url.find_first_of("?#"));
    if(url.size()>3072)throw std::runtime_error("invalid_path");
    for(size_t i=0;i<url.size();++i){
        if(url[i]!='%'){out+=url[i];continue;}
        if(i+2>=url.size())throw std::runtime_error("invalid_path");
        auto c=static_cast<char>((nibble(url[i+1])<<4)|nibble(url[i+2]));
        if(!c||c=='/'||c=='\\')throw std::runtime_error("invalid_path");
        out+=c;i+=2;
    }
    return out;
}
}
