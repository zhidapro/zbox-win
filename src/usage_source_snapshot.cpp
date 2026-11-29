#include "usage_source_snapshot.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <stdexcept>

namespace zbox::usage::prototype {
namespace {
[[noreturn]] void Fail(const char* text){throw std::runtime_error(text);}
struct File {HANDLE h=INVALID_HANDLE_VALUE;~File(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}};
struct Algorithm {BCRYPT_ALG_HANDLE h{};~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}};
struct Hash {BCRYPT_HASH_HANDLE h{};~Hash(){if(h)BCryptDestroyHash(h);}};
void Feed(BCRYPT_HASH_HANDLE hash,const void* data,std::size_t bytes){if(bytes&&BCryptHashData(hash,const_cast<PUCHAR>(static_cast<const UCHAR*>(data)),static_cast<ULONG>(bytes),0)<0)Fail("snapshot_hash_failed");}
void Length(BCRYPT_HASH_HANDLE hash,std::uint64_t value){std::array<std::uint8_t,8> bytes{};for(int i=7;i>=0;--i){bytes[static_cast<std::size_t>(i)]=static_cast<std::uint8_t>(value&255);value>>=8;}Feed(hash,bytes.data(),bytes.size());}
bool ValidID(const std::string& id){return !id.empty()&&id.size()<=128&&id.front()!='.'&&id.back()!='.'&&id.find('.')!=std::string::npos&&id.find("..")==std::string::npos&&id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")==std::string::npos;}
}
SourceSnapshot CaptureSources(const std::filesystem::path& root,std::vector<std::string> ids,const std::function<void(std::size_t)>& afterRead){
    if(!root.is_absolute()||root!=root.lexically_normal()||ids.size()>4096)Fail("invalid_snapshot_input");std::sort(ids.begin(),ids.end());if(std::adjacent_find(ids.begin(),ids.end())!=ids.end())Fail("duplicate_source_id");for(const auto& id:ids)if(!ValidID(id))Fail("invalid_source_id");
    SourceSnapshot result;File pinnedRoot;pinnedRoot.h=CreateFileW(root.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);FILE_ID_INFO rootID{};BY_HANDLE_FILE_INFORMATION rootInfo{};if(pinnedRoot.h==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(pinnedRoot.h,&rootInfo)||!(rootInfo.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(rootInfo.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!GetFileInformationByHandleEx(pinnedRoot.h,FileIdInfo,&rootID,sizeof(rootID)))Fail("snapshot_root_unavailable");result.rootVolume=rootID.VolumeSerialNumber;std::copy(std::begin(rootID.FileId.Identifier),std::end(rootID.FileId.Identifier),result.rootFileId.begin());std::size_t total=0;
    for(const auto& id:ids){LegacySource source;source.id=id;auto path=root/L"business"/std::filesystem::path(id)/L"preferences.json";
        File file;file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file.h==INVALID_HANDLE_VALUE){auto error=GetLastError();if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)Fail("snapshot_source_unavailable");}
        else {BY_HANDLE_FILE_INFORMATION before{},after{};LARGE_INTEGER size{};if(GetFileType(file.h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.h,&before)||before.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)||before.nNumberOfLinks!=1||!GetFileSizeEx(file.h,&size)||size.QuadPart<0||size.QuadPart>65536)Fail("snapshot_source_invalid");
            source.exists=true;source.bytes.resize(static_cast<std::size_t>(size.QuadPart));DWORD read{};if(!ReadFile(file.h,source.bytes.data(),static_cast<DWORD>(source.bytes.size()),&read,nullptr)||read!=source.bytes.size()||!GetFileInformationByHandle(file.h,&after)||before.nFileSizeHigh!=after.nFileSizeHigh||before.nFileSizeLow!=after.nFileSizeLow||CompareFileTime(&before.ftLastWriteTime,&after.ftLastWriteTime)!=0)Fail("snapshot_source_changed");
            total+=source.bytes.size();if(total>16u*1024u*1024u)Fail("snapshot_budget_exceeded");}
        result.sources.push_back(std::move(source));if(afterRead)afterRead(result.sources.size());
    }
    Algorithm algorithm;if(BCryptOpenAlgorithmProvider(&algorithm.h,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)Fail("snapshot_hash_failed");DWORD objectSize=0,returned=0;if(BCryptGetProperty(algorithm.h,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&objectSize),sizeof(objectSize),&returned,0)<0||returned!=sizeof(objectSize))Fail("snapshot_hash_failed");std::vector<std::uint8_t> object(objectSize);Hash hash;if(BCryptCreateHash(algorithm.h,&hash.h,object.data(),objectSize,nullptr,0,0)<0)Fail("snapshot_hash_failed");
    const char version[]="zbox-windows-legacy-usage-snapshot-v1";Feed(hash.h,version,sizeof(version)-1);Length(hash.h,result.sources.size());for(const auto& source:result.sources){Length(hash.h,source.id.size());Feed(hash.h,source.id.data(),source.id.size());std::uint8_t present=source.exists?1:0;Feed(hash.h,&present,1);Length(hash.h,source.bytes.size());Feed(hash.h,source.bytes.data(),source.bytes.size());}
    if(BCryptFinishHash(hash.h,result.sha256.data(),static_cast<ULONG>(result.sha256.size()),0)<0)Fail("snapshot_hash_failed");return result;
}
bool MatchesSources(const SourceSnapshot& snapshot,const std::filesystem::path& root,std::vector<std::string> ids){auto current=CaptureSources(root,std::move(ids));return current.sha256==snapshot.sha256&&current.rootVolume==snapshot.rootVolume&&current.rootFileId==snapshot.rootFileId;}
}
