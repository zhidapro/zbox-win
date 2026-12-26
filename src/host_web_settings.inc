HWND AddDetailValue(int index,const std::wstring& value,int x,int y,int width,int height);
namespace toolSettings {
constexpr int Zone=28200,Unit=28201,AutoCheck=28202,HideIP=28203,Timeout=28204,
    Start=28205,Export=28206,ClearCache=28207,ResetOrder=28208,HideSensitive=28209,FeedToggle=28220,FeedHandle=28240;
constexpr auto News="official.hot-news",Prompts="official.prompt-library",Computer="official.computer-info";
constexpr int Count=static_cast<int>(std::size(websettings::Feeds));
using Values=std::map<std::string,std::string>;
std::map<int,websettings::Options> choices;

void Selector(int id,int x,int y,websettings::Options items,const std::string& value){
    choices[id]=std::move(items);
    const auto& list=choices.at(id);
    Choice(id,x,y,list,value);
    auto hwnd=controls.back();
    if(SendMessageW(hwnd,CB_GETCURSEL,0,0)==CB_ERR)SendMessageW(hwnd,CB_SETCURSEL,0,0);
    if(id==Zone)SendMessageW(hwnd,CB_SETDROPPEDWIDTH,Scale(hwnd,250),0);
}

void Save(const Values& settings){
    SaveLightAppSettings(dataRoot,importedID,settings);
}
HWND pendingFocus=nullptr;
void Notify(){
    if(!supervisor->Contains(importedID))return;
    auto focus=GetFocus();
    if(focus&&GetParent(focus)==settingsPane&&GetDlgCtrlID(focus)>=FeedHandle&&GetDlgCtrlID(focus)<FeedHandle+Count)
        pendingFocus=focus;
    Begin([app=importedID](Result& result){
        result.app=app;
        if(!CollectSession(app))supervisor->UpdateContext(app,RuntimeContext(app));
    });
}

bool Enabled(){
    auto state=registeredApps.find(importedID);
    return state!=registeredApps.end()&&state->second.enabled;
}
bool HasCache(){
    const auto cache=dataRoot/L"business"/L"official.hot-news"/L"cache";
    for(const auto& feed:websettings::Feeds){
        auto file=cache/(Wide(feed.id)+L".json");
        if(GetFileAttributesW(IoPath(file).c_str())!=INVALID_FILE_ATTRIBUTES)return true;
    }
    return false;
}
void Clear(Values settings){
    if(!ui::ConfirmReminder(mainWindow,
        {{L"清除榜单缓存？",L"下次联网刷新前将无法离线查看榜单。渠道设置和快捷键会保留。",L"",L"清除",L"取消"},
         {L"Clear cached feeds?",L"Feeds will be unavailable offline until the next refresh. Your source preferences and shortcut will be kept.",L"",L"Clear",L"Cancel"}},context))return;
    if(busy||page!=ImportedSettings||importedID!=News)return;
    try{
        std::vector<std::string> paths;
        websettings::NewsCacheLock lock;
        for(const auto& feed:websettings::Feeds){
            auto path="cache/"+std::string(feed.id)+".json";
            auto file=IoPath(dataRoot/L"business"/Wide(News)/Wide(path));
            if(std::filesystem::exists(file)&&!std::filesystem::is_regular_file(file))throw std::runtime_error("invalid_cache");
            paths.push_back(path);
        }
        auto nonce=RandomPipeName();
        settings["cacheRevision"]=Utf8(nonce.substr(nonce.find_last_of(L'\\')+1));
        Save(settings);
        ClearLightAppManagedFiles(dataRoot,News,paths);
    }catch(const std::exception&){
        Notice(SettingsText(L"缓存清除失败，请检查文件权限后重试。",L"Could not clear the cache. Check file permissions and try again.").c_str());
    }
    RenderPage();
    Notify();
}
void Backup(){
    if(!Enabled())return;
    try{
        wchar_t path[32768]{};
        wcscpy_s(path,context.english?L"Prompt Library Backup.json":L"提示词库备份.json");
        OPENFILENAMEW dialog{sizeof(dialog)};
        dialog.hwndOwner=mainWindow;
        dialog.lpstrFile=path;
        dialog.nMaxFile=ARRAYSIZE(path);
        dialog.lpstrFilter=L"JSON (*.json)\0*.json\0\0";
        dialog.lpstrDefExt=L"json";
        dialog.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT|OFN_NODEREFERENCELINKS;
        if(!GetSaveFileNameW(&dialog)){
            if(CommDlgExtendedError())throw std::runtime_error("backup_picker_failed");
            return;
        }
        if(page!=ImportedSettings||importedID!=Prompts||!Enabled())return;
        promptsettings::Export(dataRoot,path);
        status=SettingsText(L"提示词库备份已保存。",L"Prompt library backup saved.");
        InvalidateRect(mainWindow,nullptr,FALSE);
    }catch(const std::exception&){
        Notice(SettingsText(L"提示词库备份失败，请检查提示词库和保存位置，选择其他目录后重试。",
            L"Could not back up the prompt library. Check the library and try a different folder.").c_str());
    }
}

// Update just the data label and action while a tool edits its own files.
// Rebuilding the whole settings pane would interrupt shortcut recording.
struct DataStatus {
    size_t label=0;
    std::filesystem::file_time_type modified{};
    bool exists=false,valid=false;
} dataStatus;
void RefreshData(HWND action,bool initial){
    const int id=GetDlgCtrlID(action);
    bool available=false;
    std::wstring text;
    if(id==Export){
        std::error_code error;
        auto modified=std::filesystem::last_write_time(IoPath(promptsettings::Location(dataRoot)),error);
        if(!initial&&dataStatus.valid&&dataStatus.modified==modified&&dataStatus.exists==!error)return;
        dataStatus.modified=modified;
        dataStatus.exists=!error;
        try{
            auto count=promptsettings::Read(dataRoot).count;
            text=context.english?std::to_wstring(count)+(count==1?L" saved prompt":L" saved prompts"):
                L"已保存 "+std::to_wstring(count)+L" 条提示词";
            dataStatus.valid=true;
            available=Enabled();
        }catch(const std::exception&){
            dataStatus.valid=false;
            text=SettingsText(L"无法读取提示词库",L"Could not read the prompt library");
        }
    }else{
        available=HasCache();
        text=available?SettingsText(L"榜单缓存",L"Feed cache"):SettingsText(L"暂无榜单缓存",L"No cached feeds");
    }
    if(available)settingUnavailable.erase(id);
    else settingUnavailable.insert(id);
    if(!initial&&available!=bool(IsWindowEnabled(action)))EnableWindow(action,available);
    if(dataStatus.label<copies.size()&&copies[dataStatus.label].text!=text){
        copies[dataStatus.label].text=text;
        if(!initial)InvalidateRect(settingsPane,nullptr,FALSE);
    }
}
LRESULT CALLBACK DataProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(msg==WM_TIMER&&wp==id){
        if(!busy&&!rendering&&IsWindowVisible(mainWindow)&&!IsIconic(mainWindow))RefreshData(hwnd,false);
        return 0;
    }
    if(msg==WM_NCDESTROY){KillTimer(hwnd,id);RemoveWindowSubclass(hwnd,DataProc,id);}
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void WatchData(int action,size_t label){
    auto hwnd=GetDlgItem(settingsPane,action);
    if(!hwnd||label>=copies.size())return;
    dataStatus={label};
    RefreshData(hwnd,true);
    SetWindowSubclass(hwnd,DataProc,5,0);
    SetTimer(hwnd,5,1000,nullptr);
}

// Native word wrapping keeps long no-space paths selectable and copyable.
int PromptPath(const std::wstring& path,int width,int top){
    auto field=AddDetailValue(0,path,19,top,width,48);
    const auto lines=static_cast<int>(SendMessageW(field,EM_GETLINECOUNT,0,0));
    auto dc=GetDC(field);
    auto old=SelectObject(dc,font);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    SelectObject(dc,old);
    ReleaseDC(field,dc);
    int height=lines*metrics.tmHeight+Scale(field,3);
    SetWindowPos(field,nullptr,0,0,Scale(field,width),height,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    RECT format{};GetClientRect(field,&format);
    SendMessageW(field,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&format));
    return MulDiv(height,96,GetDpiForWindow(field));
}

struct FeedGrid {
    std::vector<int> visible;
    int columns=2,top=0,width=0;
    static constexpr int row=58;
    int Slot(POINT point) const {
        RECT bounds{};GetClientRect(settingsPane,&bounds);
        if(!PtInRect(&bounds,point)||visible.empty())return -1;
        const auto dpi=GetDpiForWindow(settingsPane);
        int x=MulDiv(point.x,96,dpi),y=MulDiv(point.y,96,dpi)+scrollY-top;
        const int last=static_cast<int>(visible.size())-1;
        if(x<0||x>=width||y<0||y/row>last/columns)return -1;
        return std::min(last,y/row*columns+x*columns/width);
    }
} grid;
struct Gesture {
    HWND source=nullptr,preview=nullptr;
    POINT press{};
    int target=-1;
} drag;

void PaintFeed(HWND hwnd,HDC dc,int index,bool preview=false){
    const auto& feed=websettings::Feeds[index];
    RECT rect{};GetClientRect(hwnd,&rect);
    const int w=MulDiv(rect.right,96,GetDpiForWindow(hwnd));
    const bool target=drag.target>=0&&grid.visible[drag.target]==index;
    const bool active=GetFocus()==hwnd||target||preview;
    const auto background=active?palette.soft:palette.surface;
    Fill(dc,rect,palette.surface);
    if(active)Box(dc,{0,0,w,48},background,target||preview?palette.accent:background,6);
    for(int x:{11,17})for(int y:{17,23,29})Fill(dc,R(x,y,x+3,y+3),active?palette.accent:palette.secondary);
    try{
        const auto file=dataRoot/L"plugins"/L"official.hot-news"/L"current"/L"icons"/(Wide(feed.id)+L".png");
        const auto ink=std::string_view(feed.id)=="github"?palette.ink:CLR_INVALID;
        ui::ImageFile(dc,IoPath(file),R(28,11,54,37),ink,background);
    }catch(const std::exception&){Glyph(dc,L"globe",30,13,22);}
    constexpr UINT flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS;
    T(dc,SettingsText(feed.zh,feed.en),{62,3,w-3,25},type::rowTitle,palette.ink,flags);
    T(dc,feed.domain,{62,24,w-3,44},type::caption,palette.secondary,flags);
}
LRESULT CALLBACK PreviewProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR index){
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);PaintFeed(hwnd,dc,static_cast<int>(index),true);EndPaint(hwnd,&ps);return 0;}
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,PreviewProc,id);
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void Target(int slot){
    if(drag.target==slot)return;
    for(auto i:{drag.target,slot})if(i>=0){
        if(auto handle=GetDlgItem(settingsPane,FeedHandle+grid.visible[i]))InvalidateRect(handle,nullptr,FALSE);
    }
    drag.target=slot;
}
void CancelDrag(){
    if(!drag.source)return;
    Target(-1);
    auto previous=std::exchange(drag,Gesture{});
    KillTimer(previous.source,6);
    if(previous.preview)DestroyWindow(previous.preview);
    if(GetCapture()==previous.source)ReleaseCapture();
}
void UpdateDrag(POINT screen,int from){
    POINT point=screen;
    ScreenToClient(settingsPane,&point);
    const int slot=grid.Slot(point);
    Target(slot==from?-1:slot);
    SetWindowPos(drag.preview,HWND_TOP,screen.x+Scale(mainWindow,10),screen.y-Scale(mainWindow,24),0,0,
        SWP_NOACTIVATE|SWP_NOSIZE|SWP_SHOWWINDOW);
}
void Move(int from,int to){
    if(from==to||to<0||to>=static_cast<int>(grid.visible.size())||busy||rendering)return;
    try{
        auto settings=ReadLightAppSettings(dataRoot,News);
        settings["feedOrder"]=websettings::MoveFeed(websettings::FeedOrder(settings["feedOrder"]),grid.visible,from,to);
        Save(settings);
        Relayout(); // Each handle keeps its ID and focus, even in filtered results.
        Notify();
    }catch(const std::exception&){
        Notice(SettingsText(L"无法调整渠道顺序。请检查文件权限后重试。",L"Could not reorder sources. Check file permissions and try again.").c_str());
    }
}

