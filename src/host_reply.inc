// Settings and the quick panel share the same on-disk phrase library.
enum ReplyControl { ReplySearch=27000,ReplyGroup,ReplyList,ReplyNew,ReplyGroups,ReplyCopy,ReplyEdit,ReplyDelete,ReplyOpen,ReplyMove,ReplyMore,ReplyStatus,ReplyEmpty };
reply::Library replyLibrary;
std::vector<size_t> replyMatches;
HWND replySearch{},replyGroup{},replyList{},replyStatus{},replyEmpty{};
std::wstring replyQuery;
std::string replyFilter,replySelected;
bool replyRefreshing=false;
const wchar_t* ReplyText(const wchar_t* zh,const wchar_t* en){return context.english?en:zh;}
void OpenReplyPanel(){
    if(busy)return;
    auto state=PluginInstaller::Read(dataRoot,reply::ID);
    if(!state||!state->enabled){Notice(context.english?L"Enable Quick replies in settings first.":L"请先在设置中启用快捷回复。");return;}
    wchar_t windowClass[64]{};
    GetClassNameW(GetForegroundWindow(),windowClass,64);
    if(std::wstring_view(windowClass)!=L"ZBox.QuickReplies")replyTarget=clipboard::CaptureTarget();
    Begin([](Result& result){
        result.app=reply::ID;
        EnsureSession(result.app);
        if(auto pid=supervisor->Pid(result.app))AllowSetForegroundWindow(pid);
        RequireResult(supervisor->Call(result.app,"open",{},false,5000));
    });
}

