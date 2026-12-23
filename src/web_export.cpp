#include "web_export.hpp"
#include "io_path.hpp"
#include <shobjidl.h>
#include <wrl.h>
#include <fstream>
#include <algorithm>

namespace zbox::webservices {
namespace {
namespace fs=std::filesystem;
[[noreturn]] void Failed(){throw std::runtime_error("file_export_failed");}
void SafeDirectory(const fs::path& path){
    if(!path.is_absolute())Failed();fs::path cursor;
    for(const auto& part:path.lexically_normal()){cursor/=part;auto a=GetFileAttributesW(IoPath(cursor).c_str());if(a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT)||!(a&FILE_ATTRIBUTE_DIRECTORY))Failed();}
}
std::wstring Token(){GUID id{};if(FAILED(CoCreateGuid(&id)))Failed();wchar_t text[40]{};StringFromGUID2(id,text,40);return std::wstring(text+1,36);}
bool ManagedTemp(const fs::path& path){auto name=path.filename().wstring();if(name.size()!=49||!name.starts_with(L".zbox-export-"))return false;for(size_t i=13;i<name.size();++i){auto c=name[i];if(i==21||i==26||i==31||i==36){if(c!=L'-')return false;}else if(!iswxdigit(c))return false;}return true;}
}
bool ValidExportName(const std::string& name){
    if(name.empty()||name.size()>200)return false;auto wide=Wide(name);
    if(wide.empty()||wide.back()==L'.'||wide.back()==L' '||wide.find_first_of(L"<>:\"/\\|?*")!=wide.npos)return false;
    for(auto c:wide)if(c<32)return false;
    auto stem=wide.substr(0,wide.find(L'.'));while(!stem.empty()&&stem.back()==L' ')stem.pop_back();std::transform(stem.begin(),stem.end(),stem.begin(),[](wchar_t c){return towupper(c);});
    if(stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||stem==L"CONIN$"||stem==L"CONOUT$")return false;
    if(stem.size()==4&&(stem.starts_with(L"COM")||stem.starts_with(L"LPT"))&&(std::wstring_view(L"123456789¹²³").find(stem[3])!=std::wstring_view::npos))return false;
    return true;
}
bool ValidOfflineExport(const std::string& name){
    if(!ValidExportName(name)||name.starts_with("."))return false;
    auto text=Wide(name);
    for(auto c:text)if(c==0x061c||c==0x200e||c==0x200f||(c>=0x202a&&c<=0x202e)||
                        (c>=0x2066&&c<=0x2069)||(c>=127&&c<=159))return false;
    auto ext=fs::path(text).extension().wstring();
    for(auto& c:ext)if(c>=L'A'&&c<=L'Z')c=static_cast<wchar_t>(c+32);
    for(auto allowed:{L".txt",L".md",L".csv",L".json",L".tsv",L".log",L".png",L".jpg",L".jpeg",L".webp"})
        if(ext==allowed)return true;
    return false;
}
ExportDirectory::ExportDirectory(const fs::path& business):journal(business/L"export-pending.txt"){
    SafeDirectory(business);auto attributes=GetFileAttributesW(IoPath(journal).c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return;
    if(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))Failed();
    std::ifstream in(IoPath(journal),std::ios::binary);std::string text((std::istreambuf_iterator<char>(in)),{});in.close();if(text.size()>32768)Failed();
    if(!text.empty()){fs::path pending(Wide(text));if(!ManagedTemp(pending))Failed();SafeDirectory(pending.parent_path());if(!DeleteFileW(IoPath(pending).c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)Failed();}
    DeleteFileW(IoPath(journal).c_str());
}
void ExportDirectory::Select(const fs::path& path){
    auto next=path.lexically_normal();SafeDirectory(next);
    Handle selected(CreateFileW(IoPath(next).c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!selected)Failed();FILE_ATTRIBUTE_TAG_INFO info{};if(!GetFileInformationByHandleEx(selected.get(),FileAttributeTagInfo,&info,sizeof(info))||(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))Failed();
    directory=next;lease=std::move(selected);
}
void ExportDirectory::Choose(HWND owner){
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))Failed();
    DWORD options{};dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
    auto result=dialog->Show(owner);if(result==HRESULT_FROM_WIN32(ERROR_CANCELLED))throw std::runtime_error("cancelled");if(FAILED(result))Failed();
    Microsoft::WRL::ComPtr<IShellItem> item;dialog->GetResult(&item);PWSTR name{};if(!item||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&name)))Failed();fs::path path(name);CoTaskMemFree(name);Select(path);
}
void ExportDirectory::Finish(){lease.reset();directory.clear();}
std::string ExportDirectory::Write(const std::string& name,std::span<const unsigned char> bytes){
    if(!ValidExportName(name))throw std::runtime_error("invalid_filename");if(!lease)throw std::runtime_error("directory_not_selected");if(bytes.size()>20*1024*1024)throw std::runtime_error("transfer_failed");SafeDirectory(directory);
    auto temp=directory/(L".zbox-export-"+Token());
    // Record before creating the file, so a process interruption is recoverable on next open.
    {std::ofstream record(IoPath(journal),std::ios::binary|std::ios::trunc);auto value=Utf8(temp.wstring());if(!record.write(value.data(),value.size())||!record.flush())Failed();}
    Handle file(CreateFileW(IoPath(temp).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_HIDDEN,nullptr));if(!file){DeleteFileW(IoPath(journal).c_str());Failed();}
    try{
        DWORD count{};if(!WriteFile(file.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)||count!=bytes.size()||!FlushFileBuffers(file.get()))Failed();file.reset();
        auto input=fs::path(Wide(name));auto stem=input.stem().wstring(),ext=input.extension().wstring();
        for(int i=0;i<10000;++i){auto final=stem+(i?L"-"+std::to_wstring(i):L"")+ext;auto path=directory/final;
            if(MoveFileExW(IoPath(temp).c_str(),IoPath(path).c_str(),MOVEFILE_WRITE_THROUGH)){SetFileAttributesW(IoPath(path).c_str(),FILE_ATTRIBUTE_NORMAL);DeleteFileW(IoPath(journal).c_str());return Utf8(final);}
            auto error=GetLastError();if(error!=ERROR_FILE_EXISTS&&error!=ERROR_ALREADY_EXISTS&&GetFileAttributesW(IoPath(path).c_str())==INVALID_FILE_ATTRIBUTES)Failed();
        }Failed();
    }catch(...){file.reset();if(DeleteFileW(IoPath(temp).c_str()))DeleteFileW(IoPath(journal).c_str());throw;}
}
}
