#include "market.hpp"
#include "io_path.hpp"
#include "market_public.hpp"
#include "product_catalog.hpp"
#include "yyjson.h"
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <limits>
#include <set>
#include <span>

namespace zbox::market {
namespace {
namespace fs=std::filesystem;
using namespace std::chrono;
constexpr size_t CatalogLimit=2*1024*1024;
constexpr std::string_view Origin="zbox-1311786908.cos.ap-guangzhou.myqcloud.com";
constexpr std::string_view Prefix="/apps/windows/";
[[noreturn]] void Fail(const char* code="catalog_invalid") { throw std::runtime_error(code); }
void Check(const std::atomic_bool& cancel) { if(cancel.load()) Fail("cancelled"); }
uint64_t Now() { return duration_cast<seconds>(system_clock::now().time_since_epoch()).count(); }

using Document=std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)>;
using Value=yyjson_val;
std::string Text(Value* value) {
    if(!yyjson_is_str(value) || std::memchr(yyjson_get_str(value),0,yyjson_get_len(value))) Fail();
    return {yyjson_get_str(value),yyjson_get_len(value)};
}
void CheckKeys(Value* value) {
    size_t i,n; Value *key,*child;
    if(yyjson_is_obj(value)) {
        std::set<std::string> seen;
        yyjson_obj_foreach(value,i,n,key,child) {
            if(!seen.insert(Text(key)).second) Fail();
            CheckKeys(child);
        }
    } else if(yyjson_is_arr(value)) {
        yyjson_arr_foreach(value,i,n,child) CheckKeys(child);
    }
}
Document Parse(std::string_view bytes) {
    if(bytes.empty() || bytes.size()>CatalogLimit) Fail();
    Document doc(yyjson_read_opts(const_cast<char*>(bytes.data()),bytes.size(),0,nullptr,nullptr),yyjson_doc_free);
    if(!doc || !yyjson_is_obj(yyjson_doc_get_root(doc.get()))) Fail();
    CheckKeys(yyjson_doc_get_root(doc.get()));
    return doc;
}
std::string Field(Value* obj,const char* name) { return Text(yyjson_obj_get(obj,name)); }
std::string OptionalText(Value* obj,const char* name) {
    auto v=yyjson_obj_get(obj,name);
    return v && !yyjson_is_null(v) ? Text(v) : std::string{};
}
uint64_t Number(Value* obj,const char* name,uint64_t limit=INT64_MAX) {
    auto v=yyjson_obj_get(obj,name);
    if(!yyjson_is_uint(v) || yyjson_get_uint(v)>limit) Fail();
    return yyjson_get_uint(v);
}
bool Flag(Value* obj,const char* name) {
    auto v=yyjson_obj_get(obj,name);
    if(!yyjson_is_bool(v)) Fail();
    return yyjson_get_bool(v);
}
std::vector<std::string> List(Value* obj,const char* name) {
    auto a=yyjson_obj_get(obj,name);
    if(!yyjson_is_arr(a) || yyjson_arr_size(a)>64) Fail();
    std::vector<std::string> result;
    size_t i,n; Value* item;
    yyjson_arr_foreach(a,i,n,item) result.push_back(Text(item));
    return result;
}
std::string Decode(std::string_view input) {
    if(input.empty() || input.size()%4 ||
       input.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=")!=input.npos) Fail();
    DWORD length=static_cast<DWORD>(input.size());
    std::string data(length,0);
    if(!CryptStringToBinaryA(input.data(),length,CRYPT_STRING_BASE64|CRYPT_STRING_STRICT,
                             reinterpret_cast<BYTE*>(data.data()),&length,nullptr,nullptr)) Fail();
    data.resize(length);
    return data;
}
std::string CheckSignature(std::string& data,std::string& signature) {
    static_assert(sizeof(embedded::PublicPoint)==64);
    struct Blob { BCRYPT_ECCKEY_BLOB header; unsigned char point[64]; };
    Blob blob{{BCRYPT_ECDSA_PUBLIC_P256_MAGIC,32},{}};
    std::memcpy(blob.point,embedded::PublicPoint,sizeof(blob.point));
    BCRYPT_KEY_HANDLE key{};
    if(signature.size()!=64 || BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE,nullptr,
            BCRYPT_ECCPUBLIC_BLOB,&key,reinterpret_cast<PUCHAR>(&blob),sizeof(blob),0)<0) Fail("catalog_signature");
    std::array<unsigned char,32> digest{};
    bool valid=BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<PUCHAR>(data.data()),
                           static_cast<ULONG>(data.size()),digest.data(),32)>=0 &&
               BCryptVerifySignature(key,nullptr,digest.data(),32,reinterpret_cast<PUCHAR>(signature.data()),64,0)>=0;
    BCryptDestroyKey(key);
    if(!valid) Fail("catalog_signature");
    return {reinterpret_cast<const char*>(digest.data()),digest.size()};
}

