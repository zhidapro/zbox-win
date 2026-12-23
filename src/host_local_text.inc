struct LocalCapability {
    const wchar_t* icon;
    std::wstring title,scope,reason;
};
LocalCapability DescribeLocalPermission(const PluginManifest& app,const std::string& key){
    const bool storage=key.starts_with("storage.");
    LocalCapability item{storage?L"folder":key=="clipboard.writeText"?L"copy":key=="file.export"?L"download":L"settings",
        Wide(key),SettingsText(L"仅限本应用",L"This app only"),{}};
    if(storage){
        item.title=key=="storage.readText"?SettingsText(L"读取本地草稿",L"Read local drafts"):
            SettingsText(L"保存本地草稿",L"Save local drafts");
        if(app.web){
            item.reason=SettingsText(L"允许的目录 · ",L"Allowed folders · ");
            for(auto& dir:app.web->storageDirectories)item.reason+=Wide(dir)+L"  ";
            item.reason+=L"\n";
        }
    }else if(key=="file.export"){
        item.title=SettingsText(L"导出单个文件",L"Export a file");
        item.scope=SettingsText(L"每次确认",L"Confirm each time");
        item.reason=SettingsText(L"每次导出由你选择保存位置。",L"You choose where to save each export. " );
    }else if(key=="settings.read"){
        item.title=SettingsText(L"读取应用设置",L"Read app settings");
    }else{
        item.title=key=="settings.open"?SettingsText(L"打开应用设置",L"Open app settings"):SettingsText(L"写入剪贴板",L"Write to clipboard");
        item.scope=SettingsText(L"仅在主动操作时",L"User action only");
    }
    item.reason+=SettingsText(L"开发者说明 · ",L"Developer · ")+Wide(localApp::Purpose(app,key,context.english));
    return item;
}
LRESULT CALLBACK LocalEditProc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR subclass,DWORD_PTR){
    if(msg==WM_SETFOCUS&&!rendering)EnsureVisible(edit);
    if(msg==WM_KEYDOWN&&wp==VK_RETURN){
        PostMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(localApp::Save+GetDlgCtrlID(edit)-localApp::Field,BN_CLICKED),0);
        return 0;
    }
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(edit,LocalEditProc,subclass);
    return DefSubclassProc(edit,msg,wp,lp);
}
