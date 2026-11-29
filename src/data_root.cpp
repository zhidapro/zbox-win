#include "io_path.hpp"
#include "data_root.hpp"
#include <shlobj.h>

namespace zbox {
namespace fs=std::filesystem;
DataRootError::DataRootError(std::string reason,DWORD error)
    :std::runtime_error(reason+(error?" (Win32 "+std::to_string(error)+")":"")),code(std::move(reason)),win32Error(error){}
namespace {
[[noreturn]] void Fail(const char* code,DWORD error=0){throw DataRootError(code,error);}
Handle OpenDirectory(const fs::path& path,bool optional,bool ancestor=false){
    Handle file(CreateFileW(IoPath(path).c_str(),ancestor?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!file){auto error=GetLastError();if(optional&&(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND))return {};Fail("root_inspection_failed",error);}
    BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.get(),&info))Fail("root_information",GetLastError());
    if(GetFileType(file.get())!=FILE_TYPE_DISK||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)))Fail("unsafe_root_object");
    if(!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))Fail("root_object_type");
    return file;
}
std::vector<Handle> PinLocal(const fs::path& local){
    if(!local.is_absolute()||local!=local.lexically_normal()||local.native().find(L'\0')!=std::wstring::npos||local.root_name().native().size()!=2)Fail("invalid_local_app_data");
    for(const auto& part:local.relative_path()) {auto name=part.native();if(name.empty()||name.back()==L'.'||name.back()==L' '||name.find(L':')!=std::wstring::npos)Fail("invalid_local_app_data");}
    if(GetDriveTypeW(local.root_path().c_str())!=DRIVE_FIXED)Fail("unsupported_volume");
    // Pin every existing ancestor, rejecting junctions rather than following them.
    std::vector<Handle> pins;auto path=local.root_path();pins.push_back(OpenDirectory(path,false,true));
    for(const auto& part:local.relative_path()){path/=part;pins.push_back(OpenDirectory(path,false,true));}
    wchar_t type[64]{};if(!GetVolumeInformationByHandleW(pins.back().get(),nullptr,0,nullptr,nullptr,nullptr,type,64)||std::wstring(type)!=L"NTFS")Fail("unsupported_volume");
    return pins;
}
}
fs::path LocalAppDataDirectory(){
    PWSTR value{};auto result=SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_DONT_VERIFY,nullptr,&value);
    if(FAILED(result)){if(value)CoTaskMemFree(value);Fail("local_app_data_unavailable",static_cast<DWORD>(result));}
    struct Free {PWSTR value;~Free(){CoTaskMemFree(value);}} free{value};return fs::path(value);
}
fs::path PreparePortableLocalDirectory(const fs::path& executableDirectory){
    auto pins=PinLocal(executableDirectory);
    const auto data=executableDirectory/L"Data";
    fs::create_directory(IoPath(data));
    auto dataPin=OpenDirectory(data,false,true);
    const auto local=data/L"Local";
    fs::create_directory(IoPath(local));
    OpenDirectory(local,false,true);
    return local;
}
DataRootInspection InspectDataRoot(const fs::path& local){
    auto pins=PinLocal(local);
    auto root=local/L"zBox";
    return {root,bool(OpenDirectory(root,true))};
}
}
