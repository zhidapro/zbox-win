// Isolated reproduction using the actual host.cpp caller and a fake OS API.
// No window, data directory, registry or real system hotkey is opened.
#include "../src/host_hotkeys.hpp"
#include <commctrl.h>
#include <iostream>
#include <set>

namespace fake {
std::map<int,WORD> active;std::set<int> failUnregister;
BOOL WINAPI Register(HWND,int id,UINT modifiers,UINT vk){active[id]=static_cast<WORD>(((modifiers&MOD_CONTROL?HOTKEYF_CONTROL:0)|(modifiers&MOD_ALT?HOTKEYF_ALT:0))<<8|vk);return TRUE;}
BOOL WINAPI Unregister(HWND,int id){if(failUnregister.contains(id))return FALSE;return active.erase(id)?TRUE:FALSE;}
}
#define RegisterHotKey fake::Register
#define UnregisterHotKey fake::Unregister
#include "../src/host_hotkeys.cpp"
#undef RegisterHotKey
#undef UnregisterHotKey
#define wWinMain DisabledHostEntryForTest
#include "../src/host.cpp"
#undef wWinMain

int main(){
    previewMode=false;importedApps.clear();preferences.windowsShortcuts.clear();
    preferences.windowsShortcuts["host"]=static_cast<WORD>((HOTKEYF_CONTROL<<8)|'A');
    preferences.windowsShortcuts["official.screenshot"]=static_cast<WORD>((HOTKEYF_CONTROL<<8)|'B');
    captureEnabled=true;shortcuts=std::make_unique<HostHotkeys>(nullptr);
    if(!RegisterShortcuts()||!fake::active.contains(101)){std::cerr<<"SETUP FAILED\n";shortcuts.reset();return 2;}
    captureEnabled=false;fake::failUnregister.insert(101);bool reported=RegisterShortcuts();
    bool leaked=fake::active.contains(101),dispatch=shortcuts->Action(101).empty();
    std::cout<<"observed: caller_reports_success="<<reported<<" simulated_system_still_registered="<<leaked<<" retired_event_ignored="<<dispatch<<'\n';
    shortcuts.reset();
    if(reported&&leaked&&dispatch){std::cerr<<"RED: actual RegisterShortcuts caller reported success with release unconfirmed\n";return 1;}
    return 0;
}
