// Previews are built from the held snapshot, never from a path reopened after review.
Image LocalPreviewIcon(std::vector<uint8_t> bytes){
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> convert;
    UINT w{},h{};
    if(bytes.empty()||FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateStream(&stream))||FAILED(stream->InitializeFromMemory(bytes.data(),static_cast<DWORD>(bytes.size())))||
       FAILED(factory->CreateDecoder(GUID_ContainerFormatPng,nullptr,&decoder))||
       FAILED(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnLoad))||FAILED(decoder->GetFrame(0,&frame))||
       FAILED(frame->GetSize(&w,&h))||!w||!h||w>2048||h>2048||FAILED(factory->CreateFormatConverter(&convert))||
       FAILED(convert->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return {};
    Image icon(w,h);
    if(FAILED(convert->CopyPixels(nullptr,w*4,static_cast<UINT>(icon.pixels.size()),icon.pixels.data())))return {};
    return icon;
}
void PaintLocalIcon(HDC dc){
    if(scrollY>62)return;
    auto rect=R(3,4,57,58);
    if(page==LocalDetails){
        if(LocalManifest(localDetailID))CatalogIcon(dc,localDetailID,false,rect);
        return;
    }
    if(!localReview||!localReview->package||!localReview->error.empty())return;
    const auto& icon=localReview->icon;
    if(!icon.width){Glyph(dc,L"box",3,4,54,true);return;}
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(icon.width),-static_cast<LONG>(icon.height),1,32,BI_RGB,0,0,0,0,0};
    void* pixels{};
    auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    if(!bitmap)return;
    memcpy(pixels,icon.pixels.data(),icon.pixels.size());
    auto source=CreateCompatibleDC(dc);auto old=SelectObject(source,bitmap);
    AlphaBlend(dc,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,source,0,0,icon.width,icon.height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
    SelectObject(source,old);DeleteDC(source);DeleteObject(bitmap);
}
std::wstring LocalPageTitle(){
    if(!localReview||!localReview->package||!localReview->error.empty())return SettingsText(L"检查轻应用包",L"Check light app");
    if(localReview->repair)return SettingsText(L"修复轻应用",L"Repair light app");
    if(localReview->reinstall)return SettingsText(L"重装轻应用",L"Reinstall light app");
    if(localReview->rollback)return SettingsText(L"恢复上一版本",L"Restore previous version");
    return AppInstalled(localReview->package->Manifest().id)?SettingsText(L"更新轻应用",L"Update light app"):SettingsText(L"导入轻应用",L"Import light app");
}
void PaintLocalPage(HDC dc,int height){
    const auto left=PageInset,right=contentRight,bottom=height-67;
    Rule(dc,left,bottom,right);
    if(page==LocalPreview&&localReview){
        T(dc,LocalPageTitle(),{left+36,22,right-180,60},type::pageTitle,palette.ink,LabelFlags);
        Glyph(dc,L"file",left,bottom+25,16);
        const auto& review=*localReview;
        auto file=review.rollback?SettingsText(L"已保留的上一版本",L"Saved previous version"):review.paths.front().filename().wstring();
        if(review.total>1)file=std::to_wstring(review.total-review.paths.size()+1)+L" / "+std::to_wstring(review.total)+L"   "+file;
        T(dc,file,{left+27,bottom,right-385,height},type::detail,palette.secondary,LabelFlags);
    }else if(page==LocalDetails){
        Glyph(dc,L"info",left,bottom+25,16);
        T(dc,SettingsText(L"本地包需手动更新。",L"Update local packages manually."),{left+27,bottom,right-290,height},type::detail,palette.secondary,LabelFlags);
    }
}
bool DrawLocalControl(const DRAWITEMSTRUCT& item,const std::wstring& label,int w,int h,bool hover,bool down){
    const int id=static_cast<int>(item.CtlID);
    if(id<localApp::Back||id>localApp::Export)return false;
    const bool link=id==localApp::Back||id==localApp::Permissions||id==localApp::Uninstall||
        (id==localApp::Choose&&localReview&&localReview->error.empty());
    const bool enabled=IsWindowEnabled(item.hwndItem);
    const bool primary=enabled&&(id==localApp::Open||id==localApp::Continue||(id==localApp::Choose&&!link));
    auto ink=!enabled?palette.secondary:primary?ui::PrimaryInk(context):link?CatalogColors().link:palette.ink;
    auto fill=primary?(down?CatalogColors().pressed:palette.accent):hover?palette.soft:palette.surface;
    const auto dc=item.hDC;
    if(!link||hover)Box(dc,{0,0,w,h},fill,primary||link?fill:palette.line,7);
    const auto icon=id==localApp::Back?L"back":id==localApp::Permissions?L"shield":id==localApp::Settings?L"settings":
        id==localApp::Choose||id==localApp::Update?L"folder":id==localApp::Open?L"play":
        id==localApp::Continue?L"download":id==localApp::Restore?L"undo":nullptr;
    int x=0;
    if(icon){
        x=id==localApp::Back?0:std::max(4,(w-24-static_cast<int>(CatalogLabel(label,type::control).cx))/2);
        ui::Icon(dc,icon,R(x,(h-16)/2,x+16,(h+16)/2),false,primary,ink);
        x+=24;
    }
    T(dc,label,{x,0,w,h},type::control,ink,LabelFlags|(icon?DT_LEFT:DT_CENTER));
    return true;
}
void BuildLocalPage(int height){
    const bool preview=page==LocalPreview;
    const auto* review=preview?localReview.get():nullptr;
    const auto* app=preview?(review&&review->package?&review->package->Manifest():nullptr):LocalManifest(localDetailID);
    const auto right=contentRight,footer=height-51;
    const auto t=SettingsText;
    const auto back=detailOrigin==Discover?t(L"返回发现",L"Back to Discover"):detailOrigin==Home?t(L"返回首页",L"Back to Home"):t(L"返回我的",L"Back to My apps");
    Add(localApp::Back,preview?L"":back.c_str(),PageInset,23,preview?30:164,32);
    StartMarketPane(preview?LocalPageTitle():t(L"轻应用详情",L"Light app details"),PageInset,76,right-PageInset,height-143);
    const int w=paneWidth;
    if(preview&&review){
        const bool failed=!review->error.empty();
        if(!failed&&(!app||!localApp::Offline(*app))){
            CopyAt(t(L"正在检查轻应用包…",L"Checking light app package…"),
                   0,paneHeight/2-16,w,32,type::headline,palette.secondary,LabelFlags|DT_CENTER);
            FinishMarketPane(paneHeight);
            return;
        }
        const auto next=failed?t(L"重新选择",L"Choose again"):review->repair?t(L"继续修复",L"Repair"):review->rollback?t(L"继续恢复",L"Restore"):
            review->reinstall?t(L"继续重装",L"Reinstall"):app&&AppInstalled(app->id)?t(L"继续更新",L"Continue update"):t(L"继续导入",L"Continue import");
        if(!failed&&!review->rollback)Add(localApp::Choose,t(L"重新选择",L"Choose again").c_str(),right-144,24,144,34);
        if(!failed||!review->rollback)Add(failed?localApp::Choose:localApp::Continue,next.c_str(),right-158,footer,158,36);
        const auto cancel=review->paths.size()>1?t(L"跳过此包",L"Skip this file"):failed?t(L"返回",L"Back"):t(L"取消",L"Cancel");
        Add(localApp::Skip,cancel.c_str(),right-(failed&&review->rollback?118:288),footer,118,36);
    }
    if(!app||(preview&&!review->error.empty())){
        int y=std::max(12,paneHeight/2-100);
        settingsGlyphs.push_back({L"warn",w/2-20,y,40});
        CopyAt(preview?t(L"未能导入轻应用",L"Could not import light app"):t(L"轻应用已卸载",L"Light app uninstalled"),
               0,y+53,w,35,type::windowTitle,palette.ink,LabelFlags|DT_CENTER);
        auto message=review?review->error:t(L"设置与个人数据已保留。",L"Settings and data were kept.");
        const int h=SettingsTextHeight(message,w-120,type::detail);
        CopyAt(message,60,y+102,w-60,h,type::detail,palette.secondary,DT_WORDBREAK|DT_CENTER);
        FinishMarketPane(y+130+h);
        return;
    }
    const auto& m=*app;
    const auto* old=preview?LocalManifest(m.id):nullptr;
    const bool updating=preview&&!review->repair&&AppInstalled(m.id);
    const bool enabled=AppInstalled(m.id)&&registeredApps.at(m.id).enabled;
    const auto name=Wide(localApp::Name(m,context.english));
    int y=0;
    const int end=updating?w-318:preview?w:w-248;
    const auto version=Wide(m.version);
    const int badgeW=context.english?87:62;
    const int versionW=updating?0:std::min(110,static_cast<int>(CatalogLabel(version,type::badge).cx)+16);
    const auto titleEnd=std::min(end-badgeW-versionW-24,86+static_cast<int>(CatalogLabel(name,type::windowTitle).cx));
    CopyAt(name,76,0,titleEnd,34,type::windowTitle,palette.ink,LabelFlags);
    auto badge=[&](const std::wstring& label,int x,int width,bool blue){
        surfaces.push_back({{x,y+3,x+width,y+31},blue?palette.soft:palette.canvas,false,5});
        CopyAt(label,x+3,y+3,x+width-3,28,type::badge,blue?CatalogColors().link:palette.secondary,LabelFlags|DT_CENTER);
    };
    if(!updating)badge(version,titleEnd+4,versionW,false);
    badge(t(L"本地导入",L"Local import"),titleEnd+versionW+11,badgeW,true);
    const auto summary=Wide(localApp::Summary(m,context.english));
    const int summaryH=SettingsTextHeight(summary,end-76,type::detail);
    CopyAt(summary,76,39,end,summaryH,type::detail,palette.secondary,DT_WORDBREAK);
    if(updating){
        CopyAt(t(L"当前版本",L"Current version"),end+18,4,end+143,22,type::caption,palette.secondary);
        CopyAt(Wide(registeredApps.at(m.id).version),end+18,26,end+138,29,type::sectionTitle,palette.ink,LabelFlags);
        CopyAt(L"→",end+142,13,end+173,36,type::subtitle,palette.ink);
        CopyAt(review->rollback?t(L"恢复至",L"Restore to"):t(L"更新到",L"Update to"),end+182,4,w,22,type::caption,palette.secondary);
        CopyAt(version,end+182,26,w,29,type::sectionTitle,CatalogColors().link,LabelFlags);
    }else if(!preview){
        Add(localApp::Settings,t(L"设置",L"Settings").c_str(),w-218,9,106,36,BS_OWNERDRAW,settingsPane);
        Add(localApp::Open,t(L"打开",L"Open").c_str(),w-96,9,96,36,BS_OWNERDRAW,settingsPane);
        if(!enabled)settingUnavailable.insert(localApp::Open);
        Add(localApp::Uninstall,t(L"卸载轻应用",L"Uninstall light app").c_str(),right-262,footer,152,36);
        Add(localApp::Toggle,enabled?t(L"停用",L"Disable").c_str():t(L"启用",L"Enable").c_str(),right-98,footer,98,36);
    }
    y=std::max(76,56+summaryH);
    auto heading=[&](const std::wstring& text){
        CopyAt(text,0,y,w-180,28,type::sectionTitle,palette.ink);y+=42;
    };
    auto banner=[&](const std::wstring& text,bool warning){
        const bool dark=ui::IsDark(context);
        auto fg=warning?(dark?RGB(255,199,121):RGB(153,70,0)):(dark?RGB(130,226,173):RGB(18,112,74));
        auto bg=warning?(dark?RGB(67,49,32):RGB(255,246,230)):(dark?RGB(27,61,52):RGB(233,246,239));
        const int h=std::max(43,SettingsTextHeight(text,w-60,type::body)+18);
        surfaces.push_back({{0,y,w,y+h},bg,false,8});
        settingsGlyphs.push_back({warning?L"warn":L"check",14,y+(h-16)/2,16});
        CopyAt(text,40,y+9,w-16,h-18,type::body,fg,DT_WORDBREAK);
        y+=h+14;
    };
    auto row=[&](const wchar_t* icon,const std::wstring& title,const std::wstring& info,const std::wstring& scope=L"",
                 int action=0,const std::wstring& label=L""){
        int endX=w-(action?190:scope.empty()?20:185);
        const int descriptionH=SettingsTextHeight(info,endX-67,type::detail);
        const int scopeH=action||scope.empty()?0:SettingsTextHeight(scope,162,type::caption);
        const int h=std::max({65,descriptionH+44,scopeH+22});
        Card(0,y,w,y+h);
        surfaces.push_back({{19,y+h/2-17,54,y+h/2+18},palette.soft,false,8});
        settingsGlyphs.push_back({icon,28,y+h/2-8,16});
        CopyAt(title,67,y+10,endX,22,type::rowTitle,palette.ink,LabelFlags);
        CopyAt(info,67,y+36,endX,descriptionH,type::detail,palette.secondary,DT_WORDBREAK);
        if(action)Add(action,label.c_str(),w-172,y+(h-32)/2,153,32,BS_OWNERDRAW,settingsPane);
        else if(!scope.empty())CopyAt(scope,w-181,y+(h-scopeH)/2,w-19,scopeH,type::caption,palette.secondary,DT_WORDBREAK|DT_RIGHT);
        y+=h+6;
    };
    if(!preview&&!localReceipt.empty())banner(localReceipt,false);
    if(preview&&review->repair)
        banner(t(L"轻应用文件缺失或损坏。将使用同版本原包修复，保留本机数据、启停状态和已有授权。",L"Some files are missing or damaged. Repair with the original archive to keep your data, enabled status and existing permissions."),true);
    else if(preview&&review->reinstall)
        banner(t(L"本机保留了同一 ID 的轻应用数据。重装后可沿用这些数据和设置，请先核对来源。",L"Reinstalling allows access to retained data and settings for this ID. Verify the source first."),true);
    if(updating){
        if(!review->rollback)banner(t(L"无法确认此文件是否来自原作者。更新前请核对文件来源。",L"The original publisher cannot be verified. Check the source before updating."),true);
        if(old&&old->publisher!=m.publisher)
            banner(t(L"开发者名称已更改 · ",L"Publisher name changed · ")+Wide(old->publisher)+L" → "+Wide(m.publisher),true);
        heading(t(L"权限变化",L"Permission changes"));
        const PluginManifest empty;
        const auto& original=old?*old:empty;
        const auto changes=localApp::Compare(original,m);
        const auto folders=localApp::CompareFolders(original,m);
        auto diff=[&](const std::wstring& category,const std::vector<std::string>& list,
                      const std::vector<std::string>& directories,const PluginManifest& manifest){
            std::wstring permissions;
            for(auto& key:list){
                if(!permissions.empty())permissions+=L" · ";
                permissions+=DescribeLocalPermission(manifest,key).title;
            }
            for(const auto& dir:directories){
                if(!permissions.empty())permissions+=L" · ";
                permissions+=t(L"数据目录 ",L"Data folder ")+Wide(dir);
            }
            if(permissions.empty())permissions=t(L"无",L"None");
            const auto h=std::max(42,SettingsTextHeight(permissions,w-155,type::body)+14);
            Card(0,y,w,y+h);
            CopyAt(category,18,y,120,h,type::detail,palette.secondary);
            CopyAt(permissions,130,y+8,w-20,h-12,type::body,palette.ink,DT_WORDBREAK);
            y+=h;
        };
        diff(t(L"新增",L"Added"),changes.added,folders.added,m);
        diff(t(L"保留",L"Kept"),changes.kept,folders.kept,m);
        diff(t(L"移除",L"Removed"),changes.removed,folders.removed,original);
        y+=16;
        heading(t(L"保留的内容",L"What stays"));
        auto info=enabled?t(L"保留启用状态。",L"The app will stay enabled. "):t(L"保留停用状态。",L"The app will stay disabled. ");
        info+=t(L"新增权限默认关闭。",L"New permissions start off. ");
        if(!folders.added.empty()||!folders.removed.empty())
            info+=t(L"数据目录已变更，需重新授权读写。",L"Data folders changed. Allow access again in Settings. ");
        if(localApp::Contains(m.capabilities,"file.export"))
            info+=t(L"文件导出需重新授权。",L"File export requires your permission again.");
        row(L"undo",t(L"草稿、设置与快捷键",L"Drafts, settings and shortcuts"),info);
        y+=8;
    }
    // Allow long IDs and publisher names to wrap, so untrusted labels never hide the warning.
    const int mid=w/2,field=context.english?108:104;
    const auto publisher=Wide(m.publisher);
    const auto warning=t(L"身份未验证",L"Unverified");
    const int warningW=static_cast<int>(CatalogLabel(warning,type::badge).cx)+32;
    const int textH=std::max({24,SettingsTextHeight(Wide(m.id),mid-field-16,type::control),SettingsTextHeight(publisher,mid-field-warningW-30,type::control)});
    surfaces.push_back({{0,y,w,y+textH+60},palette.canvas,false,9});
    CopyAt(t(L"轻应用 ID",L"App ID"),18,y+13,field,24,type::detail,palette.secondary);
    CopyAt(Wide(m.id),field,y+16,mid-16,textH,type::control,palette.ink,DT_WORDBREAK);
    CopyAt(t(L"开发者",L"Publisher"),mid+18,y+13,mid+field,24,type::detail,palette.secondary);
    CopyAt(publisher,mid+field,y+16,w-warningW-24,textH,type::control,palette.ink,DT_WORDBREAK);
    settingsGlyphs.push_back({L"warn",w-warningW-14,y+18,14});
    CopyAt(warning,w-warningW+5,y+13,w-12,24,type::badge,ui::IsDark(context)?RGB(245,196,112):RGB(151,74,16));
    CopyAt(t(L"运行方式",L"Runtime"),18,y+textH+19,field,24,type::detail,palette.secondary);
    CopyAt(t(L"Web 轻应用 · 独立窗口",L"Web light app · Window"),field,y+textH+19,mid,24,type::control,palette.ink);
    CopyAt(t(L"支持平台",L"Platforms"),mid+18,y+textH+19,mid+field,24,type::detail,palette.secondary);
    CopyAt(localApp::Contains(m.platforms,"macos")?L"Windows x64, macOS":L"Windows x64",mid+field,y+textH+19,w-12,24,type::control,palette.ink);
    y+=76+textH;
    if(!preview){
        const auto& state=registeredApps.at(m.id);
        heading(t(L"版本管理",L"Versions"));
        row(L"refresh",t(L"从本地更新",L"Local update"),t(L"选择同一轻应用的新版 .zbox 文件。",L"Select a newer .zbox file for this app."),{},localApp::Update,t(L"选择更新包",L"Choose update"));
        if(state.previousVersion.empty())row(L"undo",t(L"恢复上一版本",L"Restore previous version"),
            t(L"成功打开后，下次更新会保留此版本。",L"Open this version successfully to keep it at the next update."),t(L"暂无备份",L"No backup"));
        else row(L"undo",t(L"恢复上一版本",L"Restore previous version"),t(L"可恢复至 ",L"Restore to ")+Wide(state.previousVersion),{},localApp::Restore,t(L"恢复上一版本",L"Restore version"));
        y+=10;
        Add(localApp::Permissions,t(L"管理权限",L"Permissions").c_str(),w-156,y,156,28,BS_OWNERDRAW,settingsPane);
        heading(t(L"权限与数据",L"Permissions and data"));
        row(L"lock",t(L"仅在本机运行",L"Offline only"),t(L"无法联网、读取剪贴板或在后台运行。卸载后保留本地数据。",L"No network, clipboard reads or background runs. Local data is kept on uninstall."),
            std::to_wstring(state.grants.size())+t(L" 项已允许",L" allowed"));
    }else{
        CopyAt(t(L"仅在本机运行",L"Offline only"),w-174,y,w,28,type::badge,CatalogColors().link,LabelFlags|DT_RIGHT);
        heading(t(L"权限与用途",L"Permissions and purposes"));
    }
    const auto grants=preview&&review->repair?review->repairGrants:
        preview?PluginInstaller::OfflineGrants(m,updating?&registeredApps.at(m.id):nullptr):
        registeredApps.at(m.id).grants;
    for(const auto& key:m.capabilities){
        auto item=DescribeLocalPermission(m,key);
        const bool allowed=localApp::Contains(grants,key);
        if(allowed)item.scope=t(L"允许 · ",L"Allowed · ")+item.scope;
        else if(updating)item.scope+=review->rollback?t(L" · 恢复后关闭",L" · Off after restore"):t(L" · 更新后关闭",L" · Off after update");
        else item.scope+=preview&&!review->repair?t(L" · 默认关闭",L" · Off by default"):t(L" · 已关闭",L" · Off");
        row(item.icon,item.title,item.reason,item.scope);
    }
    if(preview){
        if(m.capabilities.empty())row(L"shield",t(L"无需额外权限",L"No permissions requested"),L"");
        settingsGlyphs.push_back({L"lock",0,y+12,14});
        CopyAt(t(L"无法联网、读取剪贴板或在后台运行。导入后可在设置中管理权限。",L"No network, clipboard reads or background runs. Manage permissions in settings after import."),
               24,y+5,w,28,type::caption,palette.secondary);
        y+=45;
    }else if(!m.actions.empty()){
        y+=12;
        heading(t(L"支持的操作",L"Available actions"));
        for(const auto& action:m.actions){
            const auto label=Wide(localApp::ActionTitle(m,action,context.english));
            row(L"play",label,Wide(action.id),action.requiresUI?t(L"需要操作界面",L"Requires a window"):t(L"无需操作界面",L"No window required"));
        }
    }
    FinishMarketPane(y+12);
}
