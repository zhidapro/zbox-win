// All row labels and columns are in logical pixels. The header stays outside the scroll pane.
int welcomeLeft{},welcomeWidth{},welcomeListTop{};
bool welcomeExpanded{},welcomeCompact{};
bool installedHeadings{};
struct InstalledColumns {
    int current,update,state,actions;
    explicit InstalledColumns(int w):current(w*246/976),update(w*397/976),state(w*622/976),actions(w*791/976){}
};
void ShowMarketMenu(int index,HWND button){
    if(!button||index<0||static_cast<size_t>(index)>=Catalog.size())return;
    RECT bounds{};GetWindowRect(button,&bounds);
    auto menu=CreatePopupMenu();
    if(!menu)return;
    AppendMenuW(menu,MF_STRING,1000+index,SettingsText(L"查看详情",L"Details").c_str());
    AppendMenuW(menu,MF_STRING|(MarketPending(Catalog[index].id)?MF_GRAYED:0),30100+index,
                SettingsText(L"卸载轻应用",L"Uninstall light app").c_str());
    const int picked=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTALIGN|TPM_TOPALIGN,
                                    bounds.right,bounds.bottom,0,mainWindow,nullptr);
    DestroyMenu(menu);
    if(picked)SendMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(picked,BN_CLICKED),0);
}

