#include "io_path.hpp"
#include "plugin_package.hpp"
#include "common.hpp"
#include "miniz.h"
#include <bcrypt.h>
#include <sddl.h>
#include <array>
#include <map>
#include <set>
#ifdef ZBOX_PACKAGE_TESTING
#include <cstdio>
#endif

namespace zbox {
PackageError::PackageError(std::string reason,std::filesystem::path residual)
    :std::runtime_error(reason),code(std::move(reason)),residualRoot(std::move(residual)) {}
namespace {
[[noreturn]] void Fail(const char* code) { throw PackageError(code); }
#ifdef ZBOX_PACKAGE_TESTING
thread_local PackageTestHook testHook;
void Hook(const char* phase,const std::filesystem::path& path,uint64_t bytes=0) { if(testHook) testHook(phase,path,bytes); }
#else
void Hook(const char*,const std::filesystem::path&,uint64_t=0) {}
#endif
BY_HANDLE_FILE_INFORMATION Info(HANDLE handle) {
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(handle,&info)) Fail("file_information");
    if(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)) Fail("link_or_device");
    return info;
}
Handle OpenDirectory(const std::filesystem::path& path,bool owned) {
    Handle handle(CreateFileW(IoPath(path).c_str(),FILE_READ_ATTRIBUTES|(owned?DELETE:0),FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!handle) Fail("directory_open");
    if(!(Info(handle.get()).dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) Fail("not_directory");
    return handle;
}
std::pair<Handle,size_t> OpenArchive(const std::filesystem::path& path) {
    Handle file(CreateFileW(IoPath(path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!file) Fail("archive_open");
    auto info=Info(file.get());
    if((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||GetFileType(file.get())!=FILE_TYPE_DISK||info.nNumberOfLinks!=1) Fail("archive_not_regular");
    auto size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    if(!size||size>PluginArchiveLimit) Fail("archive_size");
    return {std::move(file),static_cast<size_t>(size)};
}
std::vector<unsigned char> Snapshot(const std::filesystem::path& path) {
    auto [file,size]=OpenArchive(path);
    std::vector<unsigned char> bytes(size); size_t offset=0;
    while(offset<bytes.size()) {
        DWORD read=0,requested=static_cast<DWORD>(std::min<size_t>(65536,bytes.size()-offset));
        if(!ReadFile(file.get(),bytes.data()+offset,requested,&read,nullptr)||read!=requested) Fail("archive_read");
        offset+=read;
    }
    return bytes;
}
std::string HexDigest(const std::array<unsigned char,32>& digest) {
    const char* digits="0123456789abcdef"; std::string result;
    for(auto byte:digest) { result+=digits[byte>>4]; result+=digits[byte&15]; }
    return result;
}
std::string Hash(const std::vector<unsigned char>& bytes) {
    BCRYPT_ALG_HANDLE algorithm{};
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) Fail("sha256");
    std::array<unsigned char,32> digest{};
    auto status=BCryptHash(algorithm,nullptr,0,const_cast<PUCHAR>(bytes.data()),static_cast<ULONG>(bytes.size()),digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(status<0) Fail("sha256");
    return HexDigest(digest);
}
std::wstring RandomName() {
    std::array<unsigned char,16> bytes{};
    if(BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0) Fail("random_name");
    std::wstring result=L"prepare-"; const wchar_t* digits=L"0123456789abcdef";
    for(auto byte:bytes) { result+=digits[byte>>4]; result+=digits[byte&15]; }
    return result;
}
struct PrivateSecurity {
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES),nullptr,FALSE};
    PrivateSecurity() {
        HANDLE raw{}; if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw)) Fail("private_acl");
        Handle token(raw); DWORD size=0; GetTokenInformation(token.get(),TokenUser,nullptr,0,&size);
        std::vector<unsigned char> data(size);
        if(!GetTokenInformation(token.get(),TokenUser,data.data(),size,&size)) Fail("private_acl");
        LPWSTR sid=nullptr;
        if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&sid)) Fail("private_acl");
        auto text=std::wstring(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;")+sid+L")"; LocalFree(sid);
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(),SDDL_REVISION_1,&descriptor,nullptr)) Fail("private_acl");
        attributes.lpSecurityDescriptor=descriptor;
    }
    ~PrivateSecurity() { if(descriptor) LocalFree(descriptor); }
};
uint32_t Number(const std::vector<unsigned char>& bytes,uint64_t offset,size_t length) {
    if(offset>bytes.size()||length>bytes.size()-static_cast<size_t>(offset)) Fail("zip_bounds");
    uint32_t value=0; for(size_t i=0;i<length;++i) value|=uint32_t(bytes[static_cast<size_t>(offset)+i])<<(8*i);
    return value;
}
void Extras(const std::vector<unsigned char>& bytes,uint64_t offset,uint64_t length) {
    if(offset>bytes.size()||length>bytes.size()-offset) Fail("zip_bounds");
    auto end=offset+length;
    while(offset<end) {
        if(end-offset<4) Fail("zip_extra");
        auto id=Number(bytes,offset,2),size=Number(bytes,offset+2,2);
        if(size>end-offset-4) Fail("zip_extra");
        // Timestamp/UID metadata only; never restore attributes or link metadata.
        if(id!=0x5455&&id!=0x7875&&id!=0x000a) Fail("unsupported_zip_extra");
        offset+=4+size;
    }
}
std::wstring NameKey(const std::wstring& path) {
    int count=NormalizeString(NormalizationC,path.data(),static_cast<int>(path.size()),nullptr,0);
    if(count<=0) Fail("unicode_name");
    std::wstring normalized(count,L'\0');
    count=NormalizeString(NormalizationC,path.data(),static_cast<int>(path.size()),normalized.data(),count);
    if(count<=0) Fail("unicode_name"); normalized.resize(count);
    count=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,normalized.data(),static_cast<int>(normalized.size()),nullptr,0,nullptr,nullptr,0);
    if(count<=0) Fail("unicode_name");
    std::wstring key(count,L'\0');
    if(!LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,normalized.data(),static_cast<int>(normalized.size()),key.data(),count,nullptr,nullptr,0)) Fail("unicode_name");
    return key;
}
struct Node { std::filesystem::path path; bool directory,explicitEntry; };
struct Entry { std::filesystem::path path; uint64_t size,compressed,offset; uint32_t crc; uint16_t method; bool directory; };
struct Plan { std::vector<Entry> entries; std::map<std::wstring,Node> nodes; };
Plan Inspect(mz_zip_archive& zip,const std::vector<unsigned char>& bytes) {
    auto count=mz_zip_reader_get_num_files(&zip);
    if(!count||count>PluginEntryLimit) Fail("entry_count");
    if(mz_zip_is_zip64(&zip)||mz_zip_get_archive_file_start_offset(&zip)!=0||Number(bytes,0,4)!=0x04034b50) Fail("unsupported_zip");
    auto end=zip.m_central_directory_file_ofs+mz_zip_get_central_dir_size(&zip);
    if(Number(bytes,end,4)!=0x06054b50||Number(bytes,end+4,2)||Number(bytes,end+6,2)||
       Number(bytes,end+8,2)!=count||Number(bytes,end+10,2)!=count||end+22+Number(bytes,end+20,2)!=bytes.size()) Fail("unsupported_zip");
    Plan plan; uint64_t expanded=0; bool manifest=false; std::vector<std::pair<uint64_t,uint64_t>> regions;
    for(mz_uint i=0;i<count;++i) {
        mz_zip_archive_file_stat stat{};
        if(!mz_zip_reader_file_stat(&zip,i,&stat)) Fail("zip_metadata");
        if(!stat.m_is_supported||stat.m_is_encrypted||stat.m_version_needed>20||(stat.m_bit_flag&~0x080e)||
           (stat.m_method!=0&&stat.m_method!=8)) Fail("unsupported_zip_entry");
        if(stat.m_uncomp_size>PluginExpandedLimit-expanded) Fail("expanded_size");
        expanded+=stat.m_uncomp_size;
        auto central=zip.m_central_directory_file_ofs+stat.m_central_dir_ofs,local=stat.m_local_header_ofs;
        auto nameSize=Number(bytes,central+28,2),extraSize=Number(bytes,central+30,2);
        if(!nameSize||nameSize>1025||central+46+nameSize>end) Fail("zip_name");
        std::string name(reinterpret_cast<const char*>(bytes.data()+central+46),nameSize);
        if(!(stat.m_bit_flag&0x0800)&&std::any_of(name.begin(),name.end(),[](unsigned char c){return c>=128;})) Fail("zip_name_encoding");
        bool directory=name.ends_with('/'); if(directory) name.pop_back();
        auto path=ValidatePluginRelativePath(name,"archive.entry");
        auto type=(stat.m_external_attr>>16)&0170000;
        if((stat.m_external_attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))||
           (type&&type!=(directory?0040000U:0100000U))||bool(stat.m_is_directory)!=directory) Fail("link_or_special_entry");
        if(directory&&(stat.m_uncomp_size||stat.m_comp_size||stat.m_crc32||(stat.m_bit_flag&8))) Fail("invalid_directory_entry");
        if(Number(bytes,local,4)!=0x04034b50||Number(bytes,local+4,2)!=stat.m_version_needed||Number(bytes,local+6,2)!=stat.m_bit_flag||Number(bytes,local+8,2)!=stat.m_method||
           Number(bytes,local+26,2)!=nameSize) Fail("zip_header_mismatch");
        auto localExtra=Number(bytes,local+28,2);
        auto dataStart=local+30+nameSize+localExtra;
        if(dataStart>zip.m_central_directory_file_ofs||stat.m_comp_size>zip.m_central_directory_file_ofs-dataStart) Fail("zip_bounds");
        if(!std::equal(bytes.begin()+static_cast<size_t>(central+46),bytes.begin()+static_cast<size_t>(central+46+nameSize),bytes.begin()+static_cast<size_t>(local+30))) Fail("zip_header_mismatch");
        Extras(bytes,central+46+nameSize,extraSize); Extras(bytes,local+30+nameSize,localExtra);
        auto dataEnd=dataStart+stat.m_comp_size;
        auto localCRC=Number(bytes,local+14,4),localCompressed=Number(bytes,local+18,4),localSize=Number(bytes,local+22,4);
        if(stat.m_bit_flag&8) {
            if((localCRC&&localCRC!=stat.m_crc32)||(localCompressed&&localCompressed!=stat.m_comp_size)||(localSize&&localSize!=stat.m_uncomp_size)) Fail("zip_header_mismatch");
            auto descriptor=dataEnd+(Number(bytes,dataEnd,4)==0x08074b50?4:0);
            if(Number(bytes,descriptor,4)!=stat.m_crc32||Number(bytes,descriptor+4,4)!=stat.m_comp_size||Number(bytes,descriptor+8,4)!=stat.m_uncomp_size) Fail("zip_header_mismatch");
            dataEnd=descriptor+12;
        } else if(localCRC!=stat.m_crc32||localCompressed!=stat.m_comp_size||localSize!=stat.m_uncomp_size) Fail("zip_header_mismatch");
        if(dataEnd>zip.m_central_directory_file_ofs) Fail("zip_bounds");
        regions.emplace_back(local,dataEnd);
        std::filesystem::path prefix;
        for(auto part=path.begin();part!=path.end();) {
            prefix/=*part; ++part; bool last=part==path.end(),isDirectory=!last||directory;
            auto key=NameKey(prefix.native()); auto found=plan.nodes.find(key);
            if(found!=plan.nodes.end()) {
                auto& node=found->second;
                if(node.path!=prefix||node.directory!=isDirectory||(last&&node.explicitEntry)) Fail("name_collision");
                if(last) node.explicitEntry=true;
            } else {
                if(plan.nodes.size()>=PluginEntryLimit) Fail("path_count");
                plan.nodes.emplace(std::move(key),Node{prefix,isDirectory,last});
            }
        }
        if(name=="manifest.json"&&!directory) { manifest=true; if(stat.m_uncomp_size>65536) Fail("manifest_size"); }
        plan.entries.push_back({std::move(path),stat.m_uncomp_size,stat.m_comp_size,dataStart,stat.m_crc32,stat.m_method,directory});
    }
    std::sort(regions.begin(),regions.end());
    for(size_t i=1;i<regions.size();++i) if(regions[i].first<regions[i-1].second) Fail("overlapping_entries");
    if(!manifest) Fail("missing_manifest");
    return plan;
}
}
#ifdef ZBOX_PACKAGE_TESTING
void SetPackageTestHook(PackageTestHook hook) { testHook=std::move(hook); }
#endif
struct PreparedPlugin::State {
    struct Owned { std::filesystem::path path; Handle handle; };
    Handle parent;
    std::vector<Owned> owned;
    std::filesystem::path root;
    PluginManifest manifest;
    std::string hash;
    PackageSource source=PackageSource::LocalImport;
    void Clean() {
        bool failed=false;
        for(auto it=owned.rbegin();it!=owned.rend();++it) if(it->handle) {
            FILE_DISPOSITION_INFO disposition{TRUE};
            if(SetFileInformationByHandle(it->handle.get(),FileDispositionInfo,&disposition,sizeof(disposition))) it->handle.reset();
            else failed=true;
        }
        if(failed) throw PackageError("cleanup_failed",root);
        owned.clear(); parent.reset();
    }
    ~State() { try { Clean(); } catch(...) {} }
};
PreparedPlugin::PreparedPlugin(std::unique_ptr<State> state):state_(std::move(state)) {}
PreparedPlugin::~PreparedPlugin()=default;
PreparedPlugin::PreparedPlugin(PreparedPlugin&&) noexcept=default;
const PluginManifest& PreparedPlugin::Manifest() const { return state_->manifest; }
const std::filesystem::path& PreparedPlugin::Root() const { return state_->root; }
const std::string& PreparedPlugin::Sha256() const { return state_->hash; }
void PreparedPlugin::Discard() { if(state_) state_->Clean(); }
PackageSource PreparedPlugin::Source() const { return state_->source; }
void PreparedPlugin::CopyForInstall(const std::filesystem::path& generation,const HostCompatibility& host) const {
    if(!state_||state_->owned.empty()) Fail("prepared_consumed");
    // Recheck compatibility at installation, not only at archive preparation.
    std::string json;
    for(const auto& item:state_->owned) if(item.path==state_->root/L"manifest.json") {
        auto info=Info(item.handle.get()); if(info.nFileSizeHigh||info.nFileSizeLow>65536) Fail("manifest_size");
        json.resize(info.nFileSizeLow); LARGE_INTEGER zero{}; DWORD read=0;
        if(!SetFilePointerEx(item.handle.get(),zero,nullptr,FILE_BEGIN)||
            !ReadFile(item.handle.get(),json.data(),info.nFileSizeLow,&read,nullptr)||read!=info.nFileSizeLow) Fail("manifest_read");
    }
    ReadPluginManifest(json,host,state_->source,state_->root);
    State copy; PrivateSecurity security; copy.root=generation;
    copy.parent=OpenDirectory(generation.parent_path(),false);
    if(Info(copy.parent.get()).dwVolumeSerialNumber!=Info(state_->owned.front().handle.get()).dwVolumeSerialNumber) Fail("cross_volume");
    if(!CreateDirectoryW(IoPath(generation).c_str(),&security.attributes)) {
#ifdef ZBOX_PACKAGE_TESTING
        DWORD error=GetLastError();
        std::fprintf(stderr,"generation create failure: win32=%lu path_chars=%zu\n",static_cast<unsigned long>(error),generation.native().size());
        SetLastError(error);
#endif
        Fail("generation_exists");
    }
    copy.owned.push_back({generation,OpenDirectory(generation,true)});
    auto current=generation/L"current";
    if(!CreateDirectoryW(IoPath(current).c_str(),&security.attributes)) Fail("directory_create");
    copy.owned.push_back({current,OpenDirectory(current,true)});
    std::array<unsigned char,65536> buffer{};
    for(size_t i=1;i<state_->owned.size();++i) {
        const auto& item=state_->owned[i]; auto info=Info(item.handle.get());
        auto destination=current/item.path.lexically_relative(state_->root);
        if(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
            if(!CreateDirectoryW(IoPath(destination).c_str(),&security.attributes)) Fail("directory_create");
            copy.owned.push_back({destination,OpenDirectory(destination,true)});
        } else {
            if(info.nNumberOfLinks!=1) Fail("link_or_device");
            Handle file(CreateFileW(IoPath(destination).c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
            if(!file) Fail("file_create");
            copy.owned.push_back({destination,std::move(file)});
            LARGE_INTEGER zero{}; if(!SetFilePointerEx(item.handle.get(),zero,nullptr,FILE_BEGIN)) Fail("file_seek");
            uint64_t remaining=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
            while(remaining) {
                DWORD read=0,written=0,amount=static_cast<DWORD>(std::min<uint64_t>(remaining,buffer.size()));
                if(!ReadFile(item.handle.get(),buffer.data(),amount,&read,nullptr)||read!=amount||
                    !WriteFile(copy.owned.back().handle.get(),buffer.data(),read,&written,nullptr)||written!=read) Fail("file_copy");
                remaining-=read;
            }
            if(!FlushFileBuffers(copy.owned.back().handle.get())) Fail("file_flush");
        }
    }
    // Ownership now belongs only to the installer transaction generation.
    copy.owned.clear(); copy.parent.reset();
}

std::string PluginArchiveSha256(const std::filesystem::path& archive) {
    auto [file,remaining]=OpenArchive(archive);
    struct HashHandle {
        BCRYPT_HASH_HANDLE value{};
        ~HashHandle(){if(value)BCryptDestroyHash(value);}
    } hash;
    if(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&hash.value,nullptr,0,nullptr,0,0)<0)Fail("sha256");
    std::array<unsigned char,65536> buffer;
    while(remaining){
        DWORD read=0,requested=static_cast<DWORD>(std::min(remaining,buffer.size()));
        if(!ReadFile(file.get(),buffer.data(),requested,&read,nullptr)||read!=requested)Fail("archive_read");
        if(BCryptHashData(hash.value,buffer.data(),read,0)<0)Fail("sha256");
        remaining-=read;
    }
    std::array<unsigned char,32> digest{};
    if(BCryptFinishHash(hash.value,digest.data(),static_cast<ULONG>(digest.size()),0)<0)Fail("sha256");
    return HexDigest(digest);
}
PreparedPlugin PreparePluginPackage(const std::filesystem::path& archive,const std::filesystem::path& stagingRoot,
    const HostCompatibility& host,PackageSource source) {
    auto bytes=Snapshot(archive);
    Hook("snapshot",archive,bytes.size());
    mz_zip_archive zip{};
    if(!mz_zip_reader_init_mem(&zip,bytes.data(),bytes.size(),MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)) Fail("invalid_zip");
    struct End { mz_zip_archive& zip; ~End(){mz_zip_reader_end(&zip);} } end{zip};
    auto plan=Inspect(zip,bytes);
    if(!stagingRoot.is_absolute()||stagingRoot!=stagingRoot.lexically_normal()) Fail("invalid_staging_root");
    auto state=std::make_unique<PreparedPlugin::State>(); state->hash=Hash(bytes); state->source=source;
    state->parent=OpenDirectory(stagingRoot,false); state->owned.reserve(plan.nodes.size()+1);
    bool rootCreated=false;
    try {
        PrivateSecurity security; state->root=stagingRoot/RandomName();
        if(!CreateDirectoryW(IoPath(state->root).c_str(),&security.attributes)) Fail("staging_create");
        rootCreated=true;
        state->owned.push_back({state->root,OpenDirectory(state->root,true)});
        Hook("staging",state->root);
        // Parent prefixes sort before children; all directories precede files.
        for(const auto& [key,node]:plan.nodes) if(node.directory) {
            auto path=state->root/node.path;
            if(!CreateDirectoryW(IoPath(path).c_str(),&security.attributes)) Fail("directory_create");
            state->owned.push_back({path,OpenDirectory(path,true)});
        }
        std::string manifestJSON;
        for(const auto& entry:plan.entries) {
            if(entry.directory) continue;
            auto path=state->root/entry.path;
            Hook("before_file",path);
            Handle file(CreateFileW(IoPath(path).c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            if(!file) Fail("file_create");
            state->owned.push_back({path,std::move(file)}); auto handle=state->owned.back().handle.get();
            if(Info(handle).nNumberOfLinks!=1) Fail("link_or_device");
            struct Sink {
                HANDLE file; uint64_t limit,written=0; uint32_t crc=0; std::string* manifest;
                const std::filesystem::path& path; std::exception_ptr failure;
            } sink{handle,entry.size,0,0,entry.path==L"manifest.json"?&manifestJSON:nullptr,path,{}};
            auto callback=[](const void* data,int length,void* opaque)->int {
                auto& output=*static_cast<Sink*>(opaque);
                try {
                    if(length<0||static_cast<uint64_t>(length)>output.limit-output.written) Fail("output_size");
                    auto size=static_cast<DWORD>(length);
                    Hook("write",output.path,output.written);
                    DWORD written=0;
                    if(!WriteFile(output.file,data,size,&written,nullptr)||written!=size) Fail("file_write");
                    if(output.manifest) output.manifest->append(static_cast<const char*>(data),size);
                    output.crc=static_cast<uint32_t>(mz_crc32(output.crc,static_cast<const unsigned char*>(data),size));
                    output.written+=size; return 1;
                } catch(...) { output.failure=std::current_exception(); return 0; }
            };
            bool ok=true;
            auto compressed=static_cast<size_t>(entry.compressed);
            const auto data=bytes.data()+static_cast<size_t>(entry.offset);
            if(entry.method==8) {
                // Even empty deflate streams must be decoded, bounded and CRC checked.
                ok=tinfl_decompress_mem_to_callback(data,&compressed,callback,&sink,0)==1&&compressed==entry.compressed;
            } else {
                for(size_t offset=0;offset<compressed&&ok;) {
                    auto size=static_cast<int>(std::min<size_t>(65536,compressed-offset));
                    ok=callback(data+offset,size,&sink)==1; offset+=size;
                }
            }
            if(sink.failure) std::rethrow_exception(sink.failure);
            if(!ok||sink.written!=entry.size||sink.crc!=entry.crc) Fail("crc_or_decompression");
            if(!FlushFileBuffers(handle)) Fail("file_flush");
            Hook("file",path,sink.written);
        }
        state->manifest=ReadPluginManifest(manifestJSON,host,source,state->root);
        for(const auto& owned:state->owned) {
            auto info=Info(owned.handle.get());
            if(!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&info.nNumberOfLinks!=1) Fail("link_or_device");
        }
        return PreparedPlugin(std::move(state));
    } catch(...) {
        // Do not delete a path we failed to lock/identify, even if creation succeeded.
        if(rootCreated&&state->owned.empty()) throw PackageError("staging_lock_failed",state->root);
        state->Clean(); throw;
    }
}
}
