#include "io_path.hpp"
#include "plugin_manifest.hpp"
#include "yyjson.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <memory>
#include <set>
#include <regex>

namespace zbox {
bool AllowsWebURL(const PluginManifest::Web& options,const std::string& url){
    if(url.size()>2048||!std::regex_match(url,std::regex(R"(https://([A-Za-z0-9-]+\.)+[A-Za-z0-9-]+(:443)?/[^\s?#@\\{}]*)")))return false;
    for(const auto& resource:options.networkResources){auto at=resource.find("{year}");if(at==std::string::npos){if(resource==url)return true;continue;}auto prefix=resource.substr(0,at),suffix=resource.substr(at+6);if(url.size()==prefix.size()+4+suffix.size()&&url.starts_with(prefix)&&url.ends_with(suffix)&&url.substr(at,4).find_first_not_of("0123456789")==std::string::npos)return true;}return false;
}
ManifestError::ManifestError(std::string reason, std::string location)
    : std::runtime_error(reason+": "+location), code(std::move(reason)), field(std::move(location)) {}
namespace {
using Value=yyjson_val;
[[noreturn]] void Fail(const char* code, const std::string& field) { throw ManifestError(code,field); }
std::string Text(Value* value, const std::string& field) {
    if(!yyjson_is_str(value)) Fail("expected_string",field);
    return {yyjson_get_str(value),yyjson_get_len(value)};
}
std::wstring Wide(std::string_view text, const std::string& field) {
    if(text.size()>65536) Fail("text_too_large",field);
    if(text.empty()) return {};
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(!count) Fail("invalid_utf8",field);
    std::wstring result(count,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),count);
    return result;
}
void Label(const std::string& text, size_t maximum, const std::string& field) {
    auto wide=Wide(text,field); bool visible=false;
    if(wide.empty()||wide.size()>maximum) Fail("invalid_text",field);
    for(auto c:wide) {
        if(c==0) Fail("invalid_text",field);
        WORD type{}; GetStringTypeW(CT_CTYPE1,&c,1,&type);
        if(!(type&C1_SPACE)) visible=true;
    }
    if(!visible) Fail("invalid_text",field);
}
bool ValidID(const std::string& id) {
    if(id.empty()||id.size()>100||id[0]<'a'||id[0]>'z') return false;
    bool separator=false;
    for(char c:id) {
        if(c=='.'||c=='-') { if(separator) return false; separator=true; }
        else { if(!((c>='a'&&c<='z')||(c>='0'&&c<='9'))) return false; separator=false; }
    }
    return !separator;
}
void ID(const std::string& text, const std::string& field) { if(!ValidID(text)) Fail("invalid_id",field); }
std::array<int64_t,3> Version(const std::string& text, const std::string& field) {
    std::array<int64_t,3> result{}; size_t start=0;
    if(text.size()>=32) Fail("invalid_version",field);
    for(size_t i=0;i<3;++i) {
        auto end=text.find('.',start); if(end==std::string::npos) end=text.size();
        if(start==end||(end-start>1&&text[start]=='0')||(i<2&&end==text.size())||(i==2&&end!=text.size())) Fail("invalid_version",field);
        for(size_t j=start;j<end;++j) if(text[j]<'0'||text[j]>'9') Fail("invalid_version",field);
        auto parsed=std::from_chars(text.data()+start,text.data()+end,result[i]);
        if(parsed.ec!=std::errc{}||parsed.ptr!=text.data()+end) Fail("invalid_version",field);
        start=end+1;
    }
    return result;
}
Value* Optional(Value* object, const char* key) {
    auto value=yyjson_obj_get(object,key); return yyjson_is_null(value)?nullptr:value;
}
bool Boolean(Value* value, const std::string& field) {
    if(!yyjson_is_bool(value)) Fail("expected_boolean",field);
    return yyjson_get_bool(value);
}
int Integer(Value* value, const std::string& field) {
    if(!yyjson_is_uint(value)||yyjson_get_uint(value)>INT_MAX) Fail("expected_integer",field);
    return static_cast<int>(yyjson_get_uint(value));
}
void Object(Value* value, const std::string& field) { if(!yyjson_is_obj(value)) Fail("expected_object",field); }
void Fields(Value* value, const std::string& field, std::initializer_list<std::string_view> allowed) {
    Object(value,field); size_t i,count; Value *key,*child;
    yyjson_obj_foreach(value,i,count,key,child) {
        auto name=Text(key,field);
        if(std::find(allowed.begin(),allowed.end(),name)==allowed.end()) Fail("unsupported_field",field+"."+name);
    }
}
// Reject duplicate keys even in nested objects; never silently take first/last.
void UniqueKeys(Value* value, const std::string& field) {
    size_t i,count; Value *key,*child;
    if(yyjson_is_obj(value)) {
        std::set<std::string> seen;
        yyjson_obj_foreach(value,i,count,key,child) {
            auto name=Text(key,field); auto path=field+"."+name;
            if(!seen.insert(name).second) Fail("duplicate_key",path);
            UniqueKeys(child,path);
        }
    } else if(yyjson_is_arr(value)) {
        yyjson_arr_foreach(value,i,count,child) UniqueKeys(child,field+"["+std::to_string(i)+"]");
    }
}
std::optional<std::string> OptionalText(Value* object, const char* key) {
    auto value=Optional(object,key); if(!value) return {};
    return Text(value,std::string("$.")+key);
}
std::vector<std::string> Strings(Value* value, const std::string& field) {
    if(!yyjson_is_arr(value)||yyjson_arr_size(value)>64) Fail("invalid_array",field);
    std::vector<std::string> result; size_t i,count; Value* child;
    yyjson_arr_foreach(value,i,count,child) {
        auto text=Text(child,field+"["+std::to_string(i)+"]");
        if(text.empty()||text.size()>100||std::find(result.begin(),result.end(),text)!=result.end()) Fail("invalid_array",field);
        result.push_back(std::move(text));
    }
    return result;
}
std::filesystem::path SafePath(const std::string& text, const std::string& field) {
    if(text.empty()||text.size()>1024) Fail("unsafe_path",field);
    auto wide=Wide(text,field);
    for(auto c:wide) if(c<32||(c>=127&&c<=159)||std::wstring_view(L"\\:<>\"|?*").find(c)!=std::wstring_view::npos) Fail("unsafe_path",field);
    size_t start=0;
    while(start<=wide.size()) {
        auto end=wide.find(L'/',start); if(end==std::wstring::npos) end=wide.size();
        auto part=wide.substr(start,end-start);
        if(part.empty()||part==L"."||part==L".."||part.back()==L' '||part.back()==L'.') Fail("unsafe_path",field);
        auto base=part.substr(0,part.find(L'.'));
        while(!base.empty()&&(base.back()==L' '||base.back()==L'.')) base.pop_back();
        for(auto& c:base) if(c>=L'a'&&c<=L'z') c-=L'a'-L'A';
        if(base==L"CON"||base==L"PRN"||base==L"AUX"||base==L"NUL"||base==L"CONIN$"||base==L"CONOUT$"||base==L"CLOCK$"||
           (base.size()==4&&(base.starts_with(L"COM")||base.starts_with(L"LPT"))&&std::wstring_view(L"123456789¹²³").find(base[3])!=std::wstring_view::npos)) Fail("unsafe_path",field);
        if(end==wide.size()) break;
        start=end+1;
    }
    return std::filesystem::path(wide);
}
void PlainPath(const std::filesystem::path& path, const std::string& field, bool directory) {
    auto attributes=GetFileAttributesW(IoPath(path).c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES) Fail("missing_file",field);
    if(attributes&FILE_ATTRIBUTE_REPARSE_POINT) Fail("reparse_point",field);
    if(bool(attributes&FILE_ATTRIBUTE_DIRECTORY)!=directory||(attributes&FILE_ATTRIBUTE_DEVICE)) Fail("wrong_file_type",field);
}
std::filesystem::path File(const std::filesystem::path& root, const std::string& text, const std::string& field) {
    auto relative=SafePath(text,field); auto current=root;
    for(auto iterator=relative.begin();iterator!=relative.end();) {
        current/=*iterator; ++iterator; PlainPath(current,field,iterator!=relative.end());
    }
    return current;
}
void Icon(const std::filesystem::path& root, const std::string& text, const std::string& field) {
    auto path=File(root,text,field); auto extension=path.extension().wstring();
    for(auto& c:extension) if(c>=L'A'&&c<=L'Z') c+=L'a'-L'A';
    std::error_code error; auto bytes=std::filesystem::file_size(IoPath(path),error);
    if(extension!=L".png"||error||bytes>1024*1024) Fail("invalid_icon",field);
}
std::vector<PluginAction> Actions(Value* value, const std::string& runtime) {
    if(!value) return {{"open","打开",{},{},true,false}};
    if(!yyjson_is_arr(value)||yyjson_arr_size(value)==0||yyjson_arr_size(value)>64) Fail("invalid_actions","$.actions");
    const std::set<std::string> reserved={"context","configure","stop","prepareClose","inspect","action.invoke","action.result","ready","error","windows.list","windows.focus","settings.patch","settings.error","usage.performed"};
    std::vector<PluginAction> result; std::set<std::string> ids; size_t i,count; Value* action;
    yyjson_arr_foreach(value,i,count,action) {
        auto field="$.actions["+std::to_string(i)+"]";
        Fields(action,field,{"id","title","input","output","requiresUI","agentCallable"});
        PluginAction a; a.id=Text(yyjson_obj_get(action,"id"),field+".id");
        // Existing cross-platform action names include lowerCamelCase (pauseToday).
        // Plugin IDs and parameter names keep their original lowercase constraints.
        auto actionSyntax=a.id;for(size_t letter=1;letter<actionSyntax.size();++letter)if(actionSyntax[letter]>='A'&&actionSyntax[letter]<='Z')actionSyntax[letter]+=char('a'-'A');ID(actionSyntax,field+".id");
        if(reserved.contains(a.id)||a.id.starts_with("web.")||!ids.insert(a.id).second) Fail("invalid_action",field+".id");
        a.title=Text(yyjson_obj_get(action,"title"),field+".title"); Label(a.title,100,field+".title");
        a.requiresUI=Boolean(yyjson_obj_get(action,"requiresUI"),field+".requiresUI");
        a.agentCallable=Boolean(yyjson_obj_get(action,"agentCallable"),field+".agentCallable");
        if(runtime=="web"&&!a.requiresUI) Fail("web_requires_ui",field+".requiresUI");
        auto input=yyjson_obj_get(action,"input"), output=yyjson_obj_get(action,"output");
        Object(input,field+".input"); Object(output,field+".output");
        if(yyjson_obj_size(input)>64) Fail("too_many_parameters",field+".input");
        size_t j,n; Value *key,*child;
        yyjson_obj_foreach(input,j,n,key,child) {
            auto name=Text(key,field+".input"), parameter=field+".input."+name; ID(name,parameter);
            Fields(child,parameter,{"description","required"});
            a.input.emplace(name,PluginParameter{Text(yyjson_obj_get(child,"description"),parameter+".description"),Boolean(yyjson_obj_get(child,"required"),parameter+".required")});
        }
        yyjson_obj_foreach(output,j,n,key,child) {
            auto name=Text(key,field+".output"), parameter=field+".output."+name;auto syntax=name;for(size_t letter=1;letter<syntax.size();++letter)if(syntax[letter]>='A'&&syntax[letter]<='Z')syntax[letter]+=char('a'-'A');ID(syntax,parameter);
            a.output.emplace(name,Text(child,parameter));
        }
        if(a.id=="open"&&!a.input.empty()) Fail("open_has_parameters",field+".input");
        result.push_back(std::move(a));
    }
    if(!ids.contains("open")) Fail("missing_open","$.actions");
    return result;
}
}

