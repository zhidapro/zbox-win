// Business and hover live in the native light app. The host owns settings,
// shortcuts and background startup through the common manifest/session contract.
bool LayoutHoverEnabled(){auto values=ReadLightAppSettings(dataRoot,"official.layout");return values.contains("hoverEnabled")&&values.at("hoverEnabled")=="true";}
void SyncBackgroundApp(const std::string& id){
    auto state=PluginInstaller::Read(dataRoot,id);
    if(!state||!state->installed||!state->enabled)return;
    auto manifest=PluginInstaller::Describe(dataRoot,id,WindowsHost);
    if(!manifest.background)return;
    auto values=ReadLightAppSettings(dataRoot,id);
    auto flag=values.find(manifest.background->enabledSetting);
    if(id==inputsource::ID?!inputsource::Automatic(values):(flag==values.end()||flag->second!="true"))return;
    EnsureSession(id);
    RequireResult(supervisor->Call(id,manifest.background->action,{},false,5000));
}
void SyncBackgroundApps(Result& result){
    // One unavailable provider must not block startup or the other providers.
    for(const auto& app:importedApps){
        if(!app.background||!registeredApps.at(app.id).enabled)continue;
        try{SyncBackgroundApp(app.id);}
        catch(const std::exception&){
            if(result.notice.empty())result.notice=context.english?
                L"Could not start in the background: ":L"未能在后台启动以下应用，请检查设置：";
            else result.notice+=L" / ";
            result.notice+=UsageName(app.id);
        }
    }
}
std::map<std::string,std::string> LayoutTarget(){
    auto window=GetForegroundWindow();
    DWORD pid{};
    if(window)GetWindowThreadProcessId(window,&pid);
    wchar_t name[128]{};
    if(window)GetClassNameW(window,name,128);
    if(window==GetDesktopWindow()||window==GetShellWindow()||std::wstring_view(name).starts_with(L"Shell_TrayWnd")||
        std::wstring_view(name)==L"Shell_SecondaryTrayWnd"||std::wstring_view(name)==L"WorkerW")pid=0;
    if(pid==GetCurrentProcessId()||std::wstring_view(name).starts_with(L"ZBox.Layout")){
        window=layoutLastExternal.window;
        pid=layoutLastExternal.pid;
    }
    return {{"window",std::to_string(reinterpret_cast<UINT_PTR>(window))},{"pid",std::to_string(pid)}};
}
void RunLayout(const std::string& action){
    auto state=PluginInstaller::Read(dataRoot,"official.layout");if(!state||!state->enabled){Notice(context.english?L"Enable Desktop layout in settings first.":L"请先在设置中启用桌面排列。");return;}
    auto arguments=LayoutTarget();if(action!="open")arguments["action"]=action;
    Begin([action,arguments](Result& result){
        result.app="official.layout";EnsureSession(result.app);
        if(action=="open"){
            RequireResult(supervisor->Call(result.app,"select-target",arguments,false,5000));
            RequireResult(supervisor->Call(result.app,"open",{},false,5000));
            result.status=L"桌面排列面板已打开";
        }else{
            auto reply=supervisor->Call(result.app,"layout",arguments,false,5000);
            RequireResult(reply);
            if(reply.result.values.at("status")=="arranged")result.status=L"已完成窗口排列";
        }
    });
}
void ToggleLayoutHover(){auto values=ReadLightAppSettings(dataRoot,"official.layout");values["hoverEnabled"]=LayoutHoverEnabled()?"false":"true";SaveLightAppSettings(dataRoot,"official.layout",values);RenderPage();Begin([](Result& result){result.app="official.layout";auto state=PluginInstaller::Read(dataRoot,result.app);if(state&&state->enabled){if(LayoutHoverEnabled())EnsureSession(result.app);if(supervisor->Contains(result.app)&&!CollectSession(result.app))RequireResult(supervisor->Call(result.app,"settings",{},false,5000));}result.status=L"悬停设置已保存";});}
