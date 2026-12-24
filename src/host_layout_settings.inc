    if(page==ImportedSettings&&importedID=="official.layout"){
        auto found=registeredApps.find(importedID);bool installed=found!=registeredApps.end(),enabled=installed&&found->second.enabled;
        group(L"基础设置",L"Basic settings",L"管理桌面排列的启用状态与使用方式。",L"Manage Desktop layout and how it works.");
        row(L"启用轻应用",L"Enable light app",L"停用后释放快捷键与悬停监听，保留设置。",L"Disabling releases shortcuts and hover monitoring. Settings are kept.",138,[&](int x,int top){CopyAt(enabled?SettingsText(L"已启用",L"Enabled"):SettingsText(L"已停用",L"Disabled"),x,top,x+86,32,type::badge,palette.secondary);toggle(350,enabled,L"启用轻应用",L"Enable light app")(x+98,top);});
        sub(L"使用方式",L"Usage");row(L"桌面排列",L"Desktop layout",L"悬停窗口最大化按钮，或使用快捷键排列当前窗口；也可打开操作面板。",L"Hover over a window's maximize button, use an action shortcut, or open the layout panel.",160,action(351,L"打开",L"Open",enabled));
        row(L"悬停显示排列菜单",L"Show layout menu on hover",L"悬停最大化按钮显示菜单；按住 Ctrl 保留 Windows 系统贴靠菜单，Esc 关闭。",L"Hover over maximize to show layouts. Hold Ctrl for Windows Snap layouts; Esc dismisses.",40,toggle(357,LayoutHoverEnabled(),L"悬停显示排列菜单",L"Show layout menu on hover",installed));
        row(L"使用范围",L"Supported windows",L"支持可调整尺寸的普通窗口。全屏、管理员权限或限制尺寸的窗口可能无法排列。",L"Supports resizable application windows. Full-screen, elevated or size-restricted windows may be unavailable.",0,{});
        if(installed){sub(L"版本与兼容性",L"Version & compatibility");auto version=Wide(found->second.version)+L" · ZBox ≥ 0.1.0";row(L"轻应用版本",L"App version",version.c_str(),version.c_str(),70,badge(L"原生",L"Native"));}
        shortcutGroup();for(size_t i=0;i<layout::Actions.size();++i){auto key=LayoutShortcutKey(i);shortcut(10+static_cast<int>(i),key.c_str(),layout::Actions[i].zh,layout::Actions[i].en);}
    }else
