#pragma once
#include <windows.h>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <winioctl.h>
#include <cstring>

// Test-only fixture. This is not a trusted package resolver.
namespace web_handle_fixture {
struct Handle {HANDLE value=INVALID_HANDLE_VALUE;explicit Handle(HANDLE h):value(h){}~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;};
inline constexpr const wchar_t* names[]={L"index.html",L"style.css",L"json.css",L"skin.css",L"icon.png",L"editors.js",L"app.js"};
inline bool FileInfo(HANDLE file,BY_HANDLE_FILE_INFORMATION& info){return file!=INVALID_HANDLE_VALUE&&GetFileType(file)==FILE_TYPE_DISK&&GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))&&info.nNumberOfLinks==1;}
inline bool Same(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b){return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow;}
class Resources {
    std::vector<std::unique_ptr<Handle>> pinned_;
    std::map<std::wstring,std::vector<BYTE>> bytes_;
public:
    const std::vector<BYTE>* Find(const std::wstring& name)const {auto it=bytes_.find(name);return it==bytes_.end()?nullptr:&it->second;}
    HANDLE FindHandle(const std::wstring& name)const {for(size_t i=0;i<std::size(names);++i)if(name==names[i]&&i<pinned_.size())return pinned_[i]->value;return INVALID_HANDLE_VALUE;}
    bool Prepare(const std::filesystem::path& original,const std::filesystem::path& alias){
        for(const auto* name:names){
            auto pinned=std::make_unique<Handle>(CreateFileW((original/name).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            Handle observed(CreateFileW((alias/name).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            BY_HANDLE_FILE_INFORMATION a{},b{};if(!FileInfo(pinned->value,a)||!FileInfo(observed.value,b)||!Same(a,b)||a.nFileSizeHigh||a.nFileSizeLow>1024*1024)return false;
            std::vector<BYTE> contents(a.nFileSizeLow);DWORD read=0;
            if(!ReadFile(pinned->value,contents.data(),static_cast<DWORD>(contents.size()),&read,nullptr)||read!=contents.size())return false;
            bytes_.emplace(name,std::move(contents));pinned_.push_back(std::move(pinned));
        }
        return true;
    }
};
inline bool Junction(const std::filesystem::path& junction,const std::filesystem::path& target){
    struct Mount {DWORD tag;WORD length,reserved,subOffset,subLength,printOffset,printLength;wchar_t path[32768];};
    auto buffer=std::make_unique<Mount>();auto name=std::wstring(L"\\??\\")+target.wstring();if(name.size()>=32760)return false;
    buffer->tag=IO_REPARSE_TAG_MOUNT_POINT;buffer->subLength=static_cast<WORD>(name.size()*sizeof(wchar_t));buffer->printOffset=static_cast<WORD>((name.size()+1)*sizeof(wchar_t));buffer->length=static_cast<WORD>(8+(name.size()+2)*sizeof(wchar_t));std::memcpy(buffer->path,name.c_str(),(name.size()+1)*sizeof(wchar_t));
    Handle handle(CreateFileW(junction.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));if(handle.value==INVALID_HANDLE_VALUE)return false;
    DWORD bytes=0;return DeviceIoControl(handle.value,FSCTL_SET_REPARSE_POINT,buffer.get(),8+buffer->length,nullptr,0,&bytes,nullptr)!=FALSE;
}
}
