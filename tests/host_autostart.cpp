#include "host_autostart.hpp"
#include <iostream>
int main() {
    using zbox::AutostartState;
    const auto path=L"Software\\zBox\\Validation\\AutostartTest-"+std::to_wstring(GetCurrentProcessId());
    const auto command=zbox::AutostartCommand(L"C:\\Program Files\\zBox\\ZBox.exe");
    const auto legacy=zbox::AutostartCommand(L"C:\\Program Files\\zBox\\zbox-host.exe");
    const auto moved=zbox::AutostartCommand(L"D:\\Development\\zbox\\zBox.exe");
    struct Cleanup{const wchar_t* path;~Cleanup(){RegDeleteTreeW(HKEY_CURRENT_USER,path);}} cleanup{path.c_str()};
    const auto state=[&]{return zbox::ReadAutostart(HKEY_CURRENT_USER,path.c_str(),command,legacy);};
    const auto restore=[&](bool repair,bool firstUse=false){return zbox::RestoreAutostart(HKEY_CURRENT_USER,path.c_str(),command,legacy,repair,firstUse);};
    const auto set=[&](bool enabled){zbox::SetAutostart(HKEY_CURRENT_USER,path.c_str(),command,enabled,legacy);};
    const auto seed=[&](const std::wstring& entry){zbox::WriteAutostart(HKEY_CURRENT_USER,path.c_str(),entry,true);};
    try {
        if(std::wstring(zbox::AutostartLabel(false,false,false))!=L"登录时启动：状态不可用" || std::wstring(zbox::AutostartLabel(false,true,true))!=L"登录时启动：开启" || std::wstring(zbox::AutostartLabel(false,true,false))!=L"登录时启动：关闭" || std::wstring(zbox::AutostartLabel(true,false,false))!=L"Launch at login: unavailable" || std::wstring(zbox::AutostartLabel(true,true,true))!=L"Launch at login: on" || std::wstring(zbox::AutostartLabel(true,true,false))!=L"Launch at login: off") return 7;
        if(command!=L"\"C:\\Program Files\\zBox\\ZBox.exe\" --background 1") return 1;
        if(restore(true)||state()!=AutostartState::Off) return 2;
        if(!restore(false,true)||state()!=AutostartState::On) return 12;
        set(false);
        if(restore(true)||state()!=AutostartState::Off) return 13;
        seed(zbox::AutostartCommand(L"C:\\Program Files\\zBox\\zBox.exe"));
        if(state()!=AutostartState::On) return 14;
        seed(legacy);
        if(state()!=AutostartState::On) return 3;
        set(false);
        if(state()!=AutostartState::Off) return 4;
        seed(moved);
        if(restore(false,true)||state()!=AutostartState::PreviousLocation) return 5;
        set(true);
        if(state()!=AutostartState::On) return 8;
        seed(moved);
        if(!restore(true)||state()!=AutostartState::On) return 9;
        for(const auto& foreign:{zbox::AutostartCommand(L"C:\\Other\\tool.exe"),moved+L" --other"}){
            seed(foreign);
            bool rejected=false;
            try {restore(true,true);} catch(const std::runtime_error&) {rejected=true;}
            if(!rejected||zbox::ReadAutostart(HKEY_CURRENT_USER,path.c_str(),foreign)!=AutostartState::On) return 10;
            rejected=false;
            try {set(true);} catch(const std::runtime_error&) {rejected=true;}
            if(!rejected||zbox::ReadAutostart(HKEY_CURRENT_USER,path.c_str(),foreign)!=AutostartState::On) return 11;
        }
        std::cout << "autostart migration, switch and foreign entry checks passed\n"; return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 6; }
}
