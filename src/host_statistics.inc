HWND statisticsPane{},statisticsScrollBar{};
int usageRange=0,statisticsScroll=0,statisticsHeight=0,statisticsHover=-1;
std::string usageFilter;
std::vector<std::string> statisticsIDs,statisticsPickerIDs;
usage::Records statisticsRecords;
std::vector<usage::Bucket> statisticsBuckets;
std::map<std::string,usage::LegacyTotals> statisticsDetailTotals;
void CatalogIcon(HDC,const std::string&,bool,RECT);
std::wstring ST(const wchar_t* zh,const wchar_t* en){return context.english?en:zh;}
const wchar_t* RangeTitle(int range){static const wchar_t* zh[]={L"今天",L"过去7天",L"过去30天",L"过去90天",L"过去1年",L"所有时间"};static const wchar_t* en[]={L"Today",L"Last 7 days",L"Last 30 days",L"Last 90 days",L"Last year",L"All time"};return context.english?en[range]:zh[range];}
std::wstring UsageName(const std::string& id){auto found=std::find_if(Catalog.begin(),Catalog.end(),[&](const auto& item){return id==item.id;});if(found!=Catalog.end())return ui::Localize(found->name,context.english);auto imported=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& app){return app.id==id;});return imported==importedApps.end()?Wide(id):Wide(imported->name);}
std::wstring UsageDuration(uint64_t value){auto seconds=value/1000,hours=seconds/3600,minutes=seconds%3600/60;if(hours)return std::to_wstring(hours)+ST(L"小时 ",L"h ")+std::to_wstring(minutes)+ST(L"分",L"m");if(minutes)return std::to_wstring(minutes)+ST(L"分 ",L"m ")+std::to_wstring(seconds%60)+ST(L"秒",L"s");return std::to_wstring(seconds)+ST(L"秒",L"s");}
std::wstring UsageDate(usage::Millis at,const wchar_t* format=L"%Y-%m-%d %H:%M"){if(!at)return L"—";auto seconds=static_cast<time_t>(at/1000);std::tm local{};localtime_s(&local,&seconds);wchar_t text[80]{};wcsftime(text,80,format,&local);return text;}
usage::Millis LastUsage(const std::string& id){return historyReady?usageHistory.LastUsed(id):0;}
struct StatisticsSummary {
    uint64_t count=0,duration=0,legacyCount=0,legacyTime=0;
    usage::Millis last=0;
    bool Empty() const{return !count&&!duration;}
    bool HasLegacy() const{return legacyCount||legacyTime;}
} statisticsSummary;
constexpr int StatisticsDetailTop=426,StatisticsNoticeHeight=34,StatisticsTableTop=48,StatisticsTableHeader=76,StatisticsRowHeight=49;
constexpr int StatisticsFooterTop=18,StatisticsFooterText=72,StatisticsBottom=18,StatisticsLegacyHeight=48;
void ScrollStatistics(int value,bool reveal=false){
    RECT rect{};
    GetClientRect(statisticsPane,&rect);
    const int height=MulDiv(rect.bottom,96,GetDpiForWindow(mainWindow));
    const int previous=statisticsScroll;
    statisticsHeight=StatisticsDetailTop+StatisticsNoticeHeight*(statisticsSummary.Empty()+!historyError.empty())+
        StatisticsTableTop+StatisticsTableHeader+static_cast<int>(statisticsIDs.size())*StatisticsRowHeight+
        StatisticsFooterTop+StatisticsFooterText+StatisticsBottom+(statisticsSummary.HasLegacy()?StatisticsLegacyHeight:0);
    statisticsScroll=std::clamp(value,0,std::max(0,statisticsHeight-height));
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS,0,statisticsHeight-1,static_cast<UINT>(height),statisticsScroll};
    SetScrollInfo(statisticsScrollBar,SB_CTL,&info,FALSE);
    if(reveal&&previous!=statisticsScroll)ui::RevealScrollBar(statisticsScrollBar);
    RedrawWindow(statisticsPane,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void RefreshStatistics(bool force=false){
    if(page!=Statistics||(!force&&(!IsWindowVisible(mainWindow)||IsIconic(mainWindow))))return;
    const auto now=usage::Now();
    if(!usageFilter.empty()&&std::find(installedIDs.begin(),installedIDs.end(),usageFilter)==installedIDs.end())usageFilter.clear();
    static std::optional<std::tuple<uint64_t,usage::Millis,int,std::string,std::vector<std::string>>> cached;
    const auto time=historyReady&&usageHistory.HasActiveWindows()?now:now/60000*60000;
    auto key=std::tuple{historyReady?usageHistory.Revision():0,time,usageRange,usageFilter,installedIDs};
    if(cached&&*cached==key)return;
    bool readFailed=false;
    try{statisticsRecords=historyReady?usageHistory.Snapshot(now,usage::HistoryRangeStart(usageRange,now)):usage::Records{};}
    catch(const std::exception&){
        statisticsRecords.clear();
        readFailed=true;
        historyError=ST(L"读取统计失败，将自动重试。",L"Could not read statistics; retrying automatically.");
    }
    std::erase_if(statisticsRecords,[](const auto& item){return std::find(installedIDs.begin(),installedIDs.end(),item.first)==installedIDs.end();});
    statisticsIDs=installedIDs;std::sort(statisticsIDs.begin(),statisticsIDs.end(),[](const auto& a,const auto& b){auto left=LastUsage(a),right=LastUsage(b);return left==right?a<b:left>right;});
    statisticsBuckets=usage::HistorySeries(statisticsRecords,usageFilter,usageRange,now);
    statisticsDetailTotals.clear();
    for(const auto& [id,record]:statisticsRecords){
        auto& total=statisticsDetailTotals[id];
        if(usageRange==5)total=record.legacy;
        for(const auto& bucket:usage::HistorySeries(statisticsRecords,id,usageRange,now)){
            total.opens+=bucket.opens;
            total.windowMilliseconds+=bucket.duration;
        }
    }
    statisticsSummary={};
    auto& totals=statisticsSummary;
    for(const auto& bucket:statisticsBuckets){totals.count+=bucket.opens;totals.duration+=bucket.duration;}
    for(const auto& [id,record]:statisticsRecords)if(usageFilter.empty()||id==usageFilter){
        totals.legacyCount+=record.legacy.opens;
        totals.legacyTime+=record.legacy.windowMilliseconds;
        totals.last=std::max(totals.last,LastUsage(id));
    }
    if(usageRange==5){totals.count+=totals.legacyCount;totals.duration+=totals.legacyTime;}
    if(readFailed)cached.reset();else cached=std::move(key);
    if(statisticsPane)ScrollStatistics(statisticsScroll);
}
void UsageChart(HDC dc,RECT card,bool duration){
    Box(dc,card,palette.surface,palette.line,12);T(dc,duration?ST(L"使用时长 · 分钟",L"Time open · minutes"):ST(L"使用次数 · 次",L"Uses"),{card.left+18,card.top+14,card.right-18,card.top+42},15,palette.ink,true);
    RECT plot{card.left+46,card.top+66,card.right-18,card.bottom-38};double maximum=1;for(const auto& b:statisticsBuckets)maximum=std::max(maximum,(duration?b.duration/60000.0:static_cast<double>(b.opens))*1.15);
    auto line=[&](int x,int y,int end,int bottom,COLORREF color,int width=1){auto pen=CreatePen(PS_SOLID,Scale(mainWindow,width),color);auto old=SelectObject(dc,pen);MoveToEx(dc,Scale(mainWindow,x),Scale(mainWindow,y),nullptr);LineTo(dc,Scale(mainWindow,end),Scale(mainWindow,bottom));SelectObject(dc,old);DeleteObject(pen);};
    for(int i=0;i<4;++i){int y=plot.bottom-(plot.bottom-plot.top)*i/3;line(plot.left,y,plot.right,y,palette.line);wchar_t value[32]{};if(duration)swprintf_s(value,L"%.1f",maximum*i/3);else swprintf_s(value,L"%.0f",ceil(maximum/3)*i);T(dc,value,{card.left+5,y-9,plot.left-7,y+10},10,palette.secondary,false,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);}
    if(!duration)maximum=ceil(maximum/3)*3;
    std::vector<POINT> points;auto start=statisticsBuckets.front().start,end=statisticsBuckets.back().end;
    for(const auto& b:statisticsBuckets){double value=duration?b.duration/60000.0:static_cast<double>(b.opens);points.push_back({Scale(mainWindow,plot.left+static_cast<int>((plot.right-plot.left)*static_cast<double>(b.start-start)/(end-start))),Scale(mainWindow,plot.bottom-static_cast<int>((plot.bottom-plot.top)*value/maximum))});}
    if(!points.empty()){auto area=points;area.insert(area.begin(),{points.front().x,Scale(mainWindow,plot.bottom)});area.push_back({points.back().x,Scale(mainWindow,plot.bottom)});auto brush=CreateSolidBrush(palette.soft);auto oldB=SelectObject(dc,brush),oldP=SelectObject(dc,GetStockObject(NULL_PEN));int saved=SaveDC(dc);BeginPath(dc);Polygon(dc,area.data(),static_cast<int>(area.size()));EndPath(dc);SelectClipPath(dc,RGN_AND);TRIVERTEX vertices[2]={{Scale(mainWindow,plot.left),Scale(mainWindow,plot.top),static_cast<COLOR16>(GetRValue(palette.soft)<<8),static_cast<COLOR16>(GetGValue(palette.soft)<<8),static_cast<COLOR16>(GetBValue(palette.soft)<<8),0},{Scale(mainWindow,plot.right),Scale(mainWindow,plot.bottom),static_cast<COLOR16>(GetRValue(palette.surface)<<8),static_cast<COLOR16>(GetGValue(palette.surface)<<8),static_cast<COLOR16>(GetBValue(palette.surface)<<8),0}};GRADIENT_RECT gradient{0,1};GradientFill(dc,vertices,2,&gradient,1,GRADIENT_FILL_RECT_V);RestoreDC(dc,saved);SelectObject(dc,oldB);SelectObject(dc,oldP);DeleteObject(brush);auto pen=CreatePen(PS_SOLID,Scale(mainWindow,2),palette.accent);oldP=SelectObject(dc,pen);Polyline(dc,points.data(),static_cast<int>(points.size()));brush=CreateSolidBrush(palette.accent);oldB=SelectObject(dc,brush);for(auto p:points){int r=Scale(mainWindow,statisticsBuckets.size()>40?1:2);Ellipse(dc,p.x-r,p.y-r,p.x+r+1,p.y+r+1);}SelectObject(dc,oldB);SelectObject(dc,oldP);DeleteObject(brush);DeleteObject(pen);}
    auto stride=std::max<size_t>(1,statisticsBuckets.size()/4);for(size_t i=0;i<statisticsBuckets.size();i+=stride){int x=MulDiv(points[i].x,96,GetDpiForWindow(mainWindow));auto label=UsageDate(statisticsBuckets[i].start,usageRange==0?L"%H:%M":statisticsBuckets[i].end-statisticsBuckets[i].start>2LL*86400000?L"%Y-%m":L"%m-%d");T(dc,label,{x-25,plot.bottom+9,x+32,plot.bottom+28},10,palette.secondary);}
    if(statisticsHover>=0&&statisticsHover<static_cast<int>(points.size())){auto& b=statisticsBuckets[statisticsHover];int x=MulDiv(points[statisticsHover].x,96,GetDpiForWindow(mainWindow));line(x,plot.top,x,plot.bottom,palette.secondary);int left=std::clamp<LONG>(x-80,card.left+8,card.right-188);Box(dc,{left,plot.top-3,left+180,plot.top+52},palette.surface,palette.line,6);T(dc,UsageDate(b.start),{left+8,plot.top,left+174,plot.top+24},11,palette.ink);wchar_t value[60]{};if(duration)swprintf_s(value,context.english?L"%.2f min":L"%.2f 分钟",b.duration/60000.0);else swprintf_s(value,context.english?L"%llu uses":L"%llu 次",b.opens);T(dc,value,{left+8,plot.top+24,left+174,plot.top+48},11,palette.ink);}
}
void PaintStatistics(HDC dc,int width){
    int gap=16,third=(width-2*gap)/3;
    const auto [count,duration,legacyCount,legacyTime,last]=statisticsSummary;
    for(int i=0;i<3;++i){int x=i*(third+gap),right=i==2?width:x+third;Box(dc,{x,0,right,126},palette.surface,palette.line,12);T(dc,i==0?ST(L"使用次数",L"Uses"):i==1?ST(L"使用时长",L"Time open"):ST(L"最后使用",L"Last used"),{x+18,14,right-18,38},13,palette.secondary);T(dc,i==0?std::to_wstring(count):i==1?UsageDuration(duration):UsageDate(last,L"%m-%d %H:%M"),{x+18,42,right-12,82},i==2?21:27,i==0&&context.skin==ui::Skin::ClearSky?palette.accent:i==1&&context.skin==ui::Skin::ClearSky?RGB(39,157,152):palette.ink,true);T(dc,i==2?ST(L"全部历史记录",L"Across all time"):RangeTitle(usageRange),{x+18,88,right-18,112},12,palette.secondary);}
    int half=(width-gap)/2;UsageChart(dc,{0,142,half,412},false);UsageChart(dc,{half+gap,142,width,412},true);
    int y=StatisticsDetailTop;if(statisticsSummary.Empty()){T(dc,ST(L"此时间段暂无使用记录。",L"No activity in this period."),{0,y,width,y+28},12,palette.secondary);y+=StatisticsNoticeHeight;}
    if(!historyError.empty()){T(dc,historyError,{0,y,width,y+28},12,palette.secondary);y+=StatisticsNoticeHeight;}
    T(dc,ST(L"轻应用使用明细",L"Light app usage"),{0,y,width-100,y+32},18,palette.ink,true);T(dc,RangeTitle(usageRange),{width-100,y,width,y+32},12,palette.secondary,false,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);y+=StatisticsTableTop;
    int bottom=y+StatisticsTableHeader+static_cast<int>(statisticsIDs.size())*StatisticsRowHeight;Box(dc,{0,y,width,bottom},palette.surface,palette.line,12);
    auto row=[&](int top,const std::wstring& name,const std::wstring& opens,const std::wstring& time,const std::wstring& date,bool header,const std::string& id=""){int nameX=18;if(!header&&context.skin!=ui::Skin::Classic){if(std::any_of(Catalog.begin(),Catalog.end(),[&](const auto& app){return id==app.id;}))CatalogIcon(dc,id,false,R(18,top+10,44,top+36));else{auto imported=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& app){return app.id==id;});if(imported!=importedApps.end()&&imported->icon)ui::ImageFile(dc,dataRoot/L"plugins"/Wide(id)/L"current"/ui::ManifestIcon(*imported,context),R(18,top+10,44,top+36));}nameX=54;}int size=header?12:13;auto color=header?palette.secondary:palette.ink;T(dc,name,{nameX,top,width-400,top+46},size,color,false,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);T(dc,opens,{width-390,top,width-290,top+46},size,color,false,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);T(dc,time,{width-280,top,width-180,top+46},size,color,false,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);T(dc,date,{width-170,top,width-18,top+46},size,color,false,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);};
    row(y+10,ST(L"轻应用",L"Light app"),ST(L"使用次数",L"Uses"),ST(L"使用时长",L"Time open"),ST(L"最后使用时间",L"Last used"),true);y+=56;
    for(const auto& id:statisticsIDs){
        Rule(dc,18,y,width-18);
        auto record=statisticsRecords.find(id),end=statisticsRecords.end();
        auto total=statisticsDetailTotals.find(id);
        auto values=total==statisticsDetailTotals.end()?usage::LegacyTotals{}:total->second;
        auto lastUsed=LastUsage(id);
        auto date=lastUsed?UsageDate(lastUsed):record!=end&&record->second.legacy.opens?ST(L"日期未记录",L"Date unavailable"):ST(L"尚未使用",L"Never used");
        row(y,UsageName(id),std::to_wstring(values.opens),UsageDuration(values.windowMilliseconds),date,false,id);
        y+=StatisticsRowHeight;
    }
    y=bottom+StatisticsFooterTop;T(dc,ST(L"打开轻应用窗口，或成功执行快切、排列、输入法切换、快捷语复制时计次。设置浏览和后台监听不计次，同一轻应用的重叠窗口不重复计时。\n统计仅保存在本机。",L"Window opens and successful app switches, arrangements, input-source changes or quick-reply copies count as uses. Settings and background listening are excluded. Overlapping windows of the same app count once toward time.\nStatistics stay on this PC."),{0,y,width,y+64},12,palette.secondary,false,DT_WORDBREAK);y+=StatisticsFooterText;
    if(statisticsSummary.HasLegacy())T(dc,ST(L"旧版累计数据已保留；因缺少日期，仅计入累计数据，不分摊到日期曲线。",L"Legacy totals are retained in all-time totals; undated activity is excluded from date charts."),{0,y,width,y+42},12,palette.secondary,false,DT_WORDBREAK);
}
LRESULT CALLBACK StatisticsProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT rect{};GetClientRect(hwnd,&rect);auto memory=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,std::max(1L,rect.right),std::max(1L,rect.bottom));auto old=SelectObject(memory,bitmap);hostBackdrop.Draw(memory,mainWindow,hwnd,context);SetViewportOrgEx(memory,0,-Scale(mainWindow,statisticsScroll),nullptr);PaintStatistics(memory,HostScrollBodyWidth(hwnd)-2);SetViewportOrgEx(memory,0,0,nullptr);BitBlt(dc,0,0,rect.right,rect.bottom,memory,0,0,SRCCOPY);SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);EndPaint(hwnd,&ps);return 0;}
    if(msg==WM_MOUSEWHEEL){ScrollStatistics(statisticsScroll-MulDiv(GET_WHEEL_DELTA_WPARAM(wp),72,WHEEL_DELTA),true);return 0;}
    if(msg==WM_VSCROLL||msg==WM_KEYDOWN){int value=statisticsScroll;if(msg==WM_KEYDOWN){if(wp==VK_DOWN)value+=36;if(wp==VK_UP)value-=36;if(wp==VK_NEXT)value+=300;if(wp==VK_PRIOR)value-=300;if(wp==VK_HOME)value=0;if(wp==VK_END)value=statisticsHeight;}else{switch(LOWORD(wp)){case SB_LINEUP:value-=36;break;case SB_LINEDOWN:value+=36;break;case SB_PAGEUP:value-=300;break;case SB_PAGEDOWN:value+=300;break;case SB_TOP:value=0;break;case SB_BOTTOM:value=statisticsHeight;break;case SB_THUMBTRACK:value=GetScrollPos(statisticsScrollBar,SB_CTL);break;default:return 0;}}ScrollStatistics(value,true);return 0;}
    if(msg==WM_MOUSEMOVE){int width=HostScrollBodyWidth(hwnd)-2,half=(width-16)/2,x=MulDiv(GET_X_LPARAM(lp),96,GetDpiForWindow(mainWindow)),y=MulDiv(GET_Y_LPARAM(lp),96,GetDpiForWindow(mainWindow))+statisticsScroll;if(x>half)x-=half+16;int next=!statisticsBuckets.empty()&&y>=208&&y<=374&&x>=46&&x<=half-18?std::clamp(static_cast<int>((x-46)*statisticsBuckets.size()/std::max(1,half-64)),0,static_cast<int>(statisticsBuckets.size())-1):-1;if(next!=statisticsHover){statisticsHover=next;InvalidateRect(hwnd,nullptr,FALSE);}TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};TrackMouseEvent(&track);return 0;}
    if(msg==WM_MOUSELEAVE){statisticsHover=-1;InvalidateRect(hwnd,nullptr,FALSE);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
LRESULT CALLBACK StatisticsPickerProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT r{};GetClientRect(hwnd,&r);int w=MulDiv(r.right,96,GetDpiForWindow(mainWindow)),h=MulDiv(r.bottom,96,GetDpiForWindow(mainWindow));Fill(dc,r,palette.canvas);Box(dc,{0,0,w,h},palette.surface,GetFocus()==hwnd?palette.accent:palette.line,7);wchar_t label[256]{};GetWindowTextW(hwnd,label,256);T(dc,label,{12,0,w-34,h},13,palette.ink,false,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);auto pen=CreatePen(PS_SOLID,Scale(mainWindow,1),palette.secondary);auto old=SelectObject(dc,pen);MoveToEx(dc,Scale(mainWindow,w-23),Scale(mainWindow,h/2-2),nullptr);LineTo(dc,Scale(mainWindow,w-19),Scale(mainWindow,h/2+2));LineTo(dc,Scale(mainWindow,w-15),Scale(mainWindow,h/2-2));SelectObject(dc,old);DeleteObject(pen);EndPaint(hwnd,&ps);return 0;}
    if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS)InvalidateRect(hwnd,nullptr,FALSE);
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,StatisticsPickerProc,3);
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void BuildStatistics(int height){
    RefreshStatistics(true);statisticsPickerIDs=statisticsIDs;int width=contentRight-246;for(int i=0;i<6;++i)Add(800+i,RangeTitle(i),246+i*std::min(116,(width-25)/6),111,std::min(111,(width-25)/6-5),34);
    auto picker=CreateWindowExW(0,WC_COMBOBOXW,ST(L"筛选轻应用",L"Filter light app").c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,Scale(mainWindow,contentRight-220),Scale(mainWindow,76),Scale(mainWindow,220),Scale(mainWindow,320),mainWindow,reinterpret_cast<HMENU>(806),GetModuleHandleW(nullptr),nullptr);controls.push_back(picker);SendMessageW(picker,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SendMessageW(picker,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),Scale(mainWindow,30));SendMessageW(picker,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(ST(L"全部轻应用",L"All light apps").c_str()));int choice=0;for(size_t i=0;i<statisticsIDs.size();++i){SendMessageW(picker,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(UsageName(statisticsIDs[i]).c_str()));if(statisticsIDs[i]==usageFilter)choice=static_cast<int>(i)+1;}SendMessageW(picker,CB_SETCURSEL,choice,0);SetWindowSubclass(picker,StatisticsPickerProc,3,0);
    ui::ThemeNativeScrollControl(picker,context);
    statisticsPane=CreateWindowExW(0,L"ZboxStatisticsPane",ST(L"使用趋势和明细",L"Usage trends and details").c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPCHILDREN,Scale(mainWindow,246),Scale(mainWindow,204),Scale(mainWindow,width),Scale(mainWindow,std::max(180,height-200)),mainWindow,reinterpret_cast<HMENU>(807),GetModuleHandleW(nullptr),nullptr);
    Check(statisticsPane!=nullptr,"Statistics scroll pane");
    controls.push_back(statisticsPane);
    statisticsScrollBar=CreateHostScrollBar(statisticsPane);
    ScrollStatistics(statisticsScroll);
}
