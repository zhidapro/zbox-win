// Product preferences adapter + transaction facade with isolated data and fake APIs.
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace injected {
enum class Mode {Normal,BeforeMove,AfterMove,ConcurrentMove,Cooperative};Mode mode=Mode::Normal;std::filesystem::path alternate;bool concurrentMoved=false;std::function<void()> concurrentAttempt;
BOOL WINAPI Move(LPCWSTR from,LPCWSTR to,DWORD flags){if(mode==Mode::BeforeMove){SetLastError(ERROR_WRITE_FAULT);return FALSE;}if(mode==Mode::ConcurrentMove)concurrentMoved=::MoveFileExW(alternate.c_str(),to,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;if(mode==Mode::Cooperative&&concurrentAttempt)concurrentAttempt();auto ok=::MoveFileExW(from,to,flags);if(ok&&mode==Mode::AfterMove){SetLastError(ERROR_WRITE_FAULT);return FALSE;}return ok;}
}
#define MoveFileExW injected::Move
#include "../src/host_preferences.cpp"
#undef MoveFileExW
#include "../src/host_hotkey_preferences.hpp"
#include "../src/host_hotkeys.hpp"

using namespace zbox;
namespace hc {using Api=zbox::HostHotkeyApi;using Commit=zbox::HostHotkeyCommit;using HostHotkeys=zbox::HostHotkeys;}
namespace pc=zbox::host_hotkey_preferences;
namespace fs=std::filesystem;
void Require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Fake final:hc::Api {
    std::map<int,UINT> keys;
    bool Register(HWND,int token,UINT,UINT vk,DWORD& error)noexcept override{keys[token]=vk;error=0;return true;}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{keys.erase(token);error=0;return true;}
};
void Seed(const fs::path& root,const HostPreferences& prefs){fs::create_directory(root);std::ofstream out(root/L"preferences.json",std::ios::binary);out<<EncodeHostPreferences(prefs);Require(bool(out),"fixture seed failed");}
HostPreferences Value(char key){HostPreferences p;p.windowsShortcuts.clear();p.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|key);return p;}
void CooperativeCase(const fs::path& root){
    auto folder=root/L"cooperative";auto before=Value('A'),desired=Value('B'),other=Value('C');Seed(folder,before);bool sameThreadBlocked=false,otherProcessBlocked=false;
    injected::concurrentAttempt=[&]{
        auto concurrent=pc::Save(folder,before,other);sameThreadBlocked=concurrent.state==pc::SaveState::Unknown&&concurrent.error!=nullptr;
        wchar_t executable[32768]{};Require(GetModuleFileNameW(nullptr,executable,32768)>0,"own executable path");auto alternateCase=folder.wstring();CharUpperBuffW(alternateCase.data(),static_cast<DWORD>(alternateCase.size()));auto command=L"\""+std::wstring(executable)+L"\" \""+alternateCase+L"\" --writer";
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};Require(CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)!=FALSE,"start cooperative child");CloseHandle(child.hThread);
        auto wait=WaitForSingleObject(child.hProcess,10000);if(wait!=WAIT_OBJECT_0){TerminateProcess(child.hProcess,71);WaitForSingleObject(child.hProcess,3000);}DWORD code=1;GetExitCodeProcess(child.hProcess,&code);CloseHandle(child.hProcess);otherProcessBlocked=wait==WAIT_OBJECT_0&&code==0;
    };
    injected::mode=injected::Mode::Cooperative;auto result=pc::Save(folder,before,desired);injected::mode=injected::Mode::Normal;injected::concurrentAttempt={};
    Require(result.state==pc::SaveState::Committed&&sameThreadBlocked&&otherProcessBlocked&&ReadHostPreferences(folder).windowsShortcuts.at("host")==desired.windowsShortcuts.at("host"),"cooperating writers not serialized");
}
void LegacyCase(const fs::path& root){
    auto folder=root/L"legacy";fs::create_directory(folder);const std::string bytes="{\"windowsSchemaVersion\":1,\"background\":true,\"menuBar\":true,\"theme\":\"system\",\"skin\":\"classic\",\"language\":\"auto\",\"windowsShortcuts\":{}}";
    {std::ofstream output(folder/L"preferences.json",std::ios::binary);output<<bytes;Require(bool(output),"legacy fixture seed");}auto before=ParseHostPreferences(bytes);auto desired=before;desired.language="en";
    {auto snapshot=pc::Snapshot::Acquire(folder,before,desired);Require(snapshot->Preferences().showHomeShortcuts&&snapshot->Preferences().order.empty(),"legacy defaults");}
    {std::ifstream input(folder/L"preferences.json",std::ios::binary);std::string actual{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};Require(actual==bytes,"read-only snapshot rewrote legacy bytes");}
    auto result=pc::Save(folder,before,desired);Require(result.state==pc::SaveState::Committed&&ReadHostPreferences(folder).language=="en","legacy save failed");Require(std::distance(fs::directory_iterator(folder),fs::directory_iterator{})==1,"gate created persistent data");
}
void LongPathCase(const fs::path& root){
    auto folder=root/L"long";fs::create_directory(folder);for(int i=0;i<4;++i){folder/=std::wstring(55,static_cast<wchar_t>(L'a'+i));fs::create_directory(IoPath(folder));}
    Require(folder.wstring().size()>=240,"long fixture path too short");auto before=Value('A'),desired=Value('B');{std::ofstream output(IoPath(folder/L"preferences.json"),std::ios::binary);output<<EncodeHostPreferences(before);Require(bool(output),"long fixture seed");}
    {auto snapshot=pc::Snapshot::Acquire(folder,before,desired);Require(snapshot->Preferences().windowsShortcuts.at("host")==before.windowsShortcuts.at("host"),"long snapshot failed");}
    auto result=pc::Save(folder,before,desired);Require(result.state==pc::SaveState::Committed&&ReadHostPreferences(folder).windowsShortcuts.at("host")==desired.windowsShortcuts.at("host"),"long save failed");
}
void ExplicitReloadCase(const fs::path& root){
    auto folder=root/L"reload";auto before=Value('A'),desired=Value('B'),external=Value('C');external.background=false;Seed(folder,before);
    Fake fake;auto keys=std::make_unique<hc::HostHotkeys>(nullptr,fake);keys->Reconcile(before.windowsShortcuts);
    injected::mode=injected::Mode::BeforeMove;auto result=keys->Apply(desired.windowsShortcuts,[&]{return pc::Save(folder,before,desired).state==pc::SaveState::Committed?hc::Commit::Committed:hc::Commit::Unknown;});injected::mode=injected::Mode::Normal;
    Require(result.commit==hc::Commit::Unknown&&keys->Action(100).empty(),"reload fixture not quarantined");SaveHostPreferences(folder,external);
    bool denied=false;try{(void)pc::Snapshot::Acquire(folder,before,desired);}catch(const std::exception&){denied=true;}Require(denied&&keys->Action(100).empty(),"third state automatically accepted");
    auto snapshot=pc::Snapshot::AcquireForReload(folder);auto complete=snapshot->Preferences();result=keys->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return complete.windowsShortcuts;});
    Require(result.commit==hc::Commit::RuntimeOnly&&!result.registrationFailed&&keys->Action(100).empty()&&keys->Action(101).empty()&&keys->Action(102)=="host"&&fake.keys.at(102)==static_cast<UINT>('C')&&!complete.background,"explicit full snapshot reload failed");
    snapshot.reset();Require(!ReadHostPreferences(folder).background&&ReadHostPreferences(folder).windowsShortcuts.at("host")==external.windowsShortcuts.at("host"),"reload overwrote external file");
}
void Case(const fs::path& root,injected::Mode mode){
    HostPreferences before;before.windowsShortcuts.clear();before.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'A');auto desired=before;desired.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'B');Seed(root,before);
    Fake fake;auto keys=std::make_unique<hc::HostHotkeys>(nullptr,fake);auto old=keys->Reconcile(before.windowsShortcuts);Require(!old.registrationFailed&&keys->Action(100)=="host","initial fake state");
    injected::mode=mode;pc::SaveResult saved;auto result=keys->Apply(desired.windowsShortcuts,[&]{saved=pc::Save(root,before,desired);return saved.state==pc::SaveState::Committed?hc::Commit::Committed:hc::Commit::Unknown;});injected::mode=injected::Mode::Normal;
    Require(saved.error&&result.commit==hc::Commit::Unknown&&keys->Action(100).empty()&&keys->Action(101).empty(),"ambiguous commit not isolated");
    HANDLE locked=CreateFileW((root/L"preferences.json").c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);Require(locked!=INVALID_HANDLE_VALUE,"exclusive fixture lock failed");bool denied=false;try{(void)pc::Snapshot::Acquire(root,before,desired);}catch(const std::exception&){denied=true;}CloseHandle(locked);
    Require(denied&&keys->Action(100).empty()&&keys->Action(101).empty(),"failed read released quarantine");
    auto external=before;external.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'C');SaveHostPreferences(root,external);denied=false;try{(void)pc::Snapshot::Acquire(root,before,desired);}catch(const std::exception&){denied=true;}
    Require(denied&&keys->Action(100).empty()&&keys->Action(101).empty(),"concurrent distinct state accepted");
    auto stale=pc::Save(root,before,desired);Require(stale.state==pc::SaveState::Unknown&&ReadHostPreferences(root).windowsShortcuts.at("host")==external.windowsShortcuts.at("host"),"stale preflight overwrote concurrent state");
    SaveHostPreferences(root,mode==injected::Mode::BeforeMove?before:desired);
    auto snapshot=pc::Snapshot::Acquire(root,before,desired);HANDLE writer=CreateFileW((root/L"preferences.json").c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);bool blocked=writer==INVALID_HANDLE_VALUE;if(!blocked)CloseHandle(writer);Require(blocked,"pinned snapshot allowed writer");
    result=keys->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return snapshot->Preferences().windowsShortcuts;});
    Require(result.commit==hc::Commit::RuntimeOnly&&!result.registrationFailed&&result.pendingCount==0&&keys->Action(100).empty()&&keys->Action(101).empty()&&keys->Action(102)=="host", "recovery did not track verified configuration");
    Require(fake.keys.at(102)==static_cast<UINT>(mode==injected::Mode::BeforeMove?'A':'B'),"wrong recovered key");snapshot.reset();
}
int wmain(int argc,wchar_t** argv){try{
    Require(argc==2||argc==3,"new fixture root required");auto root=fs::absolute(argv[1]).lexically_normal();
    if(argc==3&&std::wstring_view(argv[2])==L"--writer"){auto result=pc::Save(root,Value('A'),Value('C'));return result.state==pc::SaveState::Unknown?0:1;}
    Require(fs::is_directory(root)&&fs::is_empty(root),"fixture root not empty");
    if(argc==3){Require(std::wstring_view(argv[2])==L"--race","invalid mode");HostPreferences before;before.windowsShortcuts.clear();before.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'A');auto desired=before;desired.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'B');auto external=before;external.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'C');auto folder=root/L"race";Seed(folder,before);
        injected::alternate=folder/L"external.tmp";{std::ofstream output(injected::alternate,std::ios::binary);output<<EncodeHostPreferences(external);Require(bool(output),"external fixture seed");}
        injected::mode=injected::Mode::ConcurrentMove;auto result=pc::Save(folder,before,desired);injected::mode=injected::Mode::Normal;
        auto actual=ReadHostPreferences(folder);Require(injected::concurrentMoved&&result.state==pc::SaveState::Committed&&actual.windowsShortcuts.at("host")==desired.windowsShortcuts.at("host"),"concurrent race was not reproduced");
        std::cerr<<"RED concurrent replacement after snapshot is overwritten; no atomic compare-and-replace\n";return 1;}
    Case(root/L"before",injected::Mode::BeforeMove);Case(root/L"after",injected::Mode::AfterMove);CooperativeCase(root);LegacyCase(root);LongPathCase(root);ExplicitReloadCase(root);
    std::cout<<"PASS pre/post replacement fault, failed reread, cooperative writers, explicit third-state reload, legacy/long path and quarantined bindings\n";return 0;
}catch(const std::exception& e){injected::mode=injected::Mode::Normal;std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
