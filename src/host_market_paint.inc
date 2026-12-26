std::wstring AppCaption(const std::string& id,bool welcome){
    struct Caption{const char* id;const wchar_t *zh,*en;};
    static constexpr Caption shortTitles[]={
        {"official.screenshot",L"区域截图与标注",L"Capture and annotate"},
        {"official.recording",L"录制画面和声音",L"Record video and audio"},
        {"official.clipboard",L"查找剪贴板历史",L"Find copied items"},
        {"official.translator",L"多渠道对照翻译",L"Compare translations"},
        {"official.pin",L"将图片悬浮在桌面",L"Keep images on top"},
        {"official.colorpicker",L"提取屏幕颜色",L"Pick screen colors"},
        {"official.json",L"格式化与校验 JSON",L"Format and validate"},
        {"official.image-workbench",L"压缩、裁剪与拼图",L"Crop and combine"},
        {"official.daily-reminder",L"定时提醒与打卡",L"Track daily habits"},
    };
    static constexpr Caption captions[]={
        {"official.prompt-library",L"分组管理提示词，填入变量后复制成稿",L"Group prompts, fill in variables and copy."},
        {"official.network-assistant",L"查看本机 IP，测试网站连通性",L"View your IP address and test websites."},
        {"official.computer-info",L"查看电脑配置，复制本机 IP 或配置摘要",L"Check PC specs and copy your local IP."},
        {"official.wechat-editor",L"用 Markdown 写作，预览公众号排版",L"Write in Markdown and preview for WeChat."},
        {"official.switch",L"用独立快捷键启动或切换常用应用",L"Launch or switch apps with shortcuts."},
        {"official.screenshot",L"截取区域、窗口或全屏，支持标注",L"Capture and annotate a region, window or screen."},
        {"official.recording",L"录制指定区域的画面和声音",L"Record a screen region with audio."},
        {"official.translator",L"对照多个翻译渠道的译文",L"Compare translations from multiple sources."},
        {"official.hot-news",L"浏览和搜索各平台的热门话题",L"Explore trending topics across platforms."},
        {"official.image-workbench",L"批量压缩、裁剪和转换图片",L"Compress, crop and convert images in batches."},
        {"official.clipboard",L"查找并粘贴复制过的文字、图片或文件",L"Find and paste copied text, images or files."},
        {"official.colorpicker",L"拾取屏幕颜色，复制 HEX、RGB 或 HSL 色值",L"Pick a color and copy HEX, RGB or HSL."},
        {"official.capture-pin",L"截取屏幕区域，生成悬浮贴图",L"Capture a region and pin it to the desktop."},
        {"official.pin",L"将剪贴板或本地图片置顶显示",L"Keep a copied or saved image on top."},
        {"official.diff",L"并排查看两份文本，标出行内差异",L"Compare texts side by side and highlight changes."},
        {"official.layout",L"分屏排列窗口，支持跨显示器移动",L"Tile windows or move them between displays."},
        {"official.reply",L"分组管理常用短语，快速复制或填入",L"Organize and paste frequently used phrases."},
        {"official.json",L"格式化、压缩与校验 JSON，保留数字精度",L"Format, compact and validate JSON."},
        {"official.sql",L"格式化或压缩 SQL，定位语法错误",L"Format, compact and check SQL syntax."},
        {"official.timestamp",L"批量转换 Unix 时间戳与日期",L"Convert between Unix timestamps and dates."},
        {"official.calendar",L"查看农历、节气和节假日安排",L"Check lunar dates, holidays and days off."},
        {"official.daily-reminder",L"定时提醒，记录与回顾每日打卡",L"Set reminders and track daily habits."},
        {"official.input-source",L"按应用自动切换输入法",L"Switch input sources automatically by app."},
        {"official.recorder",L"录制麦克风与系统声音，支持暂停续录",L"Record microphone and system audio."},

    };
    if(welcome)for(auto& item:shortTitles)if(item.id==id)return SettingsText(item.zh,item.en);
    for(auto& item:captions)if(item.id==id)return SettingsText(item.zh,item.en);
    if(int slot=CatalogSlot(id);slot>=0)return CatalogSummary(Catalog[slot]);
    if(int slot=ImportedSlot(id);slot>=0)return Wide(localApp::Summary(importedApps[slot],context.english));
    return {};
}
void CatalogIcon(HDC dc,const std::string& id,bool hover,RECT rect){
    if(CatalogSlot(id)>=0){
        ui::ImageFile(dc,ExeDirectory()/L"generated"/L"CatalogIcons"/L"classic"/(Wide(id)+(hover?L"-hover.png":L".png")),rect);
        return;
    }
    int index=ImportedSlot(id);
    if(index>=0&&importedApps[index].icon){
        try{
            ui::ImageFile(dc,dataRoot/L"plugins"/Wide(id)/L"current"/ui::ManifestIcon(importedApps[index],context,hover),rect);
            return;
        }catch(const std::exception&){/* A broken optional icon must not hide the app's controls. */}
    }
    ui::Icon(dc,L"box",rect,false,false,palette.secondary);
}
void BrandIcon(HDC dc,int x,int y,int size){
    ui::ImageFile(dc,ExeDirectory()/L"generated"/L"Brand"/L"classic.png",R(x,y,x+size,y+size));
}

