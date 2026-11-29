// Compiles the unchanged implementation against test-only Win32 substitutes.
// No call reaches RegisterHotKey / UnregisterHotKey in the operating system.
#include "../src/host_hotkeys.hpp"
#include <commctrl.h>
#include <iostream>
#include <set>
#include <stdexcept>

namespace fake {
struct Key {UINT modifiers,key;};
std::map<int,Key> active;std::set<int> failUnregister;UINT failKey=0;
BOOL WINAPI Register(HWND,int token,UINT modifiers,UINT key){
    if(key==failKey)return FALSE;
    for(const auto& [existing,binding]:active){(void)existing;if(binding.modifiers==modifiers&&binding.key==key)return FALSE;}
    return active.emplace(token,Key{modifiers,key}).second?TRUE:FALSE;
}
BOOL WINAPI Unregister(HWND,int token){if(failUnregister.contains(token))return FALSE;return active.erase(token)?TRUE:FALSE;}
void Reset(){active.clear();failUnregister.clear();failKey=0;}
}
#define RegisterHotKey fake::Register
#define UnregisterHotKey fake::Unregister
#include "../src/host_hotkeys.cpp"
#undef RegisterHotKey
#undef UnregisterHotKey

using zbox::HostHotkeys;
void Require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
WORD Key(char key){return static_cast<WORD>((HOTKEYF_CONTROL<<8)|key);}
int wmain(){try{
    {fake::Reset();HostHotkeys hotkeys(nullptr);Require(hotkeys.Apply({{"z.old",Key('A')}}),"initial binding");fake::failKey='F';fake::failUnregister.insert(101);
        Require(!hotkeys.Apply({{"a.new",Key('B')},{"b.fail",Key('F')},{"z.old",Key('A')}}),"register failure not reported");
        Require(fake::active.contains(100)&&fake::active.contains(101)&&hotkeys.Action(100)=="z.old"&&hotkeys.Action(101).empty(),"register failure state");
        std::cout<<"REPRO register failure: false, old tracked, failed rollback leaves untracked new binding\n";}
    {fake::Reset();HostHotkeys hotkeys(nullptr);Require(hotkeys.Apply({{"old",Key('A')}}),"initial binding");fake::failUnregister.insert(101);bool threw=false;
        try{hotkeys.Apply({{"new",Key('B')},{"old",Key('A')}},[]{throw std::runtime_error("commit_failed");});}catch(const std::exception& e){threw=std::string(e.what())=="commit_failed";}
        Require(threw&&fake::active.contains(100)&&fake::active.contains(101)&&hotkeys.Action(100)=="old"&&hotkeys.Action(101).empty(),"commit failure state");
        std::cout<<"REPRO commit exception: original error, old tracked, failed rollback leaves untracked new binding\n";}
    {fake::Reset();HostHotkeys hotkeys(nullptr);Require(hotkeys.Apply({{"old",Key('A')}}),"initial binding");fake::failUnregister.insert(100);
        Require(hotkeys.Apply({})&&fake::active.contains(100)&&hotkeys.Action(100).empty(),"remove-by-apply state");
        std::cout<<"REPRO Apply removal: true, failed unregister remains active but untracked\n";}
    {fake::Reset();HostHotkeys hotkeys(nullptr);Require(hotkeys.Apply({{"old",Key('A')}}),"initial binding");fake::failUnregister.insert(100);hotkeys.Remove("old");
        Require(fake::active.contains(100)&&hotkeys.Action(100).empty(),"Remove failure state");
        std::cout<<"REPRO Remove: no result, failed unregister remains active but untracked\n";}
    {fake::Reset();HostHotkeys hotkeys(nullptr);Require(hotkeys.Apply({{"target",Key('A')}}),"initial binding");fake::failUnregister.insert(100);
        Require(hotkeys.Apply({{"target",Key('B')}})&&fake::active.contains(100)&&fake::active.contains(101)&&hotkeys.Action(100).empty()&&hotkeys.Action(101)=="target","replacement state");
        std::cout<<"REPRO replacement: true, old and new active but only new tracked\n";}
    std::cout<<"PASS controlled API-substitute reproductions; no real hotkeys registered\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