void ReplyListStatus(const wchar_t* feedback=L""){
    auto total=std::to_wstring(replyMatches.size())+ReplyText(L" 条快捷语",replyMatches.size()==1?L" phrase":L" phrases");
    if(*feedback)total+=L"  ·  "+std::wstring(feedback);
    SetWindowTextW(replyStatus,total.c_str());
}
void RefreshReplyList(){
    if(!replyList||!IsWindow(replyList))return;
    replyRefreshing=true;
    ListView_SetItemState(replyList,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    replyMatches=reply::Filter(replyLibrary,reply::Trim(replyQuery),replyFilter);
    ListView_SetItemCountEx(replyList,static_cast<int>(replyMatches.size()),0);
    const auto chosen=std::find_if(replyMatches.begin(),replyMatches.end(),[](size_t index){return replyLibrary.phrases[index].id==replySelected;});
    if(chosen!=replyMatches.end()){
        const int row=static_cast<int>(chosen-replyMatches.begin());
        ListView_SetItemState(replyList,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        ListView_EnsureVisible(replyList,row,FALSE);
    }
    replyRefreshing=false;
    SetWindowTextW(replyEmpty,!reply::Trim(replyQuery).empty()?ReplyText(L"没有匹配的短语",L"No matching phrases"):
        replyFilter.empty()?ReplyText(L"还没有快捷语",L"No phrases yet"):ReplyText(L"此分组还没有短语",L"This group has no phrases"));
    ShowWindow(replyEmpty,replyMatches.empty()?SW_SHOWNA:SW_HIDE);
    ReplyListStatus();
    InvalidateRect(replyList,nullptr,FALSE);
}
LRESULT DrawReplyList(NMLVCUSTOMDRAW& draw){
    if(draw.nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
    const auto row=draw.nmcd.dwItemSpec;
    if(draw.nmcd.dwDrawStage!=CDDS_ITEMPREPAINT||row>=replyMatches.size())return CDRF_DODEFAULT;
    const auto& phrase=replyLibrary.phrases[replyMatches[row]];
    const auto bounds=draw.nmcd.rc;
    const auto dc=draw.nmcd.hdc;
    const bool active=(ListView_GetItemState(replyList,static_cast<int>(row),LVIS_SELECTED)&LVIS_SELECTED)!=0;
    Fill(dc,bounds,active?palette.soft:palette.surface);
    Fill(dc,{bounds.left,bounds.bottom-1,bounds.right,bounds.bottom},palette.line);
    constexpr UINT flags=DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX;
    RECT content=bounds;
    content.left+=Scale(mainWindow,9);
    content.right=bounds.left+ListView_GetColumnWidth(replyList,0)-Scale(mainWindow,6);
    const auto mid=(bounds.top+bounds.bottom)/2;
    const auto dpi=GetDpiForWindow(mainWindow);
    Text(dc,phrase.title,{content.left,content.top+Scale(mainWindow,3),content.right,mid+Scale(mainWindow,3)},type::rowTitle,palette.ink,flags,dpi);
    Text(dc,phrase.text.substr(0,phrase.text.find_first_of(L"\r\n")),{content.left,mid+Scale(mainWindow,1),content.right,content.bottom-Scale(mainWindow,2)},type::caption,palette.secondary,flags,dpi);
    const wchar_t* actions[]={ReplyText(L"复制",L"Copy"),ReplyText(L"编辑",L"Edit"),L"⋯"};
    int left=bounds.left+ListView_GetColumnWidth(replyList,0);
    for(int index=1;index<=4;++index){
        const int right=left+ListView_GetColumnWidth(replyList,index);
        if(index==1){
            Text(dc,reply::GroupName(replyLibrary,phrase.group),{left+Scale(mainWindow,3),bounds.top,right-Scale(mainWindow,5),bounds.bottom},type::caption,palette.secondary,flags,dpi);
        }else{
            const RECT button{left+Scale(mainWindow,3),mid-Scale(mainWindow,13),right-Scale(mainWindow,3),mid+Scale(mainWindow,13)};
            ui::Box(dc,button,palette.surface,palette.line,Scale(mainWindow,5));
            Text(dc,actions[index-2],button,type::badge,palette.ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE,dpi);
        }
        left=right;
    }
    if(active&&GetFocus()==replyList){auto focus=bounds;InflateRect(&focus,-1,-1);DrawFocusRect(dc,&focus);}
    return CDRF_SKIPDEFAULT;
}
LRESULT ReplyListNotification(NMHDR* header){
    if(!replyList||header->hwndFrom!=replyList)return 0;
    if(header->code==NM_CUSTOMDRAW)return DrawReplyList(*reinterpret_cast<NMLVCUSTOMDRAW*>(header));
    if(header->code==LVN_GETDISPINFOW){
        auto& item=reinterpret_cast<NMLVDISPINFOW*>(header)->item;
        if((item.mask&LVIF_TEXT)&&item.iItem>=0&&size_t(item.iItem)<replyMatches.size()){
            const auto& phrase=replyLibrary.phrases[replyMatches[item.iItem]];
            const auto text=item.iSubItem==0?phrase.title+L" · "+phrase.text:item.iSubItem==1?reply::GroupName(replyLibrary,phrase.group):std::wstring{};
            wcsncpy_s(item.pszText,item.cchTextMax,text.c_str(),_TRUNCATE);
        }
    }else if(header->code==LVN_ITEMCHANGED&&!replyRefreshing){
        const auto& item=*reinterpret_cast<NMLISTVIEW*>(header);
        if(item.iItem>=0&&size_t(item.iItem)<replyMatches.size()&&(item.uChanged&LVIF_STATE)&&(item.uNewState&LVIS_SELECTED))
            replySelected=replyLibrary.phrases[replyMatches[item.iItem]].id;
    }else if(header->code==NM_CLICK||header->code==NM_DBLCLK||header->code==NM_RCLICK){
        const auto& click=*reinterpret_cast<NMITEMACTIVATE*>(header);
        if(click.iItem<0||size_t(click.iItem)>=replyMatches.size())return 0;
        const int actions[]={0,0,ReplyCopy,ReplyEdit,ReplyMore};
        const int command=header->code==NM_RCLICK?ReplyMore:
            header->code==NM_DBLCLK?(click.iSubItem<2?ReplyEdit:0):
            click.iSubItem>=0&&click.iSubItem<5?actions[click.iSubItem]:0;
        if(command){
            ListView_SetItemState(replyList,click.iItem,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
            PostMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(command,BN_CLICKED),0);
        }
    }else if(header->code==NM_RETURN){
        PostMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(ReplyEdit,BN_CLICKED),0);
    }else if(header->code==LVN_KEYDOWN){
        const auto key=reinterpret_cast<NMLVKEYDOWN*>(header)->wVKey;
        if(key==VK_APPS||(key==VK_F10&&GetKeyState(VK_SHIFT)<0))PostMessageW(mainWindow,WM_COMMAND,MAKEWPARAM(ReplyMore,BN_CLICKED),0);
    }
    return 0;
}
void BuildReplyList(int width,int top){
    bool unreadable=false;
    try{replyLibrary=reply::Read(dataRoot,context.english);}catch(const std::exception&){replyLibrary={};unreadable=true;}
    const int gap=8,groupWidth=std::min(138,width/3),manageWidth=136;
    auto child=[&](const wchar_t* cls,const wchar_t* text,int id,DWORD style,int x,int y,int w,int h){
        auto window=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,
            Scale(mainWindow,x),Scale(mainWindow,y),Scale(mainWindow,w),Scale(mainWindow,h),settingsPane,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        Check(window!=nullptr,"reply settings control");
        SendMessageW(window,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
        if(style&WS_TABSTOP)SetWindowSubclass(window,HoverProc,1,0);
        controls.push_back(window);paneControls.push_back({window,y});
        return window;
    };
    replySearch=AddSettingsSearch(ReplySearch,replyQuery.c_str(),
        ReplyText(L"搜索标题或正文",L"Search titles or text"),top,width-groupWidth-manageWidth-2*gap,32);
    SetWindowSubclass(replySearch,HoverProc,1,0);
    SendMessageW(replySearch,EM_SETLIMITTEXT,512,0);
    replyGroup=child(WC_COMBOBOXW,L"",ReplyGroup,WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,width-groupWidth-manageWidth-gap,top,groupWidth,240);
    SendMessageW(replyGroup,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),Scale(mainWindow,26));
    if(!replyFilter.empty()&&reply::GroupName(replyLibrary,replyFilter).empty())replyFilter.clear();
    reply::SetGroupChoices(replyGroup,replyLibrary.groups,replyFilter,ReplyText(L"全部分组",L"All groups"));
    Add(ReplyGroups,ReplyText(L"管理分组",L"Manage groups"),width-manageWidth,top,manageWidth,32,BS_OWNERDRAW,settingsPane);
    replyList=child(WC_LISTVIEWW,L"",ReplyList,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_OWNERDATA|LVS_NOCOLUMNHEADER|LVS_SINGLESEL|LVS_SHOWSELALWAYS,
        0,top+65,width,229);
    ListView_SetExtendedListViewStyle(replyList,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
    reply::ThemeList(replyList,palette);
    reply::ThemeControl(replyList,context);
    reply::ThemeChoice(replyGroup,context);
    auto spacing=ImageList_Create(1,Scale(mainWindow,44),ILC_COLOR32,0,1);
    ListView_SetImageList(replyList,spacing,LVSIL_SMALL);
    const int groupColumn=std::min(105,width/5);
    for(auto w:{width-groupColumn-156,groupColumn,52,52,32}){
        LVCOLUMNW column{LVCF_WIDTH};column.cx=Scale(mainWindow,w);
        ListView_InsertColumn(replyList,Header_GetItemCount(ListView_GetHeader(replyList)),&column);
    }
    replyStatus=child(L"STATIC",L"",ReplyStatus,SS_NOPREFIX|SS_CENTERIMAGE,0,top+37,width,24);
    replyEmpty=child(L"STATIC",L"",ReplyEmpty,SS_NOPREFIX|SS_CENTERIMAGE|SS_CENTER,12,top+75,width-24,40);
    RefreshReplyList();
    if(unreadable)ReplyListStatus(ReplyText(L"无法读取快捷语。",L"Could not read the phrase library."));
}

constexpr UINT_PTR ReplyRefreshTimer=93;
void NotifyReplyPanel(){
    if(busy)return;
    KillTimer(mainWindow,ReplyRefreshTimer);
    if(supervisor->Contains(reply::ID))Begin([](Result& result){
        result.app=reply::ID;
        if(!CollectSession(result.app))RequireResult(supervisor->Call(result.app,"settings",{},false,5000));
    });
}

void CommitReplyLibrary(reply::Library next,const wchar_t* feedback,const std::string& selectedID={}){
    reply::Save(dataRoot,next);
    replyLibrary=std::move(next);
    if(!selectedID.empty())replySelected=selectedID;
    if(!replyFilter.empty()&&reply::GroupName(replyLibrary,replyFilter).empty())replyFilter.clear();
    reply::SetGroupChoices(replyGroup,replyLibrary.groups,replyFilter,ReplyText(L"全部分组",L"All groups"));
    RefreshReplyList();
    ReplyListStatus(feedback);
    SetTimer(mainWindow,ReplyRefreshTimer,80,nullptr);
}

void ReplyNotice(HWND owner,const wchar_t* title,const wchar_t* enTitle,const wchar_t* body,const wchar_t* enBody){
    ui::ConfirmReminder(owner,{{title,body,L"",L"",L"返回"},{enTitle,enBody,L"",L"",L"Back"}},context);
}

enum ReplyEditorControl { ReplyTitleField=100,ReplyGroupField,ReplyBodyField,ReplyFormError,ReplyGroupRows,ReplyGroupNew,ReplyGroupRename,ReplyGroupDelete,ReplyBodyScroll };

struct ReplyBodyScrollState {
    HWND bar{};
    int wheelDelta=0;
};

void SyncReplyBodyScroll(HWND edit,HWND scroll){
    RECT area{};
    SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&area));
    const auto lines=static_cast<int>(SendMessageW(edit,EM_GETLINECOUNT,0,0));
    const auto first=static_cast<int>(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0));
    const auto visible=static_cast<UINT>(std::clamp(static_cast<int>(area.bottom-area.top)/ui::SearchEditHeight(edit),1,lines));
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};
    GetScrollInfo(scroll,SB_CTL,&info);
    if(info.nMax==lines-1&&info.nPage==visible&&info.nPos==first)return;
    const bool moved=info.nPos!=first;
    info.nMin=0;info.nMax=lines-1;info.nPage=visible;info.nPos=first;
    SetScrollInfo(scroll,SB_CTL,&info,FALSE);
    if(moved&&IsWindowVisible(edit))ui::RevealScrollBar(scroll);
    InvalidateRect(scroll,nullptr,FALSE);
}

