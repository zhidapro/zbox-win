constexpr int DetailValueFirst=28100,DetailValueCount=10;
constexpr int DetailStatus=294;
std::optional<PluginManifest> detailManifest;

bool CatalogAppEnabled(const CatalogApp& app){
    const auto state=registeredApps.find(app.id);
    return state!=registeredApps.end()&&state->second.enabled;
}

std::wstring CatalogAppStatus(const CatalogApp& app){
    if(!app.available)return ui::Localize(L"Windows 尚未实现",context.english);
    if(unreadableAppRecords.contains(app.id))return SettingsText(L"暂不可用",L"Unavailable");
    if(!AppInstalled(app.id))return SettingsText(L"未安装",L"Not installed");
    return CatalogAppEnabled(app)
        ?SettingsText(L"已启用",L"Enabled"):SettingsText(L"已停用",L"Disabled");
}

struct CatalogActionColors {COLORREF link,pressed;};
COLORREF CatalogCanvas(){
    return ui::IsDark(context)&&context.skin!=ui::Skin::Minimal?palette.surface:palette.canvas;
}
CatalogActionColors CatalogColors(){
    const bool dark=ui::IsDark(context);
    if(context.skin==ui::Skin::Minimal)return dark?CatalogActionColors{RGB(236,236,236),RGB(212,212,212)}:CatalogActionColors{RGB(52,52,52),RGB(66,66,66)};
    if(dark)return {RGB(147,182,255),RGB(44,110,235)};
    switch(context.skin){
    case ui::Skin::Warm:return {RGB(128,99,70),RGB(146,118,88)};
    case ui::Skin::Rose:return {RGB(161,16,56),RGB(141,16,52)};
    case ui::Skin::Lavender:return {RGB(96,34,237),RGB(84,32,213)};
    default:return {ui::Link,RGB(44,110,235)};
    }
}

// Measure and draw localized labels with the same style.
SIZE CatalogLabel(const std::wstring& text,TextStyle style,HDC dc=nullptr,RECT rect={},COLORREF ink=0){
    auto contextDC=dc?dc:GetDC(mainWindow);
    auto labelFont=Font(style,GetDpiForWindow(mainWindow));auto old=SelectObject(contextDC,labelFont);
    SIZE measured{};GetTextExtentPoint32W(contextDC,text.c_str(),static_cast<int>(text.size()),&measured);
    if(dc){
        auto bounds=R(rect.left,rect.top,rect.right,rect.bottom);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);
        DrawTextW(dc,text.c_str(),-1,&bounds,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    }
    SelectObject(contextDC,old);DeleteObject(labelFont);
    if(!dc)ReleaseDC(mainWindow,contextDC);
    const auto dpi=GetDpiForWindow(mainWindow);
    return {static_cast<LONG>(std::ceil(measured.cx*96.0/dpi)),static_cast<LONG>(std::ceil(measured.cy*96.0/dpi))};
}

void DrawCatalogBadge(HDC dc,const CatalogApp& app,RECT area,bool alignRight){
    const auto text=CatalogAppStatus(app);
    const auto size=CatalogLabel(text,type::badge);
    const auto width=std::min(size.cx+12,area.right-area.left);
    const auto x=alignRight?area.right-width:area.left;
    const auto y=(area.top+area.bottom-size.cy-12)/2;
    const bool enabled=app.available&&!unreadableAppRecords.contains(app.id)&&CatalogAppEnabled(app);
    const auto fill=enabled?palette.soft:CatalogCanvas();
    const auto ink=enabled?CatalogColors().link:palette.secondary;
    Box(dc,{x,y,x+width,y+size.cy+12},fill,fill,4);
    CatalogLabel(text,type::badge,dc,{x+6,y,x+width-6,y+size.cy+12},ink);
}

void LoadDetailManifest(){
    detailManifest.reset();
    const auto& app=Catalog[detailIndex];
    if(!registeredApps.contains(app.id))return;
    const auto cached=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& manifest){return manifest.id==app.id;});
    if(cached!=importedApps.end()){detailManifest=*cached;return;}
    try{detailManifest=PluginInstaller::Describe(dataRoot,app.id,WindowsHost);}
    catch(const InstallError&){}
    catch(const ManifestError&){}
}

bool IsDetailValue(int id){return id>=DetailValueFirst&&id<DetailValueFirst+DetailValueCount;}

