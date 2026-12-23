#include "io_path.hpp"
#include "host_preferences.hpp"
#include "yyjson.h"
#include "plugin_manifest.hpp"
#include <objbase.h>
#include <set>

namespace zbox {
namespace fs=std::filesystem;
namespace {
[[noreturn]] void Fail(){throw std::runtime_error("invalid_host_preferences");}
void Validate(const HostPreferences& p){
    if(p.theme!="system"&&p.theme!="light"&&p.theme!="dark")Fail();
    if(p.skin!="classic"&&p.skin!="clear-sky"&&p.skin!="warm-workbench"&&p.skin!="rose-white"&&p.skin!="lavender"&&p.skin!="minimal")Fail();
    if(p.language!="auto"&&p.language!="zh-CN"&&p.language!="en")Fail();
    if(p.windowsShortcuts.size()>256)Fail();
    if(p.order.size()>256)Fail();std::set<std::string> ordered;for(const auto& id:p.order)if(id.empty()||id.size()>128||id.find('.')==id.npos||id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")!=id.npos||!ordered.insert(id).second)Fail();
    for(const auto& [id,key]:p.windowsShortcuts){if(id.empty()||id.size()>140||id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.:-")!=id.npos)Fail();if(key&&(!(key&255)||(key>>8&~15u)))Fail();}
}
void Object(yyjson_val* value){if(!yyjson_is_obj(value))Fail();std::set<std::string> keys;size_t index,max;yyjson_val *key,*item;yyjson_obj_foreach(value,index,max,key,item)if(!keys.emplace(yyjson_get_str(key),yyjson_get_len(key)).second)Fail();}
std::string Text(yyjson_val* value){if(!yyjson_is_str(value))Fail();return {yyjson_get_str(value),yyjson_get_len(value)};}
Handle Open(const fs::path& path,bool directory,bool replace=false){Handle file(CreateFileW(IoPath(path).c_str(),directory?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ|(replace?FILE_SHARE_DELETE:0),nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));if(!file)throw std::runtime_error("preferences_unavailable");BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.get(),&info)||bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||(!directory&&info.nNumberOfLinks!=1))throw std::runtime_error("unsafe_preferences_path");return file;}
std::vector<Handle> Pin(const fs::path& root){if(!root.is_absolute()||root!=root.lexically_normal()||root.root_name().native().size()!=2)throw std::runtime_error("invalid_preferences_root");auto current=root.root_path();std::vector<Handle> pins;pins.push_back(Open(current,true));for(const auto& part:root.relative_path()){auto name=part.native();if(name.empty()||name.back()==L'.'||name.back()==L' '||name.find(L':')!=name.npos)throw std::runtime_error("invalid_preferences_root");current/=part;pins.push_back(Open(current,true));}return pins;}
std::string Read(HANDLE file,size_t limit=65536){LARGE_INTEGER size{};if(!GetFileSizeEx(file,&size)||size.QuadPart<0||static_cast<ULONGLONG>(size.QuadPart)>limit)Fail();std::string bytes(static_cast<size_t>(size.QuadPart),'\0');DWORD count=0;if(!ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)||count!=bytes.size())throw std::runtime_error("preferences_read_failed");return bytes;}
fs::path BusinessPath(const fs::path& root,const std::string& id){if(id.size()>128||id.find('.')==id.npos||id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")!=id.npos)Fail();return root/L"business"/ValidatePluginRelativePath(id,"business.id");}
LightAppData DecodeApp(const std::string& bytes){auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)Fail();struct Free{yyjson_doc* d;~Free(){yyjson_doc_free(d);}}free{doc};auto object=yyjson_doc_get_root(doc);Object(object);auto schema=yyjson_obj_get(object,"windowsSchemaVersion"),reminder=yyjson_obj_get(object,"closeReminder"),opens=yyjson_obj_get(object,"opens"),elapsed=yyjson_obj_get(object,"visibleMilliseconds");if(yyjson_obj_size(object)!=4||!yyjson_is_uint(schema)||yyjson_get_uint(schema)!=1||!yyjson_is_bool(reminder)||!yyjson_is_uint(opens)||!yyjson_is_uint(elapsed))Fail();return {yyjson_get_bool(reminder),yyjson_get_uint(opens),yyjson_get_uint(elapsed)};}
bool Present(const fs::path& path){auto attributes=GetFileAttributesW(IoPath(path).c_str());if(attributes!=INVALID_FILE_ATTRIBUTES)return true;auto error=GetLastError();if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND)return false;throw std::runtime_error("preferences_unavailable");}
void Replace(const fs::path& target,const std::string& bytes){
    Handle old;if(Present(target)){old=Open(target,false,true);WIN32_FIND_STREAM_DATA stream{};auto find=FindFirstStreamW(IoPath(target).c_str(),FindStreamInfoStandard,&stream,0);if(find==INVALID_HANDLE_VALUE)throw std::runtime_error("preferences_stream_status");bool safe=true;do{if(std::wstring(stream.cStreamName)!=L"::$DATA")safe=false;}while(FindNextStreamW(find,&stream));auto error=GetLastError();FindClose(find);if(!safe||error!=ERROR_HANDLE_EOF)throw std::runtime_error("preferences_alternate_stream");}
    GUID id{};Check(SUCCEEDED(CoCreateGuid(&id)),"Preferences temp ID");wchar_t name[40]{};StringFromGUID2(id,name,40);auto temp=target.parent_path()/(std::wstring(L".preferences-")+name+L".tmp");Handle file(CreateFileW(IoPath(temp).c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr));Check(bool(file),"Preferences temp file");
    try{DWORD written=0;Check(WriteFile(file.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file.get()),"Preferences write");file.reset();old.reset();Check(MoveFileExW(IoPath(temp).c_str(),IoPath(target).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),"Preferences replace");}
    catch(...){if(file){FILE_DISPOSITION_INFO disposition{TRUE};SetFileInformationByHandle(file.get(),FileDispositionInfo,&disposition,sizeof(disposition));}throw;}
}
}
HostPreferences ParseHostPreferences(const std::string& bytes){
    if(bytes.size()>65536)Fail();auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)Fail();struct Free{yyjson_doc* d;~Free(){yyjson_doc_free(d);}} free{doc};auto root=yyjson_doc_get_root(doc);Object(root);
    size_t fieldIndex,fieldMax;yyjson_val *field,*fieldValue;const std::set<std::string> fields={"windowsSchemaVersion","background","menuBar","theme","skin","language","windowsShortcuts","showHomeShortcuts","order"};yyjson_obj_foreach(root,fieldIndex,fieldMax,field,fieldValue)if(!fields.contains(yyjson_get_str(field)))Fail();
    auto schema=yyjson_obj_get(root,"windowsSchemaVersion");if(!yyjson_is_uint(schema)||(yyjson_get_uint(schema)!=1&&yyjson_get_uint(schema)!=2))Fail();
    HostPreferences p;auto background=yyjson_obj_get(root,"background"),menu=yyjson_obj_get(root,"menuBar");if(!yyjson_is_bool(background)||!yyjson_is_bool(menu))Fail();p.background=yyjson_get_bool(background);p.menuBar=yyjson_get_bool(menu);
    if(auto show=yyjson_obj_get(root,"showHomeShortcuts")){if(!yyjson_is_bool(show))Fail();p.showHomeShortcuts=yyjson_get_bool(show);}else if(yyjson_get_uint(schema)==2)Fail();
    if(auto order=yyjson_obj_get(root,"order")){if(!yyjson_is_arr(order))Fail();size_t index,max;yyjson_val* value;yyjson_arr_foreach(order,index,max,value)p.order.push_back(Text(value));}else if(yyjson_get_uint(schema)==2)Fail();
    p.theme=Text(yyjson_obj_get(root,"theme"));p.skin=Text(yyjson_obj_get(root,"skin"));p.language=Text(yyjson_obj_get(root,"language"));auto shortcuts=yyjson_obj_get(root,"windowsShortcuts");Object(shortcuts);p.windowsShortcuts.clear();
    size_t index,max;yyjson_val *key,*value;yyjson_obj_foreach(shortcuts,index,max,key,value){if(!yyjson_is_uint(value)||yyjson_get_uint(value)>65535)Fail();p.windowsShortcuts.emplace(std::string(yyjson_get_str(key),yyjson_get_len(key)),static_cast<uint16_t>(yyjson_get_uint(value)));}Validate(p);return p;
}
std::string EncodeHostPreferences(const HostPreferences& p){Validate(p);std::string text=std::string("{\"windowsSchemaVersion\":2,\"background\":")+(p.background?"true":"false")+",\"menuBar\":"+(p.menuBar?"true":"false")+",\"theme\":\""+p.theme+"\",\"skin\":\""+p.skin+"\",\"language\":\""+p.language+"\",\"windowsShortcuts\":{";bool first=true;for(auto& [id,key]:p.windowsShortcuts){if(!first)text+=',';first=false;text+='"'+id+"\":"+std::to_string(key);}text+=std::string("},\"showHomeShortcuts\":")+(p.showHomeShortcuts?"true":"false")+",\"order\":[";first=true;for(const auto& id:p.order){if(!first)text+=char(44);first=false;text+=char(34)+id+char(34);}return text+"]}\n";}
HostPreferences ReadHostPreferences(const fs::path& root){auto pins=Pin(root);auto file=Open(root/L"preferences.json",false);return ParseHostPreferences(Read(file.get()));}
static fs::path StatePath(const fs::path& root,HostStateFile file){
    return root/(file==HostStateFile::Welcome?L"welcome.dat":file==HostStateFile::Window?L"host-window.dat":L"update-sessions.dat");
}
std::string ReadHostState(const fs::path& root,HostStateFile file){
    auto pins=Pin(root);auto path=StatePath(root,file);
    return Present(path)?Read(Open(path,false).get()):std::string{};
}
void SaveHostState(const fs::path& root,HostStateFile file,const std::string& bytes){
    auto pins=Pin(root);Replace(StatePath(root,file),bytes);
}
std::string ReadLightAppDocument(const fs::path& root,const std::string& id,const std::string& filename,size_t limit){if(limit>4*1024*1024||filename.empty()||filename.find_first_not_of("abcdefghijklmnopqrstuvwxyz.-")!=filename.npos||filename.starts_with('.'))Fail();auto pins=Pin(root);auto path=BusinessPath(root,id);if(!Present(root/L"business"))return {};auto business=Open(root/L"business",true);if(!Present(path))return {};auto app=Open(path,true);auto file=path/Wide(filename);if(!Present(file))return {};auto handle=Open(file,false);auto bytes=Read(handle.get(),limit);if(bytes.empty())Fail();return bytes;}
void SaveLightAppDocument(const fs::path& root,const std::string& id,const std::string& filename,const std::string& bytes,size_t limit){if(limit>4*1024*1024||filename.empty()||filename.find_first_not_of("abcdefghijklmnopqrstuvwxyz.-")!=filename.npos||filename.starts_with('.')||bytes.empty()||bytes.size()>limit)Fail();auto pins=Pin(root);auto path=BusinessPath(root,id);fs::create_directory(IoPath(root/L"business"));auto business=Open(root/L"business",true);fs::create_directory(IoPath(path));auto app=Open(path,true);Replace(path/Wide(filename),bytes);}
void SaveHostPreferences(const fs::path& root,const HostPreferences& p){
    auto bytes=EncodeHostPreferences(p);auto pins=Pin(root);auto target=root/L"preferences.json";{auto old=Open(target,false,true);ParseHostPreferences(Read(old.get()));}Replace(target,bytes);
}
LightAppData ReadLightAppData(const fs::path& root,const std::string& id){auto pins=Pin(root);auto path=BusinessPath(root,id);if(!Present(root/L"business"))return {};auto business=Open(root/L"business",true);if(!Present(path))return {};auto app=Open(path,true);auto file=path/L"preferences.json";if(!Present(file))return {};auto handle=Open(file,false);return DecodeApp(Read(handle.get()));}
void ClearLightAppManagedFiles(const fs::path& root,const std::string& id,const std::vector<std::string>& paths){
    auto pins=Pin(root);auto base=BusinessPath(root,id);if(!Present(base))return;auto app=Open(base,true);
    for(const auto& name:paths){auto relative=ValidatePluginRelativePath(name,"business.managed");auto path=base/relative;if(!Present(path))continue;
        auto safe=[](const fs::path& item){auto attributes=GetFileAttributesW(IoPath(item).c_str());if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))Fail();};
        auto cursor=base;for(const auto& part:relative){cursor/=part;safe(cursor);}if(fs::is_directory(IoPath(path)))for(const auto& file:fs::recursive_directory_iterator(IoPath(path)))safe(file.path());
        fs::remove_all(IoPath(path));
    }
}
std::map<std::string,std::string> ReadLightAppSettings(const fs::path& root,const std::string& id){auto pins=Pin(root);auto path=BusinessPath(root,id);if(!Present(root/L"business"))return {};auto business=Open(root/L"business",true);if(!Present(path))return {};auto app=Open(path,true);auto file=path/L"settings.json";if(!Present(file))return {};auto handle=Open(file,false);auto bytes=Read(handle.get());auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)Fail();struct Free{yyjson_doc* d;~Free(){yyjson_doc_free(d);}}free{doc};auto object=yyjson_doc_get_root(doc);Object(object);std::map<std::string,std::string> values;size_t i,n;yyjson_val *key,*value;yyjson_obj_foreach(object,i,n,key,value)values.emplace(Text(key),Text(value));return values;}
void SaveLightAppSettings(const fs::path& root,const std::string& id,const std::map<std::string,std::string>& values){auto quote=[](const std::string& s){std::string out="\"";const char* hex="0123456789abcdef";for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=c;}return out+'"';};std::string bytes="{";for(auto& [k,v]:values){if(bytes.size()>1)bytes+=',';bytes+=quote(k)+':'+quote(v);}bytes+="}\n";if(bytes.size()>65536)Fail();auto pins=Pin(root);auto path=BusinessPath(root,id);fs::create_directory(IoPath(root/L"business"));auto business=Open(root/L"business",true);fs::create_directory(IoPath(path));auto app=Open(path,true);Replace(path/L"settings.json",bytes);}
void SaveLightAppData(const fs::path& root,const std::string& id,const LightAppData& value){auto pins=Pin(root);auto path=BusinessPath(root,id);fs::create_directory(IoPath(root/L"business"));auto business=Open(root/L"business",true);fs::create_directory(IoPath(path));auto app=Open(path,true);auto target=path/L"preferences.json";if(Present(target)){auto old=Open(target,false);DecodeApp(Read(old.get()));}Replace(target,std::string("{\"windowsSchemaVersion\":1,\"closeReminder\":")+(value.closeReminder?"true":"false")+",\"opens\":"+std::to_string(value.opens)+",\"visibleMilliseconds\":"+std::to_string(value.visibleMilliseconds)+"}\n");}
}
