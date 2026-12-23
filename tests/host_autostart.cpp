#include "host_autostart.hpp"
#include <iostream>
#include <userenv.h>

int main(int argc,char** argv) {
    const auto option=argc==2?std::string_view(argv[1]):std::string_view{};
    if(argc>2||(!option.empty()&&option!="--logic"&&option!="--container"))return 64;
    using zbox::AutostartState;
    const auto path=L"Software\\zBox\\Validation\\AutostartTest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    const auto command=zbox::AutostartCommand(L"C:\\Program Files\\zBox\\ZBox.exe");
    const auto legacy=zbox::AutostartCommand(L"C:\\Program Files\\zBox\\zbox-host.exe");
    const auto moved=zbox::AutostartCommand(L"D:\\Development\\zbox\\zBox.exe");
    try {
        if(std::wstring(zbox::AutostartLabel(false,false,false))!=L"登录时启动：状态不可用" || std::wstring(zbox::AutostartLabel(false,true,true))!=L"登录时启动：开启" || std::wstring(zbox::AutostartLabel(false,true,false))!=L"登录时启动：关闭" || std::wstring(zbox::AutostartLabel(true,false,false))!=L"Launch at login: unavailable" || std::wstring(zbox::AutostartLabel(true,true,true))!=L"Launch at login: on" || std::wstring(zbox::AutostartLabel(true,true,false))!=L"Launch at login: off") return 7;
        if(command!=L"\"C:\\Program Files\\zBox\\ZBox.exe\" --background 1") return 1;
        for(const auto& valid:{command,legacy,moved,zbox::AutostartCommand(L"C:\\Tools\\zhida-host.exe")})
            if(!zbox::IsZboxAutostartCommand(valid))return 15;
        for(const auto& foreign:{zbox::AutostartCommand(L"C:\\Other\\tool.exe"),moved+L" --other",
                                zbox::AutostartCommand(L"ZBox.exe"),zbox::AutostartCommand(L"C:\\Other\\notZBox.exe")})
            if(zbox::IsZboxAutostartCommand(foreign))return 16;
        std::cout<<"PASS autostart labels, command quoting and ownership checks\n";
        if(option=="--logic")return 0;

        // The desktop test always uses HKCU. The explicit container comparison
        // exercises the same Windows registry calls in the test's own private root.
        HKEY root=HKEY_CURRENT_USER;
        if(option=="--container"){
            const auto result=GetAppContainerRegistryLocation(KEY_READ|KEY_WRITE,&root);
            if(FAILED(result)){
                std::cerr<<"GetAppContainerRegistryLocation failed (HRESULT 0x"<<std::hex<<result<<")\n";
                return 17;
            }
        }
        struct Cleanup {
            HKEY root;
            const wchar_t* path;
            ~Cleanup(){
                RegDeleteKeyW(root,path);
                if(root!=HKEY_CURRENT_USER)RegCloseKey(root);
            }
        } cleanup{root,path.c_str()};
        const auto state=[&]{return zbox::ReadAutostart(root,path.c_str(),command,legacy);};
        const auto restore=[&](bool repair,bool firstUse=false){return zbox::RestoreAutostart(root,path.c_str(),command,legacy,repair,firstUse);};
        const auto set=[&](bool enabled){zbox::SetAutostart(root,path.c_str(),command,enabled,legacy);};
        const auto seed=[&](const std::wstring& entry){zbox::WriteAutostart(root,path.c_str(),entry,true);};
        if(restore(true)||state()!=AutostartState::Off) return 2;
        try{
            if(!restore(false,true)||state()!=AutostartState::On)return 12;
        }catch(const std::runtime_error& error){
            if(std::string_view(error.what())=="autostart_write_failed"){
                if(state()!=AutostartState::Off)return 18;
                std::cout<<"PASS failed write left the original state unchanged\n";
                HKEY probe{};
                const auto rc=RegCreateKeyExW(root,path.c_str(),0,nullptr,0,KEY_SET_VALUE,nullptr,&probe,nullptr);
                if(rc==ERROR_SUCCESS)RegCloseKey(probe);
                else std::cerr<<"RegCreateKeyExW on isolated test key failed (Win32 "<<rc<<")\n";
            }
            throw;
        }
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
            if(!rejected||zbox::ReadAutostart(root,path.c_str(),foreign)!=AutostartState::On) return 10;
            rejected=false;
            try {set(true);} catch(const std::runtime_error&) {rejected=true;}
            if(!rejected||zbox::ReadAutostart(root,path.c_str(),foreign)!=AutostartState::On) return 11;
        }
        std::cout << (option=="--container"?"PASS private container test key, ":"PASS HKCU test key, ") << "autostart migration, switch and foreign entry checks passed\n"; return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 6; }
}
