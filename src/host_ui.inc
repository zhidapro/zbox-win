// Host presentation. Commands and plugin lifecycle remain in host.cpp.
HWND settingsPane{},settingsScrollBar{},tooltips{},wechatPopover{};
std::map<HWND,std::wstring> tooltipText;
HWND feedbackBody{},feedbackContact{},feedbackType{};
std::wstring feedbackDraft,contactDraft;
int feedbackKind=0;
int settingsHeight=0,section=0,marketFilter=0,matchCount=0,marketResults=0;
std::vector<size_t> catalogMatches;
int contentRight=1242,paneWidth=760,paneHeight=550;
bool rendering=false;
#ifdef ZBOX_HOST_VALIDATION
unsigned incompletePagePaints=0;
#endif
int renderedPage=-1;std::string renderedImportedID;SIZE renderedClient{};
HostBackdrop hostBackdrop;
struct Copy { std::wstring text; RECT rect; int size; COLORREF color; bool bold; UINT flags; };
struct Surface { RECT rect; COLORREF fill; bool divider=false; int radius=10; };
std::set<int> settingUnavailable;
HWND recordingShortcut{},cancelledShortcutClick{};WORD recordingOriginal{};
std::vector<Copy> copies;
std::vector<Surface> surfaces;
struct SettingsGlyph {const wchar_t* name;int x,y,size;};
std::vector<SettingsGlyph> settingsGlyphs;
struct SettingsAppIcon{HICON icon;int x,y;};std::vector<SettingsAppIcon> settingsAppIcons;
bool IsShortcutEditor(int id){return (id>=600&&id<=605)||(id>=2000&&id<2256)||(id>=6000&&id<=6018);}
int ShortcutClearID(int id){return id>=6000?id+100:id>=2000?id+1000:id+70;}
int ShortcutSaveID(int id){return id>=6000?id+200:id>=2000?id+2000:id+50;}
int ShortcutEditorForClear(int id){return id>=6100?id-100:id>=3000?id-1000:id-70;}
bool IsShortcutClear(int id){
    const int editor=ShortcutEditorForClear(id);
    return IsShortcutEditor(editor)&&ShortcutClearID(editor)==id;
}
std::vector<std::pair<HWND,int>> paneControls;
std::vector<int> sectionOffsets;
std::vector<std::wstring> sectionNames;
void EnsureVisible(HWND control);
bool IsMyScrollKey(WPARAM key){
    return page==My&&settingsPane&&(key==VK_HOME||key==VK_END||key==VK_PRIOR||key==VK_NEXT);
}
HWND CreateHostScrollBar(HWND pane,int width=0){
    RECT area{};
    GetClientRect(pane,&area);
    if(!width)width=GetSystemMetricsForDpi(SM_CXVSCROLL,GetDpiForWindow(pane));
    auto bar=CreateWindowExW(0,L"SCROLLBAR",nullptr,WS_CHILD|WS_VISIBLE|SBS_VERT,
        area.right-width,0,width,area.bottom,pane,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(bar!=nullptr,"Host scrollbar");
    ui::ThemeScrollBar(bar,palette.canvas,palette.secondary,[](HWND window,HDC dc){
        hostBackdrop.Draw(dc,mainWindow,window,context);
    });
    return bar;
}
int HostScrollBodyWidth(HWND pane){
    RECT area{};
    GetClientRect(pane,&area);
    const auto dpi=GetDpiForWindow(pane);
    return MulDiv(area.right-GetSystemMetricsForDpi(SM_CXVSCROLL,dpi),96,dpi);
}
HWND hoveredControl{},hoveredDetailsLink{},pressedHomeTile{};
void ClearControlHover(){
    if(auto previous=std::exchange(hoveredControl,nullptr)){
        if(previous==hoveredDetailsLink)hoveredDetailsLink=nullptr;
        InvalidateRect(previous,nullptr,FALSE);
    }
}
void SuppressHomeHover(HWND tile){
    ClearControlHover();
    pressedHomeTile=tile;
    TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,tile,0};
    TrackMouseEvent(&track);
}
int catalogLinkWidth=0;
RECT CatalogLinkBounds(int height){return {15,height-43,15+catalogLinkWidth,height-15};}
constexpr int FooterLeft=16,FooterRight=196,FooterBottom=23;
constexpr int FooterRowHeight=32,FooterIconSize=15,FooterLinkSize=28,FooterLinkGap=4;
int footerLinksX=0;
int FooterTop(int height){return height-FooterBottom-3*FooterRowHeight;}
const wchar_t* FooterRepositoryLabel(){return context.english?L"Open source:":L"开源仓库：";}
struct HomeEntry {
    int id;
    std::wstring name,english,stableID,keywords;
    HWND window{};
};
std::vector<HomeEntry> homeEntries;
std::vector<size_t> filteredHome;
HWND homeScrollBar{};
int firstHomeRow=0;
struct TileSlot {HWND window;RECT bounds;};
struct HomeDrag {
    HWND tile{},previousSibling{};
    POINT grip{};
    std::vector<TileSlot> slots;
    int source=-1,target=-1;
    bool moving=false;
} homeDrag;

