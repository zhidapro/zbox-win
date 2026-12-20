#pragma once
#include "common.hpp"
#include "io_path.hpp"
#include "yyjson.h"
#include <cwctype>
#include <set>

namespace zbox::promptsettings {
namespace fs=std::filesystem;
inline fs::path Location(const fs::path& dataRoot){
    return dataRoot/L"business"/L"official.prompt-library"/L"prompts"/L"library.json";
}
inline void Require(bool valid){if(!valid)throw std::runtime_error("invalid_prompt_library");}
inline std::string String(yyjson_val* value){
    Require(yyjson_is_str(value));
    return {yyjson_get_str(value),yyjson_get_len(value)};
}
inline std::string Id(yyjson_val* value){
    auto id=String(value);
    Require(id.size()==36);
    for(size_t i=0;i<id.size();++i){
        if(i==8||i==13||i==18||i==23)Require(id[i]=='-');
        else{
            Require(isxdigit(static_cast<unsigned char>(id[i]))!=0);
            id[i]=static_cast<char>(toupper(static_cast<unsigned char>(id[i])));
        }
    }
    return id;
}
inline std::wstring RequiredText(yyjson_val* value){
    auto text=Wide(String(value));
    const auto space=[](wchar_t ch){return iswspace(ch)||ch==0x3000||ch==0xa0;};
    auto first=std::find_if_not(text.begin(),text.end(),space);
    Require(first!=text.end());
    return {first,std::find_if_not(text.rbegin(),text.rend(),space).base()};
}
inline bool ValidSource(const std::string& text){
    if(text.empty())return true;
    auto url=Wide(text);
    for(auto& ch:url){
        if(ch==L'\\'||iswcntrl(ch)||iswspace(ch))return false;
        ch=static_cast<wchar_t>(towlower(ch));
    }
    if(!url.starts_with(L"https://")&&!url.starts_with(L"http://"))return false;
    auto begin=url.find(L"//")+2;
    auto host=url.substr(begin,url.find_first_of(L"/?#",begin)-begin);
    if(host.empty()||host.front()==L'.'||host.find(L"..")!=host.npos||host.find(L'@')!=host.npos)return false;
    auto port=host.rfind(L':');
    if(port!=host.npos&&host.back()!=L']'){
        auto number=host.substr(port+1);
        if(!port||number.empty()||number.size()>5||number.find_first_not_of(L"0123456789")!=number.npos)return false;
        auto value=std::stoi(number);
        if(value<1||value>65535)return false;
    }
    return true;
}
// Validate the saved model before exporting it, so damaged data cannot
// overwrite a good backup. A missing file alone represents a fresh library.
inline size_t Validate(const std::string& bytes){
    std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> doc(yyjson_read(bytes.data(),bytes.size(),0),yyjson_doc_free);
    Require(bool(doc));
    auto root=yyjson_doc_get_root(doc.get());
    auto groups=yyjson_obj_get(root,"groups"),prompts=yyjson_obj_get(root,"prompts");
    Require(yyjson_get_uint(yyjson_obj_get(root,"version"))==1&&yyjson_is_arr(groups)&&yyjson_is_arr(prompts));
    std::set<std::wstring> names{L"未分组",L"ungrouped"};
    std::set<std::string> groupIds,promptIds;
    size_t i,n;
    yyjson_val* item;
    yyjson_arr_foreach(groups,i,n,item){
        auto name=RequiredText(yyjson_obj_get(item,"name"));
        CharLowerBuffW(name.data(),static_cast<DWORD>(name.size()));
        Require(names.insert(name).second&&groupIds.insert(Id(yyjson_obj_get(item,"id"))).second);
    }
    yyjson_arr_foreach(prompts,i,n,item){
        Require(promptIds.insert(Id(yyjson_obj_get(item,"id"))).second);
        RequiredText(yyjson_obj_get(item,"title"));
        RequiredText(yyjson_obj_get(item,"text"));
        Require(ValidSource(String(yyjson_obj_get(item,"source"))));
        auto group=yyjson_obj_get(item,"groupID"),copied=yyjson_obj_get(item,"lastCopied");
        if(group&&!yyjson_is_null(group))Require(groupIds.contains(Id(group)));
        auto count=yyjson_obj_get(item,"copyCount");
        Require(yyjson_is_bool(yyjson_obj_get(item,"starred"))&&yyjson_is_num(yyjson_obj_get(item,"edited"))&&
                (!copied||yyjson_is_null(copied)||yyjson_is_num(copied))&&
                yyjson_is_uint(count)&&yyjson_get_uint(count)<=9007199254740991ULL);
        auto tags=yyjson_obj_get(item,"tags");
        Require(yyjson_is_arr(tags));
        std::set<std::string> unique;
        size_t j,m;
        yyjson_val* tag;
        yyjson_arr_foreach(tags,j,m,tag)Require(unique.insert(String(tag)).second&&yyjson_get_len(tag)>0);
    }
    return yyjson_arr_size(prompts);
}

inline void CheckPath(const fs::path& path){
    Require(path.is_absolute()&&path==path.lexically_normal());
    auto current=path.root_path();
    for(const auto& part:path.relative_path()){
        const auto& name=part.native();
        Require(!name.empty()&&name.back()!=L'.'&&name.back()!=L' '&&name.find(L':')==name.npos);
        current/=part;
        auto attributes=GetFileAttributesW(IoPath(current).c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES){
            const auto error=GetLastError();
            Require(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND);
        }else Require(!(attributes&FILE_ATTRIBUTE_REPARSE_POINT));
    }
}
struct Snapshot{std::string bytes;size_t count;};
inline Snapshot Read(const fs::path& dataRoot){
    const auto file=Location(dataRoot);
    CheckPath(file);
    Handle handle(CreateFileW(IoPath(file).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!handle){
        const auto error=GetLastError();
        Require(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND);
        return {R"({"version":1,"groups":[],"prompts":[]})",0};
    }
    BY_HANDLE_FILE_INFORMATION info{};
    Require(GetFileInformationByHandle(handle.get(),&info)&&info.nNumberOfLinks==1&&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))&&
            info.nFileSizeHigh==0&&info.nFileSizeLow<=8*1024*1024);
    Snapshot result{std::string(info.nFileSizeLow,'\0'),0};
    DWORD read{};
    Require(ReadFile(handle.get(),result.bytes.data(),info.nFileSizeLow,&read,nullptr)&&read==info.nFileSizeLow);
    result.count=Validate(result.bytes);
    return result;
}
inline void Export(const fs::path& dataRoot,const fs::path& target){
    const auto library=Read(dataRoot);
    CheckPath(target);
    Require(_wcsicmp(target.extension().c_str(),L".json")==0);
    // Never replace the library, preferences or their aliases. A portable
    // install may keep ordinary user exports under the host's data root.
    const auto app=Location(dataRoot).parent_path().parent_path();
    const auto existing=fs::exists(IoPath(target));
    if(existing)Require(fs::is_regular_file(IoPath(target))&&fs::hard_link_count(IoPath(target))==1);
    for(auto parent=target.parent_path();!parent.empty();parent=parent.parent_path()){
        if(fs::exists(IoPath(app))&&fs::equivalent(IoPath(app),IoPath(parent))){
            Require(!existing&&_wcsicmp(target.filename().c_str(),L"library.json")!=0&&
                    _wcsicmp(target.filename().c_str(),L"settings.json")!=0&&
                    _wcsicmp(target.filename().c_str(),L"preferences.json")!=0);
            break;
        }
        if(parent==parent.root_path())break;
    }
    auto nonce=RandomPipeName();
    auto tmp=IoPath(target.parent_path()/(L".zbox-prompt-"+nonce.substr(nonce.find_last_of(L'\\')+1)+L".tmp"));
    Handle file(CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    Require(bool(file));
    try{
        DWORD written{};
        Require(WriteFile(file.get(),library.bytes.data(),static_cast<DWORD>(library.bytes.size()),&written,nullptr)&&
            written==library.bytes.size()&&FlushFileBuffers(file.get()));
        file.reset();
        Require(MoveFileExW(tmp.c_str(),IoPath(target).c_str(),MOVEFILE_WRITE_THROUGH|(existing?MOVEFILE_REPLACE_EXISTING:0)));
    }catch(...){file.reset();DeleteFileW(tmp.c_str());throw;}
}
}
