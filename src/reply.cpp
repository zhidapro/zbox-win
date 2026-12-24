#include "reply_ui.hpp"
#include "native_endpoint.hpp"
#include "recovery_ui.hpp"
#include "light_app_titlebar.hpp"
#include "search_edit.hpp"
#include <imm.h>
#include <windowsx.h>

using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+1,ParentClosed=WM_APP+2;
enum Control { Search=100, Phrases, Paste, Copy, GroupFilter, Preview, PreviewLabel, Status, Empty, Manage };
HWND window{},search{},list{},groupFilter{},preview{};
ui::LightAppTitleBar titleBar;
HFONT font{},previewLabelFont{},statusFont{};
HIMAGELIST rowSpacing{};
std::unique_ptr<NativeEndpoint> endpoint;
PluginManifest manifest;
std::filesystem::path root;
ui::ReminderContext theme;
reply::Library library;
std::vector<size_t> matches;
std::string activeGroup,selected;
bool pending=false,reminderOpen=false,refreshing=false,composing=false,candidates=false,copied=false;
struct DigitPress { WPARAM key; std::wstring text; };
std::optional<DigitPress> digitPress;

const wchar_t* Tr(const wchar_t* zh,const wchar_t* en){return theme.english?en:zh;}
std::wstring Query(){
    auto length=GetWindowTextLengthW(search);
    std::wstring text(length+1,L'\0');
    GetWindowTextW(search,text.data(),length+1);
    text.resize(length);
    return text;
}
void StatusText(){
    SetDlgItemTextW(window,Status,copied?Tr(L"已复制到剪贴板",L"Copied to the clipboard"):
        Tr(L"按编号粘贴 · ↑ ↓ 选择 · Esc 关闭",L"1–9 Paste · ↑ ↓ Select · Esc Close"));
}
void UpdateSelection(){
    const auto row=ListView_GetNextItem(list,-1,LVNI_SELECTED);
    const bool hasPhrase=row>=0&&static_cast<size_t>(row)<matches.size();
    selected=hasPhrase?library.phrases[matches[row]].id:std::string{};
    const auto content=hasPhrase?reply::EditText(library.phrases[matches[row]].text):
        Tr(L"选择一条短语查看正文。",L"Select a phrase to see its full text.");
    SetWindowTextW(preview,content.c_str());
    EnableWindow(GetDlgItem(window,Copy),hasPhrase);
    EnableWindow(GetDlgItem(window,Paste),hasPhrase);
    const auto empty=GetDlgItem(window,Empty);
    SetWindowTextW(empty,!reply::Trim(Query()).empty()?Tr(L"没有匹配的短语",L"No matching phrases"):
        activeGroup.empty()?Tr(L"还没有快捷语",L"No phrases yet"):Tr(L"此分组还没有短语",L"This group has no phrases"));
    ShowWindow(empty,hasPhrase||!matches.empty()?SW_HIDE:SW_SHOWNA);
}
void Filter(){
    const auto previous=selected;
    refreshing=true;
    ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    matches=reply::Filter(library,reply::Trim(Query()),activeGroup);
    ListView_SetItemCountEx(list,static_cast<int>(matches.size()),0);
    if(!matches.empty()){
        const auto found=std::find_if(matches.begin(),matches.end(),[&](size_t index){return library.phrases[index].id==previous;});
        const int row=found==matches.end()?0:static_cast<int>(found-matches.begin());
        ListView_SetItemState(list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        ListView_EnsureVisible(list,row,FALSE);
    }
    refreshing=false;
    copied=false;
    StatusText();
    UpdateSelection();
    InvalidateRect(list,nullptr,FALSE);
}
void Reload(){
    library=reply::Read(root,theme.english);
    if(!activeGroup.empty()&&reply::GroupName(library,activeGroup).empty())activeGroup.clear();
    reply::SetGroupChoices(groupFilter,library.groups,activeGroup,Tr(L"全部分组",L"All groups"));
    Filter();
}
void Dismiss(){
    digitPress.reset();
    if(!IsWindowVisible(window))return;
    ShowWindow(window,SW_HIDE);
    endpoint->Usage("main",false);
}
RECT SearchBounds(HWND owner,const RECT& client){
    const int left=Scale(owner,16),top=Scale(owner,ui::LightAppTitleBar::Height+16);
    return {left,top,client.right-Scale(owner,160),top+Scale(owner,32)};
}
void Layout(){
    if(!list)return;
    RECT rect{};GetClientRect(window,&rect);
    auto s=[](int value){return Scale(window,value);};
    constexpr int header=ui::LightAppTitleBar::Height;
    const auto split=(rect.right-s(32))*46/100+s(16);
    const int contentsTop=s(header+60),contentsHeight=std::max<LONG>(s(70),rect.bottom-contentsTop-s(57));
    MoveWindow(GetDlgItem(window,Manage),rect.right-s(titleBar.ControlsWidth()+136),s(7),s(126),s(29),TRUE);
    const auto searchBounds=SearchBounds(window,rect);
    const int editHeight=ui::SearchEditHeight(search),inset=s(12);
    MoveWindow(search,searchBounds.left+inset,(searchBounds.top+searchBounds.bottom-editHeight)/2,
        searchBounds.right-searchBounds.left-2*inset,editHeight,TRUE);
    MoveWindow(groupFilter,rect.right-s(152),s(header+16),s(136),s(240),TRUE);
    MoveWindow(list,s(16),contentsTop,split-s(16),contentsHeight,TRUE);
    MoveWindow(GetDlgItem(window,Empty),s(20),contentsTop+s(8),split-s(25),s(40),TRUE);
    ListView_SetColumnWidth(list,0,split-s(18)-GetSystemMetricsForDpi(SM_CXVSCROLL,GetDpiForWindow(window)));
    MoveWindow(GetDlgItem(window,PreviewLabel),split+s(12),contentsTop,rect.right-split-s(28),s(20),TRUE);
    MoveWindow(preview,split+s(12),contentsTop+s(24),rect.right-split-s(28),contentsHeight-s(24),TRUE);
    MoveWindow(GetDlgItem(window,Status),s(16),rect.bottom-s(44),rect.right-s(206),s(32),TRUE);
    MoveWindow(GetDlgItem(window,Copy),rect.right-s(184),rect.bottom-s(44),s(76),s(32),TRUE);
    MoveWindow(GetDlgItem(window,Paste),rect.right-s(100),rect.bottom-s(44),s(84),s(32),TRUE);
}
void ApplyMetrics(){
    const auto dpi=GetDpiForWindow(window);
    const auto face=Font(type::body,dpi);
    EnumChildWindows(window,[](HWND child,LPARAM value)->BOOL{SendMessageW(child,WM_SETFONT,value,FALSE);return TRUE;},reinterpret_cast<LPARAM>(face));
    if(font)DeleteObject(font);
    font=face;
    if(previewLabelFont)DeleteObject(previewLabelFont);
    if(statusFont)DeleteObject(statusFont);
    previewLabelFont=Font(type::tableHeader,dpi);
    statusFont=Font(type::caption,dpi);
    SendDlgItemMessageW(window,PreviewLabel,WM_SETFONT,reinterpret_cast<WPARAM>(previewLabelFont),FALSE);
    SendDlgItemMessageW(window,Status,WM_SETFONT,reinterpret_cast<WPARAM>(statusFont),FALSE);
    const auto spacing=ImageList_Create(1,Scale(window,52),ILC_COLOR32,0,1);
    ListView_SetImageList(list,spacing,LVSIL_SMALL);
    if(rowSpacing)ImageList_Destroy(rowSpacing);
    rowSpacing=spacing;
    SendMessageW(groupFilter,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),Scale(window,26));
    SendMessageW(groupFilter,CB_SETITEMHEIGHT,0,Scale(window,26));
}
void ApplyTheme(){
    ui::ThemeWindow(window,theme);
    ui::UseLightAppIcon(ExeDirectory()/ui::ManifestIcon(manifest,theme));
    ui::ApplyLightAppIcon(window,theme);
    SetWindowTextW(window,Tr(L"快捷调用",L"Quick replies"));
    titleBar.SetAppearance(theme);
    SetWindowTextW(GetDlgItem(window,Copy),Tr(L"复制",L"Copy"));
    SetWindowTextW(GetDlgItem(window,Manage),Tr(L"管理快捷语",L"Manage phrases"));
    SetWindowTextW(GetDlgItem(window,Paste),Tr(L"粘贴  ↵",L"Paste  ↵"));
    SetDlgItemTextW(window,PreviewLabel,Tr(L"正文预览",L"Phrase preview"));
    ui::SetSearchHint(search,Tr(L"搜索标题或正文",L"Search titles or text"),theme);
    const auto colors=ui::Colors(theme);
    reply::ThemeList(list,colors);
    for(auto control:{list,groupFilter,preview})reply::ThemeControl(control,theme);
    StatusText();
    InvalidateRect(window,nullptr,TRUE);
}
void Reminder(const ui::ReminderContent& content,bool owned=true){
    reminderOpen=true;
    try{ui::ConfirmReminder(owned?window:nullptr,content,theme);}catch(...){reminderOpen=false;throw;}
    reminderOpen=false;
}
void ActivateText(const std::wstring& text,bool paste){
    if(pending||reminderOpen)return;
    try{reply::Copy(window,text);}catch(const std::exception&){
        Reminder({{L"复制失败",L"剪贴板暂不可用，请重试。",L"",L"",L"返回"},
            {L"Copy failed",L"The clipboard is unavailable. Please try again.",L"",L"",L"Back"}});
        return;
    }
    copied=true;
    StatusText();
    if(paste){
        try{endpoint->RequestPaste();}catch(const std::exception&){
            Reminder({{L"未能粘贴，短语已复制",L"请切回目标输入框手动粘贴。",L"",L"",L"返回"},
                {L"Could not paste. Phrase copied.",L"Switch to the target field and paste manually.",L"",L"",L"Back"}});
            return;
        }
        pending=true;Dismiss();
    }
}
void Activate(bool paste){
    const int row=ListView_GetNextItem(list,-1,LVNI_SELECTED);
    if(row>=0&&size_t(row)<matches.size())ActivateText(library.phrases[matches[row]].text,paste);
}
void Open(){
    const bool shown=IsWindowVisible(window)!=FALSE;
    if(!shown){
        activeGroup.clear();selected.clear();
        SetWindowTextW(search,L"");
    }
    Reload();
    if(!shown){
        POINT point{};GetCursorPos(&point);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor);
        RECT bounds{};GetWindowRect(window,&bounds);
        const int width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
        SetWindowPos(window,HWND_TOPMOST,(monitor.rcWork.left+monitor.rcWork.right-width)/2,
            (monitor.rcWork.top+monitor.rcWork.bottom-height)/2,width,height,SWP_NOACTIVATE);
        ShowWindow(window,SW_SHOW);
        endpoint->Usage("main",true);
    }
    SetForegroundWindow(window);
    SetFocus(search);
}
LRESULT CALLBACK SearchProc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(message==WM_IME_STARTCOMPOSITION)composing=true;
    if(message==WM_IME_ENDCOMPOSITION||message==WM_KILLFOCUS)composing=false;
    if(message==WM_IME_NOTIFY&&wp==IMN_OPENCANDIDATE)candidates=true;
    if((message==WM_IME_NOTIFY&&wp==IMN_CLOSECANDIDATE)||message==WM_KILLFOCUS)candidates=false;
    return DefSubclassProc(hwnd,message,wp,lp);
}
LRESULT DrawPhrase(NMLVCUSTOMDRAW& draw){
    if(draw.nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
    const auto row=draw.nmcd.dwItemSpec;
    if(draw.nmcd.dwDrawStage!=CDDS_ITEMPREPAINT||row>=matches.size())return CDRF_DODEFAULT;
    const auto& phrase=library.phrases[matches[row]];
    const auto colors=ui::Colors(theme);
    const auto bounds=draw.nmcd.rc;
    const bool active=(ListView_GetItemState(list,static_cast<int>(row),LVIS_SELECTED)&LVIS_SELECTED)!=0;
    Fill(draw.nmcd.hdc,bounds,active?colors.soft:colors.surface);
    if(active)Fill(draw.nmcd.hdc,{bounds.left,bounds.top,bounds.left+Scale(window,2),bounds.bottom},colors.accent);
    auto line=bounds;
    line.left+=Scale(window,9);line.right-=Scale(window,row<9?36:8);
    const auto mid=(line.top+line.bottom)/2;
    constexpr UINT flags=DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX;
    const auto dpi=GetDpiForWindow(window);
    Text(draw.nmcd.hdc,phrase.title,{line.left,line.top+Scale(window,3),line.right,mid+Scale(window,3)},type::rowTitle,colors.ink,flags,dpi);
    Text(draw.nmcd.hdc,reply::GroupName(library,phrase.group),{line.left,mid+Scale(window,1),line.right,line.bottom-Scale(window,2)},type::caption,colors.secondary,flags,dpi);
    if(row<9){
        const RECT badge{bounds.right-Scale(window,30),mid-Scale(window,10),bounds.right-Scale(window,8),mid+Scale(window,10)};
        ui::Box(draw.nmcd.hdc,badge,colors.surface,colors.line,Scale(window,4));
        Text(draw.nmcd.hdc,std::to_wstring(row+1),badge,type::badge,colors.ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE,dpi);
    }
    if(active&&GetFocus()==list){auto focus=bounds;InflateRect(&focus,-2,-2);DrawFocusRect(draw.nmcd.hdc,&focus);}
    return CDRF_SKIPDEFAULT;
}
LRESULT CALLBACK WindowProc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
    try{
        if(auto result=titleBar.Message(message,wp,lp))return *result;
        switch(message){
        case Request:{
            auto request=endpoint->Take(lp);
            try{
                if(request->action=="context"){
                    root=Wide(request->values.at("dataRoot"));
                    const auto english=theme.english;
                    theme=ui::ContextFromValues(request->values);ApplyTheme();
                    if(english!=theme.english&&IsWindowVisible(hwnd))Reload();
                }else if(request->action=="prepareClose")endpoint->PreparedClose(*request,true);
                else if(request->action=="stop"){Dismiss();if(endpoint->Reply(*request))PostQuitMessage(0);}
                else if(request->action=="open"){Open();endpoint->Reply(*request,{{"status","opened"}});}
                else if(request->action=="settings"){if(IsWindowVisible(hwnd))Reload();endpoint->Reply(*request,{{"status","updated"}});}
                else if(request->action=="paste.result"){
                    pending=false;
                    endpoint->Reply(*request,{{"status","ready"}});
                    if(request->values.at("failed")=="true"){
                        const auto text=Wide(request->values.at("message"));
                        Reminder({{L"未能粘贴，短语已复制",text,L"",L"",L"返回"},{L"Could not paste. Phrase copied.",text,L"",L"",L"Back"}},false);
                    }
                }else endpoint->Reject(*request,"unknown_action","Unknown action");
            }catch(const std::exception& error){endpoint->Reject(*request,"reply_failed",error.what());}
            return 0;
        }
        case ParentClosed: PostQuitMessage(0);return 0;
        case WM_CLOSE: Dismiss();return 0;
        case WM_ACTIVATE:if(endpoint&&LOWORD(wp)==WA_INACTIVE&&!pending&&!reminderOpen)Dismiss();return 0;
        case WM_SIZE: Layout();return 0;
        case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={Scale(hwnd,480),Scale(hwnd,280)};return 0;
        case WM_DPICHANGED:{
            const auto rect=*reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd,nullptr,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,SWP_NOZORDER|SWP_NOACTIVATE);
            if(preview){ApplyMetrics();Layout();}
            return 0;
        }
        case WM_ERASEBKGND:{RECT rect{};GetClientRect(hwnd,&rect);Fill(reinterpret_cast<HDC>(wp),rect,ui::Colors(theme).surface);return 1;}
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
            RECT client{};GetClientRect(hwnd,&client);
            const auto colors=ui::Colors(theme);
            ui::Box(dc,SearchBounds(hwnd,client),colors.surface,colors.line,Scale(hwnd,6));
            titleBar.Paint(dc);EndPaint(hwnd,&ps);return 0;
        }
        case WM_LBUTTONDOWN:{
            RECT client{};GetClientRect(hwnd,&client);
            const auto bounds=SearchBounds(hwnd,client);
            if(PtInRect(&bounds,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})){SetFocus(search);return 0;}
            break;
        }
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:{
            auto dc=reinterpret_cast<HDC>(wp);const auto colors=ui::Colors(theme);
            const auto child=reinterpret_cast<HWND>(lp);
            const auto fill=child==preview?colors.canvas:colors.surface;
            SetTextColor(dc,child==preview||child==search?colors.ink:colors.secondary);SetBkColor(dc,fill);SetDCBrushColor(dc,fill);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_MEASUREITEM:if(wp==GroupFilter){reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=Scale(hwnd,26);return TRUE;}break;
        case WM_DRAWITEM:{
            const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            const auto colors=ui::Colors(theme);
            if(item.CtlType==ODT_BUTTON)Fill(item.hDC,item.rcItem,colors.surface);
            if(item.CtlID==GroupFilter)reply::DrawChoice(hwnd,item,colors);
            else if((item.CtlID==Paste||item.CtlID==Copy)&&(item.itemState&ODS_DISABLED)){
                ui::Box(item.hDC,item.rcItem,colors.canvas,colors.canvas,Scale(hwnd,6));
                Text(item.hDC,item.CtlID==Paste?Tr(L"粘贴  ↵",L"Paste  ↵"):Tr(L"复制",L"Copy"),item.rcItem,type::control,colors.secondary,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            }else if(item.CtlID==Paste){
                auto fill=ui::ButtonFill(item,colors.accent,ui::PrimaryInk(theme));
                ui::Box(item.hDC,item.rcItem,fill,fill,Scale(hwnd,6));
                Text(item.hDC,Tr(L"粘贴  ↵",L"Paste  ↵"),item.rcItem,type::control,ui::PrimaryInk(theme),DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            }else ui::DrawButton(hwnd,item,theme);
            return TRUE;
        }
        case WM_COMMAND:
            if(LOWORD(wp)==Search&&HIWORD(wp)==EN_CHANGE)Filter();
            if(LOWORD(wp)==GroupFilter&&HIWORD(wp)==CBN_SELCHANGE){
                const auto group=SendMessageW(groupFilter,CB_GETCURSEL,0,0);
                activeGroup=group>0&&size_t(group)<=library.groups.size()?library.groups[group-1].id:"";
                Filter();
            }
            if(HIWORD(wp)==BN_CLICKED){
                if(LOWORD(wp)==Manage){endpoint->OpenSettings();Dismiss();}
                if(LOWORD(wp)==Copy)Activate(false);
                if(LOWORD(wp)==Paste)Activate(true);
            }
            return 0;
        case WM_NOTIFY:{
            auto header=reinterpret_cast<NMHDR*>(lp);
            if(header->hwndFrom!=list)break;
            if(header->code==LVN_GETDISPINFOW){
                auto& item=reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
                if((item.mask&LVIF_TEXT)&&item.iItem>=0&&size_t(item.iItem)<matches.size()){
                    const auto& phrase=library.phrases[matches[item.iItem]];
                    const auto text=(item.iItem<9?std::to_wstring(item.iItem+1)+L". ":L"")+phrase.title+L" · "+reply::GroupName(library,phrase.group);
                    wcsncpy_s(item.pszText,item.cchTextMax,text.c_str(),_TRUNCATE);
                }
            }
            if(header->code==NM_CUSTOMDRAW)return DrawPhrase(*reinterpret_cast<NMLVCUSTOMDRAW*>(lp));
            if(header->code==LVN_ITEMCHANGED&&!refreshing&&reinterpret_cast<NMLISTVIEW*>(lp)->uChanged&LVIF_STATE)UpdateSelection();
            if(header->code==NM_DBLCLK&&reinterpret_cast<NMITEMACTIVATE*>(lp)->iItem>=0)Activate(true);
            return 0;
        }
        case WM_SETTINGCHANGE:case WM_THEMECHANGED: if(endpoint)ApplyTheme();break;
        }
    }catch(const std::exception&){
        if(endpoint&&!reminderOpen)Reminder({{L"快捷回复操作失败",L"请检查快捷语数据，然后重试。",L"",L"",L"返回"},
            {L"Quick replies could not complete the action",L"Check the phrase library and retry.",L"",L"",L"Back"}});
        return 0;
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    try{
        if(!NativeEndpoint::Requested())return 1;
        ComApartment apartment;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&controls);
        manifest=ReadOwnNativeManifest();
        WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=WindowProc;cls.lpszClassName=L"ZBox.QuickReplies";
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hIcon=ui::AppIcon();
        Check(RegisterClassW(&cls)!=0,"reply_window_class");
        window=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"",WS_OVERLAPPED|WS_CAPTION|WS_THICKFRAME|WS_SYSMENU|WS_CLIPCHILDREN,
            CW_USEDEFAULT,CW_USEDEFAULT,MulDiv(580,GetDpiForSystem(),96),MulDiv(380,GetDpiForSystem(),96),nullptr,nullptr,instance,nullptr);
        Check(window!=nullptr,"reply_window");
        titleBar.Attach(window,{},136);
        search=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
            0,0,10,10,window,reinterpret_cast<HMENU>(Search),instance,nullptr);
        SendMessageW(search,EM_SETLIMITTEXT,512,0);
        SetWindowSubclass(search,SearchProc,1,0);
        groupFilter=CreateWindowExW(0,WC_COMBOBOXW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,
            0,0,10,10,window,reinterpret_cast<HMENU>(GroupFilter),instance,nullptr);
        reply::ThemeChoice(groupFilter,theme);
        list=CreateWindowExW(0,WC_LISTVIEWW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_NOCOLUMNHEADER|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS,
            0,0,10,10,window,reinterpret_cast<HMENU>(Phrases),instance,nullptr);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        reply::ThemeControl(list,theme);
        LVCOLUMNW column{LVCF_WIDTH};column.cx=120;ListView_InsertColumn(list,0,&column);
        for(auto id:{PreviewLabel,Status,Empty})CreateWindowExW(0,L"STATIC",L"",WS_CHILD|(id==Empty?0:WS_VISIBLE)|SS_NOPREFIX|(id==Status?SS_CENTERIMAGE:0),
            0,0,10,10,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
        preview=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,
            0,0,10,10,window,reinterpret_cast<HMENU>(Preview),instance,nullptr);
        reply::PadMultilineEdit(preview);
        reply::ThemeControl(preview,theme);
        for(int id:{Copy,Paste,Manage})Button(window,id,L"",0,0,10,10,BS_OWNERDRAW);
        ApplyMetrics();
        Layout();
        endpoint=std::make_unique<NativeEndpoint>(window,Request,ParentClosed,manifest);
        MSG message{};
        while(GetMessageW(&message,nullptr,0,0)>0){
            if(IsWindowVisible(window)&&(message.hwnd==window||IsChild(window,message.hwnd))&&
                (message.message==WM_KEYDOWN||message.message==WM_KEYUP)){
                if(digitPress&&message.wParam==digitPress->key){
                    if(message.message==WM_KEYUP){auto text=std::move(digitPress->text);digitPress.reset();ActivateText(text,true);}
                    continue;
                }
                if(message.message==WM_KEYUP){TranslateMessage(&message);DispatchMessageW(&message);continue;}
                if(message.hwnd==search&&(composing||candidates||message.wParam==VK_PROCESSKEY)){
                    TranslateMessage(&message);DispatchMessageW(&message);continue;
                }
                if(SendMessageW(groupFilter,CB_GETDROPPEDSTATE,0,0)){
                    TranslateMessage(&message);DispatchMessageW(&message);continue;
                }
                if(message.wParam==VK_ESCAPE){Dismiss();continue;}
                const auto key=message.wParam;
                const auto rank=key>='1'&&key<='9'?key-'1':key>=VK_NUMPAD1&&key<=VK_NUMPAD9?key-VK_NUMPAD1:9;
                if(rank<9&&rank<matches.size()&&GetKeyState(VK_SHIFT)>=0&&GetKeyState(VK_CONTROL)>=0&&GetKeyState(VK_MENU)>=0&&
                    GetKeyState(VK_LWIN)>=0&&GetKeyState(VK_RWIN)>=0){
                    // Keep the panel focused until the digit is released so repeats stay out of the target app.
                    if(!digitPress&&!(message.lParam&(1LL<<30)))digitPress=DigitPress{key,library.phrases[matches[rank]].text};
                    continue;
                }
                if(message.wParam==VK_RETURN&&(message.hwnd==search||message.hwnd==list)){
                    SendMessageW(window,WM_COMMAND,MAKEWPARAM(Paste,BN_CLICKED),0);
                    continue;
                }
                if(message.hwnd==search&&(message.wParam==VK_DOWN||message.wParam==VK_UP)){
                    const int row=ListView_GetNextItem(list,-1,LVNI_SELECTED);
                    if(!matches.empty()){
                        const int next=std::clamp(row+(message.wParam==VK_UP?-1:1),0,static_cast<int>(matches.size())-1);
                        ListView_SetItemState(list,next,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
                        ListView_EnsureVisible(list,next,FALSE);
                    }
                    continue;
                }
            }
            if(IsDialogMessageW(window,&message))continue;
            TranslateMessage(&message);DispatchMessageW(&message);
        }
        endpoint.reset();DestroyWindow(window);if(rowSpacing)ImageList_Destroy(rowSpacing);DeleteObject(font);DeleteObject(previewLabelFont);DeleteObject(statusFont);ui::ClearImages();
        return 0;
    }catch(...){return 1;}
}