void ResetHomeDrag(){
    auto drag=std::exchange(homeDrag,{});
    if(!drag.tile)return;
    if(GetCapture()==drag.tile)ReleaseCapture();
    InvalidateRect(drag.tile,nullptr,FALSE);
    if(!drag.moving)return;
    for(const auto& slot:drag.slots)
        SetWindowPos(slot.window,nullptr,slot.bounds.left,slot.bounds.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    SetWindowPos(drag.tile,drag.previousSibling,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_NOACTIVATE);
    InvalidateRect(mainWindow,nullptr,FALSE);
}
void PressHomeTile(HWND tile,POINT grip){
    ResetHomeDrag();
    SuppressHomeHover(tile);
    homeDrag.tile=tile;homeDrag.grip=grip;
    for(auto index:filteredHome){
        auto window=homeEntries[index].window;
        if(!window||!IsWindowVisible(window))continue;
        RECT bounds{};GetWindowRect(window,&bounds);
        MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&bounds),2);
        if(window==tile)homeDrag.source=static_cast<int>(homeDrag.slots.size());
        homeDrag.slots.push_back({window,bounds});
    }
    SetFocus(tile);SetCapture(tile);
    InvalidateRect(tile,nullptr,FALSE);
}
int HomeDropSlot(POINT point){
    RECT client{};GetClientRect(mainWindow,&client);if(!PtInRect(&client,point))return -1;
    // Include half the gutter on each side so the pointer can cross rows smoothly.
    for(int i=0;i<static_cast<int>(homeDrag.slots.size());++i){
        auto hit=homeDrag.slots[i].bounds;
        if(PtInRect(&hit,point))return i;
    }
    for(int i=0;i<static_cast<int>(homeDrag.slots.size());++i){
        auto hit=homeDrag.slots[i].bounds;InflateRect(&hit,Scale(mainWindow,5),Scale(mainWindow,10));
        if(PtInRect(&hit,point))return i;
    }
    return -1;
}
void MoveHomeTile(POINT point){
    auto& drag=homeDrag;
    if(drag.source<0)return;
    const auto origin=drag.slots[drag.source].bounds;
    if(!drag.moving){
        auto dpi=GetDpiForWindow(mainWindow);
        if(std::abs(point.x-origin.left-drag.grip.x)<GetSystemMetricsForDpi(SM_CXDRAG,dpi)&&
           std::abs(point.y-origin.top-drag.grip.y)<GetSystemMetricsForDpi(SM_CYDRAG,dpi))return;
        drag.moving=true;
        drag.previousSibling=GetWindow(drag.tile,GW_HWNDPREV);
        SetWindowPos(drag.tile,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        if(tooltips)SendMessageW(tooltips,TTM_POP,0,0);
    }
    const int target=HomeDropSlot(point);
    if(target!=drag.target){
        drag.target=target;
        for(int i=0;i<static_cast<int>(drag.slots.size());++i){
            if(i==drag.source)continue;
            int slot=i;
            if(target>=0&&target<=i&&i<drag.source)++slot;
            if(drag.source<i&&i<=target)--slot;
            const auto bounds=drag.slots[slot].bounds;
            SetWindowPos(drag.slots[i].window,nullptr,bounds.left,bounds.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
        InvalidateRect(mainWindow,nullptr,FALSE);
    }
    POINT position{};MapWindowPoints(drag.tile,mainWindow,&position,1);
    const LONG left=point.x-drag.grip.x,top=point.y-drag.grip.y;
    if(position.x!=left||position.y!=top)
        SetWindowPos(drag.tile,nullptr,left,top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    SetCursor(LoadCursorW(nullptr,target<0?IDC_NO:IDC_SIZEALL));
}
const char* HomeAppID(int id){return id==ColorPickerTile?colorpicker::ID:id==26?recording::ID:id==25?"official.translator":id==24?"official.image-workbench":id==23?"official.calendar":id==22?"official.wechat-editor":id==10?"official.screenshot":id==11?"official.pin":id==12?"official.capture-pin":id==13?"official.json":id==14?"official.diff":id==15?"official.switch":id==16?"official.layout":id==17?clipboard::ID:id==18?habit::ID:id==19?inputsource::ID:id==21?reply::ID:nullptr;}
const PluginManifest* ImportedHomeApp(int id){
    if(page==Home&&id>=700&&id<800&&static_cast<size_t>(id-700)<importedApps.size())return &importedApps[id-700];
    return nullptr;
}
std::vector<std::string> AppOrder(){auto result=preferences.order;if(result.empty())result.assign(CatalogOrder.begin(),CatalogOrder.end());for(const auto& id:installedIDs)if(std::find(result.begin(),result.end(),id)==result.end())result.push_back(id);return result;}
const char* HomeTileAppID(int id){
    if(auto app=ImportedHomeApp(id))return app->id.c_str();
    return HomeAppID(id);
}
void ReorderHome(int source,int target){
    if(shortcutBefore){Notice(context.english?L"Reload settings before changing preferences.":L"请先重新加载设置，再更改偏好设置。");return;}
    auto sourceID=HomeTileAppID(source),targetID=HomeTileAppID(target);
    if(!sourceID||!targetID||source==target)return;
    auto next=preferences;next.order=AppOrder();
    const auto from=std::find(next.order.begin(),next.order.end(),sourceID);
    const auto to=std::find(next.order.begin(),next.order.end(),targetID);
    if(from==next.order.end()||to==next.order.end())return;
    if(from<to)std::rotate(from,from+1,to+1);
    else std::rotate(to,from,from+1);
    SaveHostPreferences(dataRoot,next);preferences=std::move(next);RenderPage();
}
std::wstring ShortcutTitle(const std::string& id){auto key=preferences.windowsShortcuts.find(id);if(key==preferences.windowsShortcuts.end()||!key->second)return L"";auto value=key->second;std::wstring title;if(HIBYTE(value)&HOTKEYF_CONTROL)title+=L"Ctrl+";if(HIBYTE(value)&HOTKEYF_ALT)title+=L"Alt+";if(HIBYTE(value)&HOTKEYF_SHIFT)title+=L"Shift+";wchar_t name[80]{};GetKeyNameTextW(static_cast<LONG>((MapVirtualKeyW(LOBYTE(value),MAPVK_VK_TO_VSC)<<16)|((HIBYTE(value)&HOTKEYF_EXT)?1u<<24:0)),name,80);return title+name;}
std::wstring HomeShortcut(const std::string& id){
    if(id=="official.switch")return context.english?L"Set per app":L"按应用设置";
    if(id=="official.layout"||id==recorder::ID)return context.english?L"Set per action":L"按动作设置";
    auto title=ShortcutTitle(id);
    return title.empty()?(context.english?L"Not set":L"未设置"):title;
}

RECT R(int left,int top,int right,int bottom) { return {Scale(mainWindow,left),Scale(mainWindow,top),Scale(mainWindow,right),Scale(mainWindow,bottom)}; }
void T(HDC dc,const std::wstring& text,RECT rect,int size=14,COLORREF color=palette.ink,bool bold=false,UINT flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE) {
    auto face=Font(size,bold,GetDpiForWindow(mainWindow)); auto old=SelectObject(dc,face);
    SetTextColor(dc,color); SetBkMode(dc,TRANSPARENT); auto physical=R(rect.left,rect.top,rect.right,rect.bottom);
    auto translated=HostLabel(text,context.english);DrawTextW(dc,translated.c_str(),static_cast<int>(translated.size()),&physical,flags|DT_NOPREFIX); SelectObject(dc,old); DeleteObject(face);
}
void Box(HDC dc,RECT r,COLORREF fill=palette.surface,COLORREF border=palette.line,int radius=10) { ui::Box(dc,R(r.left,r.top,r.right,r.bottom),fill,border,Scale(mainWindow,radius)); }
void Glyph(HDC dc,const wchar_t* name,int x,int y,int size=20,bool blue=false,bool white=false) { ui::Icon(dc,name,R(x,y,x+size,y+size),blue,white,white?ui::White:blue?palette.accent:palette.secondary); }
struct WechatArtwork {
    Image code,search;
};
const WechatArtwork& WechatImages(){
    static const auto artwork=[](){
        try{
            const auto banner=LoadImageFile(ExeDirectory()/L"generated"/L"Brand"/L"about-wechat.png");
            // Preserve the four-module quiet zone around the QR code.
            return WechatArtwork{Crop(banner,{77,77,529,529}),Crop(banner,{650,77,1650,529})};
        }catch(const std::exception&){return WechatArtwork{};}
    }();
    return artwork;
}
void DrawWechatCode(HDC dc,const Image& code,RECT bounds){
    if(!code.width)return;
    constexpr int modules=37+8;
    const int size=std::min(bounds.right-bounds.left,bounds.bottom-bounds.top)/modules*modules;
    if(!size)return;
    const int x=(bounds.left+bounds.right-size)/2,y=(bounds.top+bounds.bottom-size)/2;
    BITMAPINFO bitmap{};
    bitmap.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(code.width),-static_cast<LONG>(code.height),1,32,BI_RGB};
    const auto previous=SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,x,y,size,size,0,0,code.width,code.height,code.pixels.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
    if(previous)SetStretchBltMode(dc,previous);
}
void CloseWechatPopover(){
    if(auto window=std::exchange(wechatPopover,nullptr))DestroyWindow(window);
}
LRESULT CALLBACK WechatPopoverProc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_GETDLGCODE&&wp==VK_ESCAPE)return DLGC_WANTALLKEYS;
    if(msg==WM_KEYDOWN&&wp==VK_ESCAPE){
        CloseWechatPopover();
        SetFocus(GetDlgItem(mainWindow,FollowWechatButton));
        return 0;
    }
    if(msg==WM_KILLFOCUS&&reinterpret_cast<HWND>(wp)!=GetDlgItem(mainWindow,FollowWechatButton)){
        CloseWechatPopover();
        return 0;
    }
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(window,&ps);
        RECT bounds{};
        GetClientRect(window,&bounds);
        ui::Box(dc,bounds,palette.surface,ui::DialogBorder(context),Scale(window,10));
        InflateRect(&bounds,-Scale(window,12),-Scale(window,12));
        Fill(dc,bounds,ui::White);
        DrawWechatCode(dc,WechatImages().code,bounds);
        EndPaint(window,&ps);
        return 0;
    }
    return DefWindowProcW(window,msg,wp,lp);
}
void ToggleWechatPopover(){
    auto button=GetDlgItem(mainWindow,FollowWechatButton);
    if(wechatPopover){CloseWechatPopover();SetFocus(button);return;}
    if(!WechatImages().code.width){
        Notice(context.english?L"Could not load the WeChat QR code.":L"无法加载公众号二维码。");
        return;
    }
    static const auto registered=[](){
        WNDCLASSW type{};
        type.hInstance=GetModuleHandleW(nullptr);
        type.lpszClassName=L"ZBox.WechatQRCode";
        type.lpfnWndProc=WechatPopoverProc;
        type.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        return RegisterClassW(&type);
    }();
    Check(registered!=0,"WeChat QR popover class");
    RECT anchor{};
    GetWindowRect(button,&anchor);
    MapWindowPoints(HWND_DESKTOP,mainWindow,reinterpret_cast<POINT*>(&anchor),2);
    const int size=Scale(mainWindow,250),gap=Scale(mainWindow,8);
    const auto label=context.english?L"WeChat QR code for AI造物说":L"AI造物说公众号二维码";
    wechatPopover=CreateWindowExW(0,L"ZBox.WechatQRCode",label,WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,
        anchor.left,std::max<LONG>(gap,anchor.top-gap-size),size,size,mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(wechatPopover!=nullptr,"WeChat QR popover");
    SetWindowPos(wechatPopover,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
    auto region=CreateRoundRectRgn(0,0,size+1,size+1,Scale(wechatPopover,20),Scale(wechatPopover,20));
    if(region&&!SetWindowRgn(wechatPopover,region,TRUE))DeleteObject(region);
    SetFocus(wechatPopover);
}
void Rule(HDC dc,int x,int y,int right) { Fill(dc,R(x,y,right,y+1),palette.line); }
void CopyAt(const std::wstring& text,int x,int y,int right,int height=24,int size=14,COLORREF color=palette.ink,bool bold=false,UINT flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE) { copies.push_back({text,{x,y,right,y+height},size,color,bold,flags}); }
std::wstring CatalogSummary(const CatalogApp& app){return ui::Localize(context.english?app.englishSummary:app.summary,context.english);}
int CatalogCardHeight(const CatalogApp& app,int width){
    auto dc=GetDC(mainWindow);auto face=Font(12,false,GetDpiForWindow(mainWindow));auto old=SelectObject(dc,face);RECT text{0,0,Scale(mainWindow,width-30),0};
    auto summary=CatalogSummary(app);DrawTextW(dc,summary.c_str(),-1,&text,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(dc,old);DeleteObject(face);ReleaseDC(mainWindow,dc);
    // Two 15-unit insets, 36-unit header, two 13-unit gaps and a 28-unit footer.
    return 120+std::max(42,MulDiv(text.bottom,96,GetDpiForWindow(mainWindow)));
}
void Card(int x,int y,int right,int bottom,COLORREF color=palette.surface) { surfaces.push_back({{x,y,right,bottom},color}); }
LRESULT CALLBACK SettingsSearchCueProc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    // Let the native edit handle the caret, selection and IME while it has focus.
    if((msg==WM_PAINT||msg==WM_PRINTCLIENT)&&GetFocus()!=edit&&!GetWindowTextLengthW(edit)){
        wchar_t hint[128]{};
        if(SendMessageW(edit,EM_GETCUEBANNER,reinterpret_cast<WPARAM>(hint),ARRAYSIZE(hint))){
            PAINTSTRUCT paint{};
            auto dc=msg==WM_PAINT?BeginPaint(edit,&paint):reinterpret_cast<HDC>(wp);
            RECT bounds{};
            GetClientRect(edit,&bounds);
            Fill(dc,bounds,palette.surface);
            const auto saved=SaveDC(dc);
            SelectObject(dc,font);
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,palette.secondary);
            DrawTextW(dc,hint,-1,&bounds,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
            RestoreDC(dc,saved);
            if(msg==WM_PAINT)EndPaint(edit,&paint);
            return 0;
        }
    }
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(edit,SettingsSearchCueProc,id);
    auto result=DefSubclassProc(edit,msg,wp,lp);
    if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS)InvalidateRect(edit,nullptr,FALSE);
    return result;
}
HWND settingsSearch{};
RECT settingsSearchBounds{};
HWND AddSettingsSearch(int id,const wchar_t* value,const wchar_t* hint,int top,int width,int height){
    constexpr int inset=12;
    settingsSearchBounds={0,top,width,top+height};
    Card(0,top,width,top+height);
    auto dc=GetDC(settingsPane);
    auto previous=SelectObject(dc,font);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    SelectObject(dc,previous);
    ReleaseDC(settingsPane,dc);
    const int editTop=top+(height-MulDiv(metrics.tmHeight,96,GetDpiForWindow(mainWindow)))/2;
    auto edit=CreateWindowExW(0,L"EDIT",value,WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
        Scale(mainWindow,inset),Scale(mainWindow,editTop),Scale(mainWindow,width-2*inset),metrics.tmHeight,
        settingsPane,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    Check(edit!=nullptr,"settings search field");
    SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
    SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(hint));
    SetWindowSubclass(edit,SettingsSearchCueProc,1,0);
    controls.push_back(edit);
    paneControls.push_back({edit,editTop});
    settingsSearch=edit;
    return edit;
}
void RefreshShortcutClear(HWND editor){
    auto clear=GetDlgItem(GetParent(editor),ShortcutClearID(GetDlgCtrlID(editor)));if(!clear)return;bool recording=recordingShortcut==editor;SetWindowTextW(clear,recording?(context.english?L"Cancel recording":L"取消录入"):(context.english?L"Clear shortcut":L"清除快捷键"));EnableWindow(clear,!busy&&!shortcutBefore&&(recording||SendMessageW(editor,HKM_GETHOTKEY,0,0)!=0));InvalidateRect(clear,nullptr,FALSE);
}
void EndShortcutRecording(HWND editor,bool restore){
    if(recordingShortcut==editor){recordingShortcut=nullptr;if(restore)SendMessageW(editor,HKM_SETHOTKEY,recordingOriginal,0);}
    RefreshShortcutClear(editor);InvalidateRect(editor,nullptr,FALSE);
}
void BeginShortcutRecording(HWND editor){
    if(recordingShortcut==editor||shortcutBefore||busy)return;if(recordingShortcut)EndShortcutRecording(recordingShortcut,true);recordingOriginal=static_cast<WORD>(SendMessageW(editor,HKM_GETHOTKEY,0,0));recordingShortcut=editor;SendMessageW(editor,HKM_SETHOTKEY,0,0);RefreshShortcutClear(editor);InvalidateRect(editor,nullptr,FALSE);
}
void CenterShortcutCaret(HWND editor){
    GUITHREADINFO info{sizeof(info)};RECT field{};POINT position{};
    if(GetGUIThreadInfo(GetCurrentThreadId(),&info)&&info.hwndCaret==editor&&GetClientRect(editor,&field)&&GetCaretPos(&position)){
        const auto y=(field.bottom-(info.rcCaret.bottom-info.rcCaret.top))/2;
        if(position.y!=y)SetCaretPos(position.x,y);
    }
}
LRESULT CALLBACK HoverProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    int controlID=GetDlgCtrlID(hwnd);
    if(IsShortcutClear(controlID)){
        auto editor=GetDlgItem(GetParent(hwnd),ShortcutEditorForClear(controlID));
        if(msg==WM_LBUTTONDOWN&&recordingShortcut==editor){cancelledShortcutClick=hwnd;EndShortcutRecording(editor,true);return 0;}
        if(msg==WM_LBUTTONUP&&cancelledShortcutClick==hwnd){cancelledShortcutClick=nullptr;return 0;}
    }
    if(IsShortcutEditor(controlID)){
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT rect{};GetClientRect(hwnd,&rect);Fill(dc,rect,palette.surface);ui::Box(dc,rect,palette.surface,recordingShortcut==hwnd?palette.accent:palette.line,Scale(hwnd,6));
            auto key=static_cast<WORD>(SendMessageW(hwnd,HKM_GETHOTKEY,0,0));std::wstring value;if(key){if(HIBYTE(key)&HOTKEYF_CONTROL)value+=L"Ctrl+";if(HIBYTE(key)&HOTKEYF_ALT)value+=L"Alt+";if(HIBYTE(key)&HOTKEYF_SHIFT)value+=L"Shift+";wchar_t name[80]{};GetKeyNameTextW(static_cast<LONG>((MapVirtualKeyW(LOBYTE(key),MAPVK_VK_TO_VSC)<<16)|((HIBYTE(key)&HOTKEYF_EXT)?1u<<24:0)),name,80);value+=name;}else value=recordingShortcut==hwnd?(context.english?L"Press shortcut":L"请按快捷键"):(context.english?L"Not set":L"未设置");
            if(controlID>=2000&&controlID<2256){
                int width=MulDiv(rect.right,96,GetDpiForWindow(hwnd));
                if(key){std::vector<std::wstring> parts;size_t start=0;while(start<value.size()){auto end=value.find(L'+',start);parts.push_back(value.substr(start,end==value.npos?end:end-start));if(end==value.npos)break;start=end+1;}
                    int x=8;for(const auto& part:parts){int cap=part==L"Ctrl"?30:part==L"Shift"?34:part==L"Alt"?26:std::min(42,14+static_cast<int>(part.size())*6);Box(dc,{x,5,x+cap,27},palette.canvas,palette.line,4);T(dc,part,{x,5,x+cap,27},10,palette.ink,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE);x+=cap+4;}}
                else{rect.left+=Scale(hwnd,8);rect.right-=Scale(hwnd,28);Text(dc,value,rect,12,palette.secondary,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);}
                Glyph(dc,L"edit",width-24,8,16);
            }else{rect.left+=Scale(hwnd,10);rect.right-=Scale(hwnd,10);Text(dc,value,rect,13,key?palette.ink:palette.secondary,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);}EndPaint(hwnd,&ps);return 0;}
        if(msg==WM_GETDLGCODE&&(wp==VK_ESCAPE||wp==VK_DELETE||wp==VK_RETURN))return DLGC_WANTALLKEYS;
        if(msg==WM_LBUTTONDOWN){SetFocus(hwnd);BeginShortcutRecording(hwnd);return 0;}
        if(msg==WM_SETFOCUS){if(!rendering)EnsureVisible(hwnd);auto result=DefSubclassProc(hwnd,msg,wp,lp);BeginShortcutRecording(hwnd);CenterShortcutCaret(hwnd);return result;}
        if(msg==WM_KILLFOCUS){EndShortcutRecording(hwnd,true);return DefSubclassProc(hwnd,msg,wp,lp);}
        if((msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN)&&(wp==VK_ESCAPE||wp==VK_DELETE)){EndShortcutRecording(hwnd,true);if(wp==VK_DELETE)SendMessageW(mainWindow,WM_COMMAND,ShortcutClearID(controlID),0);return 0;}
        if((msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN)&&!recordingShortcut){if(wp==VK_RETURN||wp==VK_SPACE)BeginShortcutRecording(hwnd);return 0;}
        if(msg==WM_KEYUP||msg==WM_SYSKEYUP){auto result=DefSubclassProc(hwnd,msg,wp,lp);CenterShortcutCaret(hwnd);auto key=static_cast<WORD>(SendMessageW(hwnd,HKM_GETHOTKEY,0,0));if(recordingShortcut==hwnd&&LOBYTE(key)&&wp!=VK_CONTROL&&wp!=VK_MENU&&wp!=VK_SHIFT){EndShortcutRecording(hwnd,false);SendMessageW(mainWindow,WM_COMMAND,ShortcutSaveID(controlID),0);}InvalidateRect(hwnd,nullptr,FALSE);return result;}
        if(msg==HKM_SETHOTKEY||msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN){auto result=DefSubclassProc(hwnd,msg,wp,lp);CenterShortcutCaret(hwnd);InvalidateRect(hwnd,nullptr,FALSE);return result;}
        if(msg==WM_NCDESTROY&&recordingShortcut==hwnd)recordingShortcut=nullptr;
    }
    if(msg==WM_MOUSELEAVE||msg==WM_NCDESTROY||(msg==WM_SHOWWINDOW&&!wp)){
        if(hoveredControl==hwnd)ClearControlHover();
        if(pressedHomeTile==hwnd){
            // Disabling a tile during launch can send a leave without any pointer movement.
            RECT bounds{};POINT cursor{};
            if(msg!=WM_MOUSELEAVE||!GetWindowRect(hwnd,&bounds)||!GetCursorPos(&cursor)||!PtInRect(&bounds,cursor))
                pressedHomeTile=nullptr;
        }
    }
    if(msg==WM_ENABLE&&wp&&pressedHomeTile==hwnd){
        RECT bounds{};POINT cursor{};
        if(GetWindowRect(hwnd,&bounds)&&GetCursorPos(&cursor)&&!PtInRect(&bounds,cursor))pressedHomeTile=nullptr;
    }
    if(page==Home&&HomeTileAppID(controlID)){
        if(msg==WM_MOUSEMOVE&&hwnd!=homeDrag.tile){
            if(pressedHomeTile==hwnd){
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&track);
                return 0;
            }
            pressedHomeTile=nullptr;
        }
        if(msg==WM_KEYDOWN&&IsWindowVisible(homeScrollBar)){
            switch(wp){
            case VK_PRIOR:case VK_NEXT:case VK_HOME:case VK_END:
                return SendMessageW(mainWindow,WM_VSCROLL,wp==VK_PRIOR?SB_PAGEUP:wp==VK_NEXT?SB_PAGEDOWN:wp==VK_HOME?SB_TOP:SB_BOTTOM,reinterpret_cast<LPARAM>(homeScrollBar));
            }
        }
        if(controlID==ColorPickerTile&&wp==VK_RETURN){
            if(msg==WM_GETDLGCODE)return DLGC_WANTALLKEYS;
            if(msg==WM_KEYDOWN)return 0;
            if(msg==WM_KEYUP){SendMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(controlID,BN_CLICKED),reinterpret_cast<LPARAM>(hwnd));return 0;}
        }
        if(msg==WM_LBUTTONDOWN){PressHomeTile(hwnd,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});return 0;}
        if(homeDrag.tile==hwnd){
            if(msg==WM_MOUSEMOVE||msg==WM_LBUTTONUP){
                POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};MapWindowPoints(hwnd,mainWindow,&point,1);
                if(msg==WM_MOUSEMOVE){MoveHomeTile(point);return 0;}
                const bool moved=homeDrag.moving;
                int slot=HomeDropSlot(point);
                const int target=slot>=0?GetDlgCtrlID(homeDrag.slots[slot].window):0;
                const bool click=!moved&&homeDrag.source>=0&&PtInRect(&homeDrag.slots[homeDrag.source].bounds,point);
                ResetHomeDrag();
                try{
                    if(moved&&target&&target!=controlID)ReorderHome(controlID,target);
                    else if(click)SendMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(controlID,BN_CLICKED),reinterpret_cast<LPARAM>(hwnd));
                }catch(const std::exception& error){Notice(Wide(error.what()).c_str());}
                return 0;
            }
            if(msg==WM_GETDLGCODE&&wp==VK_ESCAPE)return DLGC_WANTALLKEYS;
            if(msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||(msg==WM_KEYDOWN&&wp==VK_ESCAPE)){ResetHomeDrag();return 0;}
        }
    }
    if(msg==WM_SETFOCUS&&!rendering&&GetParent(hwnd)==settingsPane) EnsureVisible(hwnd);
    if(msg==WM_KEYDOWN&&IsMyScrollKey(wp))return SendMessageW(settingsPane,msg,wp,lp);
    if(msg==WM_MOUSEMOVE&&page==Discover&&controlID>=1000&&controlID<1000+static_cast<int>(Catalog.size())){
        RECT client{};GetClientRect(hwnd,&client);
        const auto link=CatalogLinkBounds(MulDiv(client.bottom,96,GetDpiForWindow(hwnd)));
        const auto bounds=R(link.left,link.top,link.right,link.bottom);
        const bool inside=PtInRect(&bounds,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})!=FALSE;
        if(inside!=(hoveredDetailsLink==hwnd)){
            hoveredDetailsLink=inside?hwnd:nullptr;InvalidateRect(hwnd,&bounds,FALSE);
        }
    }
    if(msg==WM_MOUSEMOVE&&hoveredControl!=hwnd){
        ClearControlHover();
        hoveredControl=hwnd;
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
        TrackMouseEvent(&track);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,HoverProc,1);
    return DefSubclassProc(hwnd,msg,wp,lp);
}
HWND Add(int id,const wchar_t* label,int x,int y,int w,int h,DWORD style=BS_OWNERDRAW,HWND parent=nullptr) {
    auto translated=HostLabel(label,context.english);auto hwnd=Button(parent?parent:mainWindow,id,translated.c_str(),x,y+(parent?0:44),w,h,style|WS_DISABLED);
    SendMessageW(hwnd,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE); SetWindowSubclass(hwnd,HoverProc,1,0); controls.push_back(hwnd);
    SetWindowSubclass(hwnd,IconButtonProc,2,0);
    if(parent && parent==settingsPane) paneControls.push_back({hwnd,y});
    const auto* homeApp=HomeTileAppID(id);
    if(id==207||id==208||id==404||id==FollowWechatButton||id==GiteeRepositoryButton||id==GitHubRepositoryButton||id==MinimizeWindowButton||id==CloseWindowButton||homeApp){if(!tooltips){tooltips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);SendMessageW(tooltips,TTM_SETMAXTIPWIDTH,0,Scale(mainWindow,360));}auto& tip=tooltipText[hwnd];tip=id==FollowWechatButton?(context.english?L"Show the WeChat QR code":L"显示公众号二维码"):translated;if(homeApp)tip+=L" · "+HomeShortcut(homeApp);TOOLINFOW tool{sizeof(tool)};tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tool.hwnd=mainWindow;tool.uId=reinterpret_cast<UINT_PTR>(hwnd);tool.lpszText=tip.data();SendMessageW(tooltips,TTM_ADDTOOL,0,reinterpret_cast<LPARAM>(&tool));}
    return hwnd;
}
bool ContainsText(const std::wstring& text,const std::wstring& term){return term.empty()||FindNLSStringEx(LOCALE_NAME_INVARIANT,FIND_FROMSTART|NORM_IGNORECASE,text.c_str(),static_cast<int>(text.size()),term.c_str(),static_cast<int>(term.size()),nullptr,nullptr,nullptr,0)>=0;}
bool Matches(const wchar_t* text) { bool result=ContainsText(text,query)||ContainsText(ui::Localize(text,true),query); if(result) ++matchCount; return result; }
void BuildHomeEntries(){
    for(const auto& app:AppOrder()){
        auto state=registeredApps.find(app);
        if(state==registeredApps.end()||!state->second.installed||
            (!state->second.enabled&&app!=reply::ID&&app!=inputsource::ID))continue;
        int id=0;
        for(int candidate:{10,11,12,13,14,15,16,17,18,19,21,22,23,24,25,26,ColorPickerTile}){
            const auto* mapped=HomeAppID(candidate);
            if(mapped&&app==mapped){id=candidate;break;}
        }
        auto imported=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& item){return item.id==app;});
        if(!id&&imported==importedApps.end())continue;
        auto catalog=std::find_if(Catalog.begin(),Catalog.end(),[&](const auto& item){return app==item.id;});
        auto name=catalog!=Catalog.end()?std::wstring(catalog->name):Wide(imported->name);
        homeEntries.push_back({id?id:700+static_cast<int>(imported-importedApps.begin()),name,HostLabel(name,true),Wide(app),catalog!=Catalog.end()?catalog->keywords:L""});
    }
}
void FilterHome(bool resized=false){
    std::vector<size_t> matches;
    for(size_t i=0;i<homeEntries.size();++i){
        const auto& entry=homeEntries[i];
        if(ContainsText(entry.name,query)||ContainsText(entry.english,query)||ContainsText(entry.stableID,query)||ContainsText(entry.keywords,query))matches.push_back(i);
    }
    homeResults=static_cast<int>(matches.size());
    if(!resized&&matches==filteredHome)return;
    ResetHomeDrag();
    if(matches!=filteredHome)firstHomeRow=0;
    for(auto i:filteredHome)if(std::find(matches.begin(),matches.end(),i)==matches.end())ShowWindow(homeEntries[i].window,SW_HIDE);
    constexpr int columns=3, top=121, header=44, bottomMargin=16;
    constexpr int tileHeight=70, rowGap=20, pitch=tileHeight+rowGap;
    const int available=std::max(1,MulDiv(renderedClient.cy,96,GetDpiForWindow(mainWindow))-header-top-bottomMargin);
    const int rows=(homeResults+columns-1)/columns;
    const int visibleRows=std::max(1,(available+rowGap)/pitch);
    firstHomeRow=std::clamp(firstHomeRow,0,std::max(0,rows-visibleRows));
    if(rows>visibleRows){
        if(!homeScrollBar)homeScrollBar=CreateHostScrollBar(mainWindow);
        SetWindowPos(homeScrollBar,nullptr,Scale(mainWindow,contentRight+6),Scale(mainWindow,header+top),
                     Scale(mainWindow,16),Scale(mainWindow,available),SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
        SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS,0,rows-1,static_cast<UINT>(visibleRows),firstHomeRow};
        SetScrollInfo(homeScrollBar,SB_CTL,&info,TRUE);
    }else if(homeScrollBar)ShowWindow(homeScrollBar,SW_HIDE);
    const int width=(contentRight-246-20)/columns;
    for(size_t slot=0;slot<matches.size();++slot){
        auto& entry=homeEntries[matches[slot]];
        const int row=static_cast<int>(slot/columns)-firstHomeRow;
        if(row<0||row>=visibleRows){
            if(entry.window)ShowWindow(entry.window,SW_HIDE);
            continue;
        }
        const int x=246+static_cast<int>(slot%columns)*(width+10),y=top+row*pitch;
        if(!entry.window){
            entry.window=Add(entry.id,entry.name.c_str(),x,y,width,tileHeight,BS_OWNERDRAW|BS_NOTIFY|WS_CLIPSIBLINGS);
            if(!rendering)EnableWindow(entry.window,!busy);
        }else SetWindowPos(entry.window,nullptr,Scale(mainWindow,x),Scale(mainWindow,y+header),Scale(mainWindow,width),Scale(mainWindow,tileHeight),
                           SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
    }
    filteredHome=std::move(matches);
    InvalidateRect(mainWindow,nullptr,FALSE);
}
void ScrollHome(int row){
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE};
    GetScrollInfo(homeScrollBar,SB_CTL,&info);
    row=std::clamp(row,0,info.nMax+1-static_cast<int>(info.nPage));
    if(row==firstHomeRow)return;
    const auto focus=GetFocus();
    const auto focused=std::find_if(filteredHome.begin(),filteredHome.end(),[&](size_t i){return focus&&homeEntries[i].window==focus;});
    const int slot=focused==filteredHome.end()?-1:static_cast<int>(focused-filteredHome.begin());
    const int shift=row-firstHomeRow;
    firstHomeRow=row;
    FilterHome(true);
    if(slot>=0&&!IsWindowVisible(focus)){
        const int target=std::clamp(slot+shift*3,0,homeResults-1);
        SetFocus(homeEntries[filteredHome[target]].window);
    }
    ui::RevealScrollBar(homeScrollBar);
}
void ApplyHomeQuery(){
    FilterHome();
    if(auto clear=GetDlgItem(mainWindow,240))ShowWindow(clear,query.empty()?SW_HIDE:SW_SHOWNA);
    RECT area{};GetClientRect(search,&area);
    SetWindowPos(search,nullptr,0,0,Scale(mainWindow,query.empty()?180:148),area.bottom,
        SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
}
void ActivateHomeQuery(){
    if(query.empty()||filteredHome.size()!=1)return;
    const auto& match=homeEntries[filteredHome.front()];
    if(!IsWindowEnabled(match.window))return;
    SendMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(match.id,BN_CLICKED),reinterpret_cast<LPARAM>(match.window));
}
void ScrollSettings(int value,int preferred=-1) {
    const int previous=scrollY;
    const int bottom=std::max(0,settingsHeight-paneHeight);
    scrollY=std::clamp(value,0,bottom);
    // Move the controls together. SettingsProc paints the backdrop and children after this update.
    constexpr UINT flags=SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_NOCOPYBITS;
    const auto moveControls=[&](HDWP* batch){
        for(auto [hwnd,y]:paneControls){
            RECT rect{};
            GetWindowRect(hwnd,&rect);
            MapWindowPoints(nullptr,settingsPane,reinterpret_cast<POINT*>(&rect),2);
            const int top=Scale(mainWindow,y-scrollY);
            if(rect.top==top)continue;
            if(!batch)SetWindowPos(hwnd,nullptr,rect.left,top,0,0,flags);
            else if(!(*batch=DeferWindowPos(*batch,hwnd,nullptr,rect.left,top,0,0,flags)))break;
        }
    };
    if(!paneControls.empty()){
        auto batch=BeginDeferWindowPos(static_cast<int>(paneControls.size()));
        if(batch)moveControls(&batch);
        if(!batch||!EndDeferWindowPos(batch))moveControls(nullptr);
    }
    for(auto& [id,hint]:inputRuleHints){TOOLINFOW tool{sizeof(tool)};tool.hwnd=settingsPane;tool.uId=id;auto rect=hint.first;tool.rect=R(rect.left,rect.top-scrollY,rect.right,rect.bottom-scrollY);SendMessageW(tooltips,TTM_NEWTOOLRECT,0,reinterpret_cast<LPARAM>(&tool));}
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};
    info.nMin=0; info.nMax=std::max(0,settingsHeight-1); info.nPage=paneHeight; info.nPos=scrollY;
    if(settingsScrollBar){
        SetScrollInfo(settingsScrollBar,SB_CTL,&info,FALSE);
        if(!rendering&&previous!=scrollY)ui::RevealScrollBar(settingsScrollBar);
    }
    if(preferred>=0&&static_cast<size_t>(preferred)<sectionOffsets.size()&&
        sectionOffsets[preferred]<scrollY+paneHeight&&
        (static_cast<size_t>(preferred+1)==sectionOffsets.size()||sectionOffsets[preferred+1]>scrollY))section=preferred;
    else if(bottom>0&&scrollY==bottom&&!sectionOffsets.empty())section=static_cast<int>(sectionOffsets.size()-1);
    else{
        section=0;
        for(size_t i=0;i<sectionOffsets.size();++i)if(scrollY+28>=sectionOffsets[i])section=static_cast<int>(i);
    }
    for(auto hwnd:controls) if(GetDlgCtrlID(hwnd)>=250&&GetDlgCtrlID(hwnd)<=255) InvalidateRect(hwnd,nullptr,FALSE);
    RedrawWindow(settingsPane,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void EnsureVisible(HWND control) {
    RECT rect; GetWindowRect(control,&rect); MapWindowPoints(nullptr,settingsPane,reinterpret_cast<POINT*>(&rect),2);
    int top=MulDiv(rect.top,96,GetDpiForWindow(mainWindow)),bottom=MulDiv(rect.bottom,96,GetDpiForWindow(mainWindow));
    if(top<0) ScrollSettings(scrollY+top-8); else if(bottom>paneHeight) ScrollSettings(scrollY+bottom-paneHeight+8);
}
LRESULT ReplyListNotification(NMHDR*);
LRESULT CALLBACK SettingsProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_ERASEBKGND) return 1;
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps; auto dc=BeginPaint(hwnd,&ps); RECT rect; GetClientRect(hwnd,&rect);
        auto buffer=CreateCompatibleDC(dc); auto bitmap=CreateCompatibleBitmap(dc,std::max(1L,rect.right),std::max(1L,rect.bottom)); auto old=SelectObject(buffer,bitmap);
        hostBackdrop.Draw(buffer,mainWindow,hwnd,context); SetViewportOrgEx(buffer,0,-Scale(mainWindow,scrollY),nullptr);
        for(auto& surface:surfaces) {if(surface.divider)Fill(buffer,R(surface.rect.left,surface.rect.top,surface.rect.right,surface.rect.bottom),surface.fill);else Box(buffer,surface.rect,surface.fill,palette.line,surface.radius);}
        for(const auto& glyph:settingsGlyphs)Glyph(buffer,glyph.name,glyph.x,glyph.y,glyph.size,true);
        for(const auto& icon:settingsAppIcons)DrawIconEx(buffer,Scale(hwnd,icon.x),Scale(hwnd,icon.y),icon.icon,Scale(hwnd,28),Scale(hwnd,28),0,nullptr,DI_NORMAL);
        for(auto& copy:copies) T(buffer,copy.text,copy.rect,copy.size,copy.color,copy.bold,copy.flags);
        SetViewportOrgEx(buffer,0,0,nullptr); BitBlt(dc,0,0,rect.right,rect.bottom,buffer,0,0,SRCCOPY);
        SelectObject(buffer,old); DeleteObject(bitmap); DeleteDC(buffer); EndPaint(hwnd,&ps); return 0;
    }
    if(msg==WM_KEYDOWN){if(wp==VK_HOME)ScrollSettings(0);else if(wp==VK_END)ScrollSettings(settingsHeight);else if(wp==VK_NEXT)ScrollSettings(scrollY+paneHeight);else if(wp==VK_PRIOR)ScrollSettings(scrollY-paneHeight);else if(wp==VK_DOWN)ScrollSettings(scrollY+36);else if(wp==VK_UP)ScrollSettings(scrollY-36);else return DefWindowProcW(hwnd,msg,wp,lp);return 0;}
    if(msg==WM_LBUTTONDOWN&&settingsSearch&&hwnd==settingsPane){
        const auto& row=settingsSearchBounds;
        const auto bounds=R(row.left,row.top-scrollY,row.right,row.bottom-scrollY);
        if(PtInRect(&bounds,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})){SetFocus(settingsSearch);return 0;}
    }
    if(msg==WM_MOUSEWHEEL) {
        const int delta=GET_WHEEL_DELTA_WPARAM(wp);
        ScrollSettings(scrollY-MulDiv(delta,72,WHEEL_DELTA));
        return 0;
    }
    if(msg==WM_VSCROLL) {
        int value=scrollY; auto action=LOWORD(wp);
        if(action==SB_ENDSCROLL)return 0;
        if(action==SB_LINEUP) value-=36; if(action==SB_LINEDOWN) value+=36;
        if(action==SB_PAGEUP) value-=paneHeight; if(action==SB_PAGEDOWN) value+=paneHeight;if(action==SB_TOP)value=0;if(action==SB_BOTTOM)value=settingsHeight;
        if(action==SB_THUMBTRACK&&settingsScrollBar)value=GetScrollPos(settingsScrollBar,SB_CTL);
        ScrollSettings(value); return 0;
    }
    if(msg==WM_NOTIFY)return ReplyListNotification(reinterpret_cast<NMHDR*>(lp));
    if(msg==WM_HSCROLL||msg==WM_COMMAND||msg==WM_DRAWITEM||msg==WM_MEASUREITEM||msg==WM_CTLCOLOREDIT||msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLORLISTBOX) return SendMessageW(mainWindow,msg,wp,lp);
    return DefWindowProcW(hwnd,msg,wp,lp);
}
#include "host_reply.inc"
std::map<int,bool> toggleValues;
#include "host_settings.inc"
#include "host_details.inc"
#include "host_statistics.inc"
void RefreshControlAvailability(){
    for(auto control:controls){int id=GetDlgCtrlID(control);EnableWindow(control,id==MinimizeWindowButton||id==CloseWindowButton||(id==404&&HostUpdateActive())||(!busy&&!settingUnavailable.contains(id)&&!(shortcutBefore&&(IsShortcutEditor(id)||IsShortcutClear(id)))));}
    for(const auto& [id,item]:shortcutEditors){(void)id;RefreshShortcutClear(item.first);}
}
void RenderPage() {
    ResetHomeDrag();
    CloseWechatPopover();
    if(rendering||!font) return;pageRefreshPending=false;KillTimer(mainWindow,74);rendering=true;matchCount=0;
    if(page!=CaptureSettings){captureSettingsSource={};captureSettingsBackground={};captureSettingsPreview={};}
    // Keep the previous frame until controls, scroll positions and focus are ready.
    // WM_SETREDRAW changes WS_VISIBLE, so never enable it for a hidden host.
    struct PageRedraw {
        HWND window;bool visible;
        PageRedraw(HWND hwnd):window(hwnd),visible(IsWindowVisible(hwnd)!=FALSE){if(visible)SendMessageW(window,WM_SETREDRAW,FALSE,0);}
        ~PageRedraw(){rendering=false;if(visible){SendMessageW(window,WM_SETREDRAW,TRUE,0);RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME|RDW_ALLCHILDREN|RDW_UPDATENOW);}}
    } redraw(mainWindow);
    bool ruleFocused=inputRuleSearch&&GetFocus()==inputRuleSearch;DWORD ruleStart=0,ruleEnd=0;if(ruleFocused)SendMessageW(inputRuleSearch,EM_GETSEL,reinterpret_cast<WPARAM>(&ruleStart),reinterpret_cast<LPARAM>(&ruleEnd));inputRuleSearch=nullptr;
    settingsSearch=nullptr;
    toggleValues.clear();
    std::wstring previousSection;
    if(renderedPage==page&&(page!=ImportedSettings||renderedImportedID==importedID)&&static_cast<size_t>(section)<sectionNames.size())previousSection=sectionNames[section];
    std::map<std::string,WORD> candidateShortcuts;std::string focusedShortcut;bool wasRecording=recordingShortcut!=nullptr;WORD originalRecording=recordingOriginal;
    if(renderedPage==page&&(page!=ImportedSettings||renderedImportedID==importedID))for(const auto& [id,item]:shortcutEditors){(void)id;if(IsWindow(item.first)){candidateShortcuts[item.second]=static_cast<WORD>(SendMessageW(item.first,HKM_GETHOTKEY,0,0));if(GetFocus()==item.first)focusedShortcut=item.second;}}
    if(feedbackBody){feedbackDraft=ControlText(feedbackBody);contactDraft=ControlText(feedbackContact);feedbackKind=static_cast<int>(SendMessageW(feedbackType,CB_GETCURSEL,0,0));}
    feedbackBody=nullptr; feedbackContact=nullptr; feedbackType=nullptr;
    replySearch=replyGroup=replyList=nullptr;
    if(tooltips){DestroyWindow(tooltips);tooltips=nullptr;}tooltipText.clear();inputRuleHints.clear();
    for(auto hwnd:controls) if(IsWindow(hwnd)) DestroyWindow(hwnd); controls.clear(); ClearControlHover(); settingUnavailable.clear(); paneControls.clear();copies.clear();surfaces.clear();settingsGlyphs.clear();for(auto& item:settingsAppIcons)DestroyIcon(item.icon);settingsAppIcons.clear();sectionOffsets.clear();sectionNames.clear();search=nullptr;
    settingsScrollBar=nullptr;
    if(settingsPane) { DestroyWindow(settingsPane); settingsPane=nullptr; }
    statisticsPane=statisticsScrollBar=nullptr;
    homeEntries.clear();filteredHome.clear();
    if(homeScrollBar){DestroyWindow(homeScrollBar);homeScrollBar=nullptr;}
    firstHomeRow=0;
    RECT client; GetClientRect(mainWindow,&client); renderedClient={client.right,client.bottom};int width=MulDiv(client.right,96,GetDpiForWindow(mainWindow)),height=MulDiv(client.bottom,96,GetDpiForWindow(mainWindow))-44; contentRight=width-38;
    const int footer=FooterTop(height),repoTop=footer+FooterRowHeight+(FooterRowHeight-FooterLinkSize)/2;
    footerLinksX=FooterLeft+FooterIconSize+2*FooterLinkGap+CatalogLabel(FooterRepositoryLabel(),12).cx;
    Add(FollowWechatButton,context.english?L"WeChat: AI造物说":L"公众号：AI造物说",FooterLeft,footer,140,FooterRowHeight);
    Add(GiteeRepositoryButton,context.english?L"View source on Gitee":L"在 Gitee 查看源码",footerLinksX,repoTop,FooterLinkSize,FooterLinkSize);
    Add(GitHubRepositoryButton,context.english?L"View source on GitHub":L"在 GitHub 查看源码",footerLinksX+FooterLinkSize+FooterLinkGap,repoTop,FooterLinkSize,FooterLinkSize);
    if(availableUpdate){
        const auto label=HostUpdateActive()?(context.english?L"View update progress":L"查看更新进度"):
            !updateInstaller.empty()?(context.english?L"Resume update":L"继续更新"):
            (context.english?L"Update to ZBox ":L"升级到 ZBox ")+Wide(availableUpdate->version);
        Add(404,label.c_str(),FooterRight-FooterRowHeight,footer+2*FooterRowHeight,FooterRowHeight,FooterRowHeight);
    }
    Add(207,L"关于我们",width-156,-38,32,32);Add(208,L"通用设置",width-116,-38,32,32);
    Add(MinimizeWindowButton,L"最小化",width-80,-38,32,32);Add(CloseWindowButton,L"关闭窗口",width-44,-38,32,32);
    Add(200,L"首页",15,97,178,44);Add(201,L"发现",15,146,178,44);Add(206,L"统计",15,195,178,44);Add(202,L"我的",15,244,178,44);
    if(page==Home) {
        BuildHomeEntries();
        FilterHome();
    } else if(page==My) {
        constexpr int appsTop=361,scrollBarGap=10,scrollBarWidth=16;
        const auto appsTitle=SettingsText(L"已启用的应用",L"Enabled apps");
        paneWidth=contentRight-246;
        paneHeight=std::max(1,height);
        settingsPane=CreateWindowExW(WS_EX_CONTROLPARENT,L"ZboxSettingsPane",appsTitle.c_str(),
            WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,Scale(mainWindow,246),Scale(mainWindow,44),
            Scale(mainWindow,paneWidth+scrollBarGap+scrollBarWidth),Scale(mainWindow,paneHeight),
            mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
        Check(settingsPane!=nullptr,"My page scroll pane");

        const int half=(paneWidth-12)/2;
        Add(203,L"通用设置",0,151,half,90,BS_OWNERDRAW,settingsPane);
        Add(212,L"关于我们",half+12,151,half,90,BS_OWNERDRAW,settingsPane);
        Add(205,L"发现更多",paneWidth-108,271,108,30,BS_OWNERDRAW,settingsPane);
        CopyAt(L"我的",0,31,paneWidth,42,27,palette.ink,true);
        CopyAt(L"管理你的轻应用，把工具调成顺手的样子。",0,78,paneWidth,25,13,palette.secondary);
        CopyAt(L"设置与关于",0,111,paneWidth,30,18,palette.ink,true);
        const auto dpi=GetDpiForWindow(mainWindow);
        auto dc=GetDC(settingsPane);
        auto headingFont=Font(18,true,dpi);auto previous=SelectObject(dc,headingFont);
        SIZE extent{};GetTextExtentPoint32W(dc,appsTitle.c_str(),static_cast<int>(appsTitle.size()),&extent);
        SelectObject(dc,previous);DeleteObject(headingFont);ReleaseDC(settingsPane,dc);
        const int countLeft=MulDiv(extent.cx,96,dpi)+8;
        CopyAt(appsTitle,0,271,countLeft,30,18,palette.ink,true);

        int cardWidth=(paneWidth-24)/3,column=0;
        for(const auto& app:AppOrder()){
            const auto state=registeredApps.find(app);
            if(state==registeredApps.end()||!state->second.enabled)continue;
            int id=app=="official.screenshot"?210:app=="official.pin"?211:app=="official.capture-pin"?214:0;std::wstring name;
            if(id)name=id==210?L"屏幕截图":id==211?L"贴图展示":L"截屏贴图";
            else{auto item=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& value){return value.id==app;});if(item==importedApps.end())continue;id=800+static_cast<int>(item-importedApps.begin());name=Wide(item->name);}
            Add(id,name.c_str(),column%3*(cardWidth+12),appsTop+column/3*108,cardWidth,96,BS_OWNERDRAW,settingsPane);++column;
        }
        CopyAt(std::to_wstring(column)+SettingsText(L" 个",column==1?L" app":L" apps"),countLeft,271,paneWidth,30,12,palette.secondary);
        if(!column)CopyAt(SettingsText(L"暂无已启用的应用，可前往发现页启用。",L"No enabled apps. Go to Discover to enable one."),0,appsTop,paneWidth,60,14,palette.secondary,false,DT_CENTER|DT_VCENTER|DT_WORDBREAK);
        settingsHeight=appsTop+(column?((column-1)/3)*108+96:60)+24;
        if(settingsHeight>paneHeight)settingsScrollBar=CreateHostScrollBar(settingsPane,Scale(mainWindow,scrollBarWidth));
        ScrollSettings(scrollY);
    } else if(page==Discover) {
        catalogLinkWidth=25+CatalogLabel(SettingsText(L"查看详情",L"Details"),13).cx;
        const wchar_t* categories[]={L"全部",L"办公效率",L"研发设计",L"内容创作",L"生活日常"};int chipX=246;
        for(int i=0;i<5;++i){int count=0;for(const auto& app:Catalog)if(!i||app.category==i)++count;auto label=ui::Localize(categories[i],context.english)+L" "+std::to_wstring(count);int chipWidth=CatalogLabel(label,13).cx+28;Add(260+i,label.c_str(),chipX,121,chipWidth,36);chipX+=chipWidth+8;}
        catalogMatches.clear();for(auto id:DiscoveryOrder)for(size_t i=0;i<Catalog.size();++i){const auto& app=Catalog[i];if(std::string_view(app.id)!=id||(marketFilter&&app.category!=marketFilter))continue;if(ContainsText(app.name,query)||ContainsText(HostLabel(app.name,true),query)||ContainsText(Wide(app.id),query)||ContainsText(CatalogSummary(app),query)||ContainsText(app.keywords,query))catalogMatches.push_back(i);}marketResults=static_cast<int>(catalogMatches.size());
        paneWidth=contentRight-246;paneHeight=std::max(180,height-224);settingsPane=CreateWindowExW(WS_EX_CONTROLPARENT,L"ZboxSettingsPane",L"轻应用目录",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,Scale(mainWindow,246),Scale(mainWindow,224),Scale(mainWindow,paneWidth),Scale(mainWindow,paneHeight),mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);Check(settingsPane!=nullptr,"Catalog scroll pane");
        settingsScrollBar=CreateHostScrollBar(settingsPane);
        paneWidth=HostScrollBodyWidth(settingsPane);int cardWidth=(paneWidth-32)/3;
        // One logical pixel at the end absorbs independent position/size rounding at fractional DPI.
        int rowY=0;for(size_t first=0;first<catalogMatches.size();first+=3){int rowHeight=170;auto end=std::min(first+3,catalogMatches.size());for(auto slot=first;slot<end;++slot)rowHeight=std::max(rowHeight,CatalogCardHeight(Catalog[catalogMatches[slot]],cardWidth));for(auto slot=first;slot<end;++slot){auto index=catalogMatches[slot];Add(1000+static_cast<int>(index),Catalog[index].name,static_cast<int>(slot-first)*(cardWidth+16),rowY,cardWidth,rowHeight,BS_OWNERDRAW,settingsPane);}rowY+=rowHeight+16;}settingsHeight=std::max(0,rowY-16)+(marketResults?1:0);ScrollSettings(scrollY);
        if(!marketResults)CopyAt(L"未找到匹配的轻应用，请尝试其他关键词。",0,0,paneWidth,60,14,palette.secondary,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    } else if(page==Details){
        BuildDetails(width,height);
    } else if(page==About||page==Feedback) {
        Add(204,L"返回我的",246,29,184,30);
        if(page==About){
            const int center=(246+contentRight)/2;
            Add(290,L"访问官网",center-145,296,140,32);
            Add(403,UpdateCheckLabel().c_str(),center+5,296,140,32);
            const wchar_t* contacts[]={context.english?L"WeChat: zhidapro":L"微信: zhidapro",
                context.english?L"Email: 380558146@qq.com":L"邮箱: 380558146@qq.com",
                context.english?L"WeChat Official Account: AI造物说":L"公众号：AI造物说"};
            auto dc=GetDC(mainWindow);auto previousFont=SelectObject(dc,font);
            const int gap=Scale(mainWindow,12);
            std::array<int,3> widths{};int total=2*gap;
            for(size_t i=0;i<widths.size();++i){
                SIZE size{};GetTextExtentPoint32W(dc,contacts[i],lstrlenW(contacts[i]),&size);
                widths[i]=size.cx+Scale(mainWindow,4);total+=widths[i];
            }
            SelectObject(dc,previousFont);ReleaseDC(mainWindow,dc);
            int x=Scale(mainWindow,center)-total/2;
            for(size_t i=0;i<widths.size();++i){
                auto field=CreateWindowExW(0,L"EDIT",contacts[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_CENTER|ES_READONLY,
                    x,Scale(mainWindow,388),widths[i],Scale(mainWindow,20),
                    mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
                SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
                SendMessageW(field,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
                controls.push_back(field);
                x+=widths[i]+gap;
            }
        }
        if(page==Feedback) {
            int end=std::min(contentRight,1046);
            auto edit=[&](const wchar_t* text,int x,int y,int width,int height,DWORD style,int id) {
                auto control=CreateWindowExW(0,L"EDIT",text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,Scale(mainWindow,x),Scale(mainWindow,y+44),Scale(mainWindow,width),Scale(mainWindow,height),mainWindow,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
                ImmAssociateContextEx(control,nullptr,IACE_DEFAULT); SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE); SendMessageW(control,EM_SETLIMITTEXT,1024*1024,0); controls.push_back(control); return control;
            };
            feedbackType=CreateWindowExW(0,WC_COMBOBOXW,L"反馈类型",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST,Scale(mainWindow,272),Scale(mainWindow,292),Scale(mainWindow,220),Scale(mainWindow,140),mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
            ui::ThemeNativeScrollControl(feedbackType,context);
            for(auto label:{L"问题反馈",L"功能建议",L"使用体验"}){auto translated=HostLabel(label,context.english);SendMessageW(feedbackType,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(translated.c_str()));} SendMessageW(feedbackType,CB_SETCURSEL,feedbackKind,0); SendMessageW(feedbackType,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE); controls.push_back(feedbackType);
            feedbackBody=edit(feedbackDraft.c_str(),272,306,end-298,150,ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL,282); SendMessageW(feedbackBody,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"请描述使用场景、遇到的问题，或你希望改进的地方。"));
            ui::ThemeNativeScrollControl(feedbackBody,context);
            feedbackContact=edit(contactDraft.c_str(),272,504,end-298,28,ES_AUTOHSCROLL,283); SendMessageW(feedbackContact,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"邮箱，方便我们与你联系"));
            Add(281,L"保存反馈草稿",end-176,566,150,32);
        }
    } else if(page==Statistics) {
        BuildStatistics(height);
    } else {
        Add(204,settingsReturnPage==Home&&page!=General?L"返回首页":L"返回我的",246,29,184,30);
        paneWidth=contentRight-420; paneHeight=std::max(1,height-186);
        settingsPane=CreateWindowExW(WS_EX_CONTROLPARENT,L"ZboxSettingsPane",L"设置内容",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,Scale(mainWindow,420),Scale(mainWindow,218),Scale(mainWindow,paneWidth),Scale(mainWindow,paneHeight),mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
        Check(settingsPane!=nullptr,"Settings scroll pane");
        paneWidth=HostScrollBodyWidth(settingsPane);
        SettingsContent();
        if(settingsHeight>paneHeight)settingsScrollBar=CreateHostScrollBar(settingsPane);
        for(size_t i=0;i<sectionNames.size();++i)Add(250+static_cast<int>(i),sectionNames[i].c_str(),246,174+static_cast<int>(i)*50,136,44);
        auto active=std::find(sectionNames.begin(),sectionNames.end(),previousSection);
        ScrollSettings(scrollY,active==sectionNames.end()?-1:static_cast<int>(active-sectionNames.begin()));
    }
    if((page>=3&&page<=5)||page==CapturePinSettings||page==ImportedSettings||page==Discover||page==Home) {
        const bool settingsHeader=page!=Discover&&page!=Home;
        const int sx=contentRight-220,sy=settingsHeader?100:32,inset=settingsHeader?32:28;
        auto dc=GetDC(mainWindow);auto oldFont=SelectObject(dc,font);TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);SelectObject(dc,oldFont);ReleaseDC(mainWindow,dc);
        int editHeight=metrics.tmHeight;
        search=CreateWindowExW(0,L"EDIT",query.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,Scale(mainWindow,sx+inset),Scale(mainWindow,sy+44)+(Scale(mainWindow,30)-editHeight)/2,Scale(mainWindow,(query.empty()?208:176)-inset),editHeight,mainWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
        ImmAssociateContextEx(search,nullptr,IACE_DEFAULT); SendMessageW(search,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
        SendMessageW(search,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(ui::Localize(settingsHeader?L"搜索本页设置":L"搜索轻应用",context.english).c_str()));
        if(settingsHeader)SetWindowSubclass(search,SettingsSearchCueProc,1,0);
        controls.push_back(search);
        SetWindowSubclass(search,SearchProc,2,0);
        if(page==Home||!query.empty()){
            auto clear=Add(240,L"清除",contentRight-30,sy+3,24,24);
            if(query.empty())ShowWindow(clear,SW_HIDE);
        }
    }
    for(const auto& [id,item]:shortcutEditors){(void)id;auto found=candidateShortcuts.find(item.second);if(found!=candidateShortcuts.end())SendMessageW(item.first,HKM_SETHOTKEY,found->second,0);}
    rendering=false;renderedPage=page;renderedImportedID=importedID;
    if(!focusedShortcut.empty())for(const auto& [id,item]:shortcutEditors){(void)id;if(item.second==focusedShortcut){SetFocus(item.first);if(wasRecording){recordingOriginal=originalRecording;SendMessageW(item.first,HKM_SETHOTKEY,candidateShortcuts.at(item.second),0);}else{EndShortcutRecording(item.first,false);SendMessageW(item.first,HKM_SETHOTKEY,candidateShortcuts.at(item.second),0);}break;}}
    RefreshControlAvailability();UpdateHistoryTimer();
    if(ruleFocused&&inputRuleSearch){auto savedY=scrollY;SetFocus(inputRuleSearch);SendMessageW(inputRuleSearch,EM_SETSEL,ruleStart,ruleEnd);ScrollSettings(savedY);}
}
void Relayout() {
    if(rendering) return;
    auto focus=GetFocus(); int kind=focus==search&&search?1:focus==feedbackBody&&feedbackBody?3:focus==feedbackContact&&feedbackContact?4:focus==feedbackType&&feedbackType?5:0;
    int id=focus?GetDlgCtrlID(focus):0; DWORD start=0,end=0; int line=0;
    if(kind==1||kind==3||kind==4) { SendMessageW(focus,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end)); line=static_cast<int>(SendMessageW(focus,EM_GETFIRSTVISIBLELINE,0,0)); }
    wchar_t draft[128]{}; bool hasSearch=search!=nullptr; if(hasSearch) GetWindowTextW(search,draft,ARRAYSIZE(draft));
    RenderPage(); if(hasSearch&&search&&ControlText(search)!=draft) SetWindowTextW(search,draft);
    HWND target=kind==1?search:kind==3?feedbackBody:kind==4?feedbackContact:kind==5?feedbackType:nullptr;
    if(!kind&&id) for(auto control:controls) if(GetDlgCtrlID(control)==id) { target=control; break; }
    if(target) { SetFocus(target); if(kind==1||kind==3||kind==4) { SendMessageW(target,EM_SETSEL,start,end); SendMessageW(target,EM_LINESCROLL,0,line); } }
}
void RelayoutIfResized(){
    if(!IsWindowVisible(mainWindow)){pageRefreshPending=true;return;}
    RECT client{};GetClientRect(mainWindow,&client);
    if(pageRefreshPending){Relayout();return;}
    if(client.right==renderedClient.cx&&client.bottom==renderedClient.cy)return;
    if(page!=Home||!search){Relayout();return;}
    renderedClient={client.right,client.bottom};
    const auto dpi=GetDpiForWindow(mainWindow);
    const int width=MulDiv(client.right,96,dpi),height=MulDiv(client.bottom,96,dpi);
    contentRight=width-38;
    auto place=[&](HWND child,int x,int y){
        if(child)SetWindowPos(child,nullptr,Scale(mainWindow,x),Scale(mainWindow,y),0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
    };
    const int footer=FooterTop(height),repoTop=footer+FooterRowHeight+(FooterRowHeight-FooterLinkSize)/2;
    place(GetDlgItem(mainWindow,FollowWechatButton),FooterLeft,footer);
    place(GetDlgItem(mainWindow,GiteeRepositoryButton),footerLinksX,repoTop);
    place(GetDlgItem(mainWindow,GitHubRepositoryButton),footerLinksX+FooterLinkSize+FooterLinkGap,repoTop);
    place(GetDlgItem(mainWindow,404),FooterRight-FooterRowHeight,footer+2*FooterRowHeight);
    place(GetDlgItem(mainWindow,207),width-156,6);
    place(GetDlgItem(mainWindow,208),width-116,6);
    place(GetDlgItem(mainWindow,MinimizeWindowButton),width-80,6);
    place(GetDlgItem(mainWindow,CloseWindowButton),width-44,6);
    place(GetDlgItem(mainWindow,240),contentRight-30,79);
    RECT edit{};GetClientRect(search,&edit);
    SetWindowPos(search,nullptr,Scale(mainWindow,contentRight-192),Scale(mainWindow,76)+(Scale(mainWindow,30)-edit.bottom)/2,
        0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
    FilterHome(true);
}
void CatalogIcon(HDC dc,const std::string& id,bool hover,RECT rect){
    bool warm=context.skin==ui::Skin::Warm&&!ui::IsDark(context);
    auto skin=warm?std::string("minimal"):ui::IconSkin(context);
    ui::ImageFile(dc,ExeDirectory()/L"generated"/L"CatalogIcons"/Wide(skin)/(Wide(id)+(hover?L"-hover.png":L".png")),rect,warm?palette.accent:CLR_INVALID,warm?palette.soft:CLR_INVALID);
}
struct NavigationColors { COLORREF selection, muted; };
NavigationColors SidebarColors(){
    const bool dark=ui::IsDark(context);
    if(context.skin==ui::Skin::Minimal)
        return dark?NavigationColors{RGB(66,66,66),RGB(160,160,160)}:NavigationColors{RGB(232,232,232),RGB(112,112,112)};
    if(dark)return {palette.soft,RGB(137,152,173)};
    switch(context.skin){
    case ui::Skin::ClearSky:return {palette.accent,RGB(118,129,148)};
    case ui::Skin::Warm:return {RGB(230,223,211),RGB(130,124,114)};
    case ui::Skin::Rose:return {RGB(236,212,218),RGB(139,129,133)};
    case ui::Skin::Lavender:return {RGB(224,213,255),RGB(141,128,174)};
    default:return {RGB(231,238,252),RGB(118,129,148)};
    }
}
void DrawControl(const DRAWITEMSTRUCT& item) {
#ifdef ZBOX_HOST_VALIDATION
    if(rendering&&item.CtlType==ODT_BUTTON)++incompletePagePaints;
#endif
    if(item.CtlType==ODT_COMBOBOX){Fill(item.hDC,item.rcItem,item.itemState&ODS_SELECTED?palette.soft:palette.surface);if(item.itemID!=static_cast<UINT>(-1)){wchar_t label[256]{};auto length=SendMessageW(item.hwndItem,CB_GETLBTEXTLEN,item.itemID,0);if(length>=0&&length<256){SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(label));auto rect=item.rcItem;rect.left+=Scale(mainWindow,6);Text(item.hDC,label,rect,13,palette.ink);}}return;}
    if(item.CtlID==347&&captureSettingsPreview.width){Fill(item.hDC,item.rcItem,palette.surface);auto r=item.rcItem;double scale=std::min(double(r.right-r.left)/captureSettingsPreview.width,double(r.bottom-r.top)/captureSettingsPreview.height);int w=static_cast<int>(captureSettingsPreview.width*scale),h=static_cast<int>(captureSettingsPreview.height*scale);DrawImage(item.hDC,captureSettingsPreview,{(r.right-w)/2,(r.bottom-h)/2,(r.right+w)/2,(r.bottom+h)/2});return;}
    auto dc=item.hDC; int id=static_cast<int>(item.CtlID); auto dpi=GetDpiForWindow(mainWindow);
    int w=MulDiv(item.rcItem.right,96,dpi),h=MulDiv(item.rcItem.bottom,96,dpi);
    bool hover=hoveredControl==item.hwndItem||((item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT)),down=(item.itemState&ODS_SELECTED)!=0;
    wchar_t label[160]{}; GetWindowTextW(item.hwndItem,label,ARRAYSIZE(label));
    const auto* homeApp=HomeAppID(id);
    const auto* importedHomeApp=ImportedHomeApp(id);
    bool nav=(id>=200&&id<=202)||id==206,active=nav&&((id==200&&page==Home)||(id==201&&(page==Discover||page==Details))||(id==206&&page==Statistics)||(id==202&&page!=Home&&page!=Discover&&page!=Details&&page!=Statistics));
    hostBackdrop.Draw(dc,mainWindow,item.hwndItem,context);if(GetParent(item.hwndItem)==settingsPane&&page!=Discover&&page!=Details&&page!=My)Fill(dc,item.rcItem,palette.surface);
    auto buttonBox=[&](RECT bounds,COLORREF color,int radius){
        auto fill=ui::ButtonFill(item,color,palette.ink);
        Box(dc,bounds,fill,fill,radius);
    };
    if(page==Statistics&&id>=800&&id<=805){bool current=id-800==usageRange;buttonBox({0,0,w,h},current?palette.soft:hover?palette.canvas:palette.surface,7);T(dc,label,{3,0,w-3,h},12,current?palette.accent:palette.secondary,current,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    } else if(nav) {
        const auto navColors=SidebarColors();
        const bool solid=active&&context.skin==ui::Skin::ClearSky&&!ui::IsDark(context);
        const auto ink=solid?ui::White:!IsWindowEnabled(item.hwndItem)?navColors.muted:active?CatalogColors().link:palette.secondary;
        if(active||down||(hover&&GetActiveWindow()==mainWindow)){
            const auto fill=active?navColors.selection:CatalogCanvas();
            auto bounds=item.rcItem;
            const int inset=MulDiv(1,dpi,192);
            InflateRect(&bounds,-inset,-inset);
            ui::Box(dc,bounds,fill,fill,Scale(mainWindow,7));
        }
        const auto glyph=id==200?L"home":id==201?L"compass":id==206?L"chart":L"user";
        ui::Icon(dc,glyph,R(12,(h-18)/2,30,(h+18)/2),false,solid,ink);
        T(dc,label,{37,0,w-12,h},14,ink,active);
    } else if(id==FollowWechatButton){
        if(down||((item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT)))buttonBox({0,0,w,h},palette.soft,6);
        const int iconY=(h-FooterIconSize)/2;
        ui::Icon(dc,L"wechat",R(0,iconY,FooterIconSize,iconY+FooterIconSize),false,false,SidebarColors().muted);
        T(dc,label,{FooterIconSize+FooterLinkGap,0,w-6,h},12,palette.secondary);
    } else if(id==GiteeRepositoryButton||id==GitHubRepositoryButton){
        if(hover||down)buttonBox({0,0,w,h},CatalogCanvas(),7);
        const bool gitee=id==GiteeRepositoryButton,dark=ui::IsDark(context);
        const auto tint=gitee?(dark?RGB(255,104,110):RGB(199,29,35)):
            (dark?RGB(88,166,255):RGB(9,105,218));
        ui::Image(dc,gitee?L"gitee":L"github",R((w-16)/2,(h-16)/2,(w+16)/2,(h+16)/2),tint);
    } else if(id==404){
        const bool enabled=IsWindowEnabled(item.hwndItem);
        buttonBox({4,4,w-4,h-4},enabled?(down?CatalogColors().pressed:palette.accent):palette.soft,7);
        ui::Icon(dc,L"download",R((w-14)/2,(h-14)/2,(w+14)/2,(h+14)/2),false,true,enabled?ui::PrimaryInk(context):palette.secondary);
    } else if(id==207||id==208||id==MinimizeWindowButton||id==CloseWindowButton){
        if(hover||down)buttonBox({0,0,w,h},palette.soft,6);
        if(id==MinimizeWindowButton)Fill(dc,R((w-10)/2,h/2,(w+10)/2,h/2+1),palette.secondary);
        else Glyph(dc,id==207?L"info":id==208?L"settings":L"close",(w-16)/2,(h-16)/2,16);
    } else if(homeApp||importedHomeApp) {
        hover=hoveredControl==item.hwndItem;
        const bool pressed=down||homeDrag.tile==item.hwndItem;
        const auto pressedFill=context.skin==ui::Skin::ClearSky&&!ui::IsDark(context)?RGB(221,233,255):SidebarColors().selection;
        const auto fill=pressed?pressedFill:hover?palette.soft:palette.surface;
        Box(dc,{0,0,w,h},fill,pressed?palette.accent:fill,10);
        if((item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT)){
            auto focus=item.rcItem;InflateRect(&focus,-Scale(mainWindow,4),-Scale(mainWindow,4));
            DrawFocusRect(dc,&focus);
        }
        auto icon=R(14,(h-40)/2,54,(h+40)/2);
        if(homeApp)CatalogIcon(dc,homeApp,hover,icon);
        else if(importedHomeApp->icon)ui::ImageFile(dc,dataRoot/L"plugins"/Wide(importedHomeApp->id)/L"current"/ui::ManifestIcon(*importedHomeApp,context,hover),icon);
        constexpr UINT textFlags=DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS;
        T(dc,label,{66,preferences.showHomeShortcuts?h/2-20:0,w-12,preferences.showHomeShortcuts?h/2:h},13,palette.ink,true,textFlags);
        if(preferences.showHomeShortcuts)T(dc,HomeShortcut(homeApp?homeApp:importedHomeApp->id),{66,h/2,w-12,h/2+20},11,palette.secondary,false,textFlags);
    } else if(id>=1000&&id<1000+static_cast<int>(Catalog.size())){
        const auto& app=Catalog[id-1000];
        const auto fill=hover?palette.soft:palette.surface;
        const bool lavender=context.skin==ui::Skin::Lavender&&!ui::IsDark(context);
        buttonBox({0,0,w,h},fill,lavender?12:10);
        CatalogIcon(dc,app.id,hover,R(15,15,51,51));T(dc,label,{63,13,w-15,35},15,palette.ink,true,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        const wchar_t* categories[]={L"",L"办公效率",L"研发设计",L"内容创作",L"生活日常"};T(dc,categories[app.category],{63,36,w-15,53},12,palette.secondary);
        T(dc,CatalogSummary(app),{15,64,w-15,h-56},12,palette.secondary,false,DT_WORDBREAK);
        const auto details=SettingsText(L"查看详情",L"Details");
        const auto link=CatalogColors().link;
        const auto bounds=CatalogLinkBounds(h);
        const bool focus=(item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT);
        if(hoveredDetailsLink==item.hwndItem||focus){
            const auto linkFill=hoveredDetailsLink==item.hwndItem?CatalogCanvas():fill;
            buttonBox(bounds,linkFill,7);
        }
        ui::Icon(dc,L"chevron",R(15,h-38,33,h-20),false,false,link);
        CatalogLabel(details,13,dc,{40,bounds.top,bounds.right,bounds.bottom},link);
        DrawCatalogBadge(dc,app,{bounds.right+8,bounds.top,w-15,bounds.bottom},true);
        return;
    } else if(id==DetailStatus&&page==Details){
        DrawCatalogBadge(dc,Catalog[detailIndex],{0,0,w,h},false);
    } else if(id==210||id==211||id==214||id==203||id==212||id==213||(page==My&&id>=800&&id<900&&static_cast<size_t>(id-800)<importedApps.size())) {
        buttonBox({0,0,w,h},hover?palette.soft:palette.surface,10);
        bool lightApp=id==210||id==211||id==214||id>=800;std::string app=lightApp?(id>=800?importedApps[id-800].id:id==210?"official.screenshot":id==211?"official.pin":"official.capture-pin"):"";
        if(lightApp){if(id>=800&&importedApps[id-800].icon)ui::ImageFile(dc,dataRoot/L"plugins"/Wide(app)/L"current"/ui::ManifestIcon(importedApps[id-800],context,hover),R(14,(h-36)/2,50,(h+36)/2));else CatalogIcon(dc,app,hover,R(14,(h-36)/2,50,(h+36)/2));}
        else {Box(dc,{14,(h-36)/2,50,(h+36)/2},palette.canvas,palette.line,9);Glyph(dc,id==203?L"settings":id==212?L"info":L"reply",22,(h-20)/2,20);}
        bool subtitle=true; T(dc,label,{64,subtitle?13:0,w-30,subtitle?39:h},14,palette.ink,true);
        if(lightApp){auto state=registeredApps.find(app);T(dc,(context.english?L"Version ":L"版本 ")+(state!=registeredApps.end()?Wide(state->second.version):std::wstring{}),{64,39,w-32,65},12,palette.secondary);}else if(subtitle) T(dc,id==203?L"启动、后台运行、外观与语言":id==212?L"了解ZBox":L"告诉我们你的问题与建议",{64,39,w-32,65},12,palette.secondary);
        Glyph(dc,L"chevron",w-27,(h-16)/2,16);
    } else if(auto toggle=toggleValues.find(id);toggle!=toggleValues.end()){
        const bool on=toggle->second;
        Fill(dc,item.rcItem,palette.surface);
        ui::Switch(dc,R(0,(h-23)/2,w,(h+23)/2),on,IsWindowEnabled(item.hwndItem),palette.accent,palette.line,on?ui::PrimaryInk(context):ui::White);
    } else if(id>=12000&&id<13256){buttonBox({0,0,w,h},hover?palette.soft:palette.surface,6);Glyph(dc,id<13000?L"edit":L"trash",6,(h-14)/2,14);T(dc,label,{23,0,w-3,h},12,palette.ink,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    } else if(IsShortcutClear(id)){Fill(dc,item.rcItem,palette.surface);if(hover&&IsWindowEnabled(item.hwndItem))buttonBox({0,0,w,h},palette.soft,6);Glyph(dc,L"close",(w-14)/2,(h-14)/2,14);
    } else if(id>=250&&id<=255) {
        bool chosen=id==250+section; if(chosen||hover) buttonBox({0,0,w,h},palette.soft,6);
        auto [glyph,tint]=SettingsCategoryIcon(label);if(glyph)ui::Image(dc,std::wstring(L"settings-group-")+glyph,R(12,(h-18)/2,30,(h+18)/2),tint);int left=glyph?37:12;int labelHeight=SettingsTextHeight(label,w-left-12,13,chosen);T(dc,label,{left,(h-labelHeight)/2,w-12,(h+labelHeight)/2},13,chosen?palette.accent:palette.secondary,chosen,DT_WORDBREAK);
    } else if(id==204||id==205||id==240) {
        if(id==240){Glyph(dc,L"close",(w-14)/2,(h-14)/2,14);return;}Glyph(dc,id==204?L"back":L"plus",0,(h-18)/2,18,true);
        T(dc,label,{id==240?0:26,0,w,h},13,palette.accent,true);
    } else if(id==292&&page==Details) {
        const bool primary=!CatalogAppEnabled(Catalog[detailIndex]);
        const auto fill=primary?(down?CatalogColors().pressed:palette.accent):
            (hover||down?CatalogCanvas():palette.surface);
        buttonBox({0,0,w,h},fill,7);
        // The host briefly disables input during a toggle; keep the action's text color until its label changes.
        CatalogLabel(label,13,dc,{0,0,w,h},primary?ui::PrimaryInk(context):palette.ink);
        return;
    } else if(id>=260&&id<=264) {
        const bool chosen=marketFilter==id-260;
        const bool focus=(item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT);
        const auto fill=chosen?palette.soft:CatalogCanvas();
        if(chosen||hover||down||focus)buttonBox({0,0,w,h},fill,7);
        CatalogLabel(label,13,dc,{0,0,w,h},chosen?CatalogColors().link:palette.secondary);
        return;
    } else {
        bool enabled=IsWindowEnabled(item.hwndItem);bool primary=enabled&&(id==ReplyNew||id==ColorPickerStart||id==26000||id==311||id==314||id==321||id==331||id==281||id==360||id==592||id==24003); bool danger=id==324;
        buttonBox({0,0,w,h},primary?palette.accent:hover?palette.soft:palette.canvas,7);
        T(dc,label,{6,0,w-6,h},12,primary?ui::PrimaryInk(context):!enabled?palette.secondary:danger?RGB(189,59,69):palette.ink,primary,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    }
}
void Paint(HWND hwnd) {
    PAINTSTRUCT ps; auto dc=BeginPaint(hwnd,&ps); RECT rect; GetClientRect(hwnd,&rect); int height=MulDiv(rect.bottom,96,GetDpiForWindow(hwnd))-44;
    auto buffer=CreateCompatibleDC(dc); auto bitmap=CreateCompatibleBitmap(dc,std::max(1L,rect.right),std::max(1L,rect.bottom)); auto old=SelectObject(buffer,bitmap);
    hostBackdrop.Draw(buffer,hwnd,hwnd,context);T(buffer,L"ZBox",{0,0,MulDiv(rect.right,96,GetDpiForWindow(hwnd)),44},12,palette.secondary,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE);Rule(buffer,0,43,MulDiv(rect.right,96,GetDpiForWindow(hwnd)));SetViewportOrgEx(buffer,0,Scale(hwnd,44),nullptr);Fill(buffer,R(207,0,208,height),palette.line);
    ui::ImageFile(buffer,ExeDirectory()/L"generated"/L"Brand"/((context.skin==ui::Skin::Minimal?Wide(ui::IconSkin(context)):ui::IsDark(context)?std::wstring(L"classic"):context.skin==ui::Skin::Warm?std::wstring(L"warm-workbench"):Wide(ui::IconSkin(context)))+L".png"),R(24,29,62,67)); T(buffer,L"ZBox",{72,29,200,67},18,palette.ink,true);
    const int footer=FooterTop(height),repoTop=footer+FooterRowHeight,versionTop=repoTop+FooterRowHeight;
    const int iconY=(FooterRowHeight-FooterIconSize)/2;
    const auto muted=SidebarColors().muted;
    Rule(buffer,15,footer-17,193);
    ui::Icon(buffer,L"branch",R(FooterLeft,repoTop+iconY,FooterLeft+FooterIconSize,repoTop+iconY+FooterIconSize),false,false,muted);
    T(buffer,FooterRepositoryLabel(),{FooterLeft+FooterIconSize+FooterLinkGap,repoTop,footerLinksX-FooterLinkGap,versionTop},12,palette.secondary);
    ui::Icon(buffer,L"box",R(FooterLeft,versionTop+iconY,FooterLeft+FooterIconSize,versionTop+iconY+FooterIconSize),false,false,muted);
    T(buffer,L"ZBox "+Wide(WindowsHost.version),{FooterLeft+FooterIconSize+FooterLinkGap,versionTop,FooterRight-FooterRowHeight-6,versionTop+FooterRowHeight},12,palette.secondary,false,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    if(page!=Details&&page!=My){
        const wchar_t* titles[]={L"首页",L"发现",L"我的",L"通用设置",L"屏幕截图设置",L"贴图展示设置",L"关于我们",L"我要反馈",L"截屏贴图设置"}; int titleY=(page>=3&&page!=Statistics)?84:31;
        T(buffer,page==Statistics?std::wstring(L"统计"):page==ImportedSettings?UsageName(importedID)+(context.english?L" settings":L"设置"):page==CaptureSettings?SettingsText(L"屏幕截图设置",L"Screenshot settings"):page==PinSettings?SettingsText(L"贴图展示设置",L"Pinned image settings"):page==CapturePinSettings?SettingsText(L"截屏贴图设置",L"Capture and pin settings"):titles[page],{246,titleY,contentRight,titleY+42},27,palette.ink,true);
        const wchar_t* descriptions[]={L"单击图标打开轻应用，拖动可调整顺序。",L"查看轻应用详情与启停状态。",L"管理你的轻应用，把工具调成顺手的样子。",L"按你的习惯，调整工作方式。",L"随手截取，清晰表达。",L"把参考留在视线里。",L"让小工具，成为日常工作里的好帮手。",L"你的每一条反馈，都帮助 ZBox 更顺手。",L"管理轻应用的使用方式。"};
        T(buffer,page==Statistics?(context.english?L"See how often and how long you use your tools.":L"查看轻应用的使用次数、窗口时长和最近使用。"):page==ImportedSettings?SettingsText(L"管理轻应用的使用方式。",L"Manage how you use this light app."):page==CapturePinSettings?SettingsText(L"管理轻应用的使用方式。",L"Manage how you use this light app."):std::wstring(descriptions[page]),{246,titleY+47,contentRight,titleY+72},13,palette.secondary);
    }
    if(page==Home&&!homeResults)T(buffer,query.empty()?SettingsText(L"暂无已启用的轻应用，可前往发现页启用。",L"No enabled light apps. Go to Discover to enable one."):L"没有找到相关轻应用，请尝试其他关键词。",{246,121,contentRight,171},13,palette.secondary,false,DT_WORDBREAK);
    if((page>=3&&page<=5)||page==CapturePinSettings||page==ImportedSettings) { Fill(buffer,R(390,174,391,height-12),palette.line); }
    if(page==About) {
        const int center=(246+contentRight)/2;
        auto brand=ExeDirectory()/L"generated"/L"Brand";
        auto skin=context.skin==ui::Skin::Minimal?Wide(ui::IconSkin(context)):ui::IsDark(context)?L"classic":context.skin==ui::Skin::Warm?L"warm-workbench":Wide(ui::IconSkin(context));
        Box(buffer,{246,174,contentRight,596},palette.surface,palette.line,18);
        ui::ImageFile(buffer,brand/(skin+L".png"),R(center-28,198,center+28,254));
        T(buffer,SettingsText(L"把常用工具，放进一个轻巧的盒子里。",L"Your everyday tools in one lightweight box."),{266,260,contentRight-20,285},13,palette.secondary,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        T(buffer,SettingsText(L"按需启用    ·    内容本地处理    ·    Windows",L"On demand    ·    Local processing    ·    Windows"),{266,372,contentRight-20,390},12,palette.secondary,false,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        const auto& artwork=WechatImages();
        if(artwork.code.width){
            DrawWechatCode(buffer,artwork.code,R(center-242,398,center-62,578));
            DrawImage(buffer,artwork.search,R(center-46,422,center+244,553));
        }
    }
    if(page==Feedback) {
        int end=std::min(contentRight,1046);Box(buffer,{246,174,end,620});T(buffer,L"一起让 ZBox 更好用",{272,188,end-26,216},18,palette.ink,true);T(buffer,L"反馈类型",{272,220,end-26,244},13);T(buffer,L"问题描述 · 必填",{272,276,end-26,302},13);Box(buffer,{266,302,end-20,464},palette.surface,palette.line,7);T(buffer,L"联系方式 · 选填",{272,470,end-26,496},13);Box(buffer,{266,500,end-20,542},palette.surface,palette.line,7);T(buffer,L"反馈渠道尚未接入，草稿仅保存到本机。",{272,560,end-190,606},12,palette.secondary,false,DT_WORDBREAK);
    }
    if((page>=3&&page<=5)||page==CapturePinSettings||page==ImportedSettings||page==Discover||page==Home) {
        int sy=page==Discover||page==Home?32:100; Box(buffer,{contentRight-220,sy,contentRight,sy+30},palette.surface,palette.line,7); Glyph(buffer,L"search",contentRight-212,sy+7,16);
    }
    SetViewportOrgEx(buffer,0,0,nullptr);
    if(homeDrag.moving&&homeDrag.target>=0){
        ui::Box(buffer,homeDrag.slots[homeDrag.target].bounds,palette.soft,palette.accent,Scale(hwnd,10));
    }
    BitBlt(dc,0,0,rect.right,rect.bottom,buffer,0,0,SRCCOPY); SelectObject(buffer,old); DeleteObject(bitmap); DeleteDC(buffer); EndPaint(hwnd,&ps);
}
