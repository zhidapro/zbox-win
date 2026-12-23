#include "io_path.hpp"
#include "formal_root.hpp"
#include "plugin_manifest.hpp"
#include "plugin_install.hpp"
#include "host_preferences.hpp"
#include "yyjson.h"
#include <bcrypt.h>
#include <sddl.h>
#include <objbase.h>
#include <array>
#include <map>
#include <set>
#ifdef ZBOX_FORMAL_ROOT_TESTING
#include <cstdio>
#include <typeinfo>
#endif

namespace zbox {
namespace fs=std::filesystem;
FormalRootError::FormalRootError(std::string reason,fs::path residual,DWORD error):std::runtime_error(reason),code(std::move(reason)),residualRoot(std::move(residual)),win32Error(error){}
namespace {
inline constexpr uint64_t FormalRootByteLimit=264ull*1024*1024;
inline constexpr size_t FormalRootEntryLimit=4098;
[[noreturn]] void Fail(const char* code,DWORD error=0){throw FormalRootError(code,{},error);}
#ifdef ZBOX_FORMAL_ROOT_TESTING
thread_local FormalRootTestHook hook;
void Point(const char* name,const fs::path& path){if(hook)hook(name,path);}
#else
void Point(const char*,const fs::path&){}
#endif
#ifndef ZBOX_HOST_INSTANCE_MUTEX
#define ZBOX_HOST_INSTANCE_MUTEX L"Local\\ZhidaToolsPrototype-SingleInstance"
#endif
std::string Quote(const std::string& value){std::string out="\"";const char* hex="0123456789abcdef";for(unsigned char c:value){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=c;}return out+'"';}
std::string Text(const fs::path& value){auto wide=value.generic_wstring();auto count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide.data(),static_cast<int>(wide.size()),nullptr,0,nullptr,nullptr);if(!count&&!wide.empty())Fail("invalid_name");std::string result(count,'\0');if(count)WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide.data(),static_cast<int>(wide.size()),result.data(),count,nullptr,nullptr);return result;}
BY_HANDLE_FILE_INFORMATION Info(HANDLE file){BY_HANDLE_FILE_INFORMATION i{};if(!GetFileInformationByHandle(file,&i))Fail("file_information",GetLastError());if(GetFileType(file)!=FILE_TYPE_DISK||(i.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_SPARSE_FILE)))Fail("unsupported_object");if(!(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&i.nNumberOfLinks!=1)Fail("unsupported_object");return i;}
Handle Open(const fs::path& path,bool ancestor=false){Handle file(CreateFileW(IoPath(path).c_str(),ancestor?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));if(!file)Fail("source_unavailable",GetLastError());Info(file.get());return file;}
std::vector<Handle> Pin(const fs::path& path){
    if(!path.is_absolute()||path!=path.lexically_normal()||path.root_name().native().size()!=2||path.native().find(L'\0')!=path.native().npos)Fail("invalid_root");
    if(GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED)Fail("unsupported_volume");auto current=path.root_path();std::vector<Handle> pins;pins.push_back(Open(current,true));
    for(const auto& part:path.relative_path()){auto name=part.native();if(name.empty()||name.back()==L'.'||name.back()==L' '||name.find(L':')!=name.npos)Fail("invalid_root");current/=part;pins.push_back(Open(current,true));if(!(Info(pins.back().get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))Fail("invalid_root");}
    wchar_t type[64]{};if(!GetVolumeInformationByHandleW(pins.back().get(),nullptr,0,nullptr,nullptr,nullptr,type,64)||std::wstring(type)!=L"NTFS")Fail("unsupported_volume");return pins;
}
bool Exists(const fs::path& path){auto a=GetFileAttributesW(IoPath(path).c_str());if(a!=INVALID_FILE_ATTRIBUTES)return true;auto e=GetLastError();if(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND)return false;Fail("path_status",e);}
void TargetAbsent(const fs::path& local){if(Exists(local/L"zBox"))Fail("formal_root_exists");}
void Streams(const fs::path& path){WIN32_FIND_STREAM_DATA data{};auto find=FindFirstStreamW(IoPath(path).c_str(),FindStreamInfoStandard,&data,0);if(find==INVALID_HANDLE_VALUE){auto e=GetLastError();if(e==ERROR_HANDLE_EOF)return;Fail("stream_status",e);}struct Close{HANDLE h;~Close(){FindClose(h);}} close{find};do{if(std::wstring(data.cStreamName)!=L"::$DATA")Fail("alternate_stream");}while(FindNextStreamW(find,&data));if(GetLastError()!=ERROR_HANDLE_EOF)Fail("stream_status",GetLastError());}
std::string Digest(HANDLE file){
    BCRYPT_ALG_HANDLE algorithm{};BCRYPT_HASH_HANDLE hash{};if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)Fail("hash_failed");struct Close{BCRYPT_ALG_HANDLE a;BCRYPT_HASH_HANDLE& h;~Close(){if(h)BCryptDestroyHash(h);BCryptCloseAlgorithmProvider(a,0);}} close{algorithm,hash};if(BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)<0)Fail("hash_failed");LARGE_INTEGER zero{};if(!SetFilePointerEx(file,zero,nullptr,FILE_BEGIN))Fail("read_seek");std::array<unsigned char,65536> buffer{};DWORD read=0;
    do{if(!ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&read,nullptr))Fail("read_failed",GetLastError());if(read&&BCryptHashData(hash,buffer.data(),read,0)<0)Fail("hash_failed");}while(read);
    std::array<unsigned char,32> digest{};if(BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)<0)Fail("hash_failed");std::string result;const char* hex="0123456789abcdef";for(auto b:digest){result+=hex[b>>4];result+=hex[b&15];}return result;
}
struct Node{std::string identity,sha;bool directory=false;uint64_t bytes=0,modified=0;DWORD attributes=0;bool operator==(const Node&)const=default;};
using Inventory=std::map<fs::path,Node>;
struct Tree{
    fs::path root;Inventory nodes;std::map<fs::path,Handle> handles;uint64_t bytes=0;
    explicit Tree(fs::path path):root(std::move(path)){Scan({},0);}
    void Scan(const fs::path& relative,unsigned depth){
        if(nodes.size()>=FormalRootEntryLimit||depth>34u)Fail("tree_limit");if(!relative.empty())ValidatePluginRelativePath(Text(relative),"initialization.path");auto path=root/relative;auto file=Open(path);auto i=Info(file.get());Streams(path);
        Node node{std::to_string(i.dwVolumeSerialNumber)+":"+std::to_string(i.nFileIndexHigh)+":"+std::to_string(i.nFileIndexLow),{},bool(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY),0,(uint64_t(i.ftLastWriteTime.dwHighDateTime)<<32)|i.ftLastWriteTime.dwLowDateTime,i.dwFileAttributes};
        if(!node.directory){node.bytes=(uint64_t(i.nFileSizeHigh)<<32)|i.nFileSizeLow;if(node.bytes>FormalRootByteLimit-bytes)Fail("byte_limit");bytes+=node.bytes;node.sha=Digest(file.get());}
        nodes.emplace(relative,node);handles.emplace(relative,std::move(file));if(node.directory)for(const auto& item:fs::directory_iterator(IoPath(path)))Scan(relative/item.path().filename(),depth+1);
    }
    void Same(const Inventory& expected)const{if(nodes!=expected)Fail("snapshot_changed");}
};
struct PrivateSecurity{
    PSECURITY_DESCRIPTOR descriptor{};SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,FALSE};
    PrivateSecurity(){HANDLE raw{};if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw))Fail("private_acl");Handle token(raw);DWORD size=0;GetTokenInformation(token.get(),TokenUser,nullptr,0,&size);std::vector<unsigned char> bytes(size);if(!GetTokenInformation(token.get(),TokenUser,bytes.data(),size,&size))Fail("private_acl");LPWSTR sid{};if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid,&sid))Fail("private_acl");auto text=std::wstring(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;")+sid+L")";LocalFree(sid);if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(),SDDL_REVISION_1,&descriptor,nullptr))Fail("private_acl");attributes.lpSecurityDescriptor=descriptor;}
    ~PrivateSecurity(){if(descriptor)LocalFree(descriptor);}
};
std::string ObjectIdentity(HANDLE file){auto i=Info(file);return std::to_string(i.dwVolumeSerialNumber)+":"+std::to_string(i.nFileIndexHigh)+":"+std::to_string(i.nFileIndexLow);}
void WriteNew(const fs::path& path,const std::string& bytes){Handle file(CreateFileW(IoPath(path).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr));if(!file)Fail("formal_file_create",GetLastError());DWORD written=0;if(!WriteFile(file.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)||written!=bytes.size()||!FlushFileBuffers(file.get()))Fail("formal_file_write",GetLastError());}
std::string ReadSmall(const fs::path& path){auto file=Open(path);auto i=Info(file.get());if(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY||i.nFileSizeHigh||i.nFileSizeLow>65536)Fail("formal_metadata_size");Streams(path);std::string text(i.nFileSizeLow,'\0');DWORD count=0;if(!ReadFile(file.get(),text.data(),static_cast<DWORD>(text.size()),&count,nullptr)||count!=text.size())Fail("formal_metadata_read");return text;}
}
HostInstanceGuard::HostInstanceGuard(const wchar_t* mutexName){
    mutex_=Handle(CreateMutexW(nullptr,FALSE,mutexName?mutexName:ZBOX_HOST_INSTANCE_MUTEX));
    const auto error=GetLastError();
    if(!mutex_)Fail("host_instance_status",error);
    if(error==ERROR_ALREADY_EXISTS)throw HostAlreadyRunning{};
}
bool HasInitializedFormalRoot(const fs::path& local){
    auto localPins=Pin(local);auto root=local/L"zBox";if(!Exists(root))return false;auto pins=Pin(root);auto marker=root/L"initialization.json";if(!Exists(marker))return false;
    auto bytes=ReadSmall(marker);auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)Fail("invalid_formal_marker");struct Free{yyjson_doc* d;~Free(){yyjson_doc_free(d);}} free{doc};auto value=yyjson_doc_get_root(doc);
    if(!yyjson_is_obj(value)||yyjson_obj_size(value)!=5)Fail("invalid_formal_marker");
    std::set<std::string> keys;size_t index,max;yyjson_val *key,*item;yyjson_obj_foreach(value,index,max,key,item){std::string name(yyjson_get_str(key),yyjson_get_len(key));if(!keys.insert(name).second||(name!="schema"&&name!="kind"&&name!="root"&&name!="identity"&&name!="legacyIdentity"))Fail("invalid_formal_marker");}
    auto get=[&](const char* name){auto v=yyjson_obj_get(value,name);if(!yyjson_is_str(v))Fail("invalid_formal_marker");return std::string(yyjson_get_str(v),yyjson_get_len(v));};auto schema=yyjson_obj_get(value,"schema");
    if(!yyjson_is_uint(schema)||yyjson_get_uint(schema)!=1||get("kind")!="windows-formal-root"||get("root")!=Text(root)||get("identity")!=ObjectIdentity(pins.back().get()))Fail("invalid_formal_marker");
    ReadHostPreferences(root);return true;
}
fs::path InitializeFormalRoot(const HostInstanceGuard& guard,const fs::path& local,const fs::path& staging,
    const HostCompatibility& host,const std::vector<std::reference_wrapper<const PreparedPlugin>>& packages){
    (void)guard;auto localPins=Pin(local);TargetAbsent(local);auto stagePins=Pin(staging);
    auto localInfo=Info(localPins.back().get());for(auto& pin:stagePins){auto i=Info(pin.get());if(i.dwVolumeSerialNumber==localInfo.dwVolumeSerialNumber&&i.nFileIndexHigh==localInfo.nFileIndexHigh&&i.nFileIndexLow==localInfo.nFileIndexLow)Fail("staging_inside_data_root");}
    if(Info(stagePins.back().get()).dwVolumeSerialNumber!=localInfo.dwVolumeSerialNumber)Fail("initialization_cross_volume");
    PrivateSecurity security;GUID id{};if(FAILED(CoCreateGuid(&id)))Fail("preparation_id");wchar_t guidName[40]{};StringFromGUID2(id,guidName,40);
    auto candidate=staging/(std::wstring(L"initialization-")+guidName);
    if(!CreateDirectoryW(IoPath(candidate).c_str(),&security.attributes))Fail("preparation_create",GetLastError());
    bool committed=false;
    try{
        auto plan=packages.empty()?InitializationPlan{}:PlanInitialization(packages,host);
        for(const auto& app:plan.apps){
            if(app.payload!=PayloadReadiness::Compatible)Fail("initialization_payload_unavailable");
            for(const auto& p:packages)if(p.get().Manifest().id==app.id){
                PluginInstaller::Install(p.get(),candidate,host,InstallIntent::Install);
                PluginInstaller::SetEnabled(candidate,app.id,true);
            }
        }
        if(packages.empty())WriteNew(candidate/L"welcome.dat","pending");
        auto prefs=EncodeHostPreferences({});
        WriteNew(candidate/L"preferences.json",prefs);if(!CreateDirectoryW(IoPath(candidate/L"business").c_str(),nullptr))Fail("directory_create",GetLastError());
        std::string identity;{auto root=Open(candidate);identity=ObjectIdentity(root.get());}
        // Preserve the formal marker layout used by existing zBox installations.
        auto marker="{\"schema\":1,\"kind\":\"windows-formal-root\",\"root\":"+Quote(Text(local/L"zBox"))+",\"identity\":"+Quote(identity)+",\"legacyIdentity\":\"\"}\n";WriteNew(candidate/L"initialization.json",marker);
        Point("formal_prepared",candidate);
        if((packages.empty()&&ReadSmall(candidate/L"welcome.dat")!="pending")||ReadSmall(candidate/L"preferences.json")!=prefs||ReadSmall(candidate/L"initialization.json")!=marker)Fail("formal_metadata_changed");
        Tree final(candidate);
        for(const auto& item:fs::directory_iterator(IoPath(candidate))){auto name=item.path().filename();if((!packages.empty()||name!=L"welcome.dat")&&name!=L"preferences.json"&&name!=L"initialization.json"&&name!=L"business"&&name!=L"plugins"&&name!=L".install.lock")Fail("unexpected_formal_content");}
        Point("formal_before_commit",candidate);Tree(candidate).Same(final.nodes);TargetAbsent(local);final.handles.clear();
        if(!MoveFileExW(IoPath(candidate).c_str(),IoPath(local/L"zBox").c_str(),MOVEFILE_WRITE_THROUGH))Fail("formal_commit_failed",GetLastError());committed=true;Point("formal_committed",local/L"zBox");
        if(!HasInitializedFormalRoot(local))Fail("invalid_formal_marker");return local/L"zBox";
    }catch(FormalRootError& e){e.residualRoot=committed?local/L"zBox":candidate;throw;}
#ifdef ZBOX_FORMAL_ROOT_TESTING
    catch(const InstallError& e){std::fprintf(stderr,"formal install failure: code=%s win32=%lu\n",e.code.c_str(),static_cast<unsigned long>(e.win32Error));throw FormalRootError(committed?"formal_committed_check_pending":"formal_preparation_failed",committed?local/L"zBox":candidate);}
    catch(const PackageError& e){std::fprintf(stderr,"formal package failure: code=%s\n",e.code.c_str());throw FormalRootError(committed?"formal_committed_check_pending":"formal_preparation_failed",committed?local/L"zBox":candidate);}
    catch(const std::system_error& e){std::fprintf(stderr,"formal system failure: code=%d category=%s\n",e.code().value(),e.code().category().name());throw FormalRootError(committed?"formal_committed_check_pending":"formal_preparation_failed",committed?local/L"zBox":candidate);}
    catch(const std::exception& e){std::fprintf(stderr,"formal other standard failure: type=%s\n",typeid(e).name());throw FormalRootError(committed?"formal_committed_check_pending":"formal_preparation_failed",committed?local/L"zBox":candidate);}
#endif
    catch(...){throw FormalRootError(committed?"formal_committed_check_pending":"formal_preparation_failed",committed?local/L"zBox":candidate);}
}
#ifdef ZBOX_FORMAL_ROOT_TESTING
void SetFormalRootTestHook(FormalRootTestHook value){hook=std::move(value);}
#endif
}
