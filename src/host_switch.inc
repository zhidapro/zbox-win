// Settings own the one committed target list; native activation stays in its light app.
bool SaveSwitchTargets(const std::vector<appswitch::Item>& next){
    if(!switchTargetsReady||shortcutBefore||busy){Notice(context.english?L"The app list is not ready. Reopen settings and retry.":L"应用列表暂不可用，请重新进入设置后重试。");return false;}
    bool conflict=false;for(const auto& item:next){auto old=std::find_if(switchTargets.begin(),switchTargets.end(),[&](const auto& value){return value.id==item.id;});if(!item.shortcut||(old!=switchTargets.end()&&old->shortcut==item.shortcut))continue;auto all=preferences.windowsShortcuts;for(const auto& other:next)if(other.id!=item.id)all.emplace("official.switch:"+other.id,other.shortcut);for(const auto& [id,key]:all){(void)id;if(key&&(key&0x07ff)==(item.shortcut&0x07ff))conflict=true;}}if(conflict){Notice(context.english?L"This shortcut conflicts with another action. The previous setting was kept.":L"此组合键已用于其他动作，原快捷键已保留。");return false;}
    auto desired=ShortcutKeys(preferences);for(auto it=desired.begin();it!=desired.end();)if(it->first.starts_with("official.switch:"))it=desired.erase(it);else ++it;
    auto installed=registeredApps.find("official.switch");if(installed!=registeredApps.end()&&installed->second.enabled)for(const auto& item:next)desired.emplace("official.switch:"+item.id,item.shortcut);
    const auto before=switchTargets;auto save=[&]{try{appswitch::SaveTargets(dataRoot,before,next);return HostHotkeyCommit::Committed;}catch(...){try{auto actual=appswitch::ReadTargets(dataRoot);if(actual==next)return HostHotkeyCommit::Committed;if(actual==before)return HostHotkeyCommit::NotCommitted;}catch(...){}return HostHotkeyCommit::Unknown;}};
    // List-only edits must not retry unrelated, unavailable global shortcuts.
    const bool updateShortcuts=appswitch::RequiresShortcutUpdate(before,next,installed!=registeredApps.end()&&installed->second.enabled);
    HostHotkeyResult result;if(previewMode||!updateShortcuts)result.commit=save();else result=shortcuts->ApplyChanges(ShortcutKeys(preferences),desired,save);
    if(result.commit==HostHotkeyCommit::Unknown){switchTargetsReady=false;switchRecoveryRequired=true;Notice(context.english?L"Could not confirm the saved app list. Reopen settings before making further changes.":L"无法确认应用列表是否保存，请重新进入设置后再修改。");return false;}
    if(result.commit!=HostHotkeyCommit::Committed){Notice(result.registrationFailed?(context.english?L"The shortcut is unavailable. The previous setting was kept.":L"快捷键不可用，原设置已保留。"):(context.english?L"The app list could not be saved. The previous setting was kept.":L"应用列表无法保存，原设置已保留。"));return false;}
    switchTargets=next;
    if(updateShortcuts&&!RegisterShortcuts()){status=shortcutIssue;InvalidateRect(mainWindow,nullptr,FALSE);}
    return true;
}
void PickSwitchApps(){
    IFileOpenDialog* dialog{};Check(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))),"Application picker");struct Close{IFileOpenDialog* p;~Close(){p->Release();}}close{dialog};DWORD options{};dialog->GetOptions(&options);Check(SUCCEEDED(dialog->SetOptions((options&~FOS_FORCEFILESYSTEM)|FOS_ALLNONSTORAGEITEMS|FOS_ALLOWMULTISELECT|FOS_FILEMUSTEXIST|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS)),"Application picker options");IShellItem* appsFolder{};if(SUCCEEDED(SHGetKnownFolderItem(FOLDERID_AppsFolder,KF_FLAG_DEFAULT,nullptr,IID_PPV_ARGS(&appsFolder)))){dialog->AddPlace(appsFolder,FDAP_TOP);appsFolder->Release();}COMDLG_FILTERSPEC filter[]={{L"Applications (*.exe; *.lnk)",L"*.exe;*.lnk"}};dialog->SetFileTypes(1,filter);dialog->SetTitle(context.english?L"Add apps":L"添加应用");dialog->SetOkButtonLabel(context.english?L"Add apps":L"添加应用");if(dialog->Show(mainWindow)!=S_OK)return;
    IShellItemArray* selection{};Check(SUCCEEDED(dialog->GetResults(&selection)),"Selected applications");struct Items{IShellItemArray* p;~Items(){p->Release();}}items{selection};DWORD count{};selection->GetCount(&count);auto next=switchTargets;std::wstring failed;
    for(DWORD i=0;i<count;++i){IShellItem* shell{};if(FAILED(selection->GetItemAt(i,&shell)))continue;PWSTR path{};auto hr=shell->GetDisplayName(SIGDN_FILESYSPATH,&path);if(FAILED(hr))hr=shell->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING,&path);std::wstring file=SUCCEEDED(hr)?path:L"",display;CoTaskMemFree(path);IShellItem2* properties{};if(SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&properties)))){PWSTR appID{};if(SUCCEEDED(properties->GetString(PKEY_AppUserModel_ID,&appID))){if(appID&&appID[0]&&(wcschr(appID,L'!')||!std::filesystem::path(file).is_absolute()))file=L"shell:AppsFolder\\"+std::wstring(appID);CoTaskMemFree(appID);}properties->Release();}PWSTR label{};if(SUCCEEDED(shell->GetDisplayName(SIGDN_NORMALDISPLAY,&label))){display=label;CoTaskMemFree(label);}shell->Release();if(file.empty())continue;try{auto candidate=appswitch::ResolveSelection(file);if(file.starts_with(L"shell:AppsFolder\\")&&!display.empty())candidate.name=Utf8(display);auto existing=std::find_if(next.begin(),next.end(),[&](const auto& item){return appswitch::SameTarget(item,candidate);});if(existing==next.end())next.push_back(std::move(candidate));else{existing->path=candidate.path;existing->name=candidate.name;existing->identity=candidate.identity;}}catch(...){if(!failed.empty())failed+=L"\n";failed+=std::filesystem::path(file).filename().wstring();}}
    std::sort(next.begin(),next.end(),[](const auto& a,const auto& b){return a.path<b.path;});
    if(next!=switchTargets&&SaveSwitchTargets(next)){RenderPage();if(!sectionOffsets.empty())ScrollSettings(sectionOffsets.back());}
    if(!failed.empty())Notice(((context.english?L"These applications could not be added. Choose an available EXE or application shortcut:\n":L"以下应用未能添加，请选择可用的 EXE 或应用快捷方式：\n")+failed).c_str());
}
void ActivateSwitchTarget(const std::string& id){
    auto state=registeredApps.find("official.switch");if(!switchTargetsReady||state==registeredApps.end()||!state->second.enabled)return;auto found=std::find_if(switchTargets.begin(),switchTargets.end(),[&](const auto& item){return item.id==id;});if(found==switchTargets.end())return;auto path=found->path;
    Begin([path](Result& result){
        result.app="official.switch";
        EnsureSession(result.app);
        try{
            const auto reply=supervisor->Call(result.app,"activate",{{"path",path}},false,10000,{},true);
            RequireResult(reply);
            const auto& outcome=reply.result.values.at("status");
            if(outcome=="launched"||outcome=="activated")RecordHostAction(result.app);
        }catch(const ControlChannelError& e){
            if(e.code=="foreground_restricted")throw std::runtime_error(context.english?"Windows restricted foreground activation. Try the shortcut again.":"Windows 限制了窗口激活，请重新按快捷键重试。");
            throw;
        }
    });
}
