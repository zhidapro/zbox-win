#include "switch_targets.hpp"
#include "switch_core.hpp"
#include "yyjson.h"
#include <bcrypt.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <set>

namespace zbox::appswitch {
namespace {
using Microsoft::WRL::ComPtr;
[[noreturn]] void Fail(){throw std::runtime_error("invalid_switch_targets");}
void Object(yyjson_val* value,size_t count){if(!yyjson_is_obj(value)||yyjson_obj_size(value)!=count)Fail();std::set<std::string> keys;size_t i,n;yyjson_val *key,*item;yyjson_obj_foreach(value,i,n,key,item)if(!keys.emplace(yyjson_get_str(key),yyjson_get_len(key)).second)Fail();}
std::string Text(yyjson_val* v){if(!yyjson_is_str(v))Fail();std::string s(yyjson_get_str(v),yyjson_get_len(v));if(s.find('\0')!=s.npos)Fail();(void)Wide(s);return s;}
void Validate(const std::vector<Item>& items){if(items.size()>256)Fail();std::set<std::string> ids;std::set<unsigned> keys;for(const auto& item:items){if(item.id.size()!=32||item.id.find_first_not_of("0123456789abcdef")!=item.id.npos||!ids.insert(item.id).second||item.path.empty()||item.path.size()>16000||item.path.find('\0')!=item.path.npos||item.identity.size()>1024||item.identity.find_first_of("\r\n")!=item.identity.npos||item.identity.find('\0')!=item.identity.npos||item.name.empty()||item.name.size()>1024||item.name.find('\0')!=item.name.npos)Fail();if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,item.path.data(),static_cast<int>(item.path.size()),nullptr,0)||!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,item.name.data(),static_cast<int>(item.name.size()),nullptr,0))Fail();auto path=Wide(item.path);if(!path.starts_with(L"shell:AppsFolder\\")&&!std::filesystem::path(path).is_absolute())Fail();unsigned key=item.shortcut;if(key&&(!(key&255)||!(key>>8&6u)||(key>>8&~15u)||!keys.insert(key&0x07ff).second))Fail();}}
std::string Quote(const std::string& s){std::string out="\"";const char* hex="0123456789abcdef";for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=c;}return out+'"';}
}
std::vector<Item> DecodeTargets(const std::string& bytes){if(bytes.empty())return {};if(bytes.size()>65536)Fail();auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)Fail();struct Free{yyjson_doc* d;~Free(){yyjson_doc_free(d);}} free{doc};auto root=yyjson_doc_get_root(doc);Object(root,2);auto v=yyjson_obj_get(root,"schemaVersion"),array=yyjson_obj_get(root,"targets");if(!yyjson_is_uint(v)||yyjson_get_uint(v)!=1||!yyjson_is_arr(array)||yyjson_arr_size(array)>256)Fail();std::vector<Item> result;size_t i,n;yyjson_val* item;yyjson_arr_foreach(array,i,n,item){Object(item,yyjson_obj_get(item,"identity")?5:4);auto key=yyjson_obj_get(item,"shortcut");if(!yyjson_is_uint(key)||yyjson_get_uint(key)>65535)Fail();result.push_back({Text(yyjson_obj_get(item,"id")),Text(yyjson_obj_get(item,"path")),Text(yyjson_obj_get(item,"name")),static_cast<uint16_t>(yyjson_get_uint(key)),yyjson_obj_get(item,"identity")?Text(yyjson_obj_get(item,"identity")):std::string{}});}Validate(result);return result;}
std::string EncodeTargets(const std::vector<Item>& items){Validate(items);std::string out="{\"schemaVersion\":1,\"targets\":[";for(const auto& item:items){if(out.back()!='[')out+=',';out+="{\"id\":"+Quote(item.id)+",\"path\":"+Quote(item.path)+",\"name\":"+Quote(item.name)+",\"shortcut\":"+std::to_string(item.shortcut)+",\"identity\":"+Quote(item.identity)+"}";}out+="]}\n";if(out.size()>65536)Fail();return out;}
std::vector<Item> ReadTargets(const std::filesystem::path& root){return DecodeTargets(ReadLightAppDocument(root,"official.switch","targets.json"));}
void SaveTargets(const std::filesystem::path& root,const std::vector<Item>& before,const std::vector<Item>& next){auto bytes=EncodeTargets(next);if(ReadTargets(root)!=before)throw std::runtime_error("switch_targets_changed");SaveLightAppDocument(root,"official.switch","targets.json",bytes);}
bool RequiresShortcutUpdate(const std::vector<Item>& before,const std::vector<Item>& next,bool enabled){
    if(!enabled)return false;
    std::map<std::string,uint16_t> oldKeys,newKeys;
    for(const auto& item:before)if(item.shortcut)oldKeys.emplace(item.id,item.shortcut);
    for(const auto& item:next)if(item.shortcut)newKeys.emplace(item.id,item.shortcut);
    return oldKeys!=newKeys;
}
std::string NewTargetID(){unsigned char bytes[16];Check(BCryptGenRandom(nullptr,bytes,16,BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0,"Target identity");const char* hex="0123456789abcdef";std::string out;for(auto b:bytes){out+=hex[b>>4];out+=hex[b&15];}return out;}
Item ResolveSelection(const std::wstring& selected){
    auto path=selected;const std::wstring appsFolder=L"::{4234d49b-0245-4df3-b780-3893943456e1}\\";if(path.size()>appsFolder.size()&&CompareStringOrdinal(path.c_str(),static_cast<int>(appsFolder.size()),appsFolder.c_str(),static_cast<int>(appsFolder.size()),TRUE)==CSTR_EQUAL)path=L"shell:AppsFolder\\"+path.substr(appsFolder.size());auto name=std::filesystem::path(path).stem().wstring();
    WindowsPlatform platform;auto target=platform.Resolve(path);if(target.status!=ResolveStatus::Ready)throw std::runtime_error("switch_target_unavailable");
    return {NewTargetID(),Utf8(path),Utf8(name),0,Utf8(target.identity)};
}
std::wstring TargetName(const Item& item){return Wide(item.name);}
HICON TargetIcon(const Item& item){SHFILEINFOW info{};auto path=Wide(item.path);if(path.starts_with(L"shell:AppsFolder\\")){PIDLIST_ABSOLUTE pidl{};if(SUCCEEDED(SHParseDisplayName(path.c_str(),nullptr,&pidl,0,nullptr))){SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl),0,&info,sizeof(info),SHGFI_PIDL|SHGFI_ICON|SHGFI_SMALLICON);CoTaskMemFree(pidl);}}else SHGetFileInfoW(path.c_str(),0,&info,sizeof(info),SHGFI_ICON|SHGFI_SMALLICON);return info.hIcon;}
bool SameTarget(const Item& a,const Item& b){if(!a.identity.empty()&&!b.identity.empty()&&a.identity==b.identity)return true;auto first=Wide(a.path),second=Wide(b.path);if(CompareStringOrdinal(first.c_str(),-1,second.c_str(),-1,TRUE)==CSTR_EQUAL)return true;WindowsPlatform platform;auto x=platform.Resolve(first),y=platform.Resolve(second);return x.status==ResolveStatus::Ready&&y.status==ResolveStatus::Ready&&x.identity==y.identity;}
}
