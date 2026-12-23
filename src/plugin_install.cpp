#include "io_path.hpp"
#include "plugin_install.hpp"
#include "common.hpp"
#include "yyjson.h"
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <set>
#include <functional>
#include <exception>

namespace zbox {
namespace fs=std::filesystem;
InstallError::InstallError(std::string reason,fs::path pending,uint32_t nativeError)
    :std::runtime_error(reason+(nativeError?" (Win32 "+std::to_string(nativeError)+")":"")),code(std::move(reason)),transaction(std::move(pending)),win32Error(nativeError) {}
namespace {
constexpr size_t RecordLimit=8*1024*1024,JournalLimit=16*1024*1024;
[[noreturn]] void Fail(const char* code) { throw InstallError(code); }
#ifdef ZBOX_INSTALL_TESTING
thread_local InstallTestHook hook;
void Point(const char* name) { if(hook) hook(name); }
#else
void Point(const char*) {}
#endif
std::string Narrow(const fs::path& path) {
    auto value=path.generic_u8string(); return {reinterpret_cast<const char*>(value.data()),value.size()};
}
fs::path Path(const std::string& text) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()),text.size())); }
void ID(const std::string& id) {
    if(id.empty()||id.size()>100||id.front()<'a'||id.front()>'z'||id.find('.')==std::string::npos) Fail("invalid_id");
    bool separator=false;
    for(char c:id) { bool next=c=='.'||c=='-'; if((next&&separator)||(!next&&!(c>='a'&&c<='z')&&!(c>='0'&&c<='9'))) Fail("invalid_id"); separator=next; }
    if(separator) Fail("invalid_id");
    ValidatePluginRelativePath(id,"install.id");
}
BY_HANDLE_FILE_INFORMATION Info(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION i{};
    if(!GetFileInformationByHandle(h,&i)||GetFileType(h)!=FILE_TYPE_DISK||
        (i.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))||
        (!(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&i.nNumberOfLinks!=1)) Fail("unsafe_object");
    return i;
}
Handle Open(const fs::path& path,bool remove=false,bool stable=false,bool shareDelete=true) {
    Handle h(CreateFileW(IoPath(path).c_str(),(stable?FILE_READ_ATTRIBUTES:GENERIC_READ)|(remove?DELETE:0),FILE_SHARE_READ|(stable||!shareDelete?0:FILE_SHARE_DELETE),nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!h) Fail("object_locked_or_missing"); Info(h.get()); return h;
}
bool Exists(const fs::path& path) {
    auto attr=GetFileAttributesW(IoPath(path).c_str()); if(attr!=INVALID_FILE_ATTRIBUTES) return true;
    auto error=GetLastError(); if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND) return false;
    Fail("path_status");
}
std::string Identity(const BY_HANDLE_FILE_INFORMATION& i) {
    return std::to_string(i.dwVolumeSerialNumber)+":"+std::to_string(i.nFileIndexHigh)+":"+std::to_string(i.nFileIndexLow);
}
std::string ReadBytes(HANDLE h,size_t limit) {
    auto i=Info(h); uint64_t size=(uint64_t(i.nFileSizeHigh)<<32)|i.nFileSizeLow;
    if(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY||size>limit) Fail("metadata_size");
    LARGE_INTEGER zero{}; if(!SetFilePointerEx(h,zero,nullptr,FILE_BEGIN)) Fail("read_seek");
    std::string text(static_cast<size_t>(size),'\0'); DWORD read=0;
    if(!ReadFile(h,text.data(),static_cast<DWORD>(text.size()),&read,nullptr)||read!=text.size()) Fail("read_failed");
    return text;
}
std::string ReadBytes(const fs::path& path,size_t limit) { auto h=Open(path); return ReadBytes(h.get(),limit); }
std::string Digest(HANDLE file) {
    BCRYPT_ALG_HANDLE alg{}; BCRYPT_HASH_HANDLE hash{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) Fail("hash_failed");
    struct Guard { BCRYPT_ALG_HANDLE a; BCRYPT_HASH_HANDLE& h; ~Guard(){if(h) BCryptDestroyHash(h); BCryptCloseAlgorithmProvider(a,0);} } guard{alg,hash};
    if(BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)<0) Fail("hash_failed");
    LARGE_INTEGER zero{}; if(!SetFilePointerEx(file,zero,nullptr,FILE_BEGIN)) Fail("read_seek");
    std::array<unsigned char,65536> buffer{}; DWORD count=0;
    do {
        if(!ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&count,nullptr)) Fail("read_failed");
        if(count&&BCryptHashData(hash,buffer.data(),count,0)<0) Fail("hash_failed");
    } while(count);
    std::array<unsigned char,32> digest{};
    if(BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)<0) Fail("hash_failed");
    std::string result; const char* hex="0123456789abcdef";
    for(auto byte:digest){result+=hex[byte>>4];result+=hex[byte&15];} return result;
}
void Write(const fs::path& path,const std::string& text,const char* point) {
    Handle h(CreateFileW(IoPath(path).c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr));
    if(!h) Fail("write_create"); DWORD written=0;
    try {
        if(!WriteFile(h.get(),text.data(),static_cast<DWORD>(text.size()),&written,nullptr)||written!=text.size()) Fail("write_failed");
        Point(point); if(!FlushFileBuffers(h.get())) Fail("write_flush");
    } catch(...) { FILE_DISPOSITION_INFO disposition{TRUE}; SetFileInformationByHandle(h.get(),FileDispositionInfo,&disposition,sizeof(disposition)); throw; }
}
void Erase(HANDLE h) { FILE_DISPOSITION_INFO disposition{TRUE}; if(!SetFileInformationByHandle(h,FileDispositionInfo,&disposition,sizeof(disposition))) Fail("cleanup_failed"); }
void EraseFile(const fs::path& path) { auto h=Open(path,true); Erase(h.get()); }
std::string Quote(const std::string& value) {
    std::string out="\""; const char* hex="0123456789abcdef";
    for(unsigned char c:value) { if(c=='"'||c=='\\'){out+='\\';out+=c;} else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];} else out+=c; } return out+'"';
}
struct Json {
    yyjson_doc* doc=nullptr;
    explicit Json(const std::string& text) { doc=yyjson_read(text.data(),text.size(),0); if(!doc) Fail("invalid_metadata"); }
    ~Json(){yyjson_doc_free(doc);} yyjson_val* Root(){return yyjson_doc_get_root(doc);}
};
void Keys(yyjson_val* object,std::initializer_list<const char*> keys) {
    if(!yyjson_is_obj(object)||yyjson_obj_size(object)!=keys.size()) Fail("metadata_fields");
    std::set<std::string> seen; size_t index,max; yyjson_val *key,*value;
    yyjson_obj_foreach(object,index,max,key,value) {
        (void)value; std::string name(yyjson_get_str(key),yyjson_get_len(key));
        if(!seen.insert(name).second||std::none_of(keys.begin(),keys.end(),[&](const char* k){return name==k;})) Fail("metadata_fields");
    }
}
std::string Text(yyjson_val* object,const char* key) {
    auto v=yyjson_obj_get(object,key); if(!yyjson_is_str(v)) Fail("metadata_type"); return {yyjson_get_str(v),yyjson_get_len(v)};
}
bool Bool(yyjson_val* object,const char* key) { auto v=yyjson_obj_get(object,key); if(!yyjson_is_bool(v)) Fail("metadata_type"); return yyjson_get_bool(v); }
void Schema(yyjson_val* object) { auto v=yyjson_obj_get(object,"schema"); if(!yyjson_is_uint(v)||yyjson_get_uint(v)!=1) Fail("metadata_schema"); }
struct Node { std::string path,identity,sha; bool directory=false; uint64_t size=0; };
using Inventory=std::map<std::string,Node>;
// A complete generation can additionally hold active.zbox, previous.zbox and opened.
// The payload still has the original package limits. Keep metadata bounds separate.
constexpr uint64_t GenerationLimit=PluginExpandedLimit+RecordLimit+2*PluginArchiveLimit;
constexpr uint32_t GenerationEntries=PluginEntryLimit+6;
enum class InventoryRoot { Generation, Payload };
void CheckInventoryPath(const std::string& path,InventoryRoot scope,const char* field){
    if(path.empty())return;
    // Only the installer-owned prefix is outside the package's 1024-byte
    // limit. A directory called "current" inside the archive still counts.
    constexpr std::string_view prefix="current/";
    if(scope==InventoryRoot::Generation&&path.starts_with(prefix))
        ValidatePluginRelativePath(path.substr(prefix.size()),field);
    else ValidatePluginRelativePath(path,field);
}
struct Tree {
    fs::path root;
    Inventory nodes;
    std::map<std::string,Handle> handles;
    uint64_t bytes=0;
    bool removable,pinned;
    InventoryRoot scope;
    explicit Tree(const fs::path& path,bool remove=true,bool pin=false,InventoryRoot base=InventoryRoot::Generation)
        :root(path),removable(remove),pinned(pin),scope(base) { if(Exists(root)) Scan(""); }
    void Scan(const std::string& relative) {
        if(nodes.size()>=GenerationEntries) Fail("tree_budget");
        CheckInventoryPath(relative,scope,"install.path");
        auto path=relative.empty()?root:root/Path(relative); auto h=Open(path,removable,false,!pinned); auto info=Info(h.get());
        Node node{relative,Identity(info),"",(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow};
        if(node.directory) node.size=0;
        else { bytes+=node.size; if(bytes>GenerationLimit) Fail("tree_budget"); node.sha=Digest(h.get()); }
        nodes.emplace(relative,node); handles.emplace(relative,std::move(h));
        if(node.directory) for(const auto& item:fs::directory_iterator(IoPath(path))) Scan(relative.empty()?Narrow(item.path().filename()):relative+"/"+Narrow(item.path().filename()));
    }
    void Check(const Inventory& expected,bool missing=false) const {
        if(!missing&&nodes.size()!=expected.size()) Fail("tree_changed");
        for(const auto& [key,n]:nodes) {
            auto it=expected.find(key); if(it==expected.end()) Fail("unknown_content"); const auto& e=it->second;
            if(n.identity!=e.identity||n.directory!=e.directory||n.size!=e.size||n.sha!=e.sha) Fail("tree_changed");
        }
    }
    void Remove(const Inventory& expected) {
        Check(expected,true); // Validate everything before deleting anything.
        for(auto it=handles.rbegin();it!=handles.rend();++it){Erase(it->second.get());it->second.reset();Point("cleanup_entry");}
    }
};
std::string Encode(const Inventory& inventory) {
    std::string out="[";
    for(const auto& [key,n]:inventory) { if(out.size()>1) out+=','; out+="{\"path\":"+Quote(key)+",\"identity\":"+Quote(n.identity)+",\"directory\":"+(n.directory?"true":"false")+",\"size\":"+std::to_string(n.size)+",\"sha256\":"+Quote(n.sha)+"}"; } return out+"]";
}
Inventory Decode(yyjson_val* array,bool directoryRoot=true,bool payload=false) {
    const auto budget=payload?PluginExpandedLimit:GenerationLimit;
    if(!yyjson_is_arr(array)||yyjson_arr_size(array)>(payload?PluginEntryLimit+1:GenerationEntries)) Fail("inventory_budget");
    Inventory result; size_t index,max; yyjson_val* item; uint64_t total=0;
    yyjson_arr_foreach(array,index,max,item) {
        Keys(item,{"path","identity","directory","size","sha256"});
        Node n{Text(item,"path"),Text(item,"identity"),Text(item,"sha256"),Bool(item,"directory"),0};
        CheckInventoryPath(n.path,payload?InventoryRoot::Payload:InventoryRoot::Generation,"journal.path");
        auto size=yyjson_obj_get(item,"size"); if(!yyjson_is_uint(size)) Fail("metadata_type"); n.size=yyjson_get_uint(size);
        if(n.size>budget||total>budget-n.size) Fail("inventory_budget"); total+=n.size;
        if(n.identity.empty()||n.identity.size()>40||n.identity.find_first_not_of("0123456789:")!=std::string::npos||
            (n.directory?(n.size!=0||!n.sha.empty()):(n.sha.size()!=64||n.sha.find_first_not_of("0123456789abcdef")!=std::string::npos))) Fail("invalid_inventory");
        if(!result.emplace(n.path,n).second) Fail("duplicate_inventory");
    }
    if(!result.empty()&&(!result.contains("")||result.at("").directory!=directoryRoot)) Fail("invalid_inventory"); return result;
}
struct Record { InstalledPlugin value; Inventory files; };
bool ValidHash(const std::string& value){
    return value.size()==64&&value.find_first_not_of("0123456789abcdef")==std::string::npos;
}
void CheckGrants(const std::vector<std::string>& grants,yyjson_val* manifest){
    auto declared=yyjson_obj_get(manifest,"capabilities");
    if(!yyjson_is_arr(declared)||grants.size()>6)Fail("invalid_grants");
    std::set<std::string> available;
    size_t i,n;yyjson_val* value;
    yyjson_arr_foreach(declared,i,n,value){
        if(!yyjson_is_str(value))Fail("invalid_grants");
        available.emplace(yyjson_get_str(value),yyjson_get_len(value));
    }
    for(const auto& name:grants)if(!available.erase(name))Fail("invalid_grants");
}
void ReadOffline(InstalledPlugin& r,yyjson_val* offline){
    const bool hasHighestHash=yyjson_obj_get(offline,"highestSha256")!=nullptr;
    if(hasHighestHash)Keys(offline,{"grants","dataVersion","highestVersion","highestSha256","previousVersion","previousSha256"});
    else Keys(offline,{"grants","dataVersion","highestVersion","previousVersion","previousSha256"});
    if(r.source!=PackageSource::LocalImport)Fail("record_source");
    r.previousVersion=Text(offline,"previousVersion");r.previousSha256=Text(offline,"previousSha256");
    r.highestVersion=Text(offline,"highestVersion");
    if(ComparePluginVersions(r.highestVersion,r.version)<0)Fail("record_version");
    // Older receipts stored only the maximum version. Never infer the hash
    // of a different version from the current package after a rollback.
    if(hasHighestHash){
        r.highestSha256=Text(offline,"highestSha256");
        if(!ValidHash(r.highestSha256)||(r.highestVersion==r.version&&r.highestSha256!=r.sha256))Fail("record_hash");
    }else if(r.highestVersion==r.version)r.highestSha256=r.sha256;
    if(!r.previousVersion.empty()){
        if(!r.installed||!ValidHash(r.previousSha256)||ComparePluginVersions(r.previousVersion,r.version)>=0)Fail("record_version");
    }else if(!r.previousSha256.empty())Fail("record_hash");
    auto data=yyjson_obj_get(offline,"dataVersion");
    if(!yyjson_is_uint(data)||!yyjson_get_uint(data)||yyjson_get_uint(data)>INT64_MAX)Fail("record_data_version");
    r.dataVersion=yyjson_get_sint(data);
    auto grants=yyjson_obj_get(offline,"grants");
    if(!yyjson_is_arr(grants)||yyjson_arr_size(grants)>6||(!r.installed&&yyjson_arr_size(grants)))Fail("invalid_grants");
    size_t i,n;yyjson_val* entry;
    yyjson_arr_foreach(grants,i,n,entry){
        if(!yyjson_is_str(entry))Fail("invalid_grants");
        r.grants.emplace_back(yyjson_get_str(entry),yyjson_get_len(entry));
    }
}
Record ReadRecord(const fs::path& generation,const std::string& id,const PluginInstaller::ManifestVisitor& visit={},
                  const PreparedPlugin* original=nullptr) {
    auto generationLock=Open(generation,false,true);
    if(!(Info(generationLock.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) Fail("invalid_generation");
    auto registration=Open(generation/L"record.json",false,false,!visit);
    Json json(ReadBytes(registration.get(),RecordLimit)); auto root=json.Root();
    auto offline=yyjson_obj_get(root,"offline");
    if(offline)Keys(root,{"schema","id","version","sha256","source","enabled","installed","files","offline"});
    else Keys(root,{"schema","id","version","sha256","source","enabled","installed","files"});
    Schema(root);
    Record record; auto& r=record.value; r.id=Text(root,"id"); ID(r.id); if(r.id!=id) Fail("record_id");
    r.version=Text(root,"version"); ComparePluginVersions(r.version,r.version); r.sha256=Text(root,"sha256");
    if(!ValidHash(r.sha256)) Fail("record_hash");
    auto source=Text(root,"source"); if(source!="bundled"&&source!="local") Fail("record_source"); r.source=source=="bundled"?PackageSource::Bundled:PackageSource::LocalImport;
    if(r.source==PackageSource::LocalImport&&(id.starts_with("official.")||id.starts_with("dev."))) Fail("record_source");
    r.enabled=Bool(root,"enabled"); r.installed=Bool(root,"installed"); record.files=Decode(yyjson_obj_get(root,"files"),true,true);
    if(offline)ReadOffline(r,offline);
    if(r.installed==record.files.empty()||(!r.installed&&r.enabled)) Fail("record_state");
    const bool exact=original&&offline&&r.installed&&
        original->Manifest().schemaVersion==3&&original->Manifest().id==id&&original->Manifest().version==r.version&&
        original->Manifest().dataVersion==r.dataVersion&&original->Sha256()==r.sha256;
    bool activeArchive=false,previousArchive=false;
    for(const auto& item:fs::directory_iterator(IoPath(generation))){
        auto name=item.path().filename();
        if(name==L"record.json"||name==L"current")continue;
        if(offline&&r.installed){
            if(name==L"active.zbox"||(name==L"previous.zbox"&&!r.previousVersion.empty())){
                auto file=Open(generation/name,false,true);
                const auto info=Info(file.get());
                if((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||info.nFileSizeHigh||
                   info.nFileSizeLow>PluginArchiveLimit)Fail("invalid_archive");
                if(!info.nFileSizeLow&&!(exact&&name==L"active.zbox"))Fail("invalid_archive");
                if(name==L"active.zbox")activeArchive=info.nFileSizeLow!=0;
                else previousArchive=true;
                continue;
            }
            if(name==L"opened"){ReadBytes(generation/L"opened",0);r.opened=true;continue;}
        }
        Fail("unknown_content");
    }
    // A missing checkpoint must not prevent managing the live payload. Never
    // offer or promote an absent archive. The hash is checked before use.
    if(!activeArchive)r.opened=false;
    if(!previousArchive){r.previousVersion.clear();r.previousSha256.clear();}
    Tree current(generation/L"current",false,static_cast<bool>(visit),InventoryRoot::Payload);
    if(exact){
        // Only explicit reimport of identical v3 bytes can repair missing or
        // damaged files. Unknown entries, special files and links still fail.
        r.needsRepair=!activeArchive||PluginArchiveSha256(generation/L"active.zbox")!=r.sha256||
            current.nodes.size()!=record.files.size();
        for(const auto& [path,node]:current.nodes){
            auto expected=record.files.find(path);
            if(expected==record.files.end()||expected->second.directory!=node.directory)Fail("unknown_content");
            const auto& saved=expected->second;
            if(saved.identity!=node.identity||saved.size!=node.size||saved.sha!=node.sha)r.needsRepair=true;
        }
        if(r.needsRepair){
            const auto& app=original->Manifest();
            std::set<std::string> available(app.capabilities.begin(),app.capabilities.end());
            for(const auto& grant:r.grants)if(!available.erase(grant))Fail("invalid_grants");
            r.runtime=app.runtime;
            r.storageDirectories=app.web->storageDirectories;
            record.files=std::move(current.nodes);
            return record;
        }
    }
    current.Check(record.files);
    if(r.installed) {
        auto found=current.handles.find("manifest.json"); if(found==current.handles.end()) Fail("record_manifest_mismatch");
        auto bytes=ReadBytes(found->second.get(),65536);
        Json manifest(bytes);
        if(Text(manifest.Root(),"id")!=r.id||Text(manifest.Root(),"version")!=r.version) Fail("record_manifest_mismatch");
        r.runtime=Text(manifest.Root(),"runtime");
        if((yyjson_get_uint(yyjson_obj_get(manifest.Root(),"schemaVersion"))==3)!=(offline!=nullptr))Fail("record_manifest_mismatch");
        if(offline){
            auto data=yyjson_obj_get(manifest.Root(),"dataVersion");
            if((data?yyjson_get_sint(data):1)!=r.dataVersion)Fail("record_data_version");
            CheckGrants(r.grants,manifest.Root());
            auto dirs=yyjson_obj_get(yyjson_obj_get(manifest.Root(),"web"),"storageDirectories");
            if(dirs){
                if(!yyjson_is_arr(dirs)||yyjson_arr_size(dirs)>16)Fail("record_manifest_mismatch");
                size_t i,n;yyjson_val* item;
                yyjson_arr_foreach(dirs,i,n,item){
                    if(!yyjson_is_str(item))Fail("record_manifest_mismatch");
                    r.storageDirectories.emplace_back(yyjson_get_str(item),yyjson_get_len(item));
                }
            }
        }
        if(visit)visit(r,bytes,generation/L"current");
    }
    return record;
}
std::string EncodeRecord(const InstalledPlugin& r,const Inventory& files) {
    std::string extra;
    if(r.dataVersion){
        extra=",\"offline\":{\"dataVersion\":"+std::to_string(r.dataVersion)+",\"highestVersion\":"+Quote(r.highestVersion)+
              (r.highestVersion==r.version||r.highestSha256.empty()?"":",\"highestSha256\":"+Quote(r.highestSha256))+
              ",\"previousVersion\":"+Quote(r.previousVersion)+",\"previousSha256\":"+Quote(r.previousSha256)+",\"grants\":[";
        for(size_t i=0;i<r.grants.size();++i){if(i)extra+=',';extra+=Quote(r.grants[i]);}
        extra+="]}";
    }
    return "{\"schema\":1,\"id\":"+Quote(r.id)+",\"version\":"+Quote(r.version)+",\"sha256\":"+Quote(r.sha256)+",\"source\":"+
        Quote(r.source==PackageSource::Bundled?"bundled":"local")+",\"enabled\":"+(r.enabled?"true":"false")+",\"installed\":"+(r.installed?"true":"false")+",\"files\":"+Encode(files)+extra+"}";
}
struct Context {
    fs::path plugins,transactions; Handle root,lock,pluginHandle,transactionHandle;
    explicit Context(const fs::path& path) {
        if(!path.is_absolute()||path!=path.lexically_normal()) Fail("invalid_root");
        if(GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED) Fail("unsupported_volume");
        root=Open(path,false,true); if(!(Info(root.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) Fail("invalid_root");
        wchar_t type[64]{}; if(!GetVolumeInformationByHandleW(root.get(),nullptr,0,nullptr,nullptr,nullptr,type,64)||std::wstring(type)!=L"NTFS") Fail("unsupported_volume");
        lock=Handle(CreateFileW(IoPath(path/L".install.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(!lock) Fail("installer_busy"); Info(lock.get());
        plugins=path/L"plugins"; transactions=plugins/L".transactions";
        if(!CreateDirectoryW(IoPath(plugins).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS) Fail("directory_create");
        pluginHandle=Open(plugins,false,true);
        if(!CreateDirectoryW(IoPath(transactions).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS) Fail("directory_create");
        transactionHandle=Open(transactions,false,true);
        if(!(Info(pluginHandle.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||!(Info(transactionHandle.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) Fail("invalid_root");
    }
};
// Empty files persist; only the live exclusive handle grants run ownership.
// Acquired while Context.lock is held, then retained without the global lock.
struct RunGuard {
    Handle directory,file;
    RunGuard(Context& context,const std::string& id,const char* busyCode) {
        auto path=context.plugins/L".runs";
        if(!CreateDirectoryW(IoPath(path).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)Fail("directory_create");
        directory=Open(path,false,true);
        if(!(Info(directory.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))Fail("unsafe_object");
        file=Handle(CreateFileW(IoPath(path/Path(id+".lock")).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(!file) {
            if(GetLastError()==ERROR_SHARING_VIOLATION)Fail(busyCode);
            Fail("run_lock_failed");
        }
        auto info=Info(file.get());
        if((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||info.nFileSizeHigh||info.nFileSizeLow)Fail("invalid_run_lock");
    }
};
void Move(const fs::path& from,const fs::path& to,const Inventory& expected) {
    if(Exists(to)) Fail("destination_exists");
    { Tree check(from); check.Check(expected); } // Close descendant handles for Windows directory rename.
    if(!MoveFileExW(IoPath(from).c_str(),IoPath(to).c_str(),MOVEFILE_WRITE_THROUGH)) throw InstallError("rename_failed",{},GetLastError());
    Tree check(to); check.Check(expected);
}
void TxContents(const fs::path& tx) {
    for(const auto& item:fs::directory_iterator(IoPath(tx))) {
        auto name=item.path().filename(); if(name!=L"next"&&name!=L"old"&&name!=L"journal.json") Fail("unknown_transaction_content");
    }
}
void RemoveEmptyTransaction(const fs::path& tx,Handle& guard) {
    auto identity=Identity(Info(guard.get())); guard.reset();
    auto remove=Open(tx,true,true);
    if(Identity(Info(remove.get()))!=identity||!fs::is_empty(IoPath(tx))) Fail("transaction_changed");
    Erase(remove.get());
}
// State transactions replace only record.json. The replacement is the commit
// point; current is always the complete old or new file, never an in-place edit.
void RecoverEnabled(const fs::path& tx,const fs::path& current,const std::string& id,yyjson_val* object,Handle& txLock) {
    Keys(object,{"schema","id","operation","next","old"});Schema(object);
    if(Text(object,"id")!=id)Fail("journal_id");
    if(Text(object,"operation")!="enabled")Fail("journal_operation");
    auto next=Decode(yyjson_obj_get(object,"next"),false),old=Decode(yyjson_obj_get(object,"old"),false);
    if(next.size()!=1||old.size()!=1||next.at("").size>RecordLimit||old.at("").size>RecordLimit||
        next.at("").identity==old.at("").identity)Fail("invalid_inventory");
    if(Exists(tx/L"old"))Fail("unknown_transaction_content");
    Tree active(current/L"record.json",false);
    if(active.nodes.empty())Fail("state_record_missing");
    bool committed=active.nodes.at("").identity==next.at("").identity;
    active.Check(committed?next:old);
    ReadRecord(current,id); // Validate the surviving registration and payload.
    Tree staged(tx/L"next");
    if(committed&&!staged.nodes.empty())Fail("transaction_conflict");
    staged.Remove(next); // An absent candidate also covers interrupted cleanup.
    Point("state_cleanup");
    TxContents(tx);if(Exists(tx/L"next")||Exists(tx/L"old"))Fail("cleanup_failed");
    EraseFile(tx/L"journal.json");RemoveEmptyTransaction(tx,txLock);
}
void ArchiveSupersededTransaction(const fs::path& tx,const fs::path& current,const std::string& id,
                                  const Inventory& old,const Inventory& next,Handle& txLock) {
    const auto oldPath=tx/L"old",nextPath=tx/L"next";
    Tree(oldPath,false).Check(old);
    Tree(nextPath,false).Check(next);
    const auto installed=ReadRecord(current,id).value;
    const auto backup=ReadRecord(oldPath,id).value;
    const auto candidate=ReadRecord(nextPath,id).value;
    for(const auto& record:{installed,backup,candidate})
        if(!record.installed||record.source!=PackageSource::Bundled)Fail("tree_changed");
    if(ComparePluginVersions(installed.version,backup.version)<=0||
       ComparePluginVersions(installed.version,candidate.version)<=0)Fail("tree_changed");

    // Both sides of this older update are intact. Keep them and their journal together.
    const auto archive=current.parent_path().parent_path()/L"retired-plugin-transactions";
    if(!CreateDirectoryW(IoPath(archive).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)Fail("directory_create");
    auto archiveLock=Open(archive,false,true);
    if(!(Info(archiveLock.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))Fail("invalid_root");
    auto identity=Identity(Info(txLock.get()));
    auto suffix=identity;
    std::replace(suffix.begin(),suffix.end(),':','-');
    const auto destination=IoPath(archive/Path(id+"-"+suffix)).wstring();
    txLock.reset();
    auto transaction=Open(tx,true,true);
    if(Identity(Info(transaction.get()))!=identity)Fail("transaction_changed");
    const DWORD nameBytes=static_cast<DWORD>(destination.size()*sizeof(wchar_t));
    std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO)+nameBytes);
    auto rename=reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    rename->FileNameLength=nameBytes;
    std::copy(destination.begin(),destination.end(),rename->FileName);
    if(!SetFileInformationByHandle(transaction.get(),FileRenameInfo,rename,static_cast<DWORD>(buffer.size())))
        throw InstallError("rename_failed",tx,GetLastError());
}
void RecoverLocked(Context& context,const std::string& id) {
    const auto tx=context.transactions/Path(id),current=context.plugins/Path(id);
    if(!Exists(tx)) return;
    auto txLock=Open(tx,false,true); TxContents(tx);
    if(!Exists(tx/L"journal.json")) {
        if(fs::is_empty(IoPath(tx))) { RemoveEmptyTransaction(tx,txLock); return; }
        throw InstallError("preparation_incomplete",tx);
    }
    auto bytes=ReadBytes(tx/L"journal.json",JournalLimit);
    constexpr std::string_view marker="\nCOMMIT\n";
    bool committed=bytes.ends_with(marker); if(committed) bytes.resize(bytes.size()-marker.size());
    Json json(bytes); auto object=json.Root();
    if(yyjson_obj_get(object,"operation")) {
        if(committed)Fail("metadata_fields");
        RecoverEnabled(tx,current,id,object,txLock);return;
    }
    Keys(object,{"schema","id","next","old"}); Schema(object); if(Text(object,"id")!=id) Fail("journal_id");
    auto next=Decode(yyjson_obj_get(object,"next")),old=Decode(yyjson_obj_get(object,"old")); if(next.empty()) Fail("invalid_inventory");
    if(committed) {
        Tree installed(current); installed.Check(next);
        if(Exists(tx/L"next")) Fail("transaction_conflict");
        Tree backup(tx/L"old"); backup.Remove(old);
    } else {
        if(Exists(current)) {
            Tree active(current); auto identity=active.nodes.at("").identity;
            if(identity==next.at("").identity) { active.Check(next); active.handles.clear(); Move(current,tx/L"next",next); Point("rollback_new"); }
            else if(!old.empty()&&identity!=old.at("").identity&&Exists(tx/L"old")&&Exists(tx/L"next")) {
                active.handles.clear();
                ArchiveSupersededTransaction(tx,current,id,old,next,txLock);
                return;
            }
            else active.Check(old);
        }
        if(Exists(tx/L"old")) { Move(tx/L"old",current,old); Point("rollback_old"); }
        { Tree restored(current); restored.Check(old); }
        Tree staged(tx/L"next"); staged.Remove(next);
    }
    Point("cleanup");
    // Keep the journal until all owned generations have been removed/restored.
    TxContents(tx); if(Exists(tx/L"old")||Exists(tx/L"next")) Fail("cleanup_failed");
    EraseFile(tx/L"journal.json"); RemoveEmptyTransaction(tx,txLock);
}
}
#ifdef ZBOX_INSTALL_TESTING
void SetInstallTestHook(InstallTestHook value) { hook=std::move(value); }
#endif
struct InstalledPluginLease::State {
    Context context;
    RunGuard run;
    std::unique_ptr<Tree> generation;
    PluginManifest manifest;
    fs::path executable;
    bool opened=false;
    State(const fs::path& root,const std::string& id,const HostCompatibility& host)
        :context(root),run(context,id,"already_running") {
        RecoverLocked(context,id);
        auto path=context.plugins/Path(id);
        if(!Exists(path))Fail("not_installed");
        generation=std::make_unique<Tree>(path,false,true);
        auto record=ReadRecord(path,id).value;
        opened=record.opened;
        if(!record.installed)Fail("not_installed");
        if(!record.enabled)Fail("disabled");
        auto current=path/L"current";
        manifest=ReadPluginManifest(ReadBytes(current/L"manifest.json",65536),host,record.source,current);
        executable=current/Path(manifest.entry);
        // Per-ID lease + pinned payload remain held. Other IDs may now proceed.
        context.lock.reset();
    }
};
InstalledPluginLease::InstalledPluginLease(std::unique_ptr<State> state):state_(std::move(state)){}
InstalledPluginLease::~InstalledPluginLease()=default;
void InstalledPluginLease::MarkOpened() noexcept {
    if(state_->manifest.schemaVersion!=3||state_->opened)return;
    // The lease pins this generation and excludes updates. A missing marker
    // (including after a failed write) cannot promote a broken update to backup.
    try{
        Write(state_->generation->root/L"opened","","first_open");
        state_->opened=true;
    }catch(...){ /* A checkpoint is optional. The window has already opened. */ }
}
InstalledPluginLease::InstalledPluginLease(InstalledPluginLease&&) noexcept=default;
const PluginManifest& InstalledPluginLease::Manifest() const{return state_->manifest;}
const fs::path& InstalledPluginLease::Executable() const{return state_->executable;}
InstalledPluginLease PluginInstaller::AcquireForRun(const fs::path& root,const std::string& id,const HostCompatibility& host) {
    ID(id);return InstalledPluginLease(std::make_unique<InstalledPluginLease::State>(root,id,host));
}
void PluginInstaller::Recover(const fs::path& root,const std::string& id) {
    ID(id); Context context(root);
    RunGuard run(context,id,"running_update_requires_close");
    try { RecoverLocked(context,id); } catch(const InstallError& e){throw InstallError(e.code,context.transactions/Path(id),e.win32Error);}
}
std::optional<InstalledPlugin> PluginInstaller::Read(const fs::path& root,const std::string& id) {
    return Inspect(root,id,{});
}
std::optional<InstalledPlugin> PluginInstaller::Inspect(const fs::path& root,const std::string& id,const ManifestVisitor& visit) {
    ID(id); Context context(root);
    if(Exists(context.transactions/Path(id))) {RunGuard run(context,id,"running_update_requires_close");RecoverLocked(context,id);}
    auto path=context.plugins/Path(id);
    if(!Exists(path)) return {}; return ReadRecord(path,id,visit).value;
}
PluginManifest PluginInstaller::Describe(const fs::path& root,const std::string& id,const HostCompatibility& host){
    std::optional<PluginManifest> manifest;
    Inspect(root,id,[&](const InstalledPlugin& state,const std::string& bytes,const fs::path& current){
        manifest=ReadPluginManifest(bytes,host,state.source,current);
    });
    if(!manifest)Fail("not_installed");
    return std::move(*manifest);
}
std::vector<std::string> PluginInstaller::InstalledIDs(const fs::path& root,std::map<std::string,std::string>* failures){
    std::vector<std::string> ids;
    for(auto& record:InstalledRecords(root,failures))ids.push_back(std::move(record.id));
    return ids;
}
std::vector<InstalledPlugin> PluginInstaller::InstalledRecords(const fs::path& root,std::map<std::string,std::string>* failures,const ManifestVisitor& visit){
    Context context(root);std::set<std::string> ids;std::vector<InstalledPlugin> result;
    for(const auto& item:fs::directory_iterator(IoPath(context.transactions)))ids.insert(Narrow(item.path().filename()));
    for(const auto& item:fs::directory_iterator(IoPath(context.plugins))){auto id=Narrow(item.path().filename());if(id!=".runs"&&id!=".transactions")ids.insert(id);}
    for(const auto& id:ids){try{ID(id);if(Exists(context.transactions/Path(id))){RunGuard run(context,id,"running_update_requires_close");RecoverLocked(context,id);}auto path=context.plugins/Path(id);if(Exists(path)){auto state=ReadRecord(path,id,visit).value;if(state.installed)result.push_back(std::move(state));}}catch(const InstallError& error){if(!failures)throw;(*failures)[id]=error.code;}}
    return result;
}

namespace {
InstalledPlugin SetStateLocked(Context& context,const std::string& id,std::optional<bool> enabled,
                               const std::vector<std::string>* grants=nullptr) {
    RecoverLocked(context,id);
    auto current=context.plugins/Path(id),tx=context.transactions/Path(id),recordPath=current/L"record.json";
    if(!Exists(current))Fail("not_installed");
    auto generation=Open(current,false,true);auto record=ReadRecord(current,id);
    if(!record.value.installed)Fail("not_installed");
    if(enabled&&record.value.enabled==*enabled)return record.value;
    Tree payload(current/L"current",false,true,InventoryRoot::Payload);payload.Check(record.files);
    if(grants){
        if(!record.value.dataVersion)Fail("invalid_grants");
        Json manifest(ReadBytes(payload.handles.at("manifest.json").get(),65536));
        CheckGrants(*grants,manifest.Root());
        if(record.value.grants==*grants)return record.value;
        record.value.grants=*grants;
    }
    Tree old(recordPath,false);
    if(enabled)record.value.enabled=*enabled;
    auto text=EncodeRecord(record.value,record.files);if(text.size()>RecordLimit)Fail("metadata_size");
    if(!CreateDirectoryW(IoPath(tx).c_str(),nullptr))Fail("transaction_exists");
    Inventory next;bool journalReady=false,committed=false;
    try {
        Write(tx/L"next",text,"state_record_write");
        {Tree staged(tx/L"next");next=staged.nodes;}Point("state_prepared");
        auto journal="{\"schema\":1,\"id\":"+Quote(id)+",\"operation\":\"enabled\",\"next\":"+Encode(next)+",\"old\":"+Encode(old.nodes)+"}";
        Write(tx/L"journal.json",journal,"state_journal_write");journalReady=true;Point("state_journaled");
        {Tree active(recordPath,false);active.Check(old.nodes);Tree staged(tx/L"next");staged.Check(next);}
        old.handles.clear(); // Windows replacement requires releasing our target handle.
        Point("state_before_replace");
        if(!MoveFileExW(IoPath(tx/L"next").c_str(),IoPath(recordPath).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw InstallError("state_replace_failed",tx,GetLastError());
        committed=true;Point("state_replaced");
        RecoverLocked(context,id);return record.value;
    } catch(...) {
        auto original=std::current_exception();
        if(committed)throw InstallError("committed_cleanup_pending",tx);
        try {
            if(journalReady)RecoverLocked(context,id);
            else {
                {Tree staged(tx/L"next");staged.Remove(next);}
                if(Exists(tx/L"journal.json"))throw InstallError("preparation_incomplete",tx);
                auto guard=Open(tx,false,true);RemoveEmptyTransaction(tx,guard);
            }
        } catch(const InstallError& error){throw InstallError(error.code,tx,error.win32Error);}
        std::rethrow_exception(original);
    }
}
}
InstalledPlugin PluginInstaller::SetEnabled(const fs::path& root,const std::string& id,bool enabled) {
    ID(id);Context context(root);RunGuard run(context,id,"running_state_requires_close");
    return SetStateLocked(context,id,enabled);
}
InstalledPlugin PluginInstaller::SetGrants(const fs::path& root,const std::string& id,const std::vector<std::string>& grants){
    ID(id);Context context(root);RunGuard run(context,id,"running_state_requires_close");
    return SetStateLocked(context,id,std::nullopt,&grants);
}
PreparedPlugin PluginInstaller::PrepareRollback(const fs::path& root,const std::string& id,const fs::path& staging,const HostCompatibility& host){
    ID(id);Context context(root);
    if(Exists(context.transactions/Path(id))){RunGuard run(context,id,"running_update_requires_close");RecoverLocked(context,id);}
    auto current=context.plugins/Path(id);
    auto record=ReadRecord(current,id).value;
    if(record.previousVersion.empty())Fail("rollback_unavailable");
    auto package=PreparePluginPackage(current/L"previous.zbox",staging,host,PackageSource::LocalImport);
    if(package.Sha256()!=record.previousSha256||package.Manifest().id!=id||
       package.Manifest().version!=record.previousVersion||package.Manifest().schemaVersion!=3)Fail("rollback_unavailable");
    return package;
}
InstalledPlugin InstalledPluginLease::DisableAfterStop() {
    Context context(state_->context.plugins.parent_path());
    state_->generation.reset(); // Child exited; keep the per-ID run guard through commit.
    return SetStateLocked(context,state_->manifest.id,false);
}
namespace {
InstalledPlugin ReplaceGeneration(Context& context,const InstalledPlugin& result,const std::function<void(const fs::path&)>& prepare,
                                  const Inventory* repairPayload=nullptr) {
    const auto& id=result.id;
    auto current=context.plugins/Path(id),tx=context.transactions/Path(id);
    Inventory next,old; if(Exists(current)){Tree tree(current);old=tree.nodes;}
    // Do not discard files introduced between checking a damaged generation
    // and taking ownership of it. Later changes are caught by Move().
    if(repairPayload)Tree(current/L"current",false,false,InventoryRoot::Payload).Check(*repairPayload);
    if(!CreateDirectoryW(IoPath(tx).c_str(),nullptr)) Fail("transaction_exists");
    bool journalReady=false,committed=false;
    try {
        Point("before_copy"); prepare(tx/L"next");
        { Tree tree(tx/L"next");next=tree.nodes; } Point("copied");
        Inventory files; { Tree tree(tx/L"next"/L"current",true,false,InventoryRoot::Payload); files=tree.nodes; }
        auto record=EncodeRecord(result,files); if(record.size()>RecordLimit) Fail("metadata_size");
        auto addFile=[&](const std::string& name,const std::string& bytes,const char* point){
            auto path=tx/L"next"/Path(name);
            Write(path,bytes,point);
            auto file=Open(path);
            next.emplace(name,Node{name,Identity(Info(file.get())),Digest(file.get()),false,bytes.size()});
        };
        // A verified restore was already opened successfully. Publish that
        // checkpoint with the registration, even if the user updates again first.
        if(result.opened)addFile("opened","","restored_open");
        Point("before_record"); addFile("record.json",record,"record_write");
        { Tree tree(tx/L"next");tree.Check(next); } Point("recorded");
        auto journal="{\"schema\":1,\"id\":"+Quote(id)+",\"next\":"+Encode(next)+",\"old\":"+Encode(old)+"}";
        if(journal.size()>JournalLimit-8) Fail("metadata_size");
        Point("before_journal"); Write(tx/L"journal.json",journal,"journal_write"); journalReady=true; Point("journaled");
        if(!old.empty()) { Point("before_old_move"); Move(current,tx/L"old",old); Point("old_moved"); }
        Point("before_new_move"); Move(tx/L"next",current,next); Point("new_moved");
        Point("before_commit");
        {
            Handle file(CreateFileW(IoPath(tx/L"journal.json").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_WRITE_THROUGH|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            if(!file||ReadBytes(file.get(),JournalLimit)!=journal) Fail("journal_changed");
            DWORD written=0; const std::string marker="\nCOMMIT\n";
            if(!WriteFile(file.get(),marker.data(),static_cast<DWORD>(marker.size()),&written,nullptr)||written!=marker.size()) Fail("commit_uncertain");
            // Once the complete marker is written, errors must retain/recover the new pair.
            committed=true; Point("commit_write"); if(!FlushFileBuffers(file.get())) Fail("commit_flush");
        }
        Point("committed");
        RecoverLocked(context,id); return result;
    } catch(...) {
        auto original=std::current_exception();
        if(committed) throw InstallError("committed_cleanup_pending",tx);
        try {
            if(journalReady) RecoverLocked(context,id);
            else {
                // Only the exact objects recorded in memory are owned before journaling.
                {Tree staged(tx/L"next");staged.Remove(next);}
                if(Exists(tx/L"journal.json")) throw InstallError("preparation_incomplete",tx);
                auto empty=Open(tx,true); Erase(empty.get());
            }
        } catch(const InstallError& e) { throw InstallError(e.code,tx,e.win32Error); }
        std::rethrow_exception(original);
    }
}
// Preview and commit must use the same downgrade and archive-identity checks.
void CheckSuccessor(const InstalledPlugin& old,const PreparedPlugin& prepared,PackageSource source,InstallIntent intent){
    const auto& app=prepared.Manifest();
    if(old.source!=source)Fail("source_mismatch");
    if(old.installed&&app.schemaVersion==3){
        if(old.runtime!="web")Fail("source_mismatch");
        if(!old.dataVersion&&app.dataVersion!=1)Fail("incompatible_data_version");
    }
    if(old.dataVersion&&(app.schemaVersion!=3||old.dataVersion!=app.dataVersion))Fail("incompatible_data_version");
    if(intent==InstallIntent::Repair){
        if(!old.needsRepair)Fail("repair_unavailable");
        return;
    }
    if(intent==InstallIntent::Rollback){
        if(app.schemaVersion!=3||app.version!=old.previousVersion||prepared.Sha256()!=old.previousSha256)
            Fail("rollback_unavailable");
        return;
    }
    if(old.dataVersion){
        // After recovery only the exact archive previously seen at the
        // highest version may be installed without incrementing its version.
        if(old.installed&&app.version==old.version)
            Fail(prepared.Sha256()==old.sha256?"same_package":"version_conflict");
        const auto order=ComparePluginVersions(app.version,old.highestVersion);
        if(order<0)Fail("version_not_newer");
        if(order==0&&prepared.Sha256()!=old.highestSha256)Fail("version_conflict");
    }else if(old.installed&&ComparePluginVersions(app.version,old.version)<=0)Fail("version_not_newer");
}
}
std::optional<InstalledPlugin> PluginInstaller::ReviewLocal(const fs::path& root,const PreparedPlugin& prepared,bool rollback){
    if(prepared.Source()!=PackageSource::LocalImport)Fail("source_mismatch");
    const auto& id=prepared.Manifest().id;
    ID(id);Context context(root);
    if(Exists(context.transactions/Path(id))){RunGuard run(context,id,"running_update_requires_close");RecoverLocked(context,id);}
    auto path=context.plugins/Path(id);
    if(!Exists(path))return {};
    auto old=ReadRecord(path,id,{},rollback?nullptr:&prepared).value;
    if(!old.dataVersion&&old.installed&&!rollback&&old.version==prepared.Manifest().version)
        Fail(prepared.Sha256()==old.sha256?"same_package":"version_conflict");
    CheckSuccessor(old,prepared,prepared.Source(),rollback?InstallIntent::Rollback:old.needsRepair?InstallIntent::Repair:InstallIntent::Update);
    return old;
}
std::vector<std::string> PluginInstaller::OfflineGrants(const PluginManifest& app,const InstalledPlugin* previous){
    std::vector<std::string> grants;
    if(app.schemaVersion!=3||!app.web)return grants;
    const bool update=previous&&previous->installed;
    const auto& dirs=app.web->storageDirectories;
    const bool changed=update&&!std::is_permutation(dirs.begin(),dirs.end(),
        previous->storageDirectories.begin(),previous->storageDirectories.end());
    for(const auto& name:app.capabilities){
        // Each new package, including a restore, requires fresh export consent.
        if(name=="file.export")continue;
        if(changed&&(name=="storage.readText"||name=="storage.writeText"))continue;
        if(update&&std::find(previous->grants.begin(),previous->grants.end(),name)==previous->grants.end())continue;
        grants.push_back(name);
    }
    return grants;
}
InstalledPlugin PluginInstaller::Install(const PreparedPlugin& prepared,const fs::path& root,const HostCompatibility& host,InstallIntent intent,bool running) {
    if(running) Fail("running_update_requires_close");
    auto id=prepared.Manifest().id; ID(id); Context context(root); RunGuard run(context,id,"running_update_requires_close");RecoverLocked(context,id);
    auto current=context.plugins/Path(id);
    const bool repair=intent==InstallIntent::Repair;
    if(repair&&prepared.Source()!=PackageSource::LocalImport)Fail("source_mismatch");
    std::optional<Record> previous;if(Exists(current))previous=ReadRecord(current,id,{},repair?&prepared:nullptr);
    if(intent==InstallIntent::InstallEnabled&&previous&&previous->value.installed)Fail("already_installed");
    if(intent!=InstallIntent::Install&&intent!=InstallIntent::InstallEnabled&&(!previous||!previous->value.installed))Fail("not_installed");
    if(previous)CheckSuccessor(previous->value,prepared,prepared.Source(),intent);
    if(intent==InstallIntent::AutomaticUpdate&&prepared.Source()!=PackageSource::Bundled)Fail("automatic_requires_bundled");
    InstalledPlugin result{id,prepared.Manifest().version,prepared.Sha256(),prepared.Source(),previous&&previous->value.installed?previous->value.enabled:intent==InstallIntent::InstallEnabled,true};
    result.runtime=prepared.Manifest().runtime;
    fs::path checkpoint;
    if(prepared.Manifest().schemaVersion==3){
        result.dataVersion=prepared.Manifest().dataVersion;
        result.highestVersion=result.version;
        const auto* old=previous?&previous->value:nullptr;
        result.highestSha256=result.sha256;
        if(old&&old->dataVersion&&ComparePluginVersions(result.version,old->highestVersion)<0){
            result.highestVersion=old->highestVersion;
            result.highestSha256=old->highestSha256;
        }
        result.storageDirectories=prepared.Manifest().web->storageDirectories;
        result.grants=repair?old->grants:OfflineGrants(prepared.Manifest(),old);
        result.opened=intent==InstallIntent::Rollback||(repair&&old->opened);
        if(old&&old->installed&&old->dataVersion&&intent!=InstallIntent::Rollback){
            // Keep the last known working version across multiple untried updates.
            const bool promote=old->opened&&!repair;
            result.previousVersion=promote?old->version:old->previousVersion;
            result.previousSha256=promote?old->sha256:old->previousSha256;
            checkpoint=current/(promote?L"active.zbox":L"previous.zbox");
        }
    }
    return ReplaceGeneration(context,result,[&](const fs::path& next){
        prepared.CopyForInstall(next,host,checkpoint,result.previousSha256);
    },repair?&previous->files:nullptr);
}
InstalledPlugin PluginInstaller::Uninstall(const fs::path& root,const std::string& id){
    ID(id);Context context(root);RunGuard run(context,id,"running_uninstall_requires_close");RecoverLocked(context,id);
    auto current=context.plugins/Path(id);if(!Exists(current))Fail("not_installed");
    auto record=ReadRecord(current,id);if(!record.value.installed)return record.value;
    record.value.installed=false;record.value.enabled=false;
    record.value.grants.clear();record.value.previousVersion.clear();record.value.previousSha256.clear();record.value.opened=false;
    record.value.runtime.clear();record.value.storageDirectories.clear();
    return ReplaceGeneration(context,record.value,[](const fs::path& next){if(!CreateDirectoryW(IoPath(next).c_str(),nullptr))Fail("directory_create");});
}
}
