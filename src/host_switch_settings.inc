    if(page==ImportedSettings&&importedID=="official.switch"){
        const auto state=registeredApps.find(importedID);bool installed=state!=registeredApps.end(),enabled=installed&&state->second.enabled;
        group(L"基础设置",L"Basic settings",L"管理应用快切的启用状态与使用偏好。",L"Manage App switch and its preferences.");
        row(L"启用轻应用",L"Enable light app",L"停用后释放快捷键与监听，保留已保存的设置。",L"Disabling releases shortcuts and listeners. Saved settings are kept.",138,[&](int x,int top){CopyAt(enabled?SettingsText(L"已启用",L"Enabled"):SettingsText(L"已停用",L"Disabled"),x,top,x+86,32,type::badge,palette.secondary);toggle(350,enabled,L"启用轻应用",L"Enable light app")(x+98,top);});
        sub(L"使用方式",L"Usage");row(L"使用方式",L"Usage",L"为每个应用配置独立快捷键；应用未运行时启动，已运行时请求激活最近窗口。",L"Assign a shortcut to each app. Launch apps or activate their recent window.",110,badge(L"应用独立快捷键",L"Per-app shortcuts"));
        if(installed){sub(L"版本与兼容性",L"Version & compatibility");auto version=Wide(state->second.version)+L" · ZBox ≥ 0.1.0";row(L"轻应用版本",L"App version",version.c_str(),version.c_str(),70,badge(L"原生",L"Native"));}
        closePanel();
        bool groupMatch=ContainsText(L"应用快捷键 App shortcuts",query);std::vector<size_t> matches;for(size_t i=0;i<switchTargets.size();++i)if(groupMatch||ContainsText(Wide(switchTargets[i].name+" "+switchTargets[i].path),query))matches.push_back(i);
        if(query.empty()||groupMatch||!matches.empty()){
            if(!sectionOffsets.empty()){surfaces.push_back({{0,y,right,y+1},palette.line,true});y+=28;}
            sectionOffsets.push_back(y);sectionNames.push_back(SettingsText(L"应用快捷键",L"App shortcuts"));CopyAt(sectionNames.back(),0,y,right-120,32,type::sectionTitle,palette.ink);Add(360,SettingsText(L"＋ 添加应用",L"＋ Add app").c_str(),right-116,y,116,32,BS_OWNERDRAW,settingsPane);if(!switchTargetsReady)settingUnavailable.insert(360);y+=44;
            auto note=SettingsText(L"点击录入；录入时 × 或 Esc 取消，未录入时 × 清除；Delete 清除。",L"Click to record; × or Esc cancels recording. Otherwise × clears. Delete also clears.");int h=SettingsTextHeight(note,right,type::detail);CopyAt(note,0,y,right,h,type::detail,palette.secondary,DT_WORDBREAK);y+=h+24;
            if(!switchTargetsReady){CopyAt(SettingsText(L"应用列表无法读取，原文件已保留。请重新进入设置后重试。",L"Could not read the app list. The file is kept. Reopen settings to retry."),0,y,right,64,type::caption,palette.secondary,DT_WORDBREAK);y+=70;}
            else if(matches.empty()){CopyAt(SettingsText(L"添加应用后，为每个应用设置独立快捷键。",L"Add an app to assign its shortcut."),0,y,right,48,type::detail,palette.secondary,DT_WORDBREAK);y+=54;}
            else{int top=y;size_t cardIndex=surfaces.size();Card(0,top,right,top);for(auto i:matches){const auto& item=switchTargets[i];bool compact=right<520;int height=compact?100:64;int controlsY=y+(compact?52:16);if(y!=top)surfaces.push_back({{19,y,right-19,y+1},palette.line,true});auto icon=appswitch::TargetIcon(item);if(icon)settingsAppIcons.push_back({icon,19,y+(compact?10:18)});CopyAt(appswitch::TargetName(item),59,y+(compact?7:14),compact?right-19:right-326,36,type::rowTitle,palette.ink,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
                ShortcutControl(static_cast<int>(i),item.id.c_str(),appswitch::TargetName(item),right-19-304,controlsY,item.shortcut);Add(5000+static_cast<int>(i),SettingsText(L"移除",L"Remove").c_str(),right-19-72,controlsY,72,32,BS_OWNERDRAW,settingsPane);y+=height;++matchCount;}
                surfaces[cardIndex].rect.bottom=y;y+=24;}
            ++matchCount;
        }
    } else
