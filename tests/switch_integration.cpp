#include "../src/switch_core.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace zbox::appswitch;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
HWND FindOwned(DWORD wanted){struct Search{DWORD pid;HWND result;};Search search{wanted,nullptr};EnumWindows([](HWND w,LPARAM p)->BOOL{auto& s=*reinterpret_cast<Search*>(p);DWORD pid{};GetWindowThreadProcessId(w,&pid);wchar_t name[80]{};GetClassNameW(w,name,80);if((!s.pid||s.pid==pid)&&std::wstring_view(name)==L"zBox.SwitchOwnedFixture"){s.result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&search));return search.result;}
bool IsChild(DWORD pid){HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)return false;PROCESSENTRY32W entry{sizeof(entry)};bool result=false;if(Process32FirstW(snapshot,&entry))do{if(entry.th32ProcessID==pid){result=entry.th32ParentProcessID==GetCurrentProcessId();break;}}while(Process32NextW(snapshot,&entry));CloseHandle(snapshot);return result;}
template<class F> bool Until(F f){auto end=GetTickCount64()+8000;while(GetTickCount64()<end){if(f())return true;Sleep(30);}return false;}
int wmain(int argc,wchar_t** argv){PROCESS_INFORMATION child{};HWND window{};try{
    Require(argc==2,"supply absolute path to owned fixture EXE");Require(!FindOwned(0),"another switch fixture exists; do not touch it");WindowsPlatform native;auto target=native.Resolve(argv[1]);Require(target.status==ResolveStatus::Ready,"fixture resolution failed");
    STARTUPINFOW startup{sizeof(startup)};Require(CreateProcessW(target.executable.c_str(),nullptr,nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&child)!=FALSE,"create owned fixture failed");CloseHandle(child.hThread);child.hThread=nullptr;
    Require(Until([&]{window=FindOwned(child.dwProcessId);return window&&IsWindowVisible(window);}),"fixture window timeout");auto found=native.Discover(target);Require(found.ok&&found.running&&!found.windows.empty(),"real instance discovery failed");
    ShowWindow(window,SW_MINIMIZE);Require(Until([&]{return IsIconic(window)!=FALSE;}),"fixture minimize failed");auto result=Activate(native,target.executable);std::cout<<"activation outcome="<<static_cast<int>(result)<<"\n";Require(result==Outcome::ActivationRequested,"restore or foreground request failed or was restricted");Require(Until([&]{return !IsIconic(window)&&GetForegroundWindow()==window;}),"restored window did not reach foreground");
    PostMessageW(window,WM_CLOSE,0,0);Require(WaitForSingleObject(child.hProcess,8000)==WAIT_OBJECT_0,"owned fixture did not exit");CloseHandle(child.hProcess);child.hProcess=nullptr;window=nullptr;
    result=Activate(native,target.executable);Require(result==Outcome::Launched,"cold-start request failed or could not establish absence");HWND launched{};Require(Until([&]{launched=FindOwned(0);return launched!=nullptr;}),"launched fixture window timeout");DWORD launchedPID{};GetWindowThreadProcessId(launched,&launchedPID);Require(IsChild(launchedPID),"refusing to control a fixture not started by this test");child.hProcess=OpenProcess(SYNCHRONIZE,FALSE,launchedPID);Require(child.hProcess!=nullptr,"cannot monitor launched fixture");window=launched;PostMessageW(window,WM_CLOSE,0,0);Require(WaitForSingleObject(child.hProcess,8000)==WAIT_OBJECT_0,"launched fixture did not exit");CloseHandle(child.hProcess);child.hProcess=nullptr;window=nullptr;
    std::cout<<"PASS owned fixture discovery, minimize, restore, foreground, cold start and exit\n";return 0;
}catch(const std::exception& error){if(window&&IsWindow(window))PostMessageW(window,WM_CLOSE,0,0);if(child.hProcess){WaitForSingleObject(child.hProcess,3000);CloseHandle(child.hProcess);}if(child.hThread)CloseHandle(child.hThread);std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