std::string PackagePath(const Release& release) {
    return "packages/"+release.id+"/"+release.version+".zbox";
}
std::string ScreenshotPath(const Release& release) {
    return "screenshots/"+release.id+"/"+release.version+".png";
}
bool ValidDigest(const std::string& s) {
    return s.size()==64 && s.find_first_not_of("0123456789abcdef")==s.npos;
}
Release ReadRelease(Value* item,const CatalogApp& app,const HostCompatibility& host) {
    auto manifest=yyjson_obj_get(item,"manifest");
    Release r;
    r.id=app.id;
    r.runtime=Field(manifest,"runtime");
    r.version=Field(manifest,"version");
    ComparePluginVersions(r.version,r.version);
    r.bytes=Number(item,"bytes",PluginArchiveLimit);
    r.sha256=Field(item,"sha256");
    if(!r.bytes || r.runtime!=app.runtime || !ValidDigest(r.sha256) ||
       Field(item,"downloadURL")!="https://"+std::string(Origin)+std::string(Prefix)+PackagePath(r)) Fail();
    if(auto image=yyjson_obj_get(item,"screenshot"); image && !yyjson_is_null(image)) {
        r.screenshotSha256=Field(image,"sha256");
        r.screenshotWidth=static_cast<unsigned>(Number(image,"width",1280));
        r.screenshotHeight=static_cast<unsigned>(Number(image,"height",1280));
        r.screenshotBytes=static_cast<unsigned>(Number(image,"bytes",2*1024*1024));
        if(!ValidDigest(r.screenshotSha256) || !r.screenshotBytes || !r.screenshotWidth || !r.screenshotHeight ||
           Field(image,"url")!="https://"+std::string(Origin)+std::string(Prefix)+ScreenshotPath(r)) Fail();
    }
    auto platforms=List(manifest,"platforms");
    auto protocol=Number(manifest,"hostProtocol",INT_MAX);
    r.minimumHostVersion=OptionalText(manifest,"minimumHostVersion");
    r.maximumHostVersion=OptionalText(manifest,"maximumHostVersion");
    if(!r.minimumHostVersion.empty() && !r.maximumHostVersion.empty() &&
       ComparePluginVersions(r.minimumHostVersion,r.maximumHostVersion)>0) Fail();
    if(std::find(platforms.begin(),platforms.end(),host.platform)==platforms.end()) r.compatibilityIssue="incompatible_platform";
    else if(host.protocol<=0 || protocol!=static_cast<uint64_t>(host.protocol)) r.compatibilityIssue="incompatible_protocol";
    else if(!r.minimumHostVersion.empty() && ComparePluginVersions(host.version,r.minimumHostVersion)<0) r.compatibilityIssue="host_too_old";
    else if(!r.maximumHostVersion.empty() && ComparePluginVersions(host.version,r.maximumHostVersion)>0) r.compatibilityIssue="host_too_new";
    r.notes=Field(item,"notes");
    r.englishNotes=OptionalText(item,"englishNotes");
    r.publishedAt=Number(item,"publishedAt");
    r.preselected=Flag(item,"preselected");
    r.recommended=Flag(item,"recommended");
    r.order=static_cast<int>(Number(item,"order",INT_MAX));
    r.permissions=List(item,"permissions");
    if(yyjson_obj_get(item,"englishPermissions")) r.englishPermissions=List(item,"englishPermissions");
    return r;
}