std::wstring MaximizeWindowLabel(){
    return IsZoomed(mainWindow)?SettingsText(L"还原",L"Restore"):SettingsText(L"最大化",L"Maximize");
}
void HeaderActions(int width){
    const int y=-(HeaderHeight()+32)/2;
    if(page!=Welcome){
        const int ids[]={200,201,206,202};
        const wchar_t* titles[]={L"首页",L"发现",L"统计",L"我的"};
        for(int i=0;i<4;++i)
            Add(ids[i],titles[i],NavStart(width)+i*(NavWidth()+NavGap(width)),y-5,NavWidth(),42);
        if(availableUpdate){
            auto label=HostUpdateActive()?SettingsText(L"查看更新进度",L"View update progress"):
                !updateInstaller.empty()?SettingsText(L"继续更新",L"Resume update"):
                SettingsText(L"升级到 ZBox ",L"Update to ZBox ")+Wide(availableUpdate->version);
            Add(404,label.c_str(),width-228,y,32,32);
        }
        Add(207,L"关于我们",width-192,y,32,32);
        Add(208,L"通用设置",width-156,y,32,32);
    }
    Add(MinimizeWindowButton,L"最小化",width-116,y,32,32);
    Add(MaximizeWindowButton,MaximizeWindowLabel().c_str(),width-80,y,32,32);
    Add(CloseWindowButton,L"关闭窗口",width-44,y,32,32);
}
void StartMarketPane(const std::wstring& title,int left,int top,int w,int height){
    paneWidth=w;
    paneHeight=std::max(1,height);
    settingsPane=CreateWindowExW(WS_EX_CONTROLPARENT,L"ZboxSettingsPane",title.c_str(),
        WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,Scale(mainWindow,left),Scale(mainWindow,HeaderHeight()+top),
        Scale(mainWindow,paneWidth)+GetSystemMetricsForDpi(SM_CXVSCROLL,GetDpiForWindow(mainWindow))+Scale(mainWindow,6),
        Scale(mainWindow,paneHeight),mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(settingsPane!=nullptr,"Light app scroll pane");
}
void FinishMarketPane(int height){
    settingsHeight=height;
    if(settingsHeight>paneHeight)settingsScrollBar=CreateHostScrollBar(settingsPane);
    ScrollSettings(scrollY);
}
void AddMarketAction(int index,int x,int y,int w,int h){
    Add(30000+index,MarketActionLabel(Catalog[index].id).c_str(),x,y,w,h,BS_OWNERDRAW,settingsPane);
    MarketButtonState(index);
}
int MarketNotice(int top,const std::wstring& text,bool refresh=false){
    if(text.empty())return top;
    int right=paneWidth-(refresh?175:16);
    const int h=std::max(48,SettingsTextHeight(text,right-16,type::body)+24);
    surfaces.push_back({{0,top,paneWidth,top+h},palette.soft,false,8});
    CopyAt(text,16,top+12,right,h-24,type::detail,palette.secondary,DT_WORDBREAK|DT_NOPREFIX);
    if(refresh){
        Add(30507,MarketRefreshing()?SettingsText(L"检查中…",L"Checking…").c_str():SettingsText(L"刷新目录",L"Refresh").c_str(),
            right+15,top+(h-32)/2,144,32,BS_OWNERDRAW,settingsPane);
        if(MarketRefreshing()||MarketActive())settingUnavailable.insert(30507);
    }
    return top+h+10;
}
std::wstring CategoryName(int category){
    static constexpr const wchar_t* titles[]={L"全部",L"办公效率",L"研发设计",L"内容创作",L"生活日常"};
    static constexpr const wchar_t* english[]={L"All",L"Productivity",L"Development",L"Content Creation",L"Everyday"};
    return SettingsText(titles[category],english[category]);
}
void BuildCategories(int id,int x,int y){
    for(int i=0;i<5;++i){
        int count=0;for(const auto& app:Catalog)if(!i||app.category==i)++count;
        auto label=CategoryName(i)+L"  "+std::to_wstring(count);
        int w=CatalogLabel(label,type::control).cx+27;
        Add(id+i,label.c_str(),x,y,w,35);x+=w+2;
    }
}
std::vector<int> MarketIndices(){
    std::vector<int> items;
    for(const auto& id:DiscoveryOrder){
        const int index=CatalogSlot(id);
        if(index>=0)items.push_back(index);
    }
    std::stable_sort(items.begin(),items.end(),[](int a,int b){
        auto x=MarketRelease(Catalog[a].id),y=MarketRelease(Catalog[b].id);
        return (x?x->order:INT_MAX)<(y?y->order:INT_MAX);
    });
    return items;
}
void BuildWelcome(int width,int height){
    welcomeExpanded=welcomeCategory>=0;
    welcomeCompact=welcomeExpanded||height<595;
    welcomeWidth=std::min(896,width-100);welcomeLeft=(width-welcomeWidth)/2;
    const int right=welcomeLeft+welcomeWidth;
    auto items=MarketIndices();
    bool hasRecommendations=false;
    for(int index:items)if(auto rel=MarketRelease(Catalog[index].id);rel&&(rel->recommended||rel->preselected))hasRecommendations=true;
    if(!welcomeExpanded&&hasRecommendations){
        std::erase_if(items,[](int index){auto r=MarketRelease(Catalog[index].id);return !r||(!r->recommended&&!r->preselected);});
        std::stable_partition(items.begin(),items.end(),[](int index){return MarketRelease(Catalog[index].id)->preselected;});
    }else if(welcomeCategory>0)
        std::erase_if(items,[](int index){return Catalog[index].category!=welcomeCategory;});
    const int heading=welcomeCompact?83:157;
    const auto label=welcomeExpanded?(hasRecommendations?SettingsText(L"返回推荐",L"Back to recommendations"):SettingsText(L"收起分类",L"Hide categories")):
        (hasRecommendations?(context.english?L"View all "+std::to_wstring(Catalog.size()):L"查看全部 "+std::to_wstring(Catalog.size())+L" 款"):SettingsText(L"按分类浏览",L"Browse by category"));
    Add(30600,label.c_str(),right-213,heading,213,32);
    if(welcomeExpanded)BuildCategories(30601,welcomeLeft,heading+39);
    welcomeListTop=heading+(welcomeExpanded?84:41);
    StartMarketPane(SettingsText(L"选择轻应用",L"Choose light apps"),welcomeLeft,welcomeListTop,welcomeWidth,height-welcomeListTop-86);
    int y=0;
    bool retry=false;
    for(const auto& id:welcomeSelection)if(MarketFailed(id)){
        y=MarketNotice(y,UsageName(id)+L" · "+MarketError(id));retry=true;
    }
    if(!retry||!marketCatalog.IsCurrent())y=MarketNotice(y,marketNotice,!marketCatalog.IsCurrent());
    const int gap=12,tile=(paneWidth-2*gap)/3;
    for(int i=0;i<static_cast<int>(items.size());++i){
        const int index=items[i];
        const auto& app=Catalog[index];
        const int id=30400+index;
        Add(id,app.name,i%3*(tile+gap),y+i/3*(80+gap),tile,80,BS_OWNERDRAW,settingsPane);
        if(AppInstalled(app.id)||MarketActive()||!MarketAvailable(app.id))settingUnavailable.insert(id);
    }
    FinishMarketPane(y+static_cast<int>((items.size()+2)/3)*(80+gap)-gap+1);
    int controlsY=height-56;
    if(MarketActive()){
        Add(30504,SettingsText(L"取消安装",L"Cancel installation").c_str(),right-156,controlsY,156,36);
    }else{
        const bool empty=welcomeSelection.empty();
        Add(empty?30503:30502,empty?SettingsText(L"恢复推荐",L"Restore defaults").c_str():SettingsText(L"清空选择",L"Clear selection").c_str(),welcomeLeft+238,controlsY,146,36);
        Add(30500,SettingsText(L"暂时跳过",L"Skip for now").c_str(),right-284,controlsY,114,36);
        Add(retry?30505:30501,retry?SettingsText(L"重试失败项",L"Retry failed").c_str():SettingsText(L"安装并使用",L"Install and start").c_str(),right-156,controlsY,156,36);
        if(empty)settingUnavailable.insert(30501);
    }
}

void BuildDiscover(int height){
    BuildCategories(260,PageInset,84);
    Add(30613,SettingsText(L"管理已安装的轻应用",L"Manage installed light apps").c_str(),contentRight-225,height-46,225,34);
    StartMarketPane(SettingsText(L"轻应用目录",L"Light app catalog"),PageInset,136,contentRight-PageInset,height-136-PageFooterHeight);
    int y=MarketNotice(0,marketNotice,!marketCatalog.IsCurrent());
    catalogMatches.clear();
    firstLocalMatch=0;
    for(int index:MarketIndices()){
        const auto& app=Catalog[index];
        if((marketFilter&&app.category!=marketFilter)||!MatchesCatalog(app))continue;
        catalogMatches.push_back(index);
    }
    const int gap=46,card=(paneWidth-gap)/2,actionWidth=context.english?109:92;
    const int itemHeight=88;
    int slot=0;
    surfaces.push_back({{0,y,paneWidth,y+1},palette.line,true});++y;
    auto place=[&](int index,const std::string& id,const std::wstring& name,bool imported){
        int x=slot%2*(card+gap),top=y+(slot/2)*itemHeight;
        int actionX=x+card-actionWidth-7;
        ++slot;
        const auto state=registeredApps.find(id);
        const bool enabled=state!=registeredApps.end()&&state->second.enabled;
        Add((imported?800:1000)+index,name.c_str(),x,top,card-actionWidth-18,itemHeight-1,BS_OWNERDRAW,settingsPane);
        if(imported)Add(33000+index,enabled?SettingsText(L"打开",L"Open").c_str():SettingsText(L"启用",L"Enable").c_str(),
                        actionX,top+20,actionWidth,29,BS_OWNERDRAW,settingsPane);
        else AddMarketAction(index,actionX,top+20,actionWidth,29);
        const auto* info=MarketRelease(id);
        const auto subtitle=info&&(!AppInstalled(id)||HasMarketUpdate(id))?MarketSize(info->bytes):
            enabled?SettingsText(L"已安装",L"Installed"):AppInstalled(id)?SettingsText(L"已停用",L"Disabled"):SettingsText(L"不可用",L"Unavailable");
        CopyAt(subtitle,actionX,top+51,actionX+actionWidth,20,type::caption,palette.secondary,LabelFlags|DT_CENTER);
        surfaces.push_back({{x,top+itemHeight-1,x+card,top+itemHeight},palette.line,true});
    };
    for(auto index:catalogMatches)place(static_cast<int>(index),Catalog[index].id,Catalog[index].name,false);
    if(!marketFilter)for(int i=0;i<static_cast<int>(importedApps.size());++i){
        const auto& app=importedApps[i];
        if(CatalogSlot(app.id)<0&&ContainsText(Wide(localApp::SearchTerms(app)),query)){
            if(!firstLocalMatch)firstLocalMatch=800+i;
            place(i,app.id,UsageName(app.id),true);
        }
    }
    marketResults=slot;
    if(!slot)CopyAt(SettingsText(L"没有找到相关轻应用。",L"No matching light apps."),0,y,paneWidth,60,type::detail,palette.secondary,LabelFlags|DT_CENTER);
    FinishMarketPane(y+((slot+1)/2)*itemHeight+1);
}
bool MatchesInstalled(const std::string& id){
    if(query.empty())return true;
    if(auto index=CatalogSlot(id);index>=0)
        return MatchesCatalog(Catalog[index])||ContainsText(L"官方\nOfficial",query)||ContainsText(MarketError(id),query);
    const auto index=ImportedSlot(id);
    if(index<0)return false;
    const auto& app=importedApps[index];
    if(ContainsText(Wide(localApp::SearchTerms(app)),query))return true;
    for(const auto& key:app.capabilities){
        if(ContainsText(Wide(key),query))return true;
        if(!localApp::Offline(app))continue;
        const auto description=DescribeLocalPermission(app,key);
        if(ContainsText(description.title,query)||ContainsText(description.reason,query)||
           ContainsText(Wide(localApp::Purpose(app,key,!context.english)),query))return true;
    }
    return false;
}
void BuildInstalled(int height){
    if(!HasPageSearch())query.clear();
    std::array<std::vector<std::string>,3> groups;
    for(const auto& id:AppOrder()){
        if(!AppInstalled(id))continue;
        groups[0].push_back(id);
        if(HasMarketUpdate(id))groups[1].push_back(id);
        if(!registeredApps.at(id).enabled)groups[2].push_back(id);
    }
    Add(30508,SettingsText(L"本地导入",L"Import").c_str(),contentRight-262,24,114,36);
    Add(205,SettingsText(L"发现更多",L"Discover more").c_str(),contentRight-136,24,136,36);
    const std::wstring titles[]={SettingsText(L"已安装",L"Installed"),SettingsText(L"可更新",L"Updates"),SettingsText(L"已停用",L"Disabled")};
    int x=PageInset;
    for(int i=0;i<3;++i){
        auto text=titles[i]+L"  "+std::to_wstring(groups[i].size());
        int w=CatalogLabel(text,type::control).cx+28;
        Add(30610+i,text.c_str(),x,84,w,35);x+=w+2;
    }
    bool updates=!groups[1].empty();
    Add(30507,MarketRefreshing()?SettingsText(L"检查中…",L"Checking…").c_str():SettingsText(L"检查更新",L"Check for updates").c_str(),
        contentRight-166-(updates?144:0),84,166,35);
    if(MarketRefreshing()||MarketActive())settingUnavailable.insert(30507);
    if(updates){
        Add(30506,SettingsText(L"全部更新",L"Update all").c_str(),contentRight-132,84,132,35);
        if(MarketActive())settingUnavailable.insert(30506);
    }
    Add(203,SettingsText(L"通用设置",L"General settings").c_str(),contentRight-254,height-46,140,34);
    Add(212,SettingsText(L"关于我们",L"About us").c_str(),contentRight-108,height-46,108,34);

    auto& list=groups[installedFilter];
    std::erase_if(list,[](const auto& id){return !MatchesInstalled(id);});
    std::vector<int> pending;
    for(int index:MarketIndices()){
        auto id=Catalog[index].id;
        if(!AppInstalled(id)&&(MarketPending(id)||MarketFailed(id)))pending.push_back(index);
    }
    installedHeadings=!list.empty()&&pending.empty()&&marketNotice.empty();
    const int top=installedHeadings?170:134;
    StartMarketPane(SettingsText(L"我的轻应用",L"My light apps"),PageInset,top,contentRight-PageInset,height-top-PageFooterHeight);
    int y=MarketNotice(0,marketNotice);
    for(int index:pending){
        const auto& app=Catalog[index];
        CopyAt(UsageName(app.id),12,y,212,48,type::rowTitle,palette.ink,LabelFlags);
        CopyAt(MarketError(app.id),218,y,paneWidth-154,48,type::caption,palette.secondary,LabelFlags);
        AddMarketAction(index,paneWidth-140,y+9,130,30);
        y+=48;
    }
    if(list.empty()){
        if(!query.empty()){
            CopyAt(SettingsText(L"没有找到相关轻应用。",L"No matching light apps."),0,y,paneWidth,60,type::detail,palette.secondary);
        }else if(!groups[0].empty()){
            CopyAt(installedFilter==1?SettingsText(L"暂无可用更新。",L"No updates available."):SettingsText(L"没有已停用的轻应用。",L"No disabled light apps."),
                   0,y,paneWidth,60,type::detail,palette.secondary);
        }else if(pending.empty()){
            y=std::max(y,paneHeight/2-77);
            CopyAt(SettingsText(L"还没有安装轻应用",L"No light apps installed"),0,y,paneWidth,36,type::windowTitle,palette.ink,LabelFlags|DT_CENTER);
            CopyAt(SettingsText(L"安装后可以在这里管理版本、启停和设置。",L"Install light apps to manage them here."),0,y+41,paneWidth,24,type::subtitle,palette.secondary,LabelFlags|DT_CENTER);
            Add(30509,SettingsText(L"前往发现",L"Explore light apps").c_str(),(paneWidth-170)/2,y+86,170,36,BS_OWNERDRAW,settingsPane);
            y+=140;
        }
    }
    const InstalledColumns col(paneWidth);
    if(!list.empty()&&!installedHeadings){
        surfaces.push_back({{0,y,paneWidth,y+36},palette.canvas,false,7});
        CopyAt(SettingsText(L"轻应用",L"Light app"),16,y,col.current,36,type::tableHeader,palette.secondary);
        CopyAt(SettingsText(L"当前版本",L"Current version"),col.current,y,col.update,36,type::tableHeader,palette.secondary);
        CopyAt(SettingsText(L"版本更新",L"Updates"),col.update,y,col.state,36,type::tableHeader,palette.secondary);
        CopyAt(SettingsText(L"启用状态",L"Status"),col.state,y,col.actions,36,type::tableHeader,palette.secondary);
        CopyAt(SettingsText(L"操作",L"Actions"),col.actions,y,paneWidth,36,type::tableHeader,palette.secondary,LabelFlags|DT_CENTER);
        y+=36;
    }
    for(const auto& id:list){
        const auto& state=registeredApps.at(id);
        const int index=CatalogSlot(id),local=ImportedSlot(id);
        if(index<0&&local<0)continue;
        const int settings=index>=0?30300+index:800+local;
        const int toggle=index>=0?30200+index:32000+local;
        const int nameButton=index>=0?30700+index:34000+local;
        const int more=index>=0?30800+index:31000+local;
        const int row=51;
        Add(nameButton,UsageName(id).c_str(),8,y+2,col.current-17,row-5,BS_OWNERDRAW,settingsPane);
        CopyAt(Wide(state.version),col.current,y,col.update-8,row,type::detail,palette.secondary,LabelFlags);
        const auto* release=MarketRelease(id);
        const bool downloading=MarketPending(id);
        if(index>=0&&(HasMarketUpdate(id)||downloading)){
            int w=downloading?110:76;
            if(release)CopyAt(Wide(release->version),col.update,y,col.state-19-w,row,type::detail,palette.secondary,LabelFlags);
            AddMarketAction(index,col.state-16-w,y+11,w,28);
        }else if(index<0&&localApp::Offline(importedApps[local])){
            Add(36000+local,SettingsText(L"本地更新",L"Local update").c_str(),col.update,y+10,116,31,BS_OWNERDRAW,settingsPane);
        }else CopyAt(release&&MarketAvailable(id)?SettingsText(L"已是最新",L"Up to date"):L"—",col.update,y,col.state-6,row,type::detail,palette.secondary,LabelFlags);
        toggleValues[toggle]=state.enabled;
        Add(toggle,(SettingsText(L"启用",L"Enable ")+UsageName(id)).c_str(),col.state,y+13,39,24,BS_OWNERDRAW,settingsPane);
        CopyAt(state.enabled?SettingsText(L"已启用",L"Enabled"):SettingsText(L"已停用",L"Disabled"),col.state+48,y,col.actions,row,type::detail,palette.secondary,LabelFlags);
        Add(settings,SettingsText(L"设置",L"Settings").c_str(),paneWidth-137,y+10,80,31,BS_OWNERDRAW,settingsPane);
        Add(more,index>=0||LocalManifest(id)?SettingsText(L"更多操作",L"More actions").c_str():SettingsText(L"卸载",L"Uninstall").c_str(),paneWidth-45,y+10,33,31,BS_OWNERDRAW,settingsPane);
        if(downloading)settingUnavailable.insert(toggle);
        y+=row;
        if(MarketFailed(id)){
            auto error=MarketError(id);
            int h=SettingsTextHeight(error,paneWidth-30,type::caption);
            CopyAt(error,15,y,paneWidth-15,h,type::caption,palette.secondary,DT_WORDBREAK);y+=h+9;
        }
        surfaces.push_back({{0,y-1,paneWidth,y},palette.line,true});
    }
    FinishMarketPane(y+1);
}
