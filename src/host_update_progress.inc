HWND updateDialog{};
std::atomic<bool> updateInBackground=false;

int HostMessageLoop(){
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){
        if(updateDialog&&IsDialogMessageW(updateDialog,&msg))continue;
        if(IsDialogMessageW(mainWindow,&msg))continue;
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

bool HostUpdateActive(){
    return updateDownloading||updateApplyPending||updateRestartRequested;
}
void RefreshUpdateDialog(){
    if(!updateDialog)return;
    const bool en=context.english;
    const auto percent=updateProgress.load();
    std::wstring statusText;
    if(!updateDownloading)statusText=en?L"Preparing to install and restart ZBox…":L"正在准备安装并重启 ZBox…";
    else if(cancelUpdate)statusText=en?L"Cancelling download…":L"正在取消下载…";
    else if(percent==100)statusText=en?L"Verifying the download…":L"正在校验下载包…";
    else {
        statusText=en?L"Downloading update":L"正在下载更新";
        if(percent!=updates::UnknownProgress)statusText+=L"  "+std::to_wstring(percent)+L"%";
    }
    auto setText=[&](int id,const std::wstring& value){
        HWND item=GetDlgItem(updateDialog,id);
        wchar_t previous[128]{};
        GetWindowTextW(item,previous,ARRAYSIZE(previous));
        if(value!=previous)SetWindowTextW(item,value.c_str());
    };
    setText(IDC_UPDATE_TITLE,(en?L"Updating ZBox ":L"正在升级 ZBox ")+Wide(availableUpdate->version));
    setText(IDC_UPDATE_STATUS,statusText);
    setText(IDOK,en?L"Run in background":L"后台更新");
    setText(IDC_CANCEL_DOWNLOAD,en?L"Cancel download":L"取消下载");
    auto cancel=GetDlgItem(updateDialog,IDC_CANCEL_DOWNLOAD);
    if(!updateDownloading&&GetFocus()==cancel)SetFocus(GetDlgItem(updateDialog,IDOK));
    ShowWindow(cancel,updateDownloading?SW_SHOWNA:SW_HIDE);
    EnableWindow(cancel,updateDownloading&&!cancelUpdate);
    auto bar=GetDlgItem(updateDialog,IDC_UPDATE_BAR);
    const auto style=GetWindowLongPtrW(bar,GWL_STYLE);
    const bool indeterminate=updateDownloading&&percent==updates::UnknownProgress;
    if(indeterminate!=((style&PBS_MARQUEE)!=0)){
        SetWindowLongPtrW(bar,GWL_STYLE,indeterminate?(style|PBS_MARQUEE):(style&~LONG_PTR(PBS_MARQUEE)));
        SendMessageW(bar,PBM_SETMARQUEE,indeterminate,0);
    }
    const auto position=updateDownloading?percent:100u;
    if(!indeterminate&&SendMessageW(bar,PBM_GETPOS,0,0)!=static_cast<LRESULT>(position))
        SendMessageW(bar,PBM_SETPOS,position,0);
}
INT_PTR CALLBACK UpdateDialogProc(HWND dialog,UINT message,WPARAM w,LPARAM l){
    switch(message){
    case WM_INITDIALOG:
        SetWindowTheme(GetDlgItem(dialog,IDC_UPDATE_BAR),L"",L"");
        SetFocus(GetDlgItem(dialog,IDOK));
        return FALSE;
    case WM_COMMAND:
        if(LOWORD(w)==IDC_CANCEL_DOWNLOAD){
            if(updateDownloading)cancelUpdate=true;
            RefreshUpdateDialog();
            return TRUE;
        }
        if(LOWORD(w)!=IDOK&&LOWORD(w)!=IDCANCEL)return FALSE;
        [[fallthrough]];
    case WM_CLOSE:
        updateInBackground=true;
        DestroyWindow(dialog);
        return TRUE;
    case WM_NCDESTROY:
        updateDialog=nullptr;
        return FALSE;
    case WM_ERASEBKGND:{
        ui::PaintDialogBackground(dialog,reinterpret_cast<HDC>(w),context);return TRUE;
    }
    case WM_DRAWITEM:{
        auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if(item.CtlID==IDC_UPDATE_TITLE||item.CtlID==IDC_UPDATE_STATUS){
            wchar_t label[128]{};GetWindowTextW(item.hwndItem,label,ARRAYSIZE(label));
            Fill(item.hDC,item.rcItem,palette.surface);
            bool title=item.CtlID==IDC_UPDATE_TITLE;
            Text(item.hDC,label,item.rcItem,title?type::sectionTitle:type::detail,title?palette.ink:palette.secondary);
        }else ui::DrawReminderButton(dialog,item,context,item.CtlID==IDOK);
        return TRUE;
    }
    }
    return FALSE;
}
void StyleUpdateDialog(){
    if(!updateDialog)return;
    SetWindowTextW(updateDialog,context.english?L"Software update":L"软件更新");
    SendDlgItemMessageW(updateDialog,IDC_UPDATE_BAR,PBM_SETBARCOLOR,0,palette.accent);
    SendDlgItemMessageW(updateDialog,IDC_UPDATE_BAR,PBM_SETBKCOLOR,0,palette.soft);
    RefreshUpdateDialog();
    RedrawWindow(updateDialog,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void ShowUpdateDialog(){
    if(!updateDialog){
        updateDialog=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_UPDATE_PROGRESS),mainWindow,UpdateDialogProc,0);
        Check(updateDialog!=nullptr,"Create update progress dialog");
        RECT frame{},anchor{};GetWindowRect(updateDialog,&frame);
        const bool visible=IsWindowVisible(mainWindow)&&!IsIconic(mainWindow);
        if(visible)GetWindowRect(mainWindow,&anchor);
        else {MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(mainWindow,MONITOR_DEFAULTTONEAREST),&monitor);anchor=monitor.rcWork;}
        SetWindowPos(updateDialog,nullptr,anchor.left+(anchor.right-anchor.left-(frame.right-frame.left))/2,
            anchor.top+(anchor.bottom-anchor.top)/(visible?3:2)-(frame.bottom-frame.top)/2,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    updateInBackground=false;
    StyleUpdateDialog();
    ShowWindow(updateDialog,SW_SHOW);
    SetForegroundWindow(updateDialog);
    SetFocus(GetDlgItem(updateDialog,IDOK));
}