void PaintWelcome(HDC dc,int width,int height){
    const int left=welcomeLeft,right=left+welcomeWidth;
    const int start=welcomeCompact?left+60:left;
    UINT align=LabelFlags|(welcomeCompact?DT_LEFT:DT_CENTER);
    BrandIcon(dc,welcomeCompact?left:width/2-29,welcomeCompact?23:17,welcomeCompact?46:58);
    int y=welcomeCompact?15:80;
    T(dc,SettingsText(L"欢迎使用 ZBox",L"Welcome to ZBox"),{start,y,right,y+36},welcomeCompact?type::pageTitle:type::display,palette.ink,align);
    T(dc,SettingsText(L"选择你常用的轻应用，之后也可以随时在「发现」中添加。",L"Choose your favorite light apps. You can always add more in Discover."),
      {start,y+38,right,y+62},type::subtitle,palette.secondary,align);
    y=welcomeCompact?83:157;
    const bool all=welcomeExpanded||std::none_of(marketCatalog.releases.begin(),marketCatalog.releases.end(),
        [](const auto& entry){return entry.second.recommended||entry.second.preselected;});
    T(dc,all?SettingsText(L"全部轻应用",L"All light apps"):SettingsText(L"推荐轻应用",L"Recommended light apps"),{left,y,right-220,y+32},type::sectionTitle,palette.ink);
    Rule(dc,0,height-76,width);
    if(MarketActive()){
        const int percent=std::min(100u,MarketProgress());
        auto text=SettingsText(L"正在安装轻应用",L"Installing light apps")+L" · "+std::to_wstring(percent)+L"%";
        T(dc,text,{left,height-56,left+240,height-20},type::control,palette.ink);
        const int x=left+242,end=right-180;
        Box(dc,{x,height-41,end,height-35},palette.line,palette.line,3);
        if(percent>0)Box(dc,{x,height-41,x+(end-x)*percent/100,height-35},palette.accent,palette.accent,3);
        return;
    }
    uint64_t bytes=0;
    for(const auto& id:welcomeSelection)if(auto item=MarketRelease(id))bytes+=item->bytes;
    auto count=std::to_wstring(welcomeSelection.size());
    T(dc,context.english?count+L" selected":L"已选 "+count+L" 款",{left,height-56,left+94,height-20},type::control,palette.ink);
    T(dc,SettingsText(L"预计下载 ",L"Download ")+(bytes?MarketSize(bytes):L"0 KB"),{left+96,height-56,left+237,height-20},type::caption,palette.secondary);
}

COLORREF MutedText(){return ui::IsDark(context)?RGB(154,168,187):RGB(104,117,138);}
void DrawShortcut(HDC dc,const std::wstring& label,RECT area,bool configured,bool unavailable,bool centered=false){
    const auto style=centered&&!unavailable?type::badge:configured&&!centered?type::detail:type::caption;
    LOGFONTW face{};GetObjectW(font,sizeof(face),&face);
    face.lfHeight=-Scale(mainWindow,style.size);face.lfWeight=style.weight;
    face.lfStrikeOut=unavailable;
    const auto keyFont=CreateFontIndirectW(&face);
    auto old=SelectObject(dc,keyFont);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,unavailable||!configured||centered?MutedText():palette.secondary);
    auto rect=R(area.left,area.top,area.right,area.bottom);
    DrawTextW(dc,label.c_str(),-1,&rect,LabelFlags|DT_NOPREFIX|(centered?DT_CENTER:DT_LEFT));
    SelectObject(dc,old);DeleteObject(keyFont);
}