LRESULT CALLBACK DetailValueProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(msg==WM_MOUSEWHEEL)return SendMessageW(GetParent(hwnd),msg,wp,lp);
    if(msg==WM_SETFOCUS&&!rendering)EnsureVisible(hwnd);
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,DetailValueProc,id);
    return DefSubclassProc(hwnd,msg,wp,lp);
}

HWND AddDetailValue(int index,const std::wstring& value,int x,int y,int width,int height){
    auto field=CreateWindowExW(0,L"EDIT",value.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY,
        Scale(mainWindow,x),Scale(mainWindow,y),Scale(mainWindow,width),Scale(mainWindow,height),settingsPane,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(DetailValueFirst+index)),GetModuleHandleW(nullptr),nullptr);
    Check(field!=nullptr,"Detail value");
    SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
    SendMessageW(field,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
    RECT format{};
    GetClientRect(field,&format);
    SendMessageW(field,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&format));
    SetWindowSubclass(field,DetailValueProc,1,0);
    controls.push_back(field);
    paneControls.push_back({field,y});
    return field;
}

std::wstring DetailVersionRange(const std::string& minimum,const std::string& maximum){
    if(!minimum.empty()&&!maximum.empty())return Wide(minimum)+L" – "+Wide(maximum)+SettingsText(L"（含边界）",L" (inclusive)");
    if(!minimum.empty())return L"≥ "+Wide(minimum);
    if(!maximum.empty())return L"≤ "+Wide(maximum)+SettingsText(L"（未声明下限）",L" (no lower bound declared)");
    return SettingsText(L"未声明版本范围，按通信协议兼容规则检查",L"No version range declared; compatibility follows the host protocol");
}

std::wstring DetailActionTitle(std::string_view app,std::wstring_view name,std::string_view id,const std::wstring& title){
    if(id=="open"&&context.english&&(app=="official.sql"||app=="official.hot-news"||app=="official.timestamp"||
        app=="official.network-assistant"||app=="official.computer-info"||app=="official.prompt-library"))return L"Open "+std::wstring(name);
    if(title!=Wide(std::string(id))&&title!=L"打开")return title;
    struct ActionName {std::string_view app,id;const wchar_t* zh;const wchar_t* en;};
    constexpr ActionName labels[]={
        {"official.input-source","open",L"打开设置",L"Open settings"},
        {"official.input-source","input-source.start",L"启动自动切换",L"Start automatic switching"},
        {"official.input-source","input-source.status",L"查看运行状态",L"View status"},
        {"official.recording","open",L"选择录屏范围",L"Select recording region"},
        {"official.capture-pin","open",L"开始截屏贴图",L"Start capture and pin"},
        {"official.capture-pin","capture",L"选择贴图区域",L"Select a region to pin"},
        {"official.colorpicker","open",L"开始取色",L"Pick a color"},
        {"official.layout","listen",L"启动悬停菜单",L"Enable the hover menu"},
        {"official.clipboard","listen",L"开始采集剪贴板历史",L"Start collecting clipboard history"},
        {"","capture",L"开始截图",L"Take a screenshot"},
        {"","image.ack",L"确认已接收截图",L"Confirm receipt of the screenshot"},
        {"","pin.clipboard",L"贴出剪贴板图片",L"Pin a clipboard image"},
        {"","pin.file",L"从文件贴图",L"Pin an image from a file"},
        {"","pin.toggle",L"统一隐藏或显示贴图",L"Hide or show pinned images"},
        {"","pin.open",L"打开指定图片",L"Open a specified image"},
        {"","pin.receive",L"接收贴图图片",L"Receive an image to pin"},
        {"","activate",L"切换到指定应用",L"Switch to a specified app"},
        {"","select-target",L"选择目标窗口",L"Select a target window"},
        {"","layout",L"排列窗口",L"Arrange a window"},
        {"","recorder.start",L"开始录音",L"Start recording"},
        {"","recorder.pause-toggle",L"暂停 / 继续",L"Pause / Resume"},
        {"","recorder.stop",L"停止并保存",L"Stop and save"},
        {"","recording.stop",L"停止并保存",L"Stop and save"},
        {"","reminders.start",L"启动已授权提醒",L"Start authorized reminders"},
        {"","reminders.pauseToday",L"暂停今天",L"Pause for today"},
        {"","reminders.resume",L"恢复提醒",L"Resume reminders"},
        {"","settings",L"重新加载设置",L"Reload settings"},
        {"","settings.result",L"接收设置结果",L"Receive settings result"},
        {"","paste.result",L"接收回填结果",L"Receive paste result"}
    };
    for(const auto& label:labels)
        if(label.id==id&&(label.app.empty()||label.app==app))return SettingsText(label.zh,label.en);
    if(id=="open")return SettingsText(L"打开",L"Open ")+std::wstring(name);
    return title;
}

