#pragma once
// Validation executable only; never compiled into production.
#include "../src/host_hotkeys_candidate.hpp"
#include "../src/host_hotkey_commit_candidate.hpp"
#include <commctrl.h>
#include <fstream>

namespace n01_validation {
inline std::filesystem::path tracePath;
inline void Trace(const char* event,int token,int detail)noexcept{try{if(tracePath.empty())return;std::ofstream out(tracePath,std::ios::app);out<<event<<','<<token<<','<<detail<<'\n';}catch(...){}}
class FakeApi final:public zbox::hotkeys::candidate::Api {
public:
    std::map<int,WORD> active;bool failedOnce=false,failUnregister=false;
    bool Register(HWND,int token,UINT mods,UINT vk,DWORD& error)noexcept override{try{auto key=static_cast<WORD>(((mods&MOD_CONTROL?HOTKEYF_CONTROL:0)|(mods&MOD_ALT?HOTKEYF_ALT:0)|(mods&MOD_SHIFT?HOTKEYF_SHIFT:0))<<8|vk);for(const auto& [id,value]:active){(void)id;if(value==key){error=ERROR_HOTKEY_ALREADY_REGISTERED;Trace("register_failed",token,static_cast<int>(error));return false;}}active.emplace(token,key);error=0;Trace("registered",token,key);return true;}catch(...){error=ERROR_NOT_ENOUGH_MEMORY;return false;}}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{if(failUnregister&&!failedOnce){failedOnce=true;error=ERROR_ACCESS_DENIED;Trace("unregister_failed",token,static_cast<int>(error));return false;}if(active.erase(token)){error=0;Trace("unregistered",token,0);return true;}error=ERROR_HOTKEY_NOT_REGISTERED;Trace("unregister_failed",token,static_cast<int>(error));return false;}
};
inline FakeApi api;
inline bool prefFaultFired=false;
inline BOOL WINAPI MoveFile(LPCWSTR from,LPCWSTR to,DWORD flags){
    auto mode=zbox::Argument(L"--validation-pref-fault");if(!prefFaultFired&&mode==L"before"){prefFaultFired=true;Trace("pref_fault_before",0,0);SetLastError(ERROR_WRITE_FAULT);return FALSE;}
    if(!prefFaultFired&&mode==L"third"){
        prefFaultFired=true;auto target=std::filesystem::path(to);auto prefs=zbox::ReadHostPreferences(target.parent_path());prefs.background=!prefs.background;
        auto temp=target.parent_path()/L"validation-external.tmp";std::ofstream out(temp,std::ios::binary);out<<zbox::EncodeHostPreferences(prefs);out.close();if(!out||!::MoveFileExW(temp.c_str(),to,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return FALSE;
        Trace("pref_fault_third",0,0);SetLastError(ERROR_WRITE_FAULT);return FALSE;
    }
    auto ok=::MoveFileExW(from,to,flags);if(ok&&!prefFaultFired&&mode==L"after"){prefFaultFired=true;Trace("pref_fault_after",0,0);SetLastError(ERROR_WRITE_FAULT);return FALSE;}return ok;
}
}
