#pragma once
#include <windows.h>
#include <string>
#include <string_view>
#include <stdexcept>

namespace zbox {
inline std::wstring AutostartCommand(const std::wstring& exe) { return L"\"" + exe + L"\" --background 1"; }
inline const wchar_t* AutostartLabel(bool english,bool available,bool enabled) {
    if(english) return !available?L"Launch at login: unavailable":enabled?L"Launch at login: on":L"Launch at login: off";
    return !available?L"登录时启动：状态不可用":enabled?L"登录时启动：开启":L"登录时启动：关闭";
}
enum class AutostartState { Off, On, PreviousLocation };
inline bool IsZboxAutostartCommand(std::wstring_view value) {
    constexpr std::wstring_view suffix=L"\" --background 1";
    if(!value.starts_with(L'"')||!value.ends_with(suffix)||value.size()<=suffix.size()+4)return false;
    auto exe=value.substr(1,value.size()-1-suffix.size());
    if(exe[1]!=L':'||(exe[2]!=L'\\'&&exe[2]!=L'/')||exe.find(L'"')!=exe.npos)return false;
    const auto name=exe.substr(exe.find_last_of(L"\\/")+1);
    const auto matches=[&](const wchar_t* expected){
        return CompareStringOrdinal(name.data(),static_cast<int>(name.size()),expected,-1,TRUE)==CSTR_EQUAL;
    };
    return matches(L"zbox-host.exe")||matches(L"ZBox.exe")||matches(L"zhida-host.exe");
}
inline AutostartState ReadAutostart(HKEY root, const wchar_t* path, const std::wstring& command,const std::wstring& legacy={}) {
    HKEY key{}; auto error=RegOpenKeyExW(root,path,0,KEY_QUERY_VALUE,&key);
    if(error==ERROR_FILE_NOT_FOUND) return AutostartState::Off;
    if(error!=ERROR_SUCCESS) throw std::runtime_error("autostart_read_failed");
    wchar_t value[32768]{}; DWORD type=0, size=sizeof(value);
    error=RegQueryValueExW(key,L"zBox",nullptr,&type,reinterpret_cast<BYTE*>(value),&size); RegCloseKey(key);
    if(error==ERROR_FILE_NOT_FOUND) return AutostartState::Off;
    if(error!=ERROR_SUCCESS || type!=REG_SZ || size<sizeof(wchar_t) || size>sizeof(value) || size%sizeof(wchar_t)!=0 || value[size/sizeof(wchar_t)-1]!=0) throw std::runtime_error("autostart_value_invalid");
    const std::wstring_view entry(value,size/sizeof(wchar_t)-1);
    if(entry.find(L'\0')!=entry.npos)throw std::runtime_error("autostart_value_invalid");
    if(command==entry||(!legacy.empty()&&legacy==entry))return AutostartState::On;
    if(IsZboxAutostartCommand(entry)){
        if(CompareStringOrdinal(command.c_str(),-1,value,-1,TRUE)==CSTR_EQUAL)return AutostartState::On;
        return AutostartState::PreviousLocation;
    }
    throw std::runtime_error("autostart_other_installation");
}
inline void WriteAutostart(HKEY root,const wchar_t* path,const std::wstring& command,bool enabled) {
    HKEY key{}; auto error=RegCreateKeyExW(root,path,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr);
    if(error!=ERROR_SUCCESS) throw std::runtime_error("autostart_write_failed");
    if(enabled) error=RegSetValueExW(key,L"zBox",0,REG_SZ,reinterpret_cast<const BYTE*>(command.c_str()),static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));
    else error=RegDeleteValueW(key,L"zBox");
    RegCloseKey(key); if(error!=ERROR_SUCCESS) throw std::runtime_error("autostart_write_failed");
}
inline void SetAutostart(HKEY root,const wchar_t* path,const std::wstring& command,bool enabled,const std::wstring& legacy={}) {
    const bool current=ReadAutostart(root,path,command,legacy)==AutostartState::On;
    if(current!=enabled)WriteAutostart(root,path,command,enabled);
}
inline bool RestoreAutostart(HKEY root,const wchar_t* path,const std::wstring& command,const std::wstring& legacy,bool repair,bool firstUse=false) {
    const auto state=ReadAutostart(root,path,command,legacy);
    if((state==AutostartState::Off&&firstUse)||(state==AutostartState::PreviousLocation&&repair)){
        WriteAutostart(root,path,command,true);
        return true;
    }
    return state==AutostartState::On;
}
}
