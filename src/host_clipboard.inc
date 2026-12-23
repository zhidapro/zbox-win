void OpenClipboardPanel(){
    auto state=PluginInstaller::Read(dataRoot,clipboard::ID);
    if(!state||!state->enabled){Notice(context.english?L"Enable Clipboard in settings first.":L"请先在设置中启用多剪切板。");return;}
    if(busy)return;
    auto target=clipboard::CaptureTarget();
    auto settings=ReadLightAppSettings(dataRoot,clipboard::ID);
    if(settings["collectionEnabled"]!="true"){
        if(!ui::ConfirmReminder(mainWindow,{
            {L"开始采集剪贴板？",L"多剪切板会将复制的文本、图片和文件引用保存在本机。",L"关闭面板后仍会继续采集，停用轻应用可停止采集。",L"开始采集",L"取消"},
            {L"Start clipboard collection?",L"Clipboard history saves copied text, images and file references on this PC.",L"Collection continues after the panel closes. Disable the app to stop it.",L"Start collection",L"Cancel"}},context))return;
        settings["collectionEnabled"]="true";
        SaveLightAppSettings(dataRoot,clipboard::ID,settings);
    }
    clipboardTarget=target;
    Begin([](Result& result){
        result.app=clipboard::ID;
        EnsureSession(result.app);
        RequireResult(supervisor->Call(result.app,"listen",{},false,5000));
        if(auto pid=supervisor->Pid(result.app))AllowSetForegroundWindow(pid);
        RequireResult(supervisor->Call(result.app,"open",{},false,5000));
        result.status=L"";
    });
}
void ClipboardSettingsChanged(){Begin([](Result& result){result.app=clipboard::ID;if(supervisor->Contains(result.app)&&!CollectSession(result.app))RequireResult(supervisor->Call(result.app,"settings",{},false,5000));result.status=L"";});}
void AddClipboardExcluded(){
    Microsoft::WRL::ComPtr<IFileOpenDialog> picker;Check(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&picker))),"clipboard_app_picker");COMDLG_FILTERSPEC types[]={{L"Applications (*.exe)",L"*.exe"}};picker->SetFileTypes(1,types);picker->SetOptions(FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_ALLOWMULTISELECT|FOS_PATHMUSTEXIST);picker->SetTitle(context.english?L"Exclude apps from clipboard history":L"选择不记录剪贴板的应用");if(picker->Show(mainWindow)!=S_OK)return;Microsoft::WRL::ComPtr<IShellItemArray> items;Check(SUCCEEDED(picker->GetResults(&items)),"clipboard_app_selection");DWORD count{};items->GetCount(&count);auto values=ReadLightAppSettings(dataRoot,clipboard::ID);auto excluded=clipboard::Excluded(values);for(DWORD i=0;i<count;++i){Microsoft::WRL::ComPtr<IShellItem> item;PWSTR path{};Check(SUCCEEDED(items->GetItemAt(i,&item))&&SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)),"clipboard_app_path");auto value=Utf8(path);CoTaskMemFree(path);if(!clipboard::Blocked(value,excluded))excluded.push_back(value);}std::string joined;for(const auto& value:excluded){if(!joined.empty())joined+='\n';joined+=value;}values["excluded"]=joined;SaveLightAppSettings(dataRoot,clipboard::ID,values);RenderPage();ClipboardSettingsChanged();
}
