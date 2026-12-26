        else if(id=="official.timestamp"||id=="official.network-assistant"||id==toolSettings::Computer||id==toolSettings::News||id==toolSettings::Prompts){
            using namespace toolSettings;
            auto values=ReadLightAppSettings(dataRoot,id);
            auto open=(context.english?L"Open ":L"打开")+name;
            row(open.c_str(),open.c_str(),L"打开或唤起同一个轻应用窗口。",L"Open or focus the same light app window.",
                160,action(351,L"打开",L"Open",enabled));
            choices.clear();
            if(id=="official.timestamp"){
                auto zones=websettings::TimeZones(context.english);
                auto zone=values["timeZone"];
                if(std::none_of(zones.begin(),zones.end(),[&](auto& item){return item.first==zone;}))zone="local";
                auto identifier=Wide(zone);
                if(zone=="local"){
                    try{identifier=Wide(std::string(std::chrono::current_zone()->name()));}
                    catch(const std::runtime_error&){identifier=SettingsText(L"系统时区",L"system time zone");}
                }
                row(L"默认时区",L"Default time zone",(L"下次打开窗口时使用 "+identifier).c_str(),(L"New windows use "+identifier).c_str(),
                    160,[&](int x,int top){Selector(Zone,x,top,std::move(zones),zone);});
                row(L"默认单位",L"Default unit",L"下次打开窗口时生效。粘贴 10 位或 13 位时间戳时自动识别单位。",
                    L"Applies to new windows. Pasted 10- and 13-digit timestamps are detected automatically.",
                    160,[&](int x,int top){
                        Selector(Unit,x,top,{{"s",SettingsText(L"秒 (s)",L"Seconds")},{"ms",SettingsText(L"毫秒 (ms)",L"Milliseconds")}},values["unit"]);
                    });
            }else if(id==Computer){
                row(L"默认隐藏敏感信息",L"Hide sensitive information by default",
                    L"新开窗口时隐藏计算机名、主机名、卷名和网络地址。",
                    L"Hide computer and host names, volume names and network addresses in new windows.",
                    40,toggle(HideSensitive,values["hideSensitive"]=="true",L"默认隐藏敏感信息",L"Hide sensitive information by default"));
                row(L"隐私说明",L"Privacy",
                    L"仅在打开窗口和刷新时读取本机配置，关闭后清除。配置摘要始终省略计算机名、主机名、序列号、卷名和网络地址。",
                    L"Details are read locally on open and refresh, then discarded on close. Summaries always omit computer and host names, serial numbers, volume names and network addresses.");
            }else if(id=="official.network-assistant"){
                row(L"打开时自动检测网络概览",L"Check network overview on open",
                    L"新开窗口时读取本机 IP、查询公网 IPv4 并测试连通性。网站分流始终手动启动。",
                    L"Read the local IP, check public IPv4 and test connectivity in new windows. Split routing checks always start manually.",
                    40,toggle(AutoCheck,values["autoCheck"]=="true",L"打开时自动检测网络概览",L"Check network overview on open"));
                row(L"默认隐藏 IP",L"Hide IP addresses by default",L"新开窗口时遮挡 IP 地址，复制报告时也会隐藏。",
                    L"Mask IP addresses in new windows and copied reports.",
                    40,toggle(HideIP,values["hideIP"]=="true",L"默认隐藏 IP",L"Hide IP addresses by default"));
                row(L"请求超时",L"Request timeout",L"超过设定时间后，可单独重试失败的项目。",L"You can retry individual checks that time out.",
                    160,[&](int x,int top){
                        websettings::Options seconds;
                        for(auto value:{"3","5","10","15"})seconds.emplace_back(value,Wide(value)+SettingsText(L" 秒",L" seconds"));
                        auto timeout=values["timeout"];
                        if(std::none_of(seconds.begin(),seconds.end(),[&](auto& item){return item.first==timeout;}))timeout="5";
                        Selector(Timeout,x,top,std::move(seconds),timeout);
                    });
                row(L"隐私说明",L"Privacy",L"检测时会访问第三方服务，查询归属地时会将公网 IP 发给 IP.SB。关闭窗口后清除本次检测结果。",
                    L"Checks contact third-party services. Location lookups send the public IP to IP.SB. Closing the window clears the results.");
            }else if(id==Prompts){
                row(L"启动时显示",L"Show on launch",L"下次打开时显示全部提示词或我的星标。",L"Show all prompts or only starred ones in new windows.",
                    160,[&](int x,int top){
                        Selector(Start,x,top,{{"all",SettingsText(L"全部提示词",L"All prompts")},{"star",SettingsText(L"我的星标",L"Starred")}},values["start"]);
                    });
            }else{
                const auto order=websettings::FeedOrder(values["feedOrder"]);
                grid={};
                int count=0;
                for(int index:order){
                    const auto& feed=websettings::Feeds[index];
                    if(ContainsText(std::wstring(feed.zh)+L" "+feed.en+L" "+feed.domain,query))grid.visible.push_back(index);
                    if(websettings::FeedEnabled(index,values))++count;
                }
                const auto note=SettingsText(
                    L"打开窗口、刷新或新增渠道时获取榜单。GitHub 显示今日热门仓库和新增星标数。知乎和快手优先使用官方榜单，失败时尝试 soso.re。微博热搜不可用时依次尝试 soso.re、solarhell.github.io 和 60s.viki.moe。小红书日榜来自 xtikapi.com。X 热议帖取自 SoPilot 收录的近 24 小时中英文帖子，按回复数排序。",
                    L"Feeds load on open, refresh or when enabled. GitHub shows daily stars. Zhihu and Kuaishou fall back to soso.re. Weibo may use soso.re, solarhell.github.io or 60s.viki.moe. Xiaohongshu uses xtikapi.com. X ranks English and Chinese posts from SoPilot over the last 24 hours by reply count.");
                if(grid.visible.empty()&&ContainsText(groupSearch+L" 热点渠道 恢复默认排序 打开热点新闻 News sources Reset order Open Trending News "+note,query))
                    grid.visible=order;
                if(!grid.visible.empty()){
                    subSearch=query;
                    auto title=SettingsText(L"热点渠道　已开启 ",L"News sources    ")+std::to_wstring(count)+L" / "+std::to_wstring(Count);
                    row(title.c_str(),title.c_str(),L"拖动左侧手柄，或用方向键调整顺序。总览和完整榜单同步更新。",
                        L"Drag or use the arrow keys to reorder sources. Changes apply to both views.",
                        160,action(ResetOrder,L"恢复默认排序",L"Reset order",grid.visible.size()==order.size()&&order!=websettings::FeedOrder()));
                    subSearch.clear();
                    grid.top=y;grid.width=right;grid.columns=right>=490?2:1;
                    for(int i=0;i<static_cast<int>(grid.visible.size());++i){
                        int index=grid.visible[i],column=i%grid.columns,x=right*column/grid.columns;
                        int top=y+(i/grid.columns)*grid.row,end=right*(column+1)/grid.columns;
                        if(column==0)surfaces.push_back({{8,top,right-8,top+1},palette.line,true});
                        else surfaces.push_back({{x,top+3,x+1,top+grid.row-3},palette.line,true});
                        const auto& feed=websettings::Feeds[index];
                        auto label=SettingsText(L"调整位置 · ",L"Reorder · ")+SettingsText(feed.zh,feed.en);
                        auto handle=Add(FeedHandle+index,label.c_str(),x+5,top+5,end-x-65,48,BS_OWNERDRAW,settingsPane);
                        SetWindowSubclass(handle,HandleProc,4,i);
                        toggle(FeedToggle+index,websettings::FeedEnabled(index,values),feed.zh,feed.en)(end-52,top+13);
                    }
                    y+=grid.row*((static_cast<int>(grid.visible.size())+grid.columns-1)/grid.columns);
                    closePanel();
                    int h=SettingsTextHeight(note,right,type::detail);
                    CopyAt(note,0,y,right,h,type::detail,palette.secondary,DT_WORDBREAK);
                    y+=h+22;
                }
            }
        }
