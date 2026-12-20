#include "switch_core.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>
#include <memory>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <appmodel.h>
#include <dwmapi.h>
#include <wrl/client.h>

namespace zbox::appswitch {
namespace {
struct Close { void operator()(void* value)const{if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);} };
using Handle=std::unique_ptr<void,Close>;
bool EqualPath(const std::wstring& a,const std::wstring& b){return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;}
std::wstring FileIdentity(HANDLE file){FILE_ID_INFO info{};if(!GetFileInformationByHandleEx(file,FileIdInfo,&info,sizeof(info)))return {};std::wstring id=std::to_wstring(info.VolumeSerialNumber)+L":";for(auto b:info.FileId.Identifier){constexpr wchar_t hex[]=L"0123456789abcdef";id+=hex[b>>4];id+=hex[b&15];}return id;}
std::wstring FinalPath(HANDLE file){DWORD count=GetFinalPathNameByHandleW(file,nullptr,0,FILE_NAME_NORMALIZED);if(!count||count>32768)return {};std::wstring path(count,L'\0');auto written=GetFinalPathNameByHandleW(file,path.data(),count,FILE_NAME_NORMALIZED);if(!written||written>=count)return {};path.resize(written);return path;}
std::wstring BaseName(const std::wstring& path){auto at=path.find_last_of(L"\\/");return at==std::wstring::npos?path:path.substr(at+1);}
std::wstring ProcessIdentity(DWORD pid){Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!process)return {};std::wstring path(32768,L'\0');DWORD count=static_cast<DWORD>(path.size());if(!QueryFullProcessImageNameW(process.get(),0,path.data(),&count))return {};path.resize(count);Handle file(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));return file&&file.get()!=INVALID_HANDLE_VALUE?FileIdentity(file.get()):std::wstring{};}
bool StillOwned(const Window& window){auto hwnd=reinterpret_cast<HWND>(window.handle);DWORD pid{};return IsWindow(hwnd)&&GetWindowThreadProcessId(hwnd,&pid)&&pid==window.process;}
std::wstring ProcessAppID(DWORD pid){Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!process)return {};UINT32 size=0;if(GetApplicationUserModelId(process.get(),&size,nullptr)!=ERROR_INSUFFICIENT_BUFFER||size>4096)return {};std::wstring id(size,L'\0');if(GetApplicationUserModelId(process.get(),&size,id.data())!=ERROR_SUCCESS)return {};id.resize(size?size-1:0);return id;}
std::wstring WindowAppID(HWND window){Microsoft::WRL::ComPtr<IPropertyStore> properties;PROPVARIANT value{};std::wstring id;if(SUCCEEDED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&properties)))&&SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID,&value))&&value.vt==VT_LPWSTR&&value.pwszVal)id=value.pwszVal;PropVariantClear(&value);return id;}