std::filesystem::path ValidatePluginRelativePath(const std::string& text, const std::string& field) {
    return SafePath(text,field);
}

int ComparePluginVersions(const std::string& left,const std::string& right) {
    auto a=Version(left,"version"),b=Version(right,"version"); return a<b?-1:(a>b?1:0);
}
PluginManifest ReadPluginManifest(std::string_view json, const HostCompatibility& host,
    PackageSource source, const std::filesystem::path& root) {
    if(json.empty()||json.size()>65536) Fail("manifest_size","$");
    yyjson_read_err error{};
    std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> document(
        yyjson_read_opts(const_cast<char*>(json.data()),json.size(),0,nullptr,&error),yyjson_doc_free);
    if(!document) Fail("invalid_json","$@byte"+std::to_string(error.pos));
    auto object=yyjson_doc_get_root(document.get()); UniqueKeys(object,"$");
    Fields(object,"$",{"schemaVersion","id","name","version","hostProtocol","minimumHostVersion","maximumHostVersion","platforms","runtime","entry","capabilities","summary","icon","hoverIcon","appearanceIcons","actions","preparesClose","web","background"});
    PluginManifest m;
    m.schemaVersion=Integer(yyjson_obj_get(object,"schemaVersion"),"$.schemaVersion");
    if(m.schemaVersion!=1&&m.schemaVersion!=2) Fail("unsupported_schema","$.schemaVersion");
    m.id=Text(yyjson_obj_get(object,"id"),"$.id"); ID(m.id,"$.id");
    if(m.id.find('.')==std::string::npos||(source==PackageSource::LocalImport&&(m.id.starts_with("official.")||m.id.starts_with("dev.")))) Fail("reserved_or_unqualified_id","$.id");
    m.name=Text(yyjson_obj_get(object,"name"),"$.name"); Label(m.name,80,"$.name");
    m.version=Text(yyjson_obj_get(object,"version"),"$.version"); Version(m.version,"$.version");
    m.hostProtocol=Integer(yyjson_obj_get(object,"hostProtocol"),"$.hostProtocol");
    if(host.protocol!=1||m.hostProtocol!=host.protocol) Fail("incompatible_protocol","$.hostProtocol");
    auto current=Version(host.version,"host.version");
    m.minimumHostVersion=OptionalText(object,"minimumHostVersion"); m.maximumHostVersion=OptionalText(object,"maximumHostVersion");
    std::optional<std::array<int64_t,3>> minimum,maximum;
    if(m.minimumHostVersion) minimum=Version(*m.minimumHostVersion,"$.minimumHostVersion");
    if(m.maximumHostVersion) maximum=Version(*m.maximumHostVersion,"$.maximumHostVersion");
    if(minimum&&maximum&&*minimum>*maximum) Fail("inverted_range","$.maximumHostVersion");
    if(minimum&&current<*minimum) Fail("host_too_old","$.minimumHostVersion");
    if(maximum&&current>*maximum) Fail("host_too_new","$.maximumHostVersion");
    m.platforms=Strings(yyjson_obj_get(object,"platforms"),"$.platforms");
    if(host.platform!="windows-x86_64") Fail("unsupported_host_platform","host.platform");
    if(std::find(m.platforms.begin(),m.platforms.end(),host.platform)==m.platforms.end()) Fail("incompatible_platform","$.platforms");
    m.runtime=Text(yyjson_obj_get(object,"runtime"),"$.runtime");
    if(m.runtime!="native"&&m.runtime!="web") Fail("unsupported_runtime","$.runtime");
    m.actions=Actions(Optional(object,"actions"),m.runtime);
    if(auto web=Optional(object,"web")) {
        if(m.runtime!="web")Fail("unsupported_configuration","$.web");
        Fields(web,"$.web",{"storageDirectories","storageRoot","networkResources","window","requestEndpoints","userConfiguredModels"});PluginManifest::Web options;
        if(auto models=Optional(web,"userConfiguredModels"))options.userConfiguredModels=Boolean(models,"$.web.userConfiguredModels");
        if(auto endpoints=Optional(web,"requestEndpoints")){
            if(!yyjson_is_arr(endpoints)||yyjson_arr_size(endpoints)>32)Fail("invalid_endpoints","$.web.requestEndpoints");std::set<std::string> ids;size_t i,n;Value* v;
            yyjson_arr_foreach(endpoints,i,n,v){Fields(v,"endpoint",{"id","url","method","headers","queryKeys","responseLimit","sessionCookies"});PluginManifest::Web::RequestEndpoint e;
                e.id=Text(yyjson_obj_get(v,"id"),"endpoint.id");ID(e.id,"endpoint.id");if(e.id.starts_with("custom-")||!ids.insert(e.id).second)Fail("invalid_endpoint_id","endpoint.id");
                e.url=Text(yyjson_obj_get(v,"url"),"endpoint.url");PluginManifest::Web check;check.networkResources={e.url};if(!AllowsWebURL(check,e.url))Fail("invalid_endpoint_url","endpoint.url");
                e.method=Text(yyjson_obj_get(v,"method"),"endpoint.method");if(e.method!="GET"&&e.method!="POST")Fail("invalid_method","endpoint.method");
                if(auto keys=Optional(v,"queryKeys")){e.queryKeys=Strings(keys,"endpoint.queryKeys");if(e.queryKeys.size()>32)Fail("invalid_query","endpoint.queryKeys");for(auto& key:e.queryKeys)if(key.empty()||key.size()>64||key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.")!=key.npos)Fail("invalid_query","endpoint.queryKeys");}
                if(auto size=Optional(v,"responseLimit")){auto number=Integer(size,"endpoint.responseLimit");if(number<1||number>1048576)Fail("invalid_response_limit","endpoint.responseLimit");e.responseLimit=number;}
                if(auto cookies=Optional(v,"sessionCookies"))e.sessionCookies=Boolean(cookies,"endpoint.sessionCookies");
                if(auto headers=Optional(v,"headers")){Object(headers,"endpoint.headers");if(yyjson_obj_size(headers)>8)Fail("invalid_headers","endpoint.headers");size_t j,count;Value *key,*value;yyjson_obj_foreach(headers,j,count,key,value){auto name=Text(key,"header.name"),text=Text(value,"header.value");if(name!="Content-Type"&&name!="Accept"&&name!="User-Agent"&&name!="Referer"&&name!="Origin")Fail("invalid_header","header.name");if(text.size()>2048||std::any_of(text.begin(),text.end(),[](unsigned char c){return c<32||c==127;}))Fail("invalid_header","header.value");e.headers.emplace(name,text);}}
                options.requestEndpoints.push_back(std::move(e));
            }
        }
        if(auto base=Optional(web,"storageRoot")){options.storageRoot=Text(base,"$.web.storageRoot");if(options.storageRoot!="business"&&options.storageRoot!="web-storage")Fail("invalid_storage_root","$.web.storageRoot");}
        if(auto resources=Optional(web,"networkResources")){options.networkResources=Strings(resources,"$.web.networkResources");if(options.networkResources.size()>16)Fail("too_many_resources","$.web.networkResources");for(const auto& resource:options.networkResources){auto sample=resource;auto at=sample.find("{year}");if(at!=std::string::npos)sample.replace(at,6,"2026");if(!AllowsWebURL(options,sample))Fail("invalid_network_resource","$.web.networkResources");}}
        if(auto dirs=Optional(web,"storageDirectories")){options.storageDirectories=Strings(dirs,"$.web.storageDirectories");for(const auto& dir:options.storageDirectories){ID(dir,"$.web.storageDirectories");}}
        if(auto window=Optional(web,"window")){
            Fields(window,"$.web.window",{"width","height","minimumWidth","minimumHeight","englishTitle","initialHeightFraction","readOnly"});
            if(auto readOnly=Optional(window,"readOnly"))options.readOnly=Boolean(readOnly,"$.web.window.readOnly");
            auto dimension=[&](const char* key,int& target){if(auto v=Optional(window,key)){target=Integer(v,std::string("$.web.window.")+key);if(target<200||target>8192)Fail("invalid_window_size",key);}};
            dimension("width",options.width);dimension("height",options.height);dimension("minimumWidth",options.minimumWidth);dimension("minimumHeight",options.minimumHeight);
            if(options.width<options.minimumWidth||options.height<options.minimumHeight)Fail("invalid_window_size","$.web.window");
            if(auto title=Optional(window,"englishTitle")){options.englishTitle=Text(title,"$.web.window.englishTitle");Label(options.englishTitle,100,"$.web.window.englishTitle");}
            if(auto fraction=Optional(window,"initialHeightFraction")){if(!yyjson_is_num(fraction))Fail("expected_number","$.web.window.initialHeightFraction");options.initialHeightFraction=yyjson_get_num(fraction);if(!(options.initialHeightFraction>0&&options.initialHeightFraction<=1))Fail("invalid_window_fraction","$.web.window.initialHeightFraction");}
        }
        m.web=std::move(options);
    }
    if(auto background=Optional(object,"background")) {
        if(m.runtime!="native")Fail("unsupported_configuration","$.background");
        Fields(background,"$.background",{"action","enabledSetting"});
        PluginManifest::Background config{Text(yyjson_obj_get(background,"action"),"$.background.action"),Text(yyjson_obj_get(background,"enabledSetting"),"$.background.enabledSetting")};
        if(config.enabledSetting.empty()||config.enabledSetting[0]<'a'||config.enabledSetting[0]>'z'||config.enabledSetting.size()>64||config.enabledSetting.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=config.enabledSetting.npos)Fail("invalid_background_setting","$.background.enabledSetting");
        auto action=std::find_if(m.actions.begin(),m.actions.end(),[&](const auto&a){return a.id==config.action;});
        if(config.action=="open"||action==m.actions.end()||action->requiresUI||action->agentCallable||!action->input.empty())Fail("invalid_background_action","$.background.action");
        m.background=std::move(config);
    }
    if(auto close=Optional(object,"preparesClose")) {
        m.preparesClose=Boolean(close,"$.preparesClose");
    }
    m.capabilities=Strings(yyjson_obj_get(object,"capabilities"),"$.capabilities");
    std::set<std::string> capabilities={"audio.capture","camera.capture","keyboard.observe","screen.capture","clipboard.writeImage","clipboard.readImage","clipboard.writeText","network.request","app.activate","window.arrange","clipboard.history","clipboard.write","target.paste","settings.write"};
    if(m.runtime=="web") capabilities={"file.export","settings.open","clipboard.readText","settings.read","network.request","clipboard.writeText","clipboard.writeRichText","archive.manage","network.image","network.fetch","storage.readText","storage.writeText"};
    if(m.runtime=="web"&&source==PackageSource::Bundled){
        if(m.id=="official.network-assistant")capabilities.insert("assistant.request");
        if(m.id=="official.hot-news")capabilities.insert("news.fetch");
        if(m.id=="official.hot-news"||m.id=="official.prompt-library")capabilities.insert("links.open");
    }
    for(size_t i=0;i<m.capabilities.size();++i) if(!capabilities.contains(m.capabilities[i])) Fail("unsupported_capability","$.capabilities["+std::to_string(i)+"]");
    if(std::find(m.capabilities.begin(),m.capabilities.end(),"network.fetch")!=m.capabilities.end()&&(!m.web||m.web->networkResources.empty()))Fail("missing_network_resources","$.web.networkResources");
    auto has=[&](const char* c){return std::find(m.capabilities.begin(),m.capabilities.end(),c)!=m.capabilities.end();};
    if(m.runtime=="web"&&has("network.request")&&(!m.web||(m.web->requestEndpoints.empty()&&!m.web->userConfiguredModels)))Fail("missing_endpoints","$.web.requestEndpoints");
    if(m.web&&((!m.web->requestEndpoints.empty()&&!has("network.request"))||(m.web->userConfiguredModels&&(!has("network.request")||!has("settings.read")))))Fail("missing_capability","$.capabilities");
    if(!root.is_absolute()) Fail("absolute_root_required","root");
    PlainPath(root,"root",true);
    m.entry=Text(yyjson_obj_get(object,"entry"),"$.entry");
    auto entry=File(root,m.entry,"$.entry"); auto extension=entry.extension().wstring();
    for(auto& c:extension) if(c>=L'A'&&c<=L'Z') c+=L'a'-L'A';
    if(m.runtime=="native"&&extension!=L".exe") Fail("native_exe_required","$.entry");
    if(m.runtime=="web"&&extension!=L".html") Fail("web_html_required","$.entry");
    m.summary=OptionalText(object,"summary"); m.icon=OptionalText(object,"icon"); m.hoverIcon=OptionalText(object,"hoverIcon");
    if(m.schemaVersion==2&&!m.icon) Fail("missing_icon","$.icon");
    if(m.schemaVersion==2&&!m.hoverIcon) Fail("missing_icon","$.hoverIcon");
    if(m.icon) Icon(root,*m.icon,"$.icon");
    if(m.hoverIcon) Icon(root,*m.hoverIcon,"$.hoverIcon");
    if(auto appearances=Optional(object,"appearanceIcons")) {
        Object(appearances,"$.appearanceIcons");
        if(yyjson_obj_size(appearances)>8) Fail("too_many_appearances","$.appearanceIcons");
        size_t i,count; Value *key,*value;
        yyjson_obj_foreach(appearances,i,count,key,value) {
            auto skin=Text(key,"$.appearanceIcons"), field="$.appearanceIcons."+skin; ID(skin,field);
            Fields(value,field,{"icon","hoverIcon"});
            auto icon=Text(yyjson_obj_get(value,"icon"),field+".icon"), hover=Text(yyjson_obj_get(value,"hoverIcon"),field+".hoverIcon");
            Icon(root,icon,field+".icon"); Icon(root,hover,field+".hoverIcon");
            m.appearanceIcons.emplace(skin,std::make_pair(icon,hover));
        }
    }
    return m;
}

void ValidatePluginInvocation(const PluginManifest& manifest, const PluginInvocation& request, bool forAgent) {
    if(request.protocolVersion!=1) Fail("incompatible_protocol","request.protocolVersion");
    if(request.pluginID!=manifest.id) Fail("wrong_plugin","request.pluginID");
    if(request.requestID.empty()||request.requestID.size()>128) Fail("invalid_request_id","request.requestID");
    Wide(request.requestID,"request.requestID");
    auto action=std::find_if(manifest.actions.begin(),manifest.actions.end(),[&](const auto& a){return a.id==request.action;});
    if(action==manifest.actions.end()) Fail("undeclared_action","request.action");
    if(forAgent&&!action->agentCallable) Fail("not_agent_callable","request.action");
    for(const auto& [key,value]:request.arguments) {
        if(!action->input.contains(key)) Fail("unknown_argument","request.arguments."+key);
        Wide(value,"request.arguments."+key);
    }
    for(const auto& [key,parameter]:action->input) if(parameter.required&&!request.arguments.contains(key)) Fail("missing_argument","request.arguments."+key);
    // The wire encoder must enforce the existing encoded message byte limit.
}
}