// Both the local validation mirror and HTTPS share the same bounded streaming
// reader. URL components are fixed by the host, never read from a redirect.
struct Internet {
    HINTERNET value;
    explicit Internet(HINTERNET handle):value(handle) { if(!value) Fail("download_failed"); }
    ~Internet() { WinHttpCloseHandle(value); }
    Internet(const Internet&)=delete;
};
struct File {
    HANDLE value;
    explicit File(HANDLE handle):value(handle) { if(value==INVALID_HANDLE_VALUE) Fail("download_failed"); }
    ~File() { CloseHandle(value); }
    File(const File&)=delete;
};
using Sink=std::function<void(std::span<const char>)>;
void Transfer(const fs::path& mirror,const std::string& path,uint64_t limit,
              const std::atomic_bool& cancel,const Sink& sink) {
    Check(cancel);
    auto deadline=steady_clock::now()+(path=="catalog.json"?seconds(20):seconds(300));
    auto stream=[&](auto read) {
        std::array<char,64*1024> buffer;
        uint64_t received=0;
        while(true) {
            Check(cancel);
            if(steady_clock::now()>deadline) Fail("download_failed");
            DWORD count{};
            if(!read(buffer.data(),static_cast<DWORD>(buffer.size()),&count)) Fail("download_failed");
            if(!count) break;
            received+=count;
            if(received>limit) Fail("download_size");
            sink({buffer.data(),count});
        }
        Check(cancel);
        if(!received) Fail("download_size");
    };
    if(!mirror.empty()) {
        File input(CreateFileW(IoPath(mirror/path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                               FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(GetFileType(input.value)!=FILE_TYPE_DISK || !GetFileInformationByHandle(input.value,&info) ||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) Fail("download_failed");
        stream([&](char* dst,DWORD size,DWORD* read) { return ReadFile(input.value,dst,size,read,nullptr); });
        return;
    }
    std::wstring hostname(Origin.begin(),Origin.end()),object(Prefix.begin(),Prefix.end());
    object.append(path.begin(),path.end());
    Internet session(WinHttpOpen(L"ZBox/WindowsMarket",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!WinHttpSetTimeouts(session.value,4000,5000,5000,8000)) Fail("download_failed");
    Internet connection(WinHttpConnect(session.value,hostname.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0));
    Internet request(WinHttpOpenRequest(connection.value,L"GET",object.c_str(),nullptr,WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
    DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    if(!WinHttpSetOption(request.value,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)) ||
       !WinHttpSendRequest(request.value,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0) ||
       !WinHttpReceiveResponse(request.value,nullptr)) Fail("download_failed");
    DWORD status{},size=sizeof(status);
    if(!WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX) || status!=200)
        Fail("download_failed");
    stream([&](char* dst,DWORD length,DWORD* read) { return WinHttpReadData(request.value,dst,length,read); });
}

std::string FetchCatalog(const fs::path& mirror,const std::atomic_bool& cancel) {
    std::string text;
    Transfer(mirror,"catalog.json",CatalogLimit,cancel,[&](auto part) { text.append(part.data(),part.size()); });
    return text;
}

void CheckDirectory(const fs::path& root) {
    DWORD attrs=GetFileAttributesW(IoPath(root).c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY) ||
       (attrs&FILE_ATTRIBUTE_REPARSE_POINT)) Fail("market_directory");
}
struct Temporary {
    fs::path path;
    HANDLE file;
    explicit Temporary(const fs::path& root,const wchar_t* extension=L".tmp") {
        CheckDirectory(root);
        std::array<unsigned char,16> nonce{};
        if(BCryptGenRandom(nullptr,nonce.data(),16,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0) Fail("random_name");
        std::wstring name=L"market-";
        constexpr wchar_t hex[]=L"0123456789abcdef";
        for(unsigned char c:nonce) { name+=hex[c>>4]; name+=hex[c&15]; }
        path=IoPath(root/(name+extension));
        file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE) Fail("market_write");
    }
    Temporary(const Temporary&)=delete;
    void Write(std::span<const char> bytes) {
        DWORD written{};
        if(!WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr) ||
           written!=bytes.size()) Fail("market_write");
    }
    void Close() {
        if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        file=INVALID_HANDLE_VALUE;
    }
    ~Temporary() {
        Close();
        if(!path.empty()) DeleteFileW(path.c_str());
    }
};
void Persist(const fs::path& directory,std::string_view bytes) {
    if(!CreateDirectoryW(IoPath(directory).c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) Fail("market_write");
    Temporary output(directory);
    output.Write(bytes);
    if(!FlushFileBuffers(output.file)) Fail("market_write");
    output.Close();
    if(!MoveFileExW(output.path.c_str(),IoPath(directory/L"catalog.json").c_str(),
                    MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) Fail("market_write");
    output.path.clear();
}
void CheckScreenshot(const fs::path& path,const Release& release) {
    File pinned(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    LARGE_INTEGER bytes{};
    if(!GetFileSizeEx(pinned.value,&bytes) || bytes.QuadPart!=release.screenshotBytes ||
       PluginArchiveSha256(path)!=release.screenshotSha256) Fail("screenshot_mismatch");
    struct Apartment {
        HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment(){ if(SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    GUID format{};
    UINT width{},height{};
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
       FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
       FAILED(decoder->GetContainerFormat(&format)) || format!=GUID_ContainerFormatPng ||
       FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&width,&height)) ||
       width!=release.screenshotWidth || height!=release.screenshotHeight) Fail("screenshot_mismatch");
}
}

bool Snapshot::IsCurrent() const {
    auto now=Now();
    return publishedAt<=now && now<expiresAt;
}
Store::Store(const fs::path& dataRoot,HostCompatibility host,fs::path mirror)
    :cache_(dataRoot/L"market"),host_(std::move(host)),mirror_(std::move(mirror)) {}

Store::Verified Store::Verify(std::string_view envelope) const {
    auto doc=Parse(envelope);
    auto root=yyjson_doc_get_root(doc.get());
    auto data=Decode(Field(root,"payload"));
    auto signature=Decode(Field(root,"signature"));
    Verified result;
    result.digest=CheckSignature(data,signature);
    auto payload=Parse(data);
    auto object=yyjson_doc_get_root(payload.get());
    auto& snapshot=result.snapshot;
    snapshot.serial=Number(object,"serial");
    snapshot.publishedAt=Number(object,"publishedAt");
    snapshot.expiresAt=Number(object,"expiresAt");
    if(Number(object,"schemaVersion")!=1 || !snapshot.serial || !snapshot.publishedAt ||
       snapshot.expiresAt<=snapshot.publishedAt) Fail();
    auto releases=yyjson_obj_get(object,"releases");
    if(!yyjson_is_arr(releases)) Fail();
    std::set<std::pair<std::string,std::string>> versions;
    size_t i,n; Value* item;
    yyjson_arr_foreach(releases,i,n,item) {
        auto id=Field(yyjson_obj_get(item,"manifest"),"id");
        auto known=std::find_if(Catalog.begin(),Catalog.end(),[&](const CatalogApp& app) {return app.id==id;});
        if(known==Catalog.end()) continue; // New routes require a host update.
        auto release=ReadRelease(item,*known,host_);
        if(!versions.emplace(id,release.version).second) Fail();
        auto current=snapshot.releases.find(id);
        if(current!=snapshot.releases.end()) {
            auto& old=current->second;
            if(old.compatibilityIssue.empty()!=release.compatibilityIssue.empty()) {
                if(old.compatibilityIssue.empty()) continue;
            } else if(ComparePluginVersions(old.version,release.version)>0) continue;
        }
        snapshot.releases[id]=std::move(release);
    }
    return result;
}

const Store::Verified& Store::LatestLocked() {
    if(current_) return *current_;
    std::string embeddedCatalog;
    for(const char* part:embedded::Parts) embeddedCatalog+=part;
    auto best=Verify(embeddedCatalog);
    // Keep expired signed snapshots as a serial floor. A newer snapshot replaces
    // the entire release set, so a withdrawn app cannot return via a merge.
    if(GetFileAttributesW(IoPath(cache_).c_str())!=INVALID_FILE_ATTRIBUTES) {
        try {
            CheckDirectory(cache_);
            auto cached=Verify(FetchCatalog(cache_,std::atomic_bool{false}));
            if(cached.snapshot.serial>best.snapshot.serial) best=std::move(cached);
        } catch(const std::runtime_error&) {
            // Invalid or inaccessible cache: the embedded signed catalog still works offline.
        }
    }
    current_.emplace(std::move(best));
    return *current_;
}
Snapshot Store::Load() {
    std::scoped_lock guard(lock_);
    return LatestLocked().snapshot;
}
Snapshot Store::Refresh(const std::atomic_bool& cancel) {
    auto bytes=FetchCatalog(mirror_,cancel);
    auto next=Verify(bytes);
    std::scoped_lock guard(lock_);
    Check(cancel);
    if(!next.snapshot.IsCurrent()) Fail("catalog_expired");
    const auto& previous=LatestLocked();
    if(next.snapshot.serial<previous.snapshot.serial ||
       (next.snapshot.serial==previous.snapshot.serial && next.digest!=previous.digest)) Fail("catalog_stale");
    if(next.snapshot.serial==previous.snapshot.serial) return previous.snapshot;
    Persist(cache_,bytes);
    current_.emplace(std::move(next));
    return current_->snapshot;
}

fs::path Store::Screenshot(const std::string& id,const std::atomic_bool& cancel) {
    Check(cancel);
    auto selected=[&] {
        std::scoped_lock guard(lock_);
        const auto& snapshot=LatestLocked().snapshot;
        auto found=snapshot.releases.find(id);
        if(!snapshot.IsCurrent() || found==snapshot.releases.end() || found->second.screenshotSha256.empty())
            Fail("screenshot_unavailable");
        return found->second;
    };
    auto release=selected();
    auto directory=cache_/L"previews";
    for(auto& dir:{cache_,directory}) {
        if(!CreateDirectoryW(IoPath(dir).c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) Fail("market_write");
        CheckDirectory(dir);
    }
    auto path=IoPath(directory/(release.screenshotSha256+".png"));
    if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES) {
        try { CheckScreenshot(path,release); return path; }
        catch(const std::runtime_error&) { /* Replace invalid bytes only after validating the new file. */ }
    }
    Temporary image(directory);
    Transfer(mirror_,ScreenshotPath(release),release.screenshotBytes,cancel,[&](auto part) { image.Write(part); });
    image.Close();
    CheckScreenshot(image.path,release);
    Check(cancel);
    if(selected().screenshotSha256!=release.screenshotSha256) Fail("catalog_stale");
    if(!MoveFileExW(image.path.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) Fail("market_write");
    image.path.clear();
    return path;
}

PreparedPlugin Store::Prepare(const std::string& id,const fs::path& staging,
                              const std::atomic_bool& cancel,const std::function<void(unsigned)>& progress) {
    Check(cancel);
    auto authorized=[&] {
        std::scoped_lock guard(lock_);
        const auto& snapshot=LatestLocked().snapshot;
        if(!snapshot.IsCurrent()) Fail("catalog_expired");
        auto found=snapshot.releases.find(id);
        if(found==snapshot.releases.end()) Fail("catalog_unavailable");
        if(!found->second.compatibilityIssue.empty()) Fail(found->second.compatibilityIssue.c_str());
        return found->second;
    };
    auto release=authorized();
    Temporary download(staging,L".zbox");
    uint64_t received=0;
    unsigned lastPercent=0;
    if(progress) progress(0);
    Transfer(mirror_,PackagePath(release),release.bytes,cancel,[&](auto part) {
        download.Write(part);
        received+=part.size();
        auto percent=static_cast<unsigned>(received*99/release.bytes);
        if(progress && percent!=lastPercent) progress(lastPercent=percent);
    });
    if(received!=release.bytes) Fail("download_size");
    download.Close();
    // Keep an extra read-only handle to prevent replacement between hashing and
    // extraction. The installer's own immutable snapshot must match as well.
    File pinned(CreateFileW(download.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(PluginArchiveSha256(download.path)!=release.sha256) Fail("package_mismatch");
    Check(cancel);
    auto package=PreparePluginPackage(download.path,staging,host_,PackageSource::Bundled);
    const auto& manifest=package.Manifest();
    if(package.Sha256()!=release.sha256 || manifest.id!=id || manifest.version!=release.version ||
       manifest.runtime!=release.runtime || manifest.minimumHostVersion.value_or("")!=release.minimumHostVersion ||
       manifest.maximumHostVersion.value_or("")!=release.maximumHostVersion) Fail("package_mismatch");
    if(authorized().sha256!=release.sha256) Fail("catalog_stale");
    if(progress) progress(100);
    Check(cancel);
    return package;
}
}
