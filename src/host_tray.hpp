#pragma once
#include "ui.hpp"
namespace zbox {
struct TrayApp {UINT command;std::wstring name,shortcut;bool enabled,settings;};
inline std::vector<ui::MenuItem> HostTrayMenu(bool english,const std::wstring& shortcut,const std::vector<TrayApp>& apps,bool busy){
    auto title=[&](const wchar_t* zh,const wchar_t* en){return std::wstring(english?en:zh);};
    auto binding=[](std::wstring text,const std::wstring& key){return key.empty()?text:text+L"\t"+key;};
    std::vector<ui::MenuItem> menu={{401,title(L"zbox官网",L"zbox Website")},{0,L""},{400,binding(title(L"打开zbox",L"Open zbox"),shortcut)},{402,title(L"系统设置",L"System settings")},{403,title(L"检测更新",L"Check for updates")}};
    if(!apps.empty())menu.push_back({0,L""});
    for(const auto& app:apps)menu.push_back({app.command,binding(app.name,app.shortcut),false,app.settings||(!busy&&app.enabled)});
    menu.push_back({0,L""});menu.push_back({299,title(L"退出zbox",L"Quit zbox")});
    for(auto& item:menu)item.plain=true;return menu;
}
}