// A verified preview may finish while the user is selecting a manifest field.
// Extend the scrollable area in place so the existing edit controls keep their focus and selection.
void AppendDetailPreview(){
    if(page!=Details||!settingsPane||!detailPreview.empty())return;
    const auto& app=Catalog[detailIndex];
    const auto* release=MarketRelease(app.id);
    if(!release||!release->screenshotWidth||!release->screenshotHeight)return;
    detailPreview=MarketPreview(app.id);
    if(detailPreview.empty())return;
    constexpr int left=38;
    const int right=paneWidth-left;
    const auto title=SettingsText(L"界面预览",L"Preview");
    const int labelHeight=SettingsTextHeight(title,right-left,type::sectionTitle);
    CopyAt(title,left,settingsHeight,right,labelHeight,type::sectionTitle,palette.ink,DT_WORDBREAK);
    const int w=std::min(right-left,static_cast<int>(release->screenshotWidth));
    const int h=MulDiv(w,release->screenshotHeight,release->screenshotWidth);
    const int y=settingsHeight+labelHeight+14;
    previewBounds={left,y,left+w,y+h};
    settingsHeight=y+h+24;
    if(!rendering)ScrollSettings(scrollY);
}
void BuildDetails(int width,int height){
    const auto& app=Catalog[detailIndex];
    const auto* release=MarketRelease(app.id);
    const auto installed=registeredApps.find(app.id);
    const bool present=installed!=registeredApps.end();
    const bool readable=present?detailManifest.has_value():app.available&&!unreadableAppRecords.contains(app.id);
    const auto* manifest=detailManifest?&*detailManifest:nullptr;
    const auto localize=[](const std::wstring& value){return HostLabel(value,context.english);};

    paneHeight=height;
    settingsPane=CreateWindowExW(WS_EX_CONTROLPARENT,L"ZboxSettingsPane",SettingsText(L"轻应用详情",L"Light app details").c_str(),
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPCHILDREN,0,Scale(mainWindow,HeaderHeight()),
        Scale(mainWindow,width),Scale(mainWindow,paneHeight),mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(settingsPane!=nullptr,"Details scroll pane");
    settingsScrollBar=CreateHostScrollBar(settingsPane);
    paneWidth=HostScrollBodyWidth(settingsPane);

    constexpr int left=38, gap=23, inset=18;
    const int right=paneWidth-38;
    constexpr UINT wrapped=DT_WORDBREAK;
    int y=32;
    const auto line=[&](const std::wstring& text,TextStyle style,COLORREF ink){
        const int h=SettingsTextHeight(text,right-left,style);
        CopyAt(text,left,y,right,h,style,ink,wrapped);
        y+=h;
    };
    auto back=detailOrigin==Home?SettingsText(L"返回首页",L"Back to Home"):detailOrigin==My?SettingsText(L"返回我的",L"Back to My"):SettingsText(L"返回发现",L"Back to Discover");
    Add(204,back.c_str(),left,y,180,30,BS_OWNERDRAW,settingsPane);
    y+=30+gap;
    const auto name=localize(manifest?Wide(manifest->name):std::wstring(app.name));
    line(name,type::pageTitle,palette.ink);
    y+=7;
    auto detailsSummary=SettingsText(app.detailSummary,app.englishDetailSummary);
    if(manifest&&(!context.english||!*app.englishName)&&manifest->summary&&!manifest->summary->empty()&&Wide(*manifest->summary)!=app.detailSummary)
        detailsSummary=localize(Wide(*manifest->summary));
    line(detailsSummary,type::subtitle,palette.secondary);
    y+=gap;

    const auto state=CatalogAppStatus(app);
    const auto notice=[&](const std::wstring& text){
        constexpr int padding=16, icon=16, iconGap=10;
        const int start=left+padding+icon+iconGap;
        const int h=SettingsTextHeight(text,right-padding-start,type::caption);
        surfaces.push_back({{left,y,right,y+std::max(icon,h)+2*padding},palette.soft,false,8});
        settingsGlyphs.push_back({L"info",left+padding,y+padding+(std::max(icon,h)-icon)/2,icon});
        CopyAt(text,start,y+padding,right-padding,h,type::caption,palette.secondary,wrapped);
        y+=std::max(icon,h)+2*padding;
    };
    if(!readable){
        line(state,type::detail,palette.secondary);
        y+=gap;
        notice(SettingsText(L"暂时无法读取此轻应用的信息。",L"This light app’s information is temporarily unavailable."));
        settingsHeight=y+24;
        ScrollSettings(scrollY);
        return;
    }

    const bool enabled=CatalogAppEnabled(app);
    const bool showSettings=present&&(!enabled||std::string_view(app.homeEntry)!="settings");
    const bool transferring=MarketPending(app.id);
    const auto toggleLabel=enabled?SettingsText(L"停用轻应用",L"Disable light app"):SettingsText(L"启用轻应用",L"Enable light app");
    const int actionWidth=CatalogLabel(toggleLabel,type::control).cx+28;
    const int badgeWidth=CatalogLabel(state,type::badge).cx+12;
    auto badge=CreateWindowExW(0,L"STATIC",state.c_str(),WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,
        Scale(mainWindow,left),Scale(mainWindow,y),Scale(mainWindow,badgeWidth),Scale(mainWindow,36),settingsPane,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(DetailStatus)),GetModuleHandleW(nullptr),nullptr);
    Check(badge!=nullptr,"Detail status badge");
    controls.push_back(badge);paneControls.push_back({badge,y});
    int actionX=right-136;
    const int index=static_cast<int>(detailIndex);
    if(present){
        Add(30100+index,SettingsText(L"卸载",L"Uninstall").c_str(),actionX-102,y,92,36,BS_OWNERDRAW,settingsPane);
        actionX-=102;
        if(showSettings){
            Add(30300+index,SettingsText(L"设置",L"Settings").c_str(),actionX-98,y,88,36,BS_OWNERDRAW,settingsPane);
            actionX-=98;
        }
        Add(292,toggleLabel.c_str(),actionX-actionWidth-10,y,actionWidth,36,BS_OWNERDRAW,settingsPane);
        if(transferring){settingUnavailable.insert(292);settingUnavailable.insert(30100+index);}
    }
    if(!present||enabled||HasMarketUpdate(app.id)||transferring){
        Add(30000+index,MarketActionLabel(app.id).c_str(),right-126,y,126,36,BS_OWNERDRAW,settingsPane);
        MarketButtonState(index);
    }
    y+=36+gap;
    if(MarketFailed(app.id)){notice(MarketError(app.id));y+=gap;}
    if(release&&!release->compatibilityIssue.empty()){notice(MarketError(app.id));y+=gap;}
    else if(!MarketAvailable(app.id)&&!present){
        notice(!marketNotice.empty()?marketNotice:SettingsText(L"当前没有可安装的版本，请在「我的」中检查更新。",L"No release is available. Check for updates in My."));
        y+=gap;
    }
    line(SettingsText(L"基本信息",L"Basic information"),type::sectionTitle,palette.ink);
    y+=gap;

    const auto minimum=release?release->minimumHostVersion:manifest?manifest->minimumHostVersion.value_or(""):std::string(app.minimumHostVersion);
    const auto maximum=release?release->maximumHostVersion:manifest?manifest->maximumHostVersion.value_or(""):std::string(app.maximumHostVersion);
    const auto protocol=manifest?manifest->hostProtocol:static_cast<int>(app.hostProtocol);
    std::wstring platforms=app.platforms;
    if(manifest){
        platforms.clear();
        for(const auto& platform:manifest->platforms){
            if(!platforms.empty())platforms+=SettingsText(L"、",L", ");
            platforms+=Wide(platform);
        }
    }
    const bool compatible=(!release||release->compatibilityIssue.empty())&&protocol==WindowsHost.protocol&&
        (minimum.empty()||ComparePluginVersions(WindowsHost.version,minimum)>=0)&&
        (maximum.empty()||ComparePluginVersions(WindowsHost.version,maximum)<=0);
    const bool web=manifest?manifest->runtime=="web":std::string_view(app.runtime)=="web";
    const auto entry=std::string_view(app.homeEntry);
    std::vector<std::pair<std::wstring,std::wstring>> rows{
        {SettingsText(L"轻应用版本",L"App version"),Wide(manifest?manifest->version:release?release->version:app.bundledVersion)},
        {SettingsText(L"兼容 ZBox 版本",L"Compatible ZBox versions"),DetailVersionRange(minimum,maximum)},
        {SettingsText(L"当前 ZBox",L"Current ZBox"),Wide(WindowsHost.version)+L" · "+
            (compatible?SettingsText(L"兼容",L"Compatible"):SettingsText(L"不兼容",L"Incompatible"))},
        {SettingsText(L"支持平台",L"Supported platforms"),platforms},
        {SettingsText(L"运行方式",L"Runtime"),web
            ?SettingsText(L"Web 轻应用 · 本地离线界面",L"Web app · Local offline interface")
            :SettingsText(L"原生轻应用 · 独立进程",L"Native app · Separate process")},
        {SettingsText(L"首页入口",L"Home entry"),localize(entry=="settings"?L"设置页型 · 点击进入设置":
            entry=="direct"?L"直接执行型 · 点击开始核心功能":L"窗口型 · 点击打开或唤起主窗口")}
    };
    if(release){
        if(manifest&&manifest->version!=release->version)
            rows.emplace_back(SettingsText(L"市场版本",L"Market version"),Wide(release->version));
        rows.emplace_back(SettingsText(L"下载大小",L"Download size"),MarketSize(release->bytes));
    }

    const int cardTop=y,labelX=left+inset,labelWidth=150,valueX=labelX+labelWidth+16,valueWidth=right-inset-valueX;
    y+=inset;
    int rowIndex=0;
    for(const auto& [key,value]:rows){
        const int labelHeight=SettingsTextHeight(key,labelWidth,type::detail);
        const int valueHeight=SettingsTextHeight(value,valueWidth,type::body);
        CopyAt(key,labelX,y,labelX+labelWidth,labelHeight,type::detail,palette.secondary,wrapped);
        AddDetailValue(rowIndex++,value,valueX,y,valueWidth,valueHeight);
        y+=std::max(labelHeight,valueHeight)+12;
    }
    y+=inset-12;
    Card(left,cardTop,right,y,palette.canvas);
    y+=gap;
    line(SettingsText(L"详细介绍",L"About this app"),type::sectionTitle,palette.ink);
    y+=gap;
    line(SettingsText(app.introduction,app.englishIntroduction),type::body,palette.ink);
    y+=gap;
    if(release){
        auto& permissions=context.english?release->englishPermissions:release->permissions;
        if(!permissions.empty()){
            line(SettingsText(L"权限与用途",L"Permissions"),type::sectionTitle,palette.ink);y+=12;
            for(auto& use:permissions){line(Wide(use),type::body,palette.ink);y+=8;}
            y+=12;
        }
        auto& notes=context.english&&!release->englishNotes.empty()?release->englishNotes:release->notes;
        if(!notes.empty()){
            line(SettingsText(L"更新说明",L"Release notes")+L" · "+Wide(release->version),type::sectionTitle,palette.ink);y+=12;
            line(Wide(notes),type::body,palette.ink);y+=gap;
        }
    }
    line(SettingsText(L"支持的操作",L"Available actions"),type::sectionTitle,palette.ink);
    y+=gap;
    const auto addAction=[&](std::string_view id,const std::wstring& title,bool requiresUI){
        line(DetailActionTitle(app.id,name,id,title)+L" · "+(requiresUI
            ?SettingsText(L"需要操作界面",L"Requires an interface")
            :SettingsText(L"无需操作界面",L"Runs without an interface")),type::body,palette.ink);
        y+=gap;
    };
    if(manifest){for(const auto& action:manifest->actions)addAction(action.id,Wide(action.title),action.requiresUI);}
    else{for(const auto& action:app.actions)addAction(action.id,action.title,action.requiresUI);}
    notice(SettingsText(
        L"轻应用可独立更新，更新会保留启停状态与个人数据。仅在使用相关功能时请求系统权限。",
        L"Light apps update independently and keep their enabled states and data. System permissions are requested as needed."));
    settingsHeight=y+24;
    AppendDetailPreview();
    ScrollSettings(scrollY);
}
