void ChangeLocalPermission(const PluginManifest& app,size_t index){
    if(index>=app.capabilities.size())return;
    auto id=app.id;
    auto grants=registeredApps.at(id).grants;
    const auto& key=app.capabilities[index];
    if(!std::erase(grants,key))grants.push_back(key);
    // The running session owns an immutable package lease. Revoke only after it
    // has closed normally, including its own unsaved-work confirmation.
    if(supervisor->Contains(id)&&!ui::ConfirmReminder(mainWindow,
        {{L"关闭轻应用并更改权限？",L"请先保存工作。新权限将在下次打开时生效。",UsageName(id),L"关闭并更改",L"取消"},
         {L"Close the app to change permissions?",L"Save your work first. The change applies when you reopen the app.",UsageName(id),L"Apply",L"Cancel"}},context))return;
    if(busy||page!=ImportedSettings||id!=importedID)return;
    Begin([id,grants=std::move(grants)](Result& result){
        result.app=id;
        if(!CloseSession(id))return;
        PluginInstaller::SetGrants(dataRoot,id,grants);
        result.installationChanged=true;
    });
}
void SaveLocalSetting(const PluginManifest& app,int command,int notification){
    const bool explicitSave=command>=localApp::Save;
    const size_t index=command-(explicitSave?localApp::Save:localApp::Field);
    if(index>=app.settings.size())return;
    const auto& field=app.settings[index];
    auto control=GetDlgItem(settingsPane,localApp::Field+static_cast<int>(index));
    if(!control)return;
    auto values=ReadLightAppSettings(dataRoot,app.id);
    std::string value;
    if(field.type=="boolean"&&!explicitSave&&notification==BN_CLICKED){
        value=localApp::StoredValue(field,values)=="true"?"false":"true";
    }else if(field.type=="enum"&&!explicitSave&&notification==CBN_SELCHANGE){
        auto selection=static_cast<size_t>(SendMessageW(control,CB_GETCURSEL,0,0));
        if(selection>=field.options.size())return;
        value=field.options[selection];
    }else if(explicitSave&&notification==BN_CLICKED&&(field.type=="text"||field.type=="integer")){
        value=Utf8(ControlText(control));
    }else return;
    if(!field.Accepts(value)){
        auto message=field.type=="integer"?
            SettingsText(L"请输入范围内的整数 ",L"Enter an integer in this range ")+std::to_wstring(field.minimum)+L" – "+std::to_wstring(field.maximum):
            SettingsText(L"请输入不超过 1024 字节的有效文本。",L"Enter valid text up to 1,024 bytes.");
        Notice(message.c_str());
        SetFocus(control);
        return;
    }
    values["web."+field.key]=value;
    SaveLightAppSettings(dataRoot,app.id,values);
    if(field.type=="boolean"){
        toggleValues[command]=value=="true";
        InvalidateRect(control,nullptr,FALSE);
    }
    toolSettings::Notify();
}
void LocalDataCommand(int command,const std::string& id){
    const auto folder=dataRoot/L"business"/Wide(id);
    if(command==localApp::Reveal){
        if(localData::LocalWebDataSize(dataRoot,id))ShellExecuteW(mainWindow,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        return;
    }
    if(command==localApp::Export){
        auto destination=recorder::ChooseFolder(mainWindow,{});
        if(!destination||busy)return;
        auto target=*destination/(Wide(id)+L"-backup-"+std::to_wstring(GetTickCount64()));
        Begin([id,target](Result& result){
            try{
                localData::BackupLocalWebData(dataRoot,id,target);
                result.completed=[target]{ShellExecuteW(mainWindow,L"open",target.c_str(),nullptr,nullptr,SW_SHOWNORMAL);};
            }catch(const std::exception&){
                result.completed=[]{Notice(SettingsText(L"备份未完成。请检查目录及文件是否可用。",L"Backup incomplete. Check the files and destination folder.").c_str());};
            }
        });
    }else if(command==localApp::Clear&&!registeredApps.at(id).enabled){
        if(!ui::ConfirmReminder(mainWindow,
            {{L"删除本机数据？",L"删除此轻应用的设置和草稿，无法撤销。快捷键和权限不受影响。",UsageName(id),L"删除",L"取消"},
             {L"Delete local data?",L"This permanently deletes drafts and app settings. Shortcuts and permissions are kept.",UsageName(id),L"Delete",L"Cancel"}},context))return;
        if(busy||page!=ImportedSettings||importedID!=id||registeredApps.at(id).enabled)return;
        Begin([id](Result& result){
            const auto state=PluginInstaller::Read(dataRoot,id);
            if(!state||state->enabled||!state->installed||!state->dataVersion||!CollectSession(id))return;
            localData::Clear(dataRoot,id);
            result.completed=[]{RenderPage();};
        });
    }
}
int LocalMenu(const std::string& id,HWND button){
    RECT bounds{};
    if(!button||!GetWindowRect(button,&bounds))return 0;
    const auto& state=registeredApps.at(id);
    const auto menu=CreatePopupMenu();
    if(!menu)return 0;
    const auto t=SettingsText;
    AppendMenuW(menu,MF_STRING,localApp::Versions,t(L"查看详情",L"Details").c_str());
    AppendMenuW(menu,MF_STRING,state.enabled?localApp::Open:localApp::Toggle,
                state.enabled?t(L"打开轻应用",L"Open").c_str():t(L"启用轻应用",L"Enable").c_str());
    AppendMenuW(menu,MF_STRING,localApp::Permissions,t(L"管理权限",L"Permissions").c_str());
    AppendMenuW(menu,MF_STRING,localApp::Update,t(L"本地更新",L"Local update").c_str());
    if(!state.previousVersion.empty())AppendMenuW(menu,MF_STRING,localApp::Restore,t(L"恢复上一版本",L"Restore version").c_str());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,localApp::Uninstall,t(L"卸载轻应用",L"Uninstall light app").c_str());
    const int picked=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTALIGN|TPM_TOPALIGN,
                                    bounds.right,bounds.bottom,0,mainWindow,nullptr);
    DestroyMenu(menu);
    return picked;
}
bool LocalCommand(int command,int notification,HWND source){
    if(command>=36000&&command<37000){
        auto index=static_cast<size_t>(command-36000);
        if(!busy&&page==My&&notification==BN_CLICKED&&index<importedApps.size()&&localApp::Offline(importedApps[index]))
            ImportMarketFile(importedApps[index].id);
        return true;
    }
    std::string menuID;
    if(page==My&&command>=31000&&command<32000){
        const auto index=static_cast<size_t>(command-31000);
        if(index>=importedApps.size()||!localApp::Offline(importedApps[index]))return false;
        if(busy||rendering||notification!=BN_CLICKED)return true;
        menuID=importedApps[index].id;
        command=LocalMenu(menuID,source);
        if(!command||page!=My||!LocalManifest(menuID))return true;
        source=nullptr; // The menu can outlive a refresh of the installed list.
    }
    if(command<localApp::Back||command>=localApp::Save+32)return false;
    if(busy||rendering||(source&&(!IsWindow(source)||!IsWindowEnabled(source))))return true;
    if(page==LocalPreview&&localReview&&notification==BN_CLICKED){
        auto review=localReview;
        switch(command){
        case localApp::Back:
            if(review->expectedID.empty())Navigate(My);else ShowLocalDetails(review->expectedID);
            break;
        case localApp::Choose:ImportMarketFile(review->expectedID);break;
        case localApp::Continue:ConfirmLocalReview();break;
        case localApp::Skip:AdvanceLocal(review);break;
        }
        return true;
    }
    const auto id=page==LocalDetails?localDetailID:page==ImportedSettings?importedID:menuID;
    if(page==LocalDetails&&command==localApp::Back){Navigate(detailOrigin);return true;}
    const auto* app=LocalManifest(id);
    if(!app)return true;
    if(command==localApp::Restore&&registeredApps.at(id).previousVersion.empty())return true;
    if(page==ImportedSettings&&command>=localApp::Field){
        if(notification==CBN_SELCHANGE||notification==BN_CLICKED)SaveLocalSetting(*app,command,notification);
        return true;
    }
    if(notification!=BN_CLICKED)return true;
    if(page==ImportedSettings&&command>=localApp::Grant){
        ChangeLocalPermission(*app,static_cast<size_t>(command-localApp::Grant));
        return true;
    }
    switch(command){
    case localApp::Open:if(registeredApps.at(id).enabled)OpenImported(id);break;
    case localApp::Settings:case localApp::Permissions:{
        OpenAppSettings(id);
        if(command==localApp::Permissions&&page==ImportedSettings){
            const auto target=SettingsText(L"系统权限",L"System permissions");
            const auto it=std::find(sectionNames.begin(),sectionNames.end(),target);
            if(it!=sectionNames.end()){
                const auto index=static_cast<int>(it-sectionNames.begin());
                ScrollSettings(sectionOffsets[index],index);
            }
        }
        break;
    }
    case localApp::Versions:ShowLocalDetails(id);break;
    case localApp::Update:ImportMarketFile(id);break;
    case localApp::Restore:ImportMarketFile(id,true);break;
    case localApp::Toggle:ToggleLightApp(id);break;
    case localApp::Uninstall:UninstallApp(id);break;
    case localApp::Reveal:case localApp::Export:case localApp::Clear:LocalDataCommand(command,id);break;
    }
    return true;
}