LRESULT CALLBACK ReplyBodyProc(HWND edit,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
    auto& scroll=*reinterpret_cast<ReplyBodyScrollState*>(data);
    if(message==WM_NCDESTROY)RemoveWindowSubclass(edit,ReplyBodyProc,id);
    if(message==WM_MOUSEWHEEL){
        scroll.wheelDelta+=GET_WHEEL_DELTA_WPARAM(wp);
        const int steps=scroll.wheelDelta/WHEEL_DELTA;
        scroll.wheelDelta%=WHEEL_DELTA;
        if(steps){
            SCROLLINFO info{sizeof(info),SIF_PAGE};GetScrollInfo(scroll.bar,SB_CTL,&info);
            UINT lines=3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);
            SendMessageW(edit,EM_LINESCROLL,0,-steps*static_cast<int>(std::min(lines,info.nPage)));
        }
        return 0;
    }
    const auto result=DefSubclassProc(edit,message,wp,lp);
    switch(message){
    case WM_PAINT:case WM_SETTEXT:case WM_KEYDOWN:case WM_CHAR:case WM_SIZE:case WM_SETFONT:
    case WM_THEMECHANGED:case WM_VSCROLL:case EM_LINESCROLL:case EM_SCROLLCARET:
        SyncReplyBodyScroll(edit,scroll.bar);
        break;
    }
    return result;
}

struct ReplyDialog {
    HWND window{},focus{};
    HFONT labelFont{},captionFont{};
    ~ReplyDialog(){DeleteObject(labelFont);DeleteObject(captionFont);}
    RECT titleFrame{},bodyFrame{};
    ReplyBodyScrollState bodyScroll;
    int primary=IDOK;
    bool done=false,safeEnter=false;
    std::function<void(int)> action;
    std::function<bool()> dirty;

