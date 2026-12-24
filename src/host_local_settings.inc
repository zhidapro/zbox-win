if(const auto* local=page==ImportedSettings?LocalManifest(importedID):nullptr){
    const auto& app=*local;
    const auto& state=registeredApps.at(importedID);
    std::map<std::string,std::string> values;
    bool readable=true;
    try{values=ReadLightAppSettings(dataRoot,importedID);}
    catch(const std::exception&){readable=false;}
    const auto& translations=localApp::Locale(app,context.english).settings;
    auto fields=[&](std::string_view category){
        if(!readable)return;
        for(size_t i=0;i<app.settings.size();++i){
            const auto& field=app.settings[i];
            if(field.group!=category)continue;
            const int controlID=localApp::Field+static_cast<int>(i);
            auto title=Wide(translations.contains(field.key)?translations.at(field.key):field.title);
            auto detail=Wide(field.description);
            auto value=localApp::StoredValue(field,values);
            if(field.type=="boolean"){
                row(title.c_str(),title.c_str(),detail.c_str(),detail.c_str(),40,toggle(controlID,value=="true",title.c_str(),title.c_str()));
            }else if(field.type=="enum"){
                row(title.c_str(),title.c_str(),detail.c_str(),detail.c_str(),160,[&](int x,int top){
                    std::vector<std::pair<std::string,std::wstring>> options;
                    for(auto& entry:field.options)options.emplace_back(entry,Wide(entry));
                    Choice(controlID,x,top,options,value);
                });
            }else{
                if(field.type=="integer"){
                    if(!detail.empty())detail+=L" · ";
                    detail+=std::to_wstring(field.minimum)+L" – "+std::to_wstring(field.maximum);
                }
                row(title.c_str(),title.c_str(),detail.c_str(),detail.c_str(),252,[&](int x,int top){
                    const auto edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",Wide(value).c_str(),WS_CHILD|WS_TABSTOP|WS_VISIBLE|ES_AUTOHSCROLL,
                        Scale(mainWindow,x),Scale(mainWindow,top),Scale(mainWindow,172),Scale(mainWindow,32),settingsPane,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlID)),GetModuleHandleW(nullptr),nullptr);
                    Check(edit!=nullptr,"Light app setting");
                    SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
                    SendMessageW(edit,EM_SETLIMITTEXT,1024,0);
                    controls.push_back(edit);
                    paneControls.push_back({edit,top});
                    SetWindowSubclass(edit,LocalEditProc,1,0);
                    Add(localApp::Save+static_cast<int>(i),SettingsText(L"保存",L"Save").c_str(),x+180,top,72,32,BS_OWNERDRAW,settingsPane);
                });
            }
        }
    };
    group(L"基础设置",L"Basic settings");
    row(L"启用轻应用",L"Enable light app",L"停用后释放快捷键，保留已保存的设置和草稿。",L"Disabling releases the shortcut and keeps drafts and settings.",
        40,toggle(350,state.enabled,L"启用轻应用",L"Enable light app"));
    if(!readable)row(L"无法读取应用设置",L"Could not read app settings",
        L"请检查应用数据目录中的 settings.json。原文件已保留。",L"Check settings.json in the app data folder. The file has been kept.",
        120,badge(L"不可用",L"Unavailable"));
    fields("basic");
    sub(L"版本与兼容性",L"Version and compatibility");
    const auto label=UsageName(app.id)+L" "+Wide(app.version);
    auto version=L"ZBox ≥ "+Wide(app.minimumHostVersion.value_or("1.1.2"));
    if(app.maximumHostVersion)version+=L" · ≤ "+Wide(*app.maximumHostVersion);
    version+=L"\n"+Wide(app.id);
    row(label.c_str(),label.c_str(),version.c_str(),version.c_str(),238,[&](int x,int top){
        Add(localApp::Versions,SettingsText(L"版本管理",L"Versions").c_str(),x,top,125,32,BS_OWNERDRAW,settingsPane);
        Add(351,SettingsText(L"打开",L"Open").c_str(),x+136,top,102,32,BS_OWNERDRAW,settingsPane);
        if(!state.enabled)settingUnavailable.insert(351);
    });
    group(L"应用提醒",L"App reminders");
    fields("reminders");
    if(app.preparesClose.value_or(false)&&!(app.web&&app.web->readOnly)){
        row(L"关闭前提醒",L"Confirm before closing",L"有未保存的修改时，关闭前先询问。",L"Ask before closing with unsaved changes.",
            40,toggle(356,appData.at(app.id).closeReminder,L"关闭前提醒",L"Confirm before closing"));
    }
    group(L"系统权限",L"System permissions");
    for(size_t i=0;i<app.capabilities.size();++i){
        const auto& key=app.capabilities[i];
        auto permission=DescribeLocalPermission(app,key);
        const bool granted=localApp::Contains(state.grants,key);
        const auto detail=(!granted&&key=="settings.read"?SettingsText(L"关闭后应用只能使用默认设置。",L"The app uses defaults when off. "):
                          permission.scope+L" · ")+permission.reason;
        row(permission.title.c_str(),permission.title.c_str(),detail.c_str(),detail.c_str(),118,[&](int x,int top){
            CopyAt(granted?SettingsText(L"允许",L"Allowed"):SettingsText(L"已关闭",L"Off"),x,top,x+64,32,type::caption,palette.secondary,LabelFlags|DT_RIGHT);
            toggle(localApp::Grant+static_cast<int>(i),granted,permission.title.c_str(),permission.title.c_str())(x+78,top);
        });
    }
    sub(L"运行限制",L"Runtime limits");
    row(L"访问网络",L"Network access",L"网页与资源都在本机加载，禁止向外发送数据。",L"All resources load locally. Outbound connections are blocked.",120,badge(L"不可用",L"Unavailable"));
    row(L"读取剪贴板",L"Read clipboard",L"仅支持手动粘贴，无法自动读取内容。",L"Paste manually. The app cannot read the clipboard.",120,badge(L"不可用",L"Unavailable"));
    group(L"外观界面",L"Appearance");
    fields("appearance");
    group(L"应用数据",L"App data");
    std::wstring size;
    bool available=false;
    try{
        auto bytes=localData::LocalWebDataSize(dataRoot,app.id);
        size=std::to_wstring((bytes+1023)/1024)+L" KB";
        available=bytes!=0;
    }catch(const std::exception&){size=SettingsText(L"无法读取",L"Unavailable");}
    row(L"本机数据",L"Local data",L"卸载后默认保留。删除设置和草稿前请先停用。",L"Kept on uninstall. Disable before deleting settings and drafts.",296,[&](int x,int top){
        CopyAt(size,x,top,x+84,32,type::caption,palette.secondary,LabelFlags|DT_RIGHT);
        Add(localApp::Export,SettingsText(L"导出备份",L"Backup").c_str(),x+98,top,100,32,BS_OWNERDRAW,settingsPane);
        Add(localApp::Clear,SettingsText(L"删除",L"Delete").c_str(),x+208,top,88,32,BS_OWNERDRAW,settingsPane);
        if(!available)settingUnavailable.insert(localApp::Export);
        if(!available||state.enabled)settingUnavailable.insert(localApp::Clear);
    });
    const auto location=L"business/"+Wide(app.id)+L"/";
    row(L"应用数据位置",L"Data location",location.c_str(),location.c_str(),160,action(localApp::Reveal,L"查看位置",L"Show in Explorer",available));
    if(!state.previousVersion.empty()){
        const auto previous=Wide(state.previousVersion);
        row(L"恢复上一版本",L"Restore previous version",previous.c_str(),previous.c_str(),160,action(localApp::Restore,L"恢复上一版本",L"Restore version"));
    }
    shortcutGroup();
    auto open=SettingsText(L"打开",L"Open ")+UsageName(app.id);
    shortcut(5,app.id.c_str(),open.c_str(),open.c_str());
}else
