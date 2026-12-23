#include "io_path.hpp"
#include "plugin_install.hpp"
#include "common.hpp"
#include "yyjson.h"
#include <bcrypt.h>
#include <array>
#include <set>
#include <functional>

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
struct Tree {
    fs::path root;
    Inventory nodes;
    std::map<std::string,Handle> handles;
    uint64_t bytes=0;
    bool removable,pinned;
    explicit Tree(const fs::path& path,bool remove=true,bool pin=false):root(path),removable(remove),pinned(pin) { if(Exists(root)) Scan(""); }
    void Scan(const std::string& relative) {
        if(nodes.size()>=PluginEntryLimit+3) Fail("tree_budget");
        if(!relative.empty()) ValidatePluginRelativePath(relative,"install.path");
        auto path=relative.empty()?root:root/Path(relative); auto h=Open(path,removable,false,!pinned); auto info=Info(h.get());
        Node node{relative,Identity(info),"",(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow};
        if(node.directory) node.size=0;
        else { bytes+=node.size; if(bytes>PluginExpandedLimit+RecordLimit) Fail("tree_budget"); node.sha=Digest(h.get()); }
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
Inventory Decode(yyjson_val* array,bool directoryRoot=true) {
    if(!yyjson_is_arr(array)||yyjson_arr_size(array)>PluginEntryLimit+3) Fail("inventory_budget");
    Inventory result; size_t index,max; yyjson_val* item; uint64_t total=0;
    yyjson_arr_foreach(array,index,max,item) {
        Keys(item,{"path","identity","directory","size","sha256"});
        Node n{Text(item,"path"),Text(item,"identity"),Text(item,"sha256"),Bool(item,"directory"),0};
        if(!n.path.empty()) ValidatePluginRelativePath(n.path,"journal.path");
        auto size=yyjson_obj_get(item,"size"); if(!yyjson_is_uint(size)) Fail("metadata_type"); n.size=yyjson_get_uint(size);
        if(n.size>PluginExpandedLimit+RecordLimit||total>PluginExpandedLimit+RecordLimit-n.size) Fail("inventory_budget"); total+=n.size;
        if(n.identity.empty()||n.identity.size()>40||n.identity.find_first_not_of("0123456789:")!=std::string::npos||
            (n.directory?(n.size!=0||!n.sha.empty()):(n.sha.size()!=64||n.sha.find_first_not_of("0123456789abcdef")!=std::string::npos))) Fail("invalid_inventory");
        if(!result.emplace(n.path,n).second) Fail("duplicate_inventory");
    }
    if(!result.empty()&&(!result.contains("")||result.at("").directory!=directoryRoot)) Fail("invalid_inventory"); return result;
}
struct Record { InstalledPlugin value; Inventory files; };
Record ReadRecord(const fs::path& generation,const std::string& id,const PluginInstaller::ManifestVisitor& visit={}) {
    auto generationLock=Open(generation,false,true);
    if(!(Info(generationLock.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) Fail("invalid_generation");
    auto registration=Open(generation/L"record.json",false,false,!visit);
    Json json(ReadBytes(registration.get(),RecordLimit)); auto root=json.Root();
    Keys(root,{"schema","id","version","sha256","source","enabled","installed","files"}); Schema(root);
    Record record; auto& r=record.value; r.id=Text(root,"id"); ID(r.id); if(r.id!=id) Fail("record_id");
    r.version=Text(root,"version"); ComparePluginVersions(r.version,r.version); r.sha256=Text(root,"sha256");
    if(r.sha256.size()!=64||r.sha256.find_first_not_of("0123456789abcdef")!=std::string::npos) Fail("record_hash");
    auto source=Text(root,"source"); if(source!="bundled"&&source!="local") Fail("record_source"); r.source=source=="bundled"?PackageSource::Bundled:PackageSource::LocalImport;
    if(r.source==PackageSource::LocalImport&&(id.starts_with("official.")||id.starts_with("dev."))) Fail("record_source");
    r.enabled=Bool(root,"enabled"); r.installed=Bool(root,"installed"); record.files=Decode(yyjson_obj_get(root,"files"));
    if(r.installed==record.files.empty()||(!r.installed&&r.enabled)) Fail("record_state");
    for(const auto& item:fs::directory_iterator(IoPath(generation))) if(item.path().filename()!=L"record.json"&&item.path().filename()!=L"current") Fail("unknown_content");
    Tree current(generation/L"current",false,static_cast<bool>(visit)); current.Check(record.files);
    if(r.installed) {
        auto found=current.handles.find("manifest.json"); if(found==current.handles.end()) Fail("record_manifest_mismatch");
        auto bytes=ReadBytes(found->second.get(),65536);
        Json manifest(bytes);
        if(Text(manifest.Root(),"id")!=r.id||Text(manifest.Root(),"version")!=r.version) Fail("record_manifest_mismatch");
        if(visit)visit(r,bytes,generation/L"current");
    }
    return record;
}
std::string EncodeRecord(const InstalledPlugin& r,const Inventory& files) {
    return "{\"schema\":1,\"id\":"+Quote(r.id)+",\"version\":"+Quote(r.version)+",\"sha256\":"+Quote(r.sha256)+",\"source\":"+
        Quote(r.source==PackageSource::Bundled?"bundled":"local")+",\"enabled\":"+(r.enabled?"true":"false")+",\"installed\":"+(r.installed?"true":"false")+",\"files\":"+Encode(files)+"}";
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
    State(const fs::path& root,const std::string& id,const HostCompatibility& host)
        :context(root),run(context,id,"already_running") {
        RecoverLocked(context,id);
        auto path=context.plugins/Path(id);
        if(!Exists(path))Fail("not_installed");
        generation=std::make_unique<Tree>(path,false,true);
        auto record=ReadRecord(path,id).value;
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
InstalledPlugin SetEnabledLocked(Context& context,const std::string& id,bool enabled) {
    RecoverLocked(context,id);
    auto current=context.plugins/Path(id),tx=context.transactions/Path(id),recordPath=current/L"record.json";
    if(!Exists(current))Fail("not_installed");
    auto generation=Open(current,false,true);auto record=ReadRecord(current,id);
    if(!record.value.installed)Fail("not_installed");
    if(record.value.enabled==enabled)return record.value;
    Tree payload(current/L"current",false,true);payload.Check(record.files);
    Tree old(recordPath,false);record.value.enabled=enabled;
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
    return SetEnabledLocked(context,id,enabled);
}
InstalledPlugin InstalledPluginLease::DisableAfterStop() {
    Context context(state_->context.plugins.parent_path());
    state_->generation.reset(); // Child exited; keep the per-ID run guard through commit.
    return SetEnabledLocked(context,state_->manifest.id,false);
}
namespace {
InstalledPlugin ReplaceGeneration(Context& context,const InstalledPlugin& result,const std::function<void(const fs::path&)>& prepare) {
    const auto& id=result.id;
    auto current=context.plugins/Path(id),tx=context.transactions/Path(id);
    Inventory next,old; if(Exists(current)){Tree tree(current);old=tree.nodes;}
    if(!CreateDirectoryW(IoPath(tx).c_str(),nullptr)) Fail("transaction_exists");
    bool journalReady=false,committed=false;
    try {
        Point("before_copy"); prepare(tx/L"next");
        { Tree tree(tx/L"next");next=tree.nodes; } Point("copied");
        Inventory files; { Tree tree(tx/L"next"/L"current"); files=tree.nodes; }
        auto record=EncodeRecord(result,files); if(record.size()>RecordLimit) Fail("metadata_size");
        Point("before_record"); Write(tx/L"next"/L"record.json",record,"record_write");
        { auto h=Open(tx/L"next"/L"record.json");auto info=Info(h.get());next.emplace("record.json",Node{"record.json",Identity(info),Digest(h.get()),false,record.size()}); }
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
}
InstalledPlugin PluginInstaller::Install(const PreparedPlugin& prepared,const fs::path& root,const HostCompatibility& host,InstallIntent intent,bool running) {
    if(running) Fail("running_update_requires_close");
    auto id=prepared.Manifest().id; ID(id); Context context(root); RunGuard run(context,id,"running_update_requires_close");RecoverLocked(context,id);
    auto current=context.plugins/Path(id);
    std::optional<Record> previous;if(Exists(current))previous=ReadRecord(current,id);
    if(intent==InstallIntent::InstallEnabled&&previous&&previous->value.installed)Fail("already_installed");
    if(intent!=InstallIntent::Install&&intent!=InstallIntent::InstallEnabled&&(!previous||!previous->value.installed))Fail("not_installed");
    if(previous){
        if(previous->value.source!=prepared.Source())Fail("source_mismatch");
        if(previous->value.installed&&ComparePluginVersions(prepared.Manifest().version,previous->value.version)<=0)Fail("version_not_newer");
    }
    if(intent==InstallIntent::AutomaticUpdate&&prepared.Source()!=PackageSource::Bundled)Fail("automatic_requires_bundled");
    InstalledPlugin result{id,prepared.Manifest().version,prepared.Sha256(),prepared.Source(),previous&&previous->value.installed?previous->value.enabled:intent==InstallIntent::InstallEnabled,true};
    return ReplaceGeneration(context,result,[&](const fs::path& next){prepared.CopyForInstall(next,host);});
}
InstalledPlugin PluginInstaller::Uninstall(const fs::path& root,const std::string& id){
    ID(id);Context context(root);RunGuard run(context,id,"running_uninstall_requires_close");RecoverLocked(context,id);
    auto current=context.plugins/Path(id);if(!Exists(current))Fail("not_installed");
    auto record=ReadRecord(current,id);if(!record.value.installed)return record.value;
    record.value.installed=false;record.value.enabled=false;
    return ReplaceGeneration(context,record.value,[](const fs::path& next){if(!CreateDirectoryW(IoPath(next).c_str(),nullptr))Fail("directory_create");});
}
}