void PaintMarketPage(HDC dc,int height){
    const int l=PageInset,r=contentRight,footer=height-PageFooterHeight;
    const bool home=page==Home,discover=page==Discover;
    auto title=home?SettingsText(L"轻应用",L"Light apps"):discover?SettingsText(L"发现",L"Discover"):SettingsText(L"我的轻应用",L"My light apps");
    T(dc,title,{l,24,page==My&&HasPageSearch()?SearchRight()-SearchWidth()-12:r-410,60},type::pageTitle,palette.ink,LabelFlags);
    Rule(dc,l,footer,r);
    if(home){
        int countX=l+CatalogLabel(title,type::pageTitle).cx+8;
        T(dc,std::to_wstring(homeResults),{countX,28,countX+90,60},type::subtitle,MutedText());
        if(homeResults&&!query.empty())
            T(dc,SettingsText(L"已安装",L"Installed")+L" · "+std::to_wstring(homeResults),{l,HomeHeadingTop,r,HomeTop()},type::tableHeader,palette.secondary);
        for(auto& [row,name]:homeGroups){
            const int y=HomeRowY(row);
            if(y>=HomeTop()&&y+HomeSuggestionHeight<=footer){
                T(dc,name,{l,y,r,y+HomeSuggestionHeight},type::tableHeader,palette.secondary);
                Rule(dc,l,y+HomeSuggestionHeight-1,r);
            }
        }
        if(homeGroups.empty()&&!homeResults){
            const int center=(l+r)/2,y=(footer+HomeHeadingTop)/2;
            if(query.empty()){
                const bool empty=installedIDs.empty();
                const auto head=empty?SettingsText(L"添加你的第一款轻应用",L"Add your first light app"):SettingsText(L"轻应用已停用",L"Light apps disabled");
                const auto hint=empty?SettingsText(L"在「发现」中选择需要的工具，或直接搜索名称安装。",L"Browse Discover or search by name to install a light app."):SettingsText(L"可以在「我的」中重新启用轻应用。",L"Enable your light apps in My.");
                for(int i=-1;i<=1;++i){
                    const int x=center+64*i,top=y-(i==0?115:102);
                    Box(dc,{x-28,top,x+28,top+56},palette.canvas,palette.line,13);
                    CatalogIcon(dc,i==-1?"official.json":i==0?"official.screenshot":"official.pin",false,R(x-20,top+8,x+20,top+48));
                }
                T(dc,head,{l,y-40,r,y-4},type::windowTitle,palette.ink,LabelFlags|DT_CENTER);
                T(dc,hint,{l,y+3,r,y+28},type::subtitle,palette.secondary,LabelFlags|DT_CENTER);
            }else T(dc,SettingsText(L"没有找到相关轻应用，请尝试其他关键词。",L"No matching tools. Try another keyword."),{l,HomeHeadingTop,r,HomeHeadingTop+HomeHeadingHeight},type::detail,palette.secondary);
        }
        if(homeResults>1){
            Glyph(dc,L"grid",l+6,footer+22,16);
            T(dc,SettingsText(L"拖动可调整顺序",L"Drag to reorder"),{l+31,footer,l+231,height},type::detail,MutedText());
        }
        auto shortcut=ShortcutTitle("host");
        if(!shortcut.empty()){
            auto wake=SettingsText(L"唤醒 ZBox",L"Open ZBox");
            const bool unavailable=ShortcutUnavailable("host");
            int tagW=CatalogLabel(shortcut,unavailable?type::caption:type::badge).cx+24;
            const int x=r-5-tagW;
            Glyph(dc,L"keyboard",x-108,footer+22,16);
            T(dc,wake,{x-85,footer,x-6,height},type::detail,MutedText());
            if(!unavailable)Box(dc,{x,footer+17,r-5,footer+42},palette.canvas,palette.line,5);
            DrawShortcut(dc,shortcut,{x,footer,r-5,height},true,unavailable,true);
        }
    }else{
        Glyph(dc,L"info",l+5,footer+21,16);
        auto hint=discover?SettingsText(L"点击轻应用名称查看详情",L"Click a light app’s name for details"):SettingsText(L"停用后保留轻应用的设置和数据",L"Disabling a light app keeps its settings and data");
        T(dc,hint,{l+28,footer,r-275,height},type::detail,palette.secondary,LabelFlags);
        if(page==My&&installedHeadings){
            InstalledColumns col(r-l);
            Box(dc,{l,134,r,170},palette.canvas,palette.canvas,7);
            T(dc,SettingsText(L"轻应用",L"Light app"),{l+16,134,l+col.current,170},type::tableHeader,palette.secondary);
            T(dc,SettingsText(L"当前版本",L"Current version"),{l+col.current,134,l+col.update,170},type::tableHeader,palette.secondary);
            T(dc,SettingsText(L"版本更新",L"Updates"),{l+col.update,134,l+col.state,170},type::tableHeader,palette.secondary);
            T(dc,SettingsText(L"启用状态",L"Status"),{l+col.state,134,l+col.actions,170},type::tableHeader,palette.secondary);
            T(dc,SettingsText(L"操作",L"Actions"),{l+col.actions,134,r,170},type::tableHeader,palette.secondary,LabelFlags|DT_CENTER);
        }
    }
}