LRESULT CALLBACK HandleProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR position){
    const int from=static_cast<int>(position);
    const int feed=GetDlgCtrlID(hwnd)-FeedHandle;
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PRINTCLIENT){PaintFeed(hwnd,reinterpret_cast<HDC>(wp),feed);return 0;}
    if(msg==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);PaintFeed(hwnd,dc,feed);EndPaint(hwnd,&ps);return 0;}
    if(msg==WM_ENABLE&&wp&&pendingFocus==hwnd){
        pendingFocus=nullptr;
        if(GetActiveWindow()==mainWindow&&(!GetFocus()||GetFocus()==mainWindow||GetFocus()==settingsPane))SetFocus(hwnd);
    }
    if(msg==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
    if(msg==WM_GETDLGCODE&&(wp==VK_LEFT||wp==VK_RIGHT||wp==VK_UP||wp==VK_DOWN||wp==VK_HOME||wp==VK_END||wp==VK_ESCAPE))
        return DLGC_WANTALLKEYS;
    if(msg==WM_KEYDOWN){
        if(wp==VK_ESCAPE){CancelDrag();return 0;}
        if(drag.source)return 0;
        int to=from;
        if(wp==VK_LEFT)--to;
        if(wp==VK_RIGHT)++to;
        if(wp==VK_UP)to-=grid.columns;
        if(wp==VK_DOWN)to+=grid.columns;
        if(wp==VK_HOME)to=0;
        if(wp==VK_END)to=static_cast<int>(grid.visible.size())-1;
        if(to!=from){Move(from,to);return 0;}
    }
    if(msg==WM_LBUTTONDOWN&&!busy){
        POINT press{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd,&press);
        SetFocus(hwnd);
        if(grid.visible.size()>1){
            drag.source=hwnd;drag.press=press;
            SetCapture(hwnd);
        }
        return 0;
    }
    if(drag.source==hwnd){
        if(msg==WM_MOUSEMOVE){
            POINT screen{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd,&screen);
            if(!drag.preview){
                if(std::max(abs(screen.x-drag.press.x),abs(screen.y-drag.press.y))<Scale(hwnd,4))return 0;
                RECT rect{};GetClientRect(hwnd,&rect);
                drag.preview=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_LAYERED,
                    L"STATIC",L"",WS_POPUP,0,0,rect.right,rect.bottom,mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(!drag.preview){CancelDrag();return 0;}
                SetWindowSubclass(drag.preview,PreviewProc,7,feed);
                SetLayeredWindowAttributes(drag.preview,0,210,LWA_ALPHA);
                SetTimer(hwnd,6,33,nullptr);
            }
            UpdateDrag(screen,from);
            return 0;
        }
        if(msg==WM_TIMER&&wp==6){
            POINT screen{};GetCursorPos(&screen);
            RECT bounds{};GetWindowRect(settingsPane,&bounds);
            if(PtInRect(&bounds,screen)){
                int step=screen.y<bounds.top+Scale(hwnd,22)?-10:screen.y>=bounds.bottom-Scale(hwnd,22)?10:0;
                if(step)ScrollSettings(scrollY+step);
            }
            UpdateDrag(screen,from);
            return 0;
        }
        if(msg==WM_LBUTTONUP){
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            MapWindowPoints(hwnd,settingsPane,&point,1);
            int to=drag.preview?grid.Slot(point):-1;
            CancelDrag();
            Move(from,to);
            return 0;
        }
        if(msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||msg==WM_KILLFOCUS||msg==WM_NCDESTROY)CancelDrag();
    }
    if(msg==WM_MOUSEWHEEL)return SendMessageW(settingsPane,msg,wp,lp);
    if(msg==WM_NCDESTROY){
        if(pendingFocus==hwnd)pendingFocus=nullptr;
        RemoveWindowSubclass(hwnd,HandleProc,id);
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
}

bool WebToolSettingsCommand(int id,int notification,HWND control){
    using namespace toolSettings;
    if(id<Zone||id>=FeedHandle+Count)return false;
    if(page!=ImportedSettings||busy||rendering||!control||control!=GetDlgItem(settingsPane,id)||!IsWindowEnabled(control))return true;
    const bool selector=id==Zone||id==Unit||id==Timeout||id==Start;
    if(notification!=(selector?CBN_SELCHANGE:BN_CLICKED))return true;
    if(id==Export&&importedID==Prompts){Backup();return true;}
    if(id>=FeedHandle)return true;
    try{
        auto values=ReadLightAppSettings(dataRoot,importedID);
        if(selector){
            auto selection=SendMessageW(control,CB_GETCURSEL,0,0);
            const auto& items=choices.at(id);
            if(selection<0||static_cast<size_t>(selection)>=items.size())return true;
            values[id==Zone?"timeZone":id==Unit?"unit":id==Start?"start":"timeout"]=items[selection].first;
        }else if(importedID=="official.network-assistant"&&(id==AutoCheck||id==HideIP)){
            values[id==AutoCheck?"autoCheck":"hideIP"]=toggleValues.at(id)?"false":"true";
        }else if(importedID==Computer&&id==HideSensitive){
            values["hideSensitive"]=toggleValues.at(id)?"false":"true";
        }else if(importedID==News&&id>=FeedToggle&&id<FeedToggle+Count){
            values[websettings::FeedKey(id-FeedToggle)]=toggleValues.at(id)?"false":"true";
        }else if(importedID==News&&id==ResetOrder)values["feedOrder"]=websettings::EncodeOrder(websettings::FeedOrder());
        else if(importedID==News&&id==ClearCache){Clear(values);return true;}
        else return true;
        Save(values);
        if(!selector||id==Zone)Relayout();
        Notify();
    }catch(const std::exception&){
        RenderPage();
        Notice(SettingsText(L"设置保存失败，请检查文件权限后重试。",L"Could not save settings. Check file permissions and try again.").c_str());
    }
    return true;
}