    HWND Field(const wchar_t* kind,const wchar_t* label,int id,DWORD style,int x,int y,int w,int h,HFONT face=font) const{
        auto s=[&](int value){return Scale(window,value);};
        auto control=CreateWindowExW(0,kind,label,WS_CHILD|WS_VISIBLE|style,s(x),s(y),s(w),s(h),window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        Check(control!=nullptr,"reply dialog control");
        SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(id==ReplyFormError?captionFont:face),FALSE);
        return control;
    }
    HWND Label(const wchar_t* text,int y,int width,int height=20,HFONT face=nullptr) const{
        return Field(L"STATIC",text,0,SS_NOPREFIX,24,y,width,height,face?face:labelFont);
    }
    HWND GroupChoice(const std::vector<reply::Group>& groups,const std::string& selectedID,int y,int width) const{
        auto control=Field(WC_COMBOBOXW,L"",ReplyGroupField,WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,24,y,width,220);
        SendMessageW(control,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),Scale(window,26));
        reply::SetGroupChoices(control,groups,selectedID);
        reply::ThemeChoice(control,context);
        return control;
    }
    void Footer(int width,int y,const wchar_t* left,const wchar_t* right){
        constexpr int buttonWidth=128,gap=10;
        if(left)Field(L"BUTTON",left,IDOK,WS_TABSTOP|BS_OWNERDRAW,width-24-2*buttonWidth-gap,y,buttonWidth,32);
        Field(L"BUTTON",right,IDCANCEL,WS_TABSTOP|BS_OWNERDRAW,width-24-buttonWidth,y,buttonWidth,32);
    }
    void Cancel(){
        if(!dirty||!dirty()||ui::ConfirmReminder(window,{{L"放弃未保存的修改？",L"返回可继续编辑，已经输入的内容会保留。",L"",L"放弃修改",L"继续编辑"},
            {L"Discard unsaved changes?",L"Go back to continue editing with your changes intact.",L"",L"Discard changes",L"Keep editing"}},context))done=true;
    }
};

LRESULT CALLBACK ReplyDialogProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_NCCREATE)SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto dlg=reinterpret_cast<ReplyDialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(!dlg)return DefWindowProcW(window,message,wp,lp);
    switch(message){
    case WM_COMMAND:{
        const int id=LOWORD(wp);
        if((id==ReplyTitleField||id==ReplyBodyField)&&HIWORD(wp)==EN_CHANGE)SetDlgItemTextW(window,ReplyFormError,L"");
        if(HIWORD(wp)==BN_CLICKED){
            try{
                if(id==IDCANCEL)dlg->Cancel();
                else if(dlg->action)dlg->action(id);
            }catch(const std::exception& error){
                const bool limited=std::string_view(error.what()).starts_with("reply_library_limit");
                const auto* zh=limited?L"快捷语或分组已达到容量上限。":L"保存未完成，请检查本地存储后重试。";
                const auto* en=limited?L"The phrase library has reached its limit.":L"Could not save. Check local storage and try again.";
                if(GetDlgItem(window,ReplyFormError))SetDlgItemTextW(window,ReplyFormError,ReplyText(zh,en));
                else ReplyNotice(window,L"保存未完成",L"Could not save",zh,en);
            }
        }
        return 0;
    }
    case WM_CLOSE:dlg->Cancel();return 0;
    case WM_LBUTTONDOWN:
        if(POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};PtInRect(&dlg->titleFrame,point)){
            const auto title=GetDlgItem(window,ReplyTitleField);
            MapWindowPoints(window,title,&point,1);
            return SendMessageW(title,message,wp,MAKELPARAM(point.x,0));
        }
        break;
    case WM_MOUSEWHEEL:{
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(window,&point);
        if(PtInRect(&dlg->bodyFrame,point))return SendDlgItemMessageW(window,ReplyBodyField,message,wp,lp);
        break;
    }
    case WM_VSCROLL:
        if(const auto scroll=dlg->bodyScroll.bar;scroll&&reinterpret_cast<HWND>(lp)==scroll){
            const auto edit=GetDlgItem(window,ReplyBodyField);
            const int action=LOWORD(wp);
            if(action==SB_THUMBTRACK||action==SB_THUMBPOSITION){
                const auto first=SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0);
                SendMessageW(edit,EM_LINESCROLL,0,GetScrollPos(scroll,SB_CTL)-first);
                InvalidateRect(scroll,nullptr,FALSE);
            }else if(action!=SB_ENDSCROLL)SendMessageW(edit,WM_VSCROLL,wp,0);
            return 0;
        }
        break;
    case WM_MEASUREITEM:
        if(wp==ReplyGroupField||wp==ReplyGroupRows){reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=Scale(window,28);return TRUE;}
        break;
    case WM_DRAWITEM:{
        const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        const auto colors=ui::Colors(context);
        if(item.CtlType==ODT_COMBOBOX)reply::DrawChoice(window,item,colors);
        else if(item.CtlType==ODT_LISTBOX){
            Fill(item.hDC,item.rcItem,item.itemState&ODS_SELECTED?colors.soft:colors.surface);
            if(item.itemID!=static_cast<UINT>(-1)){
                wchar_t value[160]{};
                SendMessageW(item.hwndItem,LB_GETTEXT,item.itemID,reinterpret_cast<LPARAM>(value));
                auto row=item.rcItem;row.left+=Scale(window,8);row.right-=Scale(window,8);
                Text(item.hDC,value,row,type::rowTitle,colors.ink,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
            }
            if(item.itemState&ODS_FOCUS){auto focus=item.rcItem;InflateRect(&focus,-2,-2);DrawFocusRect(item.hDC,&focus);}
        }
        else ui::DrawReminderButton(window,item,context,item.CtlID==static_cast<UINT>(dlg->primary));
        return TRUE;
    }
    case WM_ERASEBKGND:{
        const auto dc=reinterpret_cast<HDC>(wp);
        if(dlg->safeEnter){ui::PaintDialogBackground(window,dc,context);return TRUE;}
        RECT r{};GetClientRect(window,&r);
        const auto colors=ui::Colors(context);
        Fill(dc,r,colors.surface);
        for(auto frame:{dlg->titleFrame,dlg->bodyFrame}){
            if(IsRectEmpty(&frame))continue;
            Fill(dc,frame,colors.line);
            InflateRect(&frame,-Scale(window,1),-Scale(window,1));
            Fill(dc,frame,colors.canvas);
        }
        return TRUE;
    }
    case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:{
        const auto colors=ui::Colors(context);
        auto dc=reinterpret_cast<HDC>(wp);
        const auto child=reinterpret_cast<HWND>(lp);
        const auto fill=message==WM_CTLCOLOREDIT?colors.canvas:colors.surface;
        SetTextColor(dc,GetDlgCtrlID(child)==ReplyFormError?(ui::IsDark(context)?RGB(255,179,184):RGB(156,36,50)):colors.ink);
        SetBkColor(dc,fill);SetDCBrushColor(dc,fill);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_THEMECHANGED:case WM_SETTINGCHANGE:
        ui::ThemeWindow(window,context);
        for(int id:{ReplyTitleField,ReplyGroupField,ReplyBodyField,ReplyGroupRows})if(auto child=GetDlgItem(window,id))reply::ThemeControl(child,context);
        if(auto scroll=GetDlgItem(window,ReplyBodyScroll)){
            const auto colors=ui::Colors(context);
            ui::ThemeScrollBar(scroll,colors.canvas,colors.secondary);
        }
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
        return 0;
    }
    return DefWindowProcW(window,message,wp,lp);
}