bool NormalWindow(HWND hwnd){
    if(!IsWindowVisible(hwnd)||IsIconic(hwnd))return false;
    const auto style=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if(style&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST))return false;
    if(style&WS_EX_LAYERED){
        BYTE alpha{};DWORD flags{};
        if(GetLayeredWindowAttributes(hwnd,nullptr,&alpha,&flags)&&(flags&LWA_ALPHA)&&!alpha)return false;
    }
    DWORD cloaked{};
    return FAILED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))||!cloaked;
}
// Keep a snapshot even if a foreground event cancels the pending request while enumerating.
std::vector<Window> CoveredWindows(std::vector<Window> app){
    std::vector<Frame> screens;
    if(!EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR,HDC,LPRECT r,LPARAM data)->BOOL{
        reinterpret_cast<std::vector<Frame>*>(data)->push_back({r->left,r->top,r->right,r->bottom});
        return TRUE;
    },reinterpret_cast<LPARAM>(&screens))||screens.size()<2)return {};

    // Discover returns the MRU order, so sample the actual desktop Z order after activation.
    // Match both HWND and PID: a single ApplicationFrameHost can host unrelated apps.
    struct Snapshot {const std::vector<Window>& app;std::vector<Layer> layers;} snapshot{app,{}};
    if(!EnumWindows([](HWND hwnd,LPARAM data)->BOOL{
        if(!NormalWindow(hwnd))return TRUE;
        auto& s=*reinterpret_cast<Snapshot*>(data);
        RECT r{};
        if(FAILED(DwmGetWindowAttribute(hwnd,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof(r)))&&!GetWindowRect(hwnd,&r))return TRUE;
        DWORD pid{};
        if(IsRectEmpty(&r)||!GetWindowThreadProcessId(hwnd,&pid))return TRUE;
        const auto handle=reinterpret_cast<std::uintptr_t>(hwnd);
        const bool same=std::any_of(s.app.begin(),s.app.end(),[&](const Window& w){return w.handle==handle&&w.process==pid;});
        s.layers.push_back({{handle,pid,false},{r.left,r.top,r.right,r.bottom},same});
        return TRUE;
    },reinterpret_cast<LPARAM>(&snapshot)))return {};
    return CoveredSiblings(app.front().handle,screens,snapshot.layers);
}
}
bool CouldBeTargetImage(const std::wstring& observed,const Target& target){return EqualPath(observed,target.imageName)||EqualPath(observed,BaseName(target.executable));}
Target WindowsPlatform::Resolve(const std::wstring& path){
    if(path.size()<7||path.size()>32767||path.find(L'\0')!=std::wstring::npos)return {};
    if(path.starts_with(L"shell:AppsFolder\\")){
        auto id=path.substr(17);if(id.empty()||id.size()>512||id.find_first_of(L"/\r\n")!=id.npos)return {};
        // Desktop app IDs can be known-folder-relative paths, including backslashes.
        Microsoft::WRL::ComPtr<IShellItem2> item;
        if(FAILED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder,KF_FLAG_DEFAULT,id.c_str(),IID_PPV_ARGS(&item))))return {ResolveStatus::Missing};
        if(id.find(L'!')==id.npos||id.find(L'\\')!=id.npos){
            // AppsFolder also contains desktop apps. Resolve their file identity so
            // selection, duplicate detection and window activation match EXE/LNK entries.
            PWSTR value{};if(FAILED(item->GetString(PKEY_Link_TargetParsingPath,&value)))return {};
            std::wstring executable=value?value:L"";CoTaskMemFree(value);
            if(executable.size()<4||_wcsicmp(executable.c_str()+executable.size()-4,L".exe"))return {};
            auto target=Resolve(executable);value=nullptr;if(SUCCEEDED(item->GetString(PKEY_Link_Arguments,&value))){target.arguments=value?value:L"";CoTaskMemFree(value);}return target;
        }
        Target target{ResolveStatus::Ready,path,path,L""};target.appID=id;return target;
    }
    if(_wcsicmp(path.c_str()+path.size()-4,L".lnk")==0){
        using Microsoft::WRL::ComPtr;ComPtr<IShellLinkW> link;ComPtr<IPersistFile> file;if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))||FAILED(link.As(&file))||FAILED(file->Load(path.c_str(),STGM_READ)))return {ResolveStatus::Missing};
        ComPtr<IPropertyStore> props;PROPVARIANT app{};std::wstring targetPath;if(SUCCEEDED(link.As(&props))&&SUCCEEDED(props->GetValue(PKEY_AppUserModel_ID,&app))){if(app.vt==VT_LPWSTR&&app.pwszVal&&wcschr(app.pwszVal,L'!'))targetPath=L"shell:AppsFolder\\"+std::wstring(app.pwszVal);PropVariantClear(&app);}
        wchar_t resolved[32768]{},args[32768]{},directory[32768]{};if(targetPath.empty()){if(FAILED(link->GetPath(resolved,32768,nullptr,SLGP_RAWPATH))||!resolved[0]||_wcsicmp(resolved+wcslen(resolved)-std::min<size_t>(4,wcslen(resolved)),L".exe"))return {};targetPath=resolved;}auto target=Resolve(targetPath);link->GetArguments(args,32768);link->GetWorkingDirectory(directory,32768);target.arguments=args;target.directory=directory;return target;
    }
    const bool drive=std::iswalpha(path[0])&&path[1]==L':'&&(path[2]==L'\\'||path[2]==L'/');
    const bool unc=path.size()>4&&path[0]==L'\\'&&path[1]==L'\\'&&path[2]!=L'?'&&path[2]!=L'.';
    if(!drive&&!unc)return {};
    const auto suffix=path.substr(path.size()-4);if(CompareStringOrdinal(suffix.c_str(),-1,L".exe",-1,TRUE)!=CSTR_EQUAL)return {};
    Handle file(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file||file.get()==INVALID_HANDLE_VALUE){auto error=GetLastError();return {error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND?ResolveStatus::Missing:ResolveStatus::Denied,{},{}};}
    BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.get(),&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return {};
    auto identity=FileIdentity(file.get()),canonical=FinalPath(file.get());if(identity.empty()||canonical.empty())return {ResolveStatus::Denied,{},{},{}};
    return {ResolveStatus::Ready,path,identity,BaseName(canonical)};
}
void WindowsPlatform::RememberForeground(std::uintptr_t window){
    DWORD pid{};if(!window||!GetWindowThreadProcessId(reinterpret_cast<HWND>(window),&pid))return;
    if(!pending_.empty()){
        if(window==pending_.front().handle)source_=0;
        else if(window!=source_)CancelRaise();
    }
    recent_[window]={pid,++sequence_};if(recent_.size()>128){auto oldest=std::min_element(recent_.begin(),recent_.end(),[](const auto& a,const auto& b){return a.second.second<b.second.second;});recent_.erase(oldest);}
}
Discovery WindowsPlatform::Discover(const Target& target){
    Discovery result;Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot||snapshot.get()==INVALID_HANDLE_VALUE)return result;
    PROCESSENTRY32W entry{sizeof(entry)};if(!Process32FirstW(snapshot.get(),&entry))return result;
    std::vector<DWORD> matches;do{const auto identity=target.appID.empty()?ProcessIdentity(entry.th32ProcessID):ProcessAppID(entry.th32ProcessID);if(identity.empty()){if(target.appID.empty()&&CouldBeTargetImage(entry.szExeFile,target))result.uncertain=true;}else if(EqualPath(identity,target.appID.empty()?target.identity:target.appID))matches.push_back(entry.th32ProcessID);}while(Process32NextW(snapshot.get(),&entry));if(GetLastError()!=ERROR_NO_MORE_FILES)return result;
    result.running=!matches.empty();struct Context{const std::vector<DWORD>* matches;std::vector<Window>* windows;const std::wstring* appID;};Context context{&matches,&result.windows,&target.appID};
    if(!EnumWindows([](HWND hwnd,LPARAM data)->BOOL{
        auto& c=*reinterpret_cast<Context*>(data);if(!IsWindowVisible(hwnd)||GetWindow(hwnd,GW_OWNER))return TRUE;DWORD cloaked{};if(SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)return TRUE;
        DWORD pid{};GetWindowThreadProcessId(hwnd,&pid);bool match=std::find(c.matches->begin(),c.matches->end(),pid)!=c.matches->end();
        if(!match&&!c.appID->empty())match=EqualPath(WindowAppID(hwnd),*c.appID);
        if(!match&&!c.appID->empty()){
            // UWP content can live under a top-level ApplicationFrameHost window.
            struct Children{const std::vector<DWORD>* matches;bool found=false;} children{c.matches};
            EnumChildWindows(hwnd,[](HWND child,LPARAM value)->BOOL{auto& c=*reinterpret_cast<Children*>(value);DWORD pid{};GetWindowThreadProcessId(child,&pid);if(std::find(c.matches->begin(),c.matches->end(),pid)!=c.matches->end()){c.found=true;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&children));match=children.found;
        }
        if(!match)return TRUE;auto candidate=GetLastActivePopup(hwnd);DWORD popupPID{};GetWindowThreadProcessId(candidate,&popupPID);if(!IsWindowVisible(candidate)||popupPID!=pid)candidate=hwnd;if(IsWindowEnabled(candidate))c.windows->push_back({reinterpret_cast<std::uintptr_t>(candidate),pid,IsIconic(candidate)!=FALSE});return TRUE;
    },reinterpret_cast<LPARAM>(&context)))return result;
    auto rank=[&](const Window& w){auto found=recent_.find(w.handle);return found!=recent_.end()&&found->second.first==w.process?found->second.second:0;};
    std::stable_sort(result.windows.begin(),result.windows.end(),[&](const auto& a,const auto& b){return rank(a)>rank(b);});
    result.ok=true;return result;
}
bool WindowsPlatform::Launch(const Target& target){
    if(!target.appID.empty()){Microsoft::WRL::ComPtr<IApplicationActivationManager> manager;DWORD pid{};return SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&manager)))&&SUCCEEDED(manager->ActivateApplication(target.appID.c_str(),target.arguments.c_str(),AO_NOERRORUI,&pid));}
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};auto command=L"\""+target.executable+L"\""+(target.arguments.empty()?L"":L" "+target.arguments);BOOL inJob=FALSE;if(!IsProcessInJob(GetCurrentProcess(),nullptr,&inJob))return false;
    if(!CreateProcessW(target.executable.c_str(),command.data(),nullptr,nullptr,FALSE,inJob?CREATE_BREAKAWAY_FROM_JOB:0,nullptr,target.directory.empty()?nullptr:target.directory.c_str(),&startup,&process))return false;CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,3000);CloseHandle(process.hProcess);return true;
}
bool WindowsPlatform::Restore(const Window& window){return StillOwned(window)&&ShowWindowAsync(reinterpret_cast<HWND>(window.handle),SW_RESTORE)!=FALSE;}
bool WindowsPlatform::RequestForeground(const std::vector<Window>& recentFirst){
    CancelRaise();
    source_=reinterpret_cast<std::uintptr_t>(GetForegroundWindow());
    if(recentFirst.empty()||!StillOwned(recentFirst.front())||!SetForegroundWindow(reinterpret_cast<HWND>(recentFirst.front().handle)))return false;
    if(recentFirst.size()>1&&GetSystemMetrics(SM_CMONITORS)>1){
        pending_=recentFirst;
        deadline_=GetTickCount64()+800;
    }
    return true;
}
bool WindowsPlatform::RaiseCoveredSiblings(){
    if(pending_.empty()||GetTickCount64()>=deadline_)return false;
    const Window recent=pending_.front();
    const auto anchor=reinterpret_cast<HWND>(recent.handle);
    if(!StillOwned(recent))return false;
    const auto front=GetForegroundWindow();
    if(front!=anchor)return !front||reinterpret_cast<std::uintptr_t>(front)==source_;
    source_=0;
    if(IsIconic(anchor))return true; // ShowWindowAsync may still be restoring the recent window.
    if(!NormalWindow(anchor))return false;
    const auto covered=CoveredWindows(pending_);
    for(const auto& sibling:covered){
        const auto hwnd=reinterpret_cast<HWND>(sibling.handle);
        if(!StillOwned(sibling)||!NormalWindow(hwnd)||!IsWindowEnabled(hwnd))continue;
        if(pending_.empty()||GetTickCount64()>=deadline_||GetForegroundWindow()!=anchor||!StillOwned(recent)||!NormalWindow(anchor))return false;
        // Insert behind the recent window, never above it or into the topmost band.
        SetWindowPos(hwnd,anchor,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS);
    }
    return !covered.empty();
}
}
