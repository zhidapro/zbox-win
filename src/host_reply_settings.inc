    if(page==ImportedSettings&&importedID==reply::ID){
        const auto state=registeredApps.find(importedID);
        const bool enabled=state!=registeredApps.end()&&state->second.enabled;
        group(L"基础设置",L"Basic settings");
        row(L"启用轻应用",L"Enable light app",L"停用后释放快捷键，已保存的快捷语仍可管理。",L"Disabling releases the shortcut. Saved phrases can still be managed.",40,toggle(350,enabled,L"启用轻应用",L"Enable light app"));
        row(L"快捷调用",L"Quick panel",L"通过快捷键打开，按短语编号粘贴到原输入框。",L"Open with a shortcut and press a phrase number to paste into the previous field.",160,action(ReplyOpen,L"打开快捷调用",L"Open quick panel",enabled));
        if(state!=registeredApps.end()){
            auto version=Wide(state->second.version);
            row(L"轻应用版本",L"App version",version.c_str(),version.c_str(),72,badge(L"原生",L"Native"));
        }
        group(L"应用数据",L"App data");
        const auto before=matchCount;
        row(L"快捷语列表",L"Phrases",L"管理常用回复和分组，改动同步到快捷调用。",L"Manage saved replies and groups. Changes appear in the quick panel.",160,action(ReplyNew,L"新建短语",L"New phrase"));
        if(before!=matchCount){closePanel();BuildReplyList(right,y);y+=320;}
        shortcutGroup();shortcut(5,reply::ID,L"打开快捷调用",L"Open quick panel");closePanel();
    }else