void DrawHomeCard(HDC dc,const std::string& id,const std::wstring& label,RECT bounds,int w,int h,
                  bool hover,bool down,bool keyboardFocus){
    const auto pressed=ui::IsDark(context)?RGB(50,74,109):RGB(221,233,255);
    ui::Box(dc,bounds,down?pressed:hover?palette.soft:palette.surface,
            keyboardFocus?palette.accent:palette.line,Scale(mainWindow,8));

    // Use the narrowest column for all four icons, even when widths differ by one pixel.
    const int width=(contentRight-PageInset+HomeColumnGap)/HomeColumns-HomeColumnGap;
    const bool compact=context.english&&width<238;
    const int padding=compact?8:12,gap=compact?7:10,trailing=compact?7:8;
    const int nameWidth=compact?154:140;
    const int icon=std::clamp(width-padding-gap-trailing-nameWidth,24,46);
    const int left=padding+icon+gap,right=w-trailing,mid=h/2;
    CatalogIcon(dc,id,hover,R(padding,mid-icon/2,padding+icon,mid-icon/2+icon));
    const bool local=localApp::Imported(id);
    const int nameY=preferences.showHomeShortcuts||local?mid-11:mid;
    T(dc,label,{left,nameY-12,right,nameY+12},type::headline,palette.ink,LabelFlags);
    int shortcutLeft=left;
    if(local){
        auto origin=SettingsText(L"本地",L"Local");
        if(preferences.showHomeShortcuts)origin+=L" · ";
        shortcutLeft+=CatalogLabel(origin,type::caption).cx+2;
        T(dc,origin,{left,mid+3,shortcutLeft,mid+23},type::caption,CatalogColors().link);
    }
    if(preferences.showHomeShortcuts){
        const auto key=HomeShortcut(id);
        DrawShortcut(dc,key.label,{shortcutLeft,mid+3,right,mid+23},key.configured,key.unavailable);
    }
}

