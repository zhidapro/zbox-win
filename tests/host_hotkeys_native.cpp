#include "../src/host_hotkeys.hpp"
#include <commctrl.h>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace zbox;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){HWND window{};bool probeA=false,probeB=false;try{
    window=CreateWindowExW(0,L"STATIC",L"zBox hotkey transaction fixture",WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Require(window!=nullptr,"create hidden fixture window");
    constexpr UINT modifiers=MOD_CONTROL|MOD_ALT|MOD_NOREPEAT;
    probeA=RegisterHotKey(window,1,modifiers,VK_F24)!=FALSE;Require(probeA,"Ctrl+Alt+F24 unavailable; no existing binding changed");
    probeB=RegisterHotKey(window,2,modifiers,VK_F23)!=FALSE;Require(probeB,"Ctrl+Alt+F23 unavailable; no existing binding changed");
    Require(UnregisterHotKey(window,1)!=FALSE,"release F24 probe");probeA=false;
    Require(UnregisterHotKey(window,2)!=FALSE,"release F23 probe");probeB=false;
    {
        auto keys=std::make_unique<HostHotkeys>(window);
        WORD old=MAKEWORD(VK_F24,HOTKEYF_CONTROL|HOTKEYF_ALT),next=MAKEWORD(VK_F23,HOTKEYF_CONTROL|HOTKEYF_ALT);
        auto result=keys->Reconcile({{"fixture",old}});Require(!result.registrationFailed&&!result.pendingCount&&keys->Action(100)=="fixture","initial registration");
        result=keys->Apply({{"fixture",next}},[]()->HostHotkeyCommit{throw std::runtime_error("synthetic persistence failure");});
        Require(result.commit==HostHotkeyCommit::Unknown&&result.commitError&&keys->Action(100).empty()&&keys->Action(101).empty(),"unknown commit event quarantine");
        result=keys->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return std::map<std::string,WORD>{{"fixture",old}};});
        Require(result.commit==HostHotkeyCommit::RuntimeOnly&&!result.registrationFailed&&!result.pendingCount&&keys->Action(102)=="fixture","verified old snapshot recovery");
        probeB=RegisterHotKey(window,2,modifiers,VK_F23)!=FALSE;Require(probeB,"candidate released after recovery");
        result=keys->Apply({{"fixture",next}},[]{return HostHotkeyCommit::Committed;});
        Require(result.commit==HostHotkeyCommit::NotCommitted&&result.registrationFailed&&keys->Action(102)=="fixture","registration conflict preserves original");
        Require(UnregisterHotKey(window,2)!=FALSE,"release conflict fixture");probeB=false;
        result=keys->Reconcile({});Require(!result.registrationFailed&&!result.pendingCount&&keys->Action(102).empty(),"clear confirmed registration");
    }
    probeA=RegisterHotKey(window,1,modifiers,VK_F24)!=FALSE;Require(probeA,"final F24 release");
    probeB=RegisterHotKey(window,2,modifiers,VK_F23)!=FALSE;Require(probeB,"final F23 release");
    Require(UnregisterHotKey(window,1)!=FALSE,"final F24 probe cleanup");probeA=false;
    Require(UnregisterHotKey(window,2)!=FALSE,"final F23 probe cleanup");probeB=false;
    DestroyWindow(window);window=nullptr;
    std::cout<<"PASS native hidden-window hotkey registration, unknown isolation, recovery, conflict, clear and release\n";return 0;
}catch(const std::exception& error){if(probeA)UnregisterHotKey(window,1);if(probeB)UnregisterHotKey(window,2);if(window)DestroyWindow(window);std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