void RunReplyDialog(HWND owner,const wchar_t* caption,int width,int height,bool confirm,const std::function<void(ReplyDialog&)>& setup){
    const auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=ReplyDialogProc;
    cls.lpszClassName=L"zBox.ReplyEditor";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
    ReplyDialog dlg;
    dlg.safeEnter=confirm;
    const auto style=WS_POPUP|(confirm?0:WS_CAPTION|WS_SYSMENU);
    constexpr DWORD extended=0;
    RECT bounds{0,0,Scale(owner,width),Scale(owner,height)};
    AdjustWindowRectExForDpi(&bounds,style,FALSE,extended,GetDpiForWindow(owner));
    const auto w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    RECT anchor{};GetWindowRect(mainWindow,&anchor);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(mainWindow,MONITOR_DEFAULTTONEAREST),&monitor);
    const bool anchored=IsWindowVisible(mainWindow)&&!IsIconic(mainWindow);
    if(!anchored)anchor=monitor.rcWork;
    const auto x=std::clamp((anchor.left+anchor.right-w)/2,monitor.rcWork.left,std::max(monitor.rcWork.left,monitor.rcWork.right-w));
    const auto y=std::clamp(anchor.top+(anchor.bottom-anchor.top)/(anchored?3:2)-h/2,monitor.rcWork.top,std::max(monitor.rcWork.top,monitor.rcWork.bottom-h));
    dlg.window=CreateWindowExW(extended,cls.lpszClassName,caption,style,x,y,w,h,owner,nullptr,instance,&dlg);
    Check(dlg.window!=nullptr,"reply dialog window");
    dlg.labelFont=Font(type::control,GetDpiForWindow(dlg.window));
    dlg.captionFont=Font(type::caption,GetDpiForWindow(dlg.window));
    try{setup(dlg);}catch(...){DestroyWindow(dlg.window);throw;}
    const auto previous=GetFocus();
    EnableWindow(owner,FALSE);ui::ThemeWindow(dlg.window,context);ShowWindow(dlg.window,SW_SHOW);SetFocus(dlg.focus);
    MSG message{};
    while(!dlg.done&&IsWindow(dlg.window)){
        const auto value=GetMessageW(&message,nullptr,0,0);
        if(value<=0){if(!value)PostQuitMessage(static_cast<int>(message.wParam));break;}
        if(message.message==WM_KEYDOWN&&(message.hwnd==dlg.window||IsChild(dlg.window,message.hwnd))){
            const bool dropping=SendDlgItemMessageW(dlg.window,ReplyGroupField,CB_GETDROPPEDSTATE,0,0)!=0;
            if(!dropping&&(message.wParam==VK_ESCAPE||(dlg.safeEnter&&message.wParam==VK_RETURN))){dlg.Cancel();continue;}
        }
        if(!IsDialogMessageW(dlg.window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
    }
    EnableWindow(owner,TRUE);
    if(IsWindow(dlg.window))DestroyWindow(dlg.window);
    if(IsWindow(owner)){SetActiveWindow(owner);SetFocus(IsWindow(previous)?previous:owner);}
}

void EditReplyPhrase(reply::Phrase phrase,bool isNew){
    constexpr int width=448,inner=width-48;
    RunReplyDialog(mainWindow,isNew?ReplyText(L"新建短语",L"New phrase"):ReplyText(L"编辑短语",L"Edit phrase"),width,353,false,[&](ReplyDialog& dlg){
        dlg.primary=IDOK;
        auto s=[&](int n){return Scale(dlg.window,n);};
        const int border=s(1);
        dlg.Label(ReplyText(L"标题",L"Title"),20,inner);
        dlg.titleFrame={s(24),s(45),s(24)+s(inner),s(45)+s(30)};
        auto title=dlg.Field(L"EDIT",phrase.title.c_str(),ReplyTitleField,WS_TABSTOP|ES_AUTOHSCROLL,24,45,inner,30);
        const int titleHeight=ui::SearchEditHeight(title);
        MoveWindow(title,dlg.titleFrame.left+border,(dlg.titleFrame.top+dlg.titleFrame.bottom-titleHeight)/2,
            s(inner)-2*border,titleHeight,FALSE);
        const int titlePadding=s(10)-border;
        SendMessageW(title,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(titlePadding,titlePadding));
        SendMessageW(title,EM_SETLIMITTEXT,160,0);
        dlg.Label(ReplyText(L"分组",L"Group"),83,inner);
        auto group=dlg.GroupChoice(replyLibrary.groups,phrase.group,107,inner);
        const auto originalGroup=SendMessageW(group,CB_GETCURSEL,0,0);
        dlg.Label(ReplyText(L"正文",L"Phrase text"),147,inner);
        const auto originalText=reply::EditText(phrase.text);
        dlg.bodyFrame={s(24),s(171),s(24)+s(inner),s(171)+s(100)};
        auto content=dlg.Field(L"EDIT",originalText.c_str(),ReplyBodyField,WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,24,171,inner,100);
        auto scroll=dlg.Field(L"SCROLLBAR",L"",ReplyBodyScroll,SBS_VERT,24,171,14,100);
        dlg.bodyScroll.bar=scroll;
        const int bodyWidth=s(inner)-2*border-s(14),bodyHeight=s(100)-2*border;
        MoveWindow(content,dlg.bodyFrame.left+border,dlg.bodyFrame.top+border,bodyWidth,bodyHeight,FALSE);
        MoveWindow(scroll,dlg.bodyFrame.left+border+bodyWidth,dlg.bodyFrame.top+border,s(14),bodyHeight,FALSE);
        reply::PadMultilineEdit(content);
        const auto colors=ui::Colors(context);
        ui::ThemeScrollBar(scroll,colors.canvas,colors.secondary);
        SetWindowSubclass(content,ReplyBodyProc,1,reinterpret_cast<DWORD_PTR>(&dlg.bodyScroll));
        SyncReplyBodyScroll(content,scroll);
        SendMessageW(content,EM_SETLIMITTEXT,16000,0);
        dlg.Field(L"STATIC",L"",ReplyFormError,SS_NOPREFIX,24,277,inner,19);
        dlg.Field(L"BUTTON",ReplyText(L"取消",L"Cancel"),IDCANCEL,WS_TABSTOP|BS_OWNERDRAW,width-24-266,301,128,32);
        dlg.Field(L"BUTTON",ReplyText(L"保存",L"Save"),IDOK,WS_TABSTOP|BS_OWNERDRAW,width-24-128,301,128,32);
        dlg.focus=title;
        for(auto edit:{title,content})reply::ThemeControl(edit,context);
        dlg.dirty=[&,title,group,content,originalGroup,originalText]{
            return ControlText(title)!=phrase.title||ControlText(content)!=originalText||SendMessageW(group,CB_GETCURSEL,0,0)!=originalGroup;
        };
        dlg.action=[&,title,group,content,originalText](int id){
            if(id!=IDOK)return;
            auto name=reply::Trim(ControlText(title));
            auto text=ControlText(content);
            if(name.empty()||reply::Trim(text).empty()){
                SetDlgItemTextW(dlg.window,ReplyFormError,ReplyText(L"请填写标题和正文。",L"Enter a title and phrase text."));
                SetFocus(name.empty()?title:content);return;
            }
            if(text==originalText)text=phrase.text;
            if(text.size()>8000){
                SetDlgItemTextW(dlg.window,ReplyFormError,ReplyText(L"正文最多可保存 8,000 个字符。",L"Phrase text is limited to 8,000 characters."));
                SetFocus(content);return;
            }
            auto next=replyLibrary;
            const auto groupIndex=SendMessageW(group,CB_GETCURSEL,0,0);
            if(groupIndex<0||size_t(groupIndex)>=next.groups.size())return;
            auto updated=reply::Phrase{phrase.id,next.groups[groupIndex].id,std::move(name),std::move(text)};
            if(isNew)next.phrases.push_back(std::move(updated));
            else{
                auto item=std::find_if(next.phrases.begin(),next.phrases.end(),[&](const auto& entry){return entry.id==phrase.id;});
                if(item==next.phrases.end())return;
                *item=std::move(updated);
            }
            CommitReplyLibrary(std::move(next),ReplyText(L"短语已保存。",L"Phrase saved."),phrase.id);
            dlg.done=true;
        };
    });
}

void EditReplyGroup(HWND owner,const reply::Group& group){
    constexpr int width=400,inner=width-48;
    RunReplyDialog(owner,group.id.empty()?ReplyText(L"新建分组",L"New group"):ReplyText(L"重命名分组",L"Rename group"),width,164,false,[&](ReplyDialog& dlg){
        dlg.Label(ReplyText(L"分组名称",L"Group name"),20,inner);
        auto name=dlg.Field(L"EDIT",group.name.c_str(),ReplyTitleField,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,24,45,inner,30);
        SendMessageW(name,EM_SETLIMITTEXT,120,0);reply::ThemeControl(name,context);
        dlg.Field(L"STATIC",L"",ReplyFormError,SS_NOPREFIX,24,80,inner,22);
        dlg.Field(L"BUTTON",ReplyText(L"取消",L"Cancel"),IDCANCEL,WS_TABSTOP|BS_OWNERDRAW,110,108,128,32);
        dlg.Field(L"BUTTON",ReplyText(L"保存",L"Save"),IDOK,WS_TABSTOP|BS_OWNERDRAW,248,108,128,32);
        dlg.focus=name;
        dlg.dirty=[&,name]{return ControlText(name)!=group.name;};
        dlg.action=[&,name](int id){
            if(id!=IDOK)return;
            auto value=reply::Trim(ControlText(name));
            const bool duplicate=std::any_of(replyLibrary.groups.begin(),replyLibrary.groups.end(),[&](const auto& item){return item.id!=group.id&&item.name==value;});
            if(value.empty()||duplicate){
                SetDlgItemTextW(dlg.window,ReplyFormError,value.empty()?ReplyText(L"请输入分组名称。",L"Enter a group name."):
                    ReplyText(L"已存在同名分组。",L"A group with this name already exists."));
                SetFocus(name);return;
            }
            auto next=replyLibrary;
            if(group.id.empty())next.groups.push_back({reply::NewID(),std::move(value)});
            else for(auto& item:next.groups)if(item.id==group.id){item.name=std::move(value);break;}
            CommitReplyLibrary(std::move(next),ReplyText(L"分组已保存。",L"Group saved."));
            dlg.done=true;
        };
    });
}

void ChooseReplyGroup(HWND owner,const std::string& excluded,const wchar_t* title,const std::wstring& body,const wchar_t* action,
    const std::function<void(const std::string&)>& commit){
    std::vector<reply::Group> groups;
    for(const auto& group:replyLibrary.groups)if(group.id!=excluded)groups.push_back(group);
    if(groups.empty())return;
    constexpr int width=400,inner=width-48;
    HDC dc=GetDC(owner);
    auto old=SelectObject(dc,font);
    RECT bounds{0,0,Scale(owner,inner),0};
    DrawTextW(dc,body.c_str(),-1,&bounds,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL);
    SelectObject(dc,old);ReleaseDC(owner,dc);
    const int bodyHeight=std::max(20,MulDiv(bounds.bottom,96,GetDpiForWindow(owner))+2);
    HFONT heading=Font(type::sectionTitle,GetDpiForWindow(owner));
    RunReplyDialog(owner,title,width,205+bodyHeight,true,[&](ReplyDialog& dlg){
        dlg.primary=IDCANCEL;
        dlg.Label(title,24,inner,26,heading);
        dlg.Label(body.c_str(),58,inner,bodyHeight,font);
        dlg.Label(ReplyText(L"目标分组",L"Destination group"),66+bodyHeight,inner);
        auto choice=dlg.GroupChoice(groups,"",90+bodyHeight,inner);
        dlg.Field(L"STATIC",L"",ReplyFormError,SS_NOPREFIX,24,121+bodyHeight,inner,18);
        dlg.Footer(width,149+bodyHeight,action,ReplyText(L"保留并返回",L"Keep and return"));
        dlg.focus=GetDlgItem(dlg.window,IDCANCEL);
        dlg.action=[&,choice](int id){
            const auto index=SendMessageW(choice,CB_GETCURSEL,0,0);
            if(id!=IDOK||index<0||size_t(index)>=groups.size())return;
            commit(groups[index].id);
            dlg.done=true;
        };
    });
    DeleteObject(heading);
}

void ManageReplyGroups(){
    constexpr int width=460,inner=width-48;
    RunReplyDialog(mainWindow,ReplyText(L"管理分组",L"Manage groups"),width,300,false,[&](ReplyDialog& dlg){
        dlg.primary=IDCANCEL;
        auto list=dlg.Field(L"LISTBOX",L"",ReplyGroupRows,WS_TABSTOP|WS_BORDER|LBS_NOTIFY|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT|WS_VSCROLL,24,22,inner,174);
        reply::ThemeControl(list,context);
        dlg.Field(L"BUTTON",ReplyText(L"新建分组",L"New group"),ReplyGroupNew,WS_TABSTOP|BS_OWNERDRAW,24,213,120,32);
        dlg.Field(L"BUTTON",ReplyText(L"重命名",L"Rename"),ReplyGroupRename,WS_TABSTOP|BS_OWNERDRAW,152,213,88,32);
        dlg.Field(L"BUTTON",ReplyText(L"删除",L"Delete"),ReplyGroupDelete,WS_TABSTOP|BS_OWNERDRAW,248,213,68,32);
        dlg.Field(L"BUTTON",ReplyText(L"关闭",L"Close"),IDCANCEL,WS_TABSTOP|BS_OWNERDRAW,324,213,112,32);
        auto groupHint=dlg.Label(L"",255,inner,20,dlg.captionFont);
        const auto refresh=[&,list,groupHint](size_t row){
            SendMessageW(list,LB_RESETCONTENT,0,0);
            for(const auto& group:replyLibrary.groups){
                const auto count=std::count_if(replyLibrary.phrases.begin(),replyLibrary.phrases.end(),[&](const auto& phrase){return phrase.group==group.id;});
                const auto label=group.name+L"  ·  "+std::to_wstring(count)+ReplyText(L" 条快捷语",count==1?L" phrase":L" phrases");
                SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            }
            SendMessageW(list,LB_SETCURSEL,std::min(row,replyLibrary.groups.size()-1),0);
            const bool canDelete=replyLibrary.groups.size()>1;
            EnableWindow(GetDlgItem(dlg.window,ReplyGroupDelete),canDelete);
            SetWindowTextW(groupHint,canDelete?L"":ReplyText(L"至少保留一个分组。",L"Keep at least one group."));
        };
        refresh(0);
        dlg.focus=list;
        dlg.action=[&,list,refresh](int id){
            const auto row=SendMessageW(list,LB_GETCURSEL,0,0);
            if(id==ReplyGroupNew){
                const auto before=replyLibrary.groups.size();
                EditReplyGroup(dlg.window,{});
                refresh(replyLibrary.groups.size()>before?before:static_cast<size_t>(std::max<LRESULT>(row,0)));
                return;
            }
            if(row<0||size_t(row)>=replyLibrary.groups.size())return;
            const auto group=replyLibrary.groups[row];
            if(id==ReplyGroupRename){EditReplyGroup(dlg.window,group);refresh(row);return;}
            if(id!=ReplyGroupDelete||replyLibrary.groups.size()<2)return;
            const auto remove=[&](const std::string& destination){
                auto next=replyLibrary;
                for(auto& item:next.phrases)if(item.group==group.id)item.group=destination;
                std::erase_if(next.groups,[&](const auto& item){return item.id==group.id;});
                CommitReplyLibrary(std::move(next),ReplyText(L"分组已删除。",L"Group deleted."));
            };
            const auto members=std::count_if(replyLibrary.phrases.begin(),replyLibrary.phrases.end(),[&](const auto& item){return item.group==group.id;});
            if(members){
                const auto body=group.name+L" · "+std::to_wstring(members)+ReplyText(L" 条快捷语\n请选择这些短语要移入的分组。",
                    members==1?L" phrase\nChoose where to move it.":L" phrases\nChoose where to move them.");
                ChooseReplyGroup(dlg.window,group.id,ReplyText(L"删除这个分组？",L"Delete this group?"),body,ReplyText(L"删除",L"Delete"),remove);
            }else if(ui::ConfirmReminder(dlg.window,{{L"删除这个分组？",group.name,L"这个分组没有短语。",L"删除",L"保留"},
                {L"Delete this group?",group.name,L"This group has no phrases.",L"Delete",L"Keep"}},context))remove({});
            refresh(row);
        };
    });
}

bool ReplySettingsCommand(int id,int notification){
    if(page!=ImportedSettings||importedID!=reply::ID||id<ReplySearch||id>ReplyMore)return false;
    if(id==ReplySearch){if(notification==EN_CHANGE&&!rendering){replyQuery=ControlText(replySearch);RefreshReplyList();}return true;}
    if(id==ReplyGroup){
        if(notification==CBN_SELCHANGE){
            const auto index=SendMessageW(replyGroup,CB_GETCURSEL,0,0);
            replyFilter=index>0&&size_t(index)<=replyLibrary.groups.size()?replyLibrary.groups[index-1].id:"";
            RefreshReplyList();
        }
        return true;
    }
    if(id==ReplyList||notification!=BN_CLICKED||busy)return true;
    if(id==ReplyOpen){OpenReplyPanel();return true;}
    if(replyLibrary.groups.empty()){
        ReplyNotice(mainWindow,L"无法读取快捷语",L"Could not read the phrase library",L"请检查本地短语数据，重新打开设置后重试。",
            L"Check the local phrase library and reopen settings to retry.");
        return true;
    }
    if(id==ReplyGroups){ManageReplyGroups();return true;}
    if(id==ReplyNew){
        EditReplyPhrase({reply::NewID(),replyFilter.empty()?replyLibrary.groups.front().id:replyFilter,{},{}},true);
        return true;
    }
    const auto row=ListView_GetNextItem(replyList,-1,LVNI_SELECTED);
    if(row<0||size_t(row)>=replyMatches.size())return true;
    const auto phrase=replyLibrary.phrases[replyMatches[row]];
    if(id==ReplyMore){
        id=static_cast<int>(ui::PopupMenu(mainWindow,{{ReplyCopy,ReplyText(L"复制",L"Copy")},{ReplyEdit,ReplyText(L"编辑",L"Edit")},
            {ReplyMove,ReplyText(L"移到分组",L"Move to group"),false,replyLibrary.groups.size()>1},{ReplyDelete,ReplyText(L"删除",L"Delete")}},context));
    }
    if(id==ReplyCopy){
        try{reply::Copy(mainWindow,phrase.text);}
        catch(const std::exception&){ReplyNotice(mainWindow,L"复制失败",L"Copy failed",L"剪贴板暂不可用，请重试。",L"The clipboard is unavailable. Please try again.");return true;}
        ReplyListStatus(ReplyText(L"已复制到剪贴板。",L"Copied to the clipboard."));
        RecordHostAction(reply::ID);
    }else if(id==ReplyEdit)EditReplyPhrase(phrase,false);
    else if(id==ReplyMove){
        ChooseReplyGroup(mainWindow,phrase.group,ReplyText(L"移到分组",L"Move to group"),phrase.title,ReplyText(L"移动",L"Move"),[&](const auto& destination){
            auto next=replyLibrary;
            for(auto& item:next.phrases)if(item.id==phrase.id){item.group=destination;break;}
            CommitReplyLibrary(std::move(next),ReplyText(L"短语已移动。",L"Phrase moved."));
        });
    }else if(id==ReplyDelete&&ui::ConfirmReminder(mainWindow,{{L"删除这条短语？",phrase.title,L"",L"删除",L"保留"},
        {L"Delete this phrase?",phrase.title,L"",L"Delete",L"Keep"}},context)){
        auto next=replyLibrary;
        std::erase_if(next.phrases,[&](const auto& item){return item.id==phrase.id;});
        try{CommitReplyLibrary(std::move(next),ReplyText(L"短语已删除。",L"Phrase deleted."));}
        catch(const std::exception&){ReplyNotice(mainWindow,L"删除未保存",L"Deletion was not saved",L"请检查本地存储后重试。",L"Check local storage and try again.");}
    }
    return true;
}