bool DrawMarketControl(const DRAWITEMSTRUCT& item,const std::wstring& label,int w,int h,bool hover,bool down){
    const int id=static_cast<int>(item.CtlID);
    const auto dc=item.hDC;
    const bool enabled=IsWindowEnabled(item.hwndItem)!=FALSE;
    const bool action=id>=30000&&id<30000+static_cast<int>(Catalog.size());
    const bool welcome=id>=30400&&id<30400+static_cast<int>(Catalog.size());
    const bool local=id>=33000&&id<34000;
    const bool details=id>=1000&&id<1000+static_cast<int>(Catalog.size());
    const bool importedDetails=page==Discover&&id>=800&&id<900;
    const bool title=(id>=30700&&id<30800)||(id>=34000&&id<35000);
    auto textColor=enabled?palette.ink:palette.secondary;
    auto link=CatalogColors().link;
    auto primaryInk=ui::PrimaryInk(context);
    if(welcome){
        const auto& app=Catalog[id-30400];
        const bool installed=AppInstalled(app.id),checked=installed||welcomeSelection.contains(app.id);
        auto fill=checked||hover?palette.soft:palette.surface;
        Box(dc,{1,1,w-1,h-1},fill,checked||hover||down?palette.accent:palette.line,11);
        CatalogIcon(dc,app.id,hover,R(15,(h-42)/2,57,(h+42)/2));
        T(dc,label,{67,h/2-21,w-44,h/2},type::headline,palette.ink,LabelFlags);
        auto caption=installed?SettingsText(L"已安装",L"Installed"):!MarketAvailable(app.id)?MarketError(app.id):AppCaption(app.id,true);
        T(dc,caption,{67,h/2+1,w-44,h/2+21},welcomeExpanded?type::caption:type::detail,palette.secondary,LabelFlags);
        Box(dc,{w-34,h/2-9,w-16,h/2+9},checked?palette.accent:fill,checked?palette.accent:palette.secondary,9);
        if(checked)ui::Icon(dc,L"check",R(w-32,h/2-7,w-18,h/2+7),false,true,primaryInk);
    }else if(details||importedDetails||title){
        const std::string app=details?Catalog[id-1000].id:importedDetails?importedApps[id-800].id:
                              id<30800?Catalog[id-30700].id:importedApps[id-34000].id;
        const int size=title||page==Home?32:44;
        if(hover||down)Box(dc,{0,0,w,h},palette.soft,palette.soft,7);
        CatalogIcon(dc,app,hover,R(7,(h-size)/2,7+size,(h+size)/2));
        if(title){
            int end=w-8;
            if(localApp::Imported(app)){
                const auto badge=SettingsText(L"本地",L"Local");
                const int x=end-static_cast<int>(CatalogLabel(badge,type::badge).cx)-18;
                Box(dc,{x,h/2-11,end,h/2+11},palette.soft,palette.soft,5);
                T(dc,badge,{x,0,end,h},type::badge,link,LabelFlags|DT_CENTER);
                end=x-6;
            }
            T(dc,label,{50,0,end,h},type::rowTitle,palette.ink,LabelFlags);
            return true;
        }
        const int left=7+size+13;
        const auto subtitle=MarketFailed(app)||(!AppInstalled(app)&&!MarketAvailable(app))?MarketError(app):AppCaption(app);
        const auto category=details?CategoryName(Catalog[id-1000].category):SettingsText(L"本地导入",L"Imported");
        int divider=left+CatalogLabel(label,type::headline).cx+16;
        const int top=page==Home?3:14;
        const bool showCategory=page!=Home&&divider+CatalogLabel(category,type::caption).cx+22<=w;
        T(dc,label,{left,top,showCategory?divider-5:w-4,top+23},type::headline,palette.ink,LabelFlags);
        if(showCategory){
            Fill(dc,R(divider,top+5,divider+1,top+18),palette.line);
            T(dc,category,{divider+12,top,w-4,top+23},type::caption,palette.secondary,LabelFlags);
        }
        T(dc,subtitle,{left,top+25,w-4,h-4},page==Home?type::caption:type::detail,palette.secondary,
          page==Home?LabelFlags:DT_WORDBREAK|DT_END_ELLIPSIS);
    }else if((id>=30800&&id<30900)||(id>=31000&&id<32000)){
        if(hover||down)Box(dc,{0,0,w,h},palette.soft,palette.soft,6);
        const bool more=id<30900||(static_cast<size_t>(id-31000)<importedApps.size()&&localApp::Offline(importedApps[id-31000]));
        Glyph(dc,more?L"more":L"trash",(w-18)/2,(h-18)/2,18);
    }else if((id>=260&&id<=264)||(id>=30601&&id<=30605)||(id>=30610&&id<=30612)){
        const bool chosen=id<300?marketFilter==id-260:id<30610?welcomeCategory==id-30601:installedFilter==id-30610;
        auto fill=chosen?palette.soft:hover?palette.line:palette.canvas;
        Box(dc,{0,0,w,h},fill,fill,7);
        T(dc,label,{5,0,w-5,h},type::control,chosen?link:palette.secondary,LabelFlags|DT_CENTER);
    }else if(action||local||(id>=30100&&id<30200)||(id>=30300&&id<30400)||(id>=30500&&id<=30509)||id==30600||id==30613||
             id==205||id==203||id==212||(page==My&&id>=800&&id<900)){
        const bool emptyLink=id==30613&&page==Home;
        const bool primary=enabled&&((action&&!AppInstalled(Catalog[id-30000].id)&&!MarketPending(Catalog[id-30000].id))||
                           id==205||id==30501||id==30505||id==30509||emptyLink);
        const bool plain=(id==30613&&!emptyLink)||id==203||id==212||id==30600||id==30502||id==30503||id==30500;
        const bool update=action&&(HasMarketUpdate(Catalog[id-30000].id)||MarketPending(Catalog[id-30000].id));
        const auto fill=primary?(down?CatalogColors().pressed:palette.accent):hover||update?palette.soft:plain?palette.surface:palette.canvas;
        const auto ink=primary?primaryInk:!enabled?palette.secondary:id>=30100&&id<30200?RGB(213,68,68):
                       id==30502||id==30503||id==30600||update?link:plain?palette.secondary:textColor;
        Box(dc,{0,0,w,h},fill,fill,7);
        const wchar_t* glyph=id==205?L"plus":id==30508?L"folder":id==30507?L"refresh":id==30501||id==30505||id==30506?L"download":
                             id==203?L"settings":id==212?L"info":id==30613&&!emptyLink?L"user":nullptr;
        int left=4;UINT align=DT_CENTER;
        if(glyph){
            int x=std::max(5,(w-22-static_cast<int>(CatalogLabel(label,type::control).cx))/2);
            ui::Icon(dc,glyph,R(x,(h-16)/2,x+16,(h+16)/2),false,false,ink);
            left=x+22;align=DT_LEFT;
        }
        T(dc,label,{left,0,w-4,h},type::control,ink,LabelFlags|align);
    }else return false;
    return true;
}
