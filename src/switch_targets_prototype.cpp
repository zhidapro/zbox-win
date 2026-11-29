#include "switch_targets_prototype.hpp"
#include "yyjson.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>

namespace zbox::appswitch::prototype {
namespace {
[[noreturn]] void Fail(const char* code){throw std::runtime_error(code);}
struct Handle{HANDLE h=INVALID_HANDLE_VALUE;~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}};
struct Doc{yyjson_doc* d{};~Doc(){if(d)yyjson_doc_free(d);}};
void Object(yyjson_val* object,std::size_t count){if(!yyjson_is_obj(object)||yyjson_obj_size(object)!=count)Fail("invalid_object");std::set<std::string> keys;size_t i,n;yyjson_val *key,*value;yyjson_obj_foreach(object,i,n,key,value)if(!keys.emplace(yyjson_get_str(key),yyjson_get_len(key)).second)Fail("duplicate_field");}
std::string Text(yyjson_val* value){if(!yyjson_is_str(value))Fail("invalid_text");return {yyjson_get_str(value),yyjson_get_len(value)};}
bool ValidPath(const std::string& path){
    if(path.empty()||path.size()>32000||path.find('\0')!=path.npos)return false;
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.data(),static_cast<int>(path.size()),nullptr,0);if(count<=0)return false;
    std::wstring value(count,L'\0');if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.data(),static_cast<int>(path.size()),value.data(),count))return false;
    bool drive=value.size()>=3&&((value[0]>=L'A'&&value[0]<=L'Z')||(value[0]>=L'a'&&value[0]<=L'z'))&&value[1]==L':'&&(value[2]==L'\\'||value[2]==L'/');
    bool unc=value.size()>4&&value[0]==L'\\'&&value[1]==L'\\'&&value[2]!=L'?'&&value[2]!=L'.';
    return (drive||unc)&&value.size()>=4&&CompareStringOrdinal(value.c_str()+value.size()-4,4,L".exe",4,TRUE)==CSTR_EQUAL;
}
void Validate(const std::vector<Item>& items){if(items.size()>256)Fail("too_many_targets");std::set<std::string> ids;std::set<unsigned> keys;for(const auto& item:items){if(item.id.size()!=32||item.id.find_first_not_of("0123456789abcdef")!=item.id.npos||!ids.insert(item.id).second||!ValidPath(item.path))Fail("invalid_target");unsigned key=item.shortcut;if(key&&(!(key&255)||!(key>>8&6u)||(key>>8&~15u)||!keys.insert(key&0x07ff).second))Fail("invalid_shortcut");}}
std::string Escape(const std::string& text){std::string out="\"";const char hex[]="0123456789abcdef";for(unsigned char c:text){if(c=='"'||c=='\\'){out+='\\';out+=static_cast<char>(c);}else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=static_cast<char>(c);}return out+'"';}
std::string Encode(const std::vector<Item>& items){Validate(items);std::string out="{\"schemaVersion\":1,\"targets\":[";bool first=true;for(const auto& item:items){if(!first)out+=',';first=false;out+="{\"id\":"+Escape(item.id)+",\"path\":"+Escape(item.path)+",\"shortcut\":"+std::to_string(item.shortcut)+"}";}out+="]}\n";if(out.size()>65536)Fail("too_large");return out;}
std::vector<Item> Decode(const std::string& bytes){if(bytes.size()>65536)Fail("too_large");Doc doc{yyjson_read(bytes.data(),bytes.size(),0)};if(!doc.d)Fail("invalid_json");auto root=yyjson_doc_get_root(doc.d);Object(root,2);auto version=yyjson_obj_get(root,"schemaVersion"),array=yyjson_obj_get(root,"targets");if(!yyjson_is_uint(version)||yyjson_get_uint(version)!=1||!yyjson_is_arr(array)||yyjson_arr_size(array)>256)Fail("invalid_schema");std::vector<Item> items;size_t i,n;yyjson_val* value;yyjson_arr_foreach(array,i,n,value){Object(value,3);auto key=yyjson_obj_get(value,"shortcut");if(!yyjson_is_uint(key)||yyjson_get_uint(key)>65535)Fail("invalid_shortcut");items.push_back({Text(yyjson_obj_get(value,"id")),Text(yyjson_obj_get(value,"path")),static_cast<std::uint16_t>(yyjson_get_uint(key))});}Validate(items);return items;}
std::string Read(const std::filesystem::path& path,bool& exists){Handle file;file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(file.h==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_NOT_FOUND){exists=false;return {};}Fail("read_failed");}exists=true;BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};if(!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||info.nNumberOfLinks!=1||!GetFileSizeEx(file.h,&size)||size.QuadPart<0||size.QuadPart>65536)Fail("invalid_store");std::string out(static_cast<std::size_t>(size.QuadPart),'\0');DWORD read=0;if(!ReadFile(file.h,out.data(),static_cast<DWORD>(out.size()),&read,nullptr)||read!=out.size())Fail("read_failed");return out;}
std::string RandomID(){std::array<unsigned char,16> bytes{};if(BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)Fail("random_failed");const char hex[]="0123456789abcdef";std::string id;for(auto byte:bytes){id+=hex[byte>>4];id+=hex[byte&15];}return id;}
void Replace(const std::filesystem::path& path,const std::string& bytes){auto id=RandomID();auto temp=path.parent_path()/std::filesystem::path(L".switch-"+std::wstring(id.begin(),id.end())+L".tmp");Handle file;file.h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr);if(file.h==INVALID_HANDLE_VALUE)Fail("write_failed");try{DWORD written=0;if(!WriteFile(file.h,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)||written!=bytes.size()||!FlushFileBuffers(file.h))Fail("write_failed");CloseHandle(file.h);file.h=INVALID_HANDLE_VALUE;if(!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))Fail("replace_failed");}catch(...){if(file.h!=INVALID_HANDLE_VALUE){CloseHandle(file.h);file.h=INVALID_HANDLE_VALUE;}DeleteFileW(temp.c_str());throw;}}
void Unique(const std::vector<Item>& items,const std::string& path,const std::string& except,const Identity& identity){if(!ValidPath(path))Fail("invalid_path");auto wanted=identity(path);if(wanted.empty())Fail("identity_unavailable");for(const auto& item:items)if(item.id!=except){auto other=identity(item.path);if(other.empty())Fail("identity_unavailable");if(other==wanted)Fail("duplicate_target");}}
auto Find(std::vector<Item>& items,const std::string& id){auto it=std::find_if(items.begin(),items.end(),[&](const auto& item){return item.id==id;});if(it==items.end())Fail("unknown_target");return it;}
}
Store::Store(std::filesystem::path file,Identity identity):file_(std::move(file)),identity_(std::move(identity)){if(!file_.is_absolute()||file_!=file_.lexically_normal()||!identity_)Fail("invalid_input");baseline_=Read(file_,existed_);if(existed_)items_=Decode(baseline_);}
void Store::Save(const std::vector<Item>& candidate,const Commit& commit){
    if(uncertain_)Fail("store_outcome_uncertain");auto next=candidate;auto bytes=Encode(next);if(!commit)Fail("invalid_commit");
    auto lockPath=file_;lockPath+=L".lock";Handle lock;lock.h=CreateFileW(lockPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(lock.h==INVALID_HANDLE_VALUE)Fail("store_busy");
    bool exists=false;auto old=Read(file_,exists);if(exists)Decode(old);if(exists!=existed_||old!=baseline_)Fail("stale_store");
    bool persisted=false;
    try{commit(next,[&]{if(persisted)Fail("repeated_commit");Replace(file_,bytes);persisted=true;});if(!persisted)Fail("missing_commit");}
    catch(...){if(persisted){items_=std::move(next);baseline_=std::move(bytes);existed_=true;uncertain_=true;Fail("commit_outcome_uncertain");}throw;}
    items_=std::move(next);baseline_=std::move(bytes);existed_=true;
}
void Store::Add(const std::string& path,const Commit& commit){auto next=items_;Unique(next,path,"",identity_);next.push_back({RandomID(),path,0});Save(next,commit);}
void Store::Relink(const std::string& id,const std::string& path,const Commit& commit){auto next=items_;Unique(next,path,id,identity_);Find(next,id)->path=path;Save(next,commit);}
void Store::Remove(const std::string& id,const Commit& commit){auto next=items_;next.erase(Find(next,id));Save(next,commit);}
void Store::Shortcut(const std::string& id,std::uint16_t key,const Commit& commit){auto next=items_;Find(next,id)->shortcut=key;Save(next,commit);}
}
