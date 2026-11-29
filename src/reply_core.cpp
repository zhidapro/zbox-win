#include "reply_core.hpp"
#include "yyjson.h"
#include <objbase.h>
#include <set>

namespace zbox::reply {
namespace {
constexpr size_t Limit=4*1024*1024,MaxPhrases=10000,MaxGroups=128;
void Validate(const Library& library){
    Check(!library.groups.empty()&&library.groups.size()<=MaxGroups&&library.phrases.size()<=MaxPhrases,"reply_library_limit");
    std::set<std::string> groups,phrases;
    std::set<std::wstring> names;
    auto validID=[](const auto& id){return !id.empty()&&id.size()<=64&&id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-")==id.npos;};
    for(const auto& group:library.groups)
        Check(validID(group.id)&&group.name.size()<=120&&!Trim(group.name).empty()&&group.name.find(L'\0')==group.name.npos&&
              names.insert(group.name).second&&groups.insert(group.id).second,"reply_invalid_group");
    for(const auto& phrase:library.phrases)
        Check(validID(phrase.id)&&groups.contains(phrase.group)&&phrases.insert(phrase.id).second&&
              phrase.title.size()<=160&&phrase.text.size()<=8000&&!Trim(phrase.title).empty()&&!Trim(phrase.text).empty()&&
              phrase.title.find(L'\0')==phrase.title.npos&&phrase.text.find(L'\0')==phrase.text.npos,"reply_invalid_phrase");
}
std::string String(yyjson_val* item,const char* key){
    auto value=yyjson_obj_get(item,key);
    Check(yyjson_is_str(value),"reply_invalid_file");
    return {yyjson_get_str(value),yyjson_get_len(value)};
}
std::string Quote(const std::string& value){
    std::string result="\"";
    for(unsigned char c:value){
        if(c=='"'||c=='\\')result+='\\';
        if(c<32){char escaped[7];sprintf_s(escaped,"\\u%04x",c);result+=escaped;}
        else result+=static_cast<char>(c);
    }
    return result+'"';
}
bool Contains(std::wstring_view text,const std::wstring& query){
    return query.empty()||FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE,
        text.data(),static_cast<int>(text.size()),query.data(),static_cast<int>(query.size()),nullptr,nullptr,nullptr,0)>=0;
}
}
std::wstring Trim(std::wstring value){
    const auto first=value.find_first_not_of(L" \t\r\n");
    if(first==value.npos)return {};
    return value.substr(first,value.find_last_not_of(L" \t\r\n")-first+1);
}
Library Read(const std::filesystem::path& root,bool english){
    auto data=ReadLightAppDocument(root,ID,"phrases.json",Limit);
    if(data.empty())return {{{"default",english?L"Default":L"默认分组"}},{}};
    std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> doc(yyjson_read(data.data(),data.size(),0),yyjson_doc_free);
    Check(bool(doc),"reply_invalid_file");
    auto value=yyjson_doc_get_root(doc.get()),groups=yyjson_obj_get(value,"groups"),phrases=yyjson_obj_get(value,"phrases");
    Check(yyjson_is_arr(groups)&&yyjson_arr_size(groups)<=MaxGroups&&yyjson_is_arr(phrases)&&yyjson_arr_size(phrases)<=MaxPhrases,"reply_invalid_file");
    Library library;
    size_t i,n;yyjson_val* item;
    yyjson_arr_foreach(groups,i,n,item)library.groups.push_back({String(item,"id"),Wide(String(item,"name"))});
    yyjson_arr_foreach(phrases,i,n,item)library.phrases.push_back({String(item,"id"),String(item,"group"),Wide(String(item,"title")),Wide(String(item,"text"))});
    Validate(library);
    return library;
}
void Save(const std::filesystem::path& root,const Library& library){
    Validate(library);
    std::string data="{\"groups\":[";
    for(size_t i=0;i<library.groups.size();++i){
        if(i)data+=',';
        const auto& group=library.groups[i];
        data+="{\"id\":"+Quote(group.id)+",\"name\":"+Quote(Utf8(group.name))+"}";
    }
    data+="],\"phrases\":[";
    for(size_t i=0;i<library.phrases.size();++i){
        if(i)data+=',';
        const auto& phrase=library.phrases[i];
        data+="{\"id\":"+Quote(phrase.id)+",\"group\":"+Quote(phrase.group)+
            ",\"title\":"+Quote(Utf8(phrase.title))+",\"text\":"+Quote(Utf8(phrase.text))+"}";
        Check(data.size()<=Limit,"reply_library_limit");
    }
    SaveLightAppDocument(root,ID,"phrases.json",data+"]}",Limit);
}
std::string NewID(){
    GUID id{};
    Check(SUCCEEDED(CoCreateGuid(&id)),"reply_id_failed");
    wchar_t text[40]{};
    StringFromGUID2(id,text,40);
    return Utf8(std::wstring(text+1,36));
}
std::vector<size_t> Filter(const Library& library,const std::wstring& query,const std::string& group){
    std::vector<size_t> matches;
    for(size_t i=0;i<library.phrases.size();++i){
        const auto& p=library.phrases[i];
        if((group.empty()||p.group==group)&&(Contains(p.title,query)||Contains(p.text,query)))matches.push_back(i);
    }
    return matches;
}
void Copy(HWND owner,const std::wstring& text){
    auto bytes=(text.size()+1)*sizeof(wchar_t);
    auto memory=GlobalAlloc(GMEM_MOVEABLE,bytes);
    Check(memory!=nullptr,"reply_clipboard_unavailable");
    auto value=GlobalLock(memory);
    if(!value){GlobalFree(memory);throw std::runtime_error("reply_clipboard_unavailable");}
    memcpy(value,text.c_str(),bytes);GlobalUnlock(memory);
    if(!OpenClipboard(owner)){GlobalFree(memory);throw std::runtime_error("reply_clipboard_unavailable");}
    const bool copied=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory);
    CloseClipboard();
    if(!copied){GlobalFree(memory);throw std::runtime_error("reply_clipboard_unavailable");}
}
}
