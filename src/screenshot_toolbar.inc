// Included in the screenshot session; all controls share the host palette.
struct ToolButton {int id;Tool tool;const wchar_t* zh;const wchar_t* en;const wchar_t* glyph;};
const ToolButton toolButtons[]={{101,RectTool,L"矩形",L"Rectangle",L"square"},{114,OvalTool,L"椭圆",L"Ellipse",L"ellipse"},{115,Line,L"直线",L"Line",L"line"},{102,Arrow,L"箭头",L"Arrow",L"arrow"},{116,Pencil,L"铅笔",L"Pencil",L"pencil"},{104,Mosaic,L"马赛克",L"Mosaic",L"mosaic"},{103,Label,L"文字",L"Text",L"text"},{117,Step,L"步骤",L"Step",L"step"},{118,Highlight,L"高亮",L"Highlight",L"highlight"}};
std::vector<HWND> propertyControls;
std::vector<int> propertyWidths;
HWND tooltip{};
RECT propertyBar{},hintBar{};
bool hintVisible=true;
constexpr COLORREF HintSurface=RGB(42,61,88);
constexpr UINT HintTextFlags=DT_CENTER|DT_WORDBREAK|DT_NOPREFIX;
RECT HintTextBounds(RECT bar){
    InflateRect(&bar,-Scale(overlay,12),-Scale(overlay,7));
    if(!capturePin)bar.right-=Scale(overlay,28);
    return bar;
}
const wchar_t* CaptureHint(){
    if(capturePin)return context.english?L"Drag to pin · Click to select a window / display · Esc cancel":L"拖动框选，松手贴图 · 单击选取窗口 / 整屏 · Esc 取消";
    if(windowMode)return context.english?L"Click a window · Esc cancel":L"点击目标窗口 · Esc 取消";
    if(!hasSelection)return context.english?
        L"Move to pick a window / display · Click to confirm · Drag to select · Esc cancel · R RGB · H HEX":
        L"移动鼠标预选窗口 / 整屏 · 单击确认 · 拖动框选 · Esc 取消 · R 复制 RGB · H 复制十六进制";
    if(tool==Label&&editor)return context.english?L"Enter new line · Ctrl+Enter confirm · Esc cancel text":L"Enter 换行 · Ctrl+Enter 确认文字 · Esc 取消文字";
    return context.english?
        L"Shift square / circle · Ctrl+Z undo · Ctrl+Shift+Z redo · Right-click reselect · Enter copy · Esc cancel · R RGB · H HEX":
        L"Shift 正方形 / 正圆 · Ctrl+Z 撤销 · Ctrl+Shift+Z 重做 · 右键重选 · Enter 复制 · Esc 取消 · R 复制 RGB · H 复制十六进制";
}
RECT MarkSelectionFrame(const Annotation& mark){
    auto bounds=shot::Bounds(mark);
    const bool liveStep=editor&&mark.tool==Step&&editingMark==selectedMark;
    if(mark.tool==Step&&!liveStep&&!mark.text.empty()){
        auto text=StepTextBounds(mark,base.width,base.height);
        UnionRect(&bounds,&bounds,&text);
    }
    const auto a=OverlayPoint({bounds.left,bounds.top}),b=OverlayPoint({bounds.right,bounds.bottom});
    RECT frame{a.x,a.y,b.x,b.y};
    if(liveStep)UnionRect(&frame,&frame,&liveStepTextBounds);
    const int pad=Scale(overlay,4);
    InflateRect(&frame,pad,pad);
    return frame;
}
void PositionMarkDelete(){
    const auto button=GetDlgItem(overlay,123);
    if(!button)return;
    if(!hasSelection||capturePin||RangeFeedbackVisible()||selectedMark<0||static_cast<size_t>(selectedMark)>=applied||
        (editor&&!EditingStep()&&editingMark==selectedMark)){
        if(GetWindowLongPtrW(button,GWL_STYLE)&WS_VISIBLE)ShowWindow(button,SW_HIDE);
        return;
    }
    const auto bounds=MarkSelectionFrame(annotations[selectedMark]);
    RECT client{};
    GetClientRect(overlay,&client);
    const int size=Scale(overlay,28),gap=Scale(overlay,4);
    const int x=std::clamp<int>(bounds.right-size/2,gap,std::max<int>(gap,client.right-size-gap));
    const int y=std::clamp<int>(bounds.top-size-gap,gap,std::max<int>(gap,client.bottom-size-gap));
    SetWindowPos(button,nullptr,x,y,size,size,SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
}
int cornerRadius=0;
POINT toolbarOrigin{-1,-1};
void ChooseTool(Tool value);
LRESULT CALLBACK PropertyProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_KEYDOWN&&wp==VK_ESCAPE){PostMessageW(overlay,WM_KEYDOWN,VK_ESCAPE,0);return 0;}
    if(msg==WM_PAINT){wchar_t cls[32]{};GetClassNameW(hwnd,cls,32);bool combo=_wcsicmp(cls,L"ComboBox")==0,check=_wcsicmp(cls,L"Button")==0;if(combo||check){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT r{};GetClientRect(hwnd,&r);auto colors=ui::Colors(context);Fill(dc,r,colors.surface);wchar_t label[128]{};GetWindowTextW(hwnd,label,128);int size=Scale(overlay,14);RECT box{4,(r.bottom-size)/2,4+size,(r.bottom+size)/2};if(check){ui::Box(dc,box,SendMessageW(hwnd,BM_GETCHECK,0,0)==BST_CHECKED?colors.accent:colors.surface,colors.line,3);if(SendMessageW(hwnd,BM_GETCHECK,0,0)==BST_CHECKED)Text(dc,L"✓",box,11,ui::PrimaryInk(context),true,DT_CENTER|DT_VCENTER|DT_SINGLELINE);r.left=box.right+6;}else{ui::Box(dc,r,colors.surface,GetFocus()==hwnd?colors.accent:colors.line,5);Text(dc,L"⌄",{r.right-size-5,0,r.right-3,r.bottom},12,colors.secondary);r.left+=8;r.right-=size+8;}Text(dc,label,r,type::badge,colors.ink,DT_LEFT|DT_VCENTER|DT_SINGLELINE);EndPaint(hwnd,&ps);return 0;}}
    if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS||msg==BM_SETCHECK)InvalidateRect(hwnd,nullptr,FALSE);
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,PropertyProc,2);return DefSubclassProc(hwnd,msg,wp,lp);
}
void RefreshProperties(){
    for(auto control:propertyControls)DestroyWindow(control);propertyControls.clear();propertyWidths.clear();
    if(!hasSelection||(!effectsVisible&&tool==Select)||capturePin)return;
    auto add=[&](const wchar_t* cls,int id,const wchar_t* title,int x,int width,DWORD style){auto c=CreateWindowExW(0,cls,title,WS_CHILD|style,Scale(overlay,x),0,Scale(overlay,width),Scale(overlay,26),overlay,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(id>=300?captionFont:badgeFont),TRUE);propertyControls.push_back(c);propertyWidths.push_back(width);if((wcscmp(cls,L"BUTTON")==0&&(style&BS_TYPEMASK)==BS_AUTOCHECKBOX)||wcscmp(cls,L"COMBOBOX")==0)SetWindowSubclass(c,PropertyProc,2,0);return c;};
    int x=10;
    auto textWidth=[&](const wchar_t* text,int padding){auto dc=GetDC(overlay);auto old=SelectObject(dc,badgeFont);SIZE size{};GetTextExtentPoint32W(dc,text,static_cast<int>(wcslen(text)),&size);SelectObject(dc,old);ReleaseDC(overlay,dc);return MulDiv(size.cx,96,GetDpiForWindow(overlay))+padding;};
    auto slider=[&](int id,const wchar_t* name,int value,int min,int max){add(L"STATIC",0,name,x,textWidth(name,2),SS_CENTERIMAGE);auto c=add(TRACKBAR_CLASSW,id,L"",x,56,TBS_HORZ|TBS_NOTICKS);SendMessageW(c,TBM_SETRANGE,TRUE,MAKELPARAM(min,max));SendMessageW(c,TBM_SETPOS,TRUE,value);auto label=std::to_wstring(value);add(L"STATIC",id+100,label.c_str(),x,26,SS_CENTERIMAGE);};
    auto check=[&](int id,const wchar_t* name,bool value){auto c=add(L"BUTTON",id,name,x,textWidth(name,26),BS_AUTOCHECKBOX);SendMessageW(c,BM_SETCHECK,value?BST_CHECKED:BST_UNCHECKED,0);};
    auto combo=[&](int id,std::initializer_list<const wchar_t*> options,int selected){int width=80;for(auto label:options)width=std::max(width,textWidth(label,28));auto c=add(L"COMBOBOX",id,L"",x,width,CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL);ui::ThemeNativeScrollControl(c,context);for(auto value:options)SendMessageW(c,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));SendMessageW(c,CB_SETCURSEL,selected,0);SetWindowPos(c,nullptr,0,0,Scale(overlay,width),Scale(overlay,200),SWP_NOMOVE|SWP_NOZORDER);};
    if(effectsVisible){slider(220,context.english?L"Radius":L"圆角",cornerRadius,0,200);add(L"BUTTON",221,context.english?L"Default":L"使用默认",x,textWidth(context.english?L"Default":L"使用默认",18),BS_OWNERDRAW);x+=120;check(222,context.english?L"Background":L"背景",useBackground);return;}
    auto& s=styles[tool];
    if(tool!=Highlight)slider(200,context.english?L"Size":L"大小",s.size,tool==Label||tool==Step?12:1,tool==Label||tool==Step?72:tool==Pencil||tool==Mosaic?80:20);
    slider(201,context.english?L"Opacity":L"不透明度",s.opacity,10,100);
    if(tool!=Mosaic&&tool!=Highlight){add(L"BUTTON",202,context.english?L"Color":L"颜色",x,textWidth(context.english?L"Color":L"颜色",18),BS_OWNERDRAW);x+=73;}
    if(tool==RectTool||tool==OvalTool||tool==Step)check(203,context.english?L"Filled":L"实心",s.filled);
    if(tool==RectTool)check(204,context.english?L"Rounded":L"圆角",s.rounded);
    if(tool==Pencil||tool==Mosaic){if(tool==Mosaic)combo(205,context.english?std::initializer_list<const wchar_t*>{L"Blur",L"Mosaic"}:std::initializer_list<const wchar_t*>{L"毛玻璃",L"马赛克"},s.effect-1);else combo(205,context.english?std::initializer_list<const wchar_t*>{L"Pen",L"Blur",L"Mosaic"}:std::initializer_list<const wchar_t*>{L"画笔",L"毛玻璃",L"马赛克"},s.effect);slider(206,context.english?L"Strength":L"强度",s.strength,4,30);if(tool==Mosaic)check(207,context.english?L"Region":L"矩形区域",s.region);}
    if(tool==Highlight)combo(208,context.english?std::initializer_list<const wchar_t*>{L"Rectangle",L"Ellipse"}:std::initializer_list<const wchar_t*>{L"矩形",L"椭圆"},s.ellipse?1:0);
    if(tool==Label||tool==Step){combo(209,{L"Segoe UI",context.english?L"YaHei":L"微软雅黑",L"Consolas"},s.font==L"Consolas"?2:s.font==L"Microsoft YaHei"?1:0);if(tool==Label){combo(210,context.english?std::initializer_list<const wchar_t*>{L"Plain",L"Background",L"Outline"}:std::initializer_list<const wchar_t*>{L"普通",L"底色",L"描边"},s.textStyle);add(L"BUTTON",211,context.english?L"Style color":L"样式颜色",x,textWidth(context.english?L"Style color":L"样式颜色",18),BS_OWNERDRAW);}}
}
void MoveToolbar(POINT origin){
    if(!hasSelection||capturePin||IsRectEmpty(&annotationBar))return;
    RECT client{};GetClientRect(overlay,&client);int dpi=GetDpiForWindow(overlay),width=MulDiv(client.right,96,dpi),height=MulDiv(client.bottom,96,dpi),barWidth=MulDiv(annotationBar.right-annotationBar.left,96,dpi);
    origin.x=std::clamp<LONG>(origin.x,8,std::max(8,width-barWidth-8));origin.y=std::clamp<LONG>(origin.y,8,std::max(8,height-150));
    int dx=Scale(overlay,origin.x)-annotationBar.left,dy=Scale(overlay,origin.y)-annotationBar.top;if(!dx&&!dy)return;
    RECT dirty=annotationBar;if(!IsRectEmpty(&propertyBar))UnionRect(&dirty,&dirty,&propertyBar);if(hintVisible)UnionRect(&dirty,&dirty,&hintBar);RECT next=dirty;OffsetRect(&next,dx,dy);UnionRect(&dirty,&dirty,&next);
    // Move the group without presenting intermediate child positions or erased backgrounds.
    auto batch=BeginDeferWindowPos(static_cast<int>(controls.size()+propertyControls.size()));if(!batch)return;
    auto move=[&](HWND c){if(!batch||!(GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE)||GetDlgCtrlID(c)==123)return;RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,overlay,reinterpret_cast<POINT*>(&r),2);batch=DeferWindowPos(batch,c,nullptr,r.left+dx,r.top+dy,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_NOCOPYBITS);};
    for(auto c:controls)move(c);for(auto c:propertyControls)move(c);if(!batch||!EndDeferWindowPos(batch))return;
    toolbarOrigin=origin;OffsetRect(&annotationBar,dx,dy);if(!IsRectEmpty(&propertyBar))OffsetRect(&propertyBar,dx,dy);OffsetRect(&hintBar,dx,dy);
    RedrawWindow(overlay,&dirty,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
}
LRESULT CALLBACK GripProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){static POINT anchor{},origin{};static bool active=false;if(msg==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,active?IDC_SIZEALL:IDC_HAND));return TRUE;}if(msg==WM_LBUTTONDOWN){anchor={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ClientToScreen(hwnd,&anchor);origin={MulDiv(annotationBar.left,96,GetDpiForWindow(overlay)),MulDiv(annotationBar.top,96,GetDpiForWindow(overlay))};active=true;SetCapture(hwnd);return 0;}if(msg==WM_MOUSEMOVE&&active){POINT now{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ClientToScreen(hwnd,&now);MoveToolbar({origin.x+MulDiv(now.x-anchor.x,96,GetDpiForWindow(overlay)),origin.y+MulDiv(now.y-anchor.y,96,GetDpiForWindow(overlay))});return 0;}if(msg==WM_LBUTTONUP&&active){active=false;ReleaseCapture();return 0;}if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,GripProc,1);return DefSubclassProc(hwnd,msg,wp,lp);}
void LayoutControls(){
    tooltip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP,0,0,0,0,overlay,nullptr,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(tooltip,WM_SETFONT,reinterpret_cast<WPARAM>(captionFont),FALSE);
    SendMessageW(tooltip,TTM_SETMAXTIPWIDTH,0,Scale(overlay,300));
    for(int id=101;id<=125;++id){
        if(id>=111&&id<=113)continue;
        const wchar_t* title=L"";switch(id){case 105:title=context.english?L"Undo":L"撤销";break;case 106:title=context.english?L"Redo":L"重做";break;case 107:title=context.english?L"Copy and close":L"复制后关闭";break;case 108:title=context.english?L"Save":L"保存";break;case 109:title=context.english?L"Pin":L"贴图";break;case 110:title=context.english?L"Cancel":L"取消";break;case 119:title=context.english?L"Recognize text (O)":L"OCR 文字识别 (O)";break;case 121:title=context.english?L"Scrolling capture (S)":L"长截图 (S)";break;case 122:title=context.english?L"Effects":L"特效";break;case 123:title=context.english?L"Delete mark":L"删除标记";break;case 124:title=context.english?L"Drag toolbar":L"拖动工具栏";break;case 125:title=context.english?L"Hide hints":L"关闭提示条";break;}
        for(auto& b:toolButtons)if(id==b.id)title=context.english?b.en:b.zh;
        auto c=Button(overlay,id,title,0,0,34,34,BS_OWNERDRAW);controls.push_back(c);if(id==124)SetWindowSubclass(c,GripProc,1,0);TOOLINFOW ti{sizeof(ti)};ti.uFlags=TTF_IDISHWND|TTF_SUBCLASS;ti.hwnd=overlay;ti.uId=reinterpret_cast<UINT_PTR>(c);ti.lpszText=const_cast<wchar_t*>(title);SendMessageW(tooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&ti));
    }PositionControls();
}
void PositionControls(){
    if(controls.empty()||!overlay)return;RECT client{};GetClientRect(overlay,&client);int dpi=GetDpiForWindow(overlay),width=MulDiv(client.right,96,dpi),height=MulDiv(client.bottom,96,dpi);
    std::array<bool,26> shown{};
    if(RangeFeedbackVisible()){
        annotationBar={};propertyBar={};hintBar={};
        for(auto c:controls)ShowWindow(c,SW_HIDE);
        for(auto c:propertyControls)ShowWindow(c,SW_HIDE);
        return;
    }
    auto move=[&](int id,int x,int y,int w=32,int h=34){auto control=GetDlgItem(overlay,id);shown[id-100]=true;SetWindowPos(control,nullptr,Scale(overlay,x),Scale(overlay,y),Scale(overlay,w),Scale(overlay,h),SWP_NOZORDER|SWP_NOACTIVATE);ShowWindow(control,SW_SHOWNA);};
    annotationBar={};propertyBar={};hintBar={};
    if(hasSelection&&!capturePin){const auto canvas=CapturePlacement().canvas;int optionsWidth=20;for(auto w:propertyWidths)optionsWidth+=w+4;int barWidth=std::min(std::max(676,optionsWidth),width-16);int x=std::clamp(MulDiv(canvas.left+canvas.right,48,dpi)-barWidth/2,8,std::max(8,width-barWidth-8));int y=MulDiv(canvas.bottom,96,dpi)+12;if(y+150>height)y=std::max(8,height-150);if(toolbarOrigin.x>=0){x=std::clamp(int(toolbarOrigin.x),8,std::max(8,width-barWidth-8));y=std::clamp(int(toolbarOrigin.y),8,std::max(8,height-150));}annotationBar={Scale(overlay,x),Scale(overlay,y),Scale(overlay,x+barWidth),Scale(overlay,y+48)};int cx=x+7;for(int id:{124,101,114,115,102,116,104,103,117,118,105,106,119,121,109,122,108,107}){move(id,cx,y+7);cx+=std::max(28,(barWidth-14)/18);}
        int py=y+54;int total=propertyControls.empty()?0:static_cast<int>((propertyControls.size()-1)*4);for(auto w:propertyWidths)total+=w;
        int optionBarWidth=std::min(barWidth,total+20),optionX=x+(barWidth-optionBarWidth)/2,px=optionX+10;
        int excess=std::max(0,total-(optionBarWidth-20));
        for(size_t i=0;i<propertyControls.size();++i){auto c=propertyControls[i];int w=propertyWidths[i];wchar_t className[32]{};GetClassNameW(c,className,32);if(_wcsicmp(className,TRACKBAR_CLASSW)==0){int shrink=std::min(excess,std::max(0,w-24));w-=shrink;excess-=shrink;}SetWindowPos(c,nullptr,Scale(overlay,px),Scale(overlay,py),Scale(overlay,w),Scale(overlay,_wcsicmp(className,L"ComboBox")==0?200:26),SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_SHOWWINDOW);px+=w+4;}
        if(!propertyControls.empty())propertyBar={Scale(overlay,optionX),Scale(overlay,y+50),Scale(overlay,optionX+optionBarWidth),Scale(overlay,y+84)};
        shown[23]=true;
    }else for(auto c:propertyControls)ShowWindow(c,SW_HIDE);
    if(hintVisible||capturePin){
        const bool standalone=IsRectEmpty(&annotationBar);
        const int groupWidth=standalone?client.right-Scale(overlay,16):annotationBar.right-annotationBar.left;
        auto dc=GetDC(overlay);
        auto old=SelectObject(dc,captionFont);
        auto bounds=HintTextBounds({0,0,groupWidth,0});
        const int padding=groupWidth-(bounds.right-bounds.left);
        DrawTextW(dc,CaptureHint(),-1,&bounds,HintTextFlags|DT_CALCRECT);
        SelectObject(dc,old);ReleaseDC(overlay,dc);
        const int hintWidth=std::min<int>(groupWidth,bounds.right-bounds.left+padding+Scale(overlay,4));
        const int hintHeight=bounds.bottom-bounds.top+2*Scale(overlay,7);
        const int hintTop=standalone?client.bottom-hintHeight-Scale(overlay,14):
            (propertyBar.bottom?propertyBar.bottom:annotationBar.bottom)+Scale(overlay,5);
        const int center=standalone?client.right/2:(annotationBar.left+annotationBar.right)/2;
        hintBar={center-hintWidth/2,hintTop,center-hintWidth/2+hintWidth,hintTop+hintHeight};
        if(!capturePin)move(125,MulDiv(hintBar.right,96,dpi)-29,MulDiv(hintBar.top+hintBar.bottom,48,dpi)-12,24,24);
    }
    for(auto control:controls)if(!shown[GetDlgCtrlID(control)-100]&&(GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE))ShowWindow(control,SW_HIDE);
    PositionMarkDelete();
    EnableWindow(GetDlgItem(overlay,105),!undoStates.empty());EnableWindow(GetDlgItem(overlay,106),!redoStates.empty());EnableWindow(GetDlgItem(overlay,121),hasSelection&&!applied&&!windowPreview);for(auto c:controls)InvalidateRect(c,nullptr,FALSE);
    // A synchronous canvas paint alone skips these child windows under WS_CLIPCHILDREN.
    if(!IsRectEmpty(&propertyBar))RedrawWindow(overlay,&propertyBar,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
}
void DrawControl(const DRAWITEMSTRUCT& item){if(item.CtlType==ODT_COMBOBOX){auto colors=ui::Colors(context);Fill(item.hDC,item.rcItem,item.itemState&ODS_SELECTED?colors.soft:colors.surface);if(item.itemID!=static_cast<UINT>(-1)){wchar_t value[128]{};SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(value));auto r=item.rcItem;r.left+=6;Text(item.hDC,value,r,type::badge,colors.ink,DT_LEFT|DT_VCENTER|DT_SINGLELINE);}return;}auto dc=item.hDC;int id=item.CtlID;auto colors=ui::Colors(context);bool active=false;const wchar_t* glyph=nullptr;for(auto& b:toolButtons)if(id==b.id){active=tool==b.tool;glyph=b.glyph;}
    switch(id){case 130:glyph=L"capture-scroll";active=autoScroll;break;case 131:glyph=L"back";break;case 105:glyph=L"undo";break;case 106:glyph=L"redo";break;case 107:glyph=L"copy";break;case 108:glyph=L"download";break;case 109:glyph=L"pin";break;case 125:case 110:glyph=L"close";break;case 119:glyph=L"ocr";break;case 121:glyph=L"capture-scroll";break;case 122:glyph=L"capture-effects";active=effectsVisible;break;case 123:glyph=L"trash";break;}
    if(id==125){
        Fill(dc,item.rcItem,HintSurface);
        const int size=Scale(overlay,14),x=(item.rcItem.right-size)/2,y=(item.rcItem.bottom-size)/2;
        ui::Icon(dc,L"close",{x,y,x+size,y+size},false,false,RGB(255,255,255));
        return;
    }
    bool primary=id==107;auto bg=ui::ButtonFill(item,primary?colors.accent:active?colors.soft:colors.surface,primary?ui::PrimaryInk(context):colors.ink);Fill(dc,item.rcItem,colors.surface);ui::Box(dc,item.rcItem,bg,bg,Scale(overlay,7));auto ink=primary?ui::PrimaryInk(context):active?colors.accent:colors.ink;if(item.itemState&ODS_DISABLED)ink=colors.secondary;
    int w=item.rcItem.right,h=item.rcItem.bottom;if(glyph){int s=Scale(overlay,18);ui::Icon(dc,glyph,{(w-s)/2,(h-s)/2,(w+s)/2,(h+s)/2},false,false,ink);}else{wchar_t title[100]{};GetWindowTextW(item.hwndItem,title,100);Text(dc,id==124?L"⠿":title,item.rcItem,id==124?type::caption:type::badge,ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}
    if(id==202||id==211){auto r=item.rcItem;r.top=r.bottom-4;Fill(dc,r,id==202?styles[tool].color:styles[tool].effectColor);}
}
void ChooseTool(Tool value){tool=tool==value?Select:value;selectedMark=-1;effectPreview={};effectsVisible=false;RefreshProperties();PositionControls();InvalidateRect(overlay,nullptr,FALSE);}
void ApplyStyle(COLORREF Style::*colorMember=nullptr){
    SaveStyles();
    if(selectedMark>=0&&static_cast<size_t>(selectedMark)<applied){
        SaveUndo();
        if(colorMember)annotations[selectedMark].style.*colorMember=styles[tool].*colorMember;
        else annotations[selectedMark].style=styles[tool];
        if(tool==Highlight)for(size_t i=0;i<applied;++i)if(annotations[i].tool==Highlight)annotations[i].style.opacity=styles[tool].opacity;
        annotations.resize(applied);
    }
    if(editor&&!colorMember)ConfigureTextEditor();
    Compose(colorMember==nullptr);
}

UINT_PTR CALLBACK AnnotationColorHook(HWND dialog,UINT msg,WPARAM wp,LPARAM lp){
    constexpr UINT_PTR previewTimer=0x5b01;
    if(msg==WM_INITDIALOG){
        const auto choose=reinterpret_cast<const CHOOSECOLORW*>(lp);
        POINT center{(selection.left+selection.right)/2,(selection.top+selection.bottom)/2};
        ClientToScreen(choose->hwndOwner,&center);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromPoint(center,MONITOR_DEFAULTTONEAREST),&monitor);
        RECT bounds{};GetWindowRect(dialog,&bounds);
        const LONG width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
        const auto work=monitor.rcWork;
        const LONG x=std::clamp(center.x-width/2,work.left,std::max(work.left,work.right-width));
        const LONG y=std::clamp(center.y-height/2,work.top,std::max(work.top,work.bottom-height));
        SetWindowPos(dialog,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        if(tool==Label&&(editor||selectedMark>=0)){
            SetPropW(dialog,L"zbox.colorProperty",reinterpret_cast<HANDLE>(choose->lCustData));
            SetTimer(dialog,previewTimer,32,nullptr);
        }
    }else if(msg==WM_TIMER&&wp==previewTimer){
        BOOL valid[3]{};
        const auto r=GetDlgItemInt(dialog,COLOR_RED,&valid[0],FALSE);
        const auto g=GetDlgItemInt(dialog,COLOR_GREEN,&valid[1],FALSE);
        const auto b=GetDlgItemInt(dialog,COLOR_BLUE,&valid[2],FALSE);
        const auto member=reinterpret_cast<INT_PTR>(GetPropW(dialog,L"zbox.colorProperty"))==211?&Style::effectColor:&Style::color;
        if(valid[0]&&valid[1]&&valid[2]&&r<=255&&g<=255&&b<=255&&styles[Label].*member!=RGB(r,g,b)){
            styles[Label].*member=RGB(r,g,b);
            if(selectedMark>=0)annotations[selectedMark].style.*member=RGB(r,g,b);
            Compose(false);
        }
    }else if(msg==WM_DESTROY){
        KillTimer(dialog,previewTimer);
        RemovePropW(dialog,L"zbox.colorProperty");
    }
    return 0;
}
void ChooseAnnotationColor(HWND owner,int property){
    static COLORREF custom[16]{};
    const auto member=property==202?&Style::color:&Style::effectColor;
    const auto original=styles[tool].*member;
    const auto originalMarkColor=selectedMark>=0?annotations[selectedMark].style.*member:original;
    CHOOSECOLORW choose{sizeof(choose)};
    choose.hwndOwner=owner;choose.rgbResult=original;choose.lpCustColors=custom;
    choose.Flags=CC_FULLOPEN|CC_RGBINIT|CC_ENABLEHOOK;
    choose.lpfnHook=AnnotationColorHook;choose.lCustData=property;
    // Labels preview their exported outline/background. Steps keep the native editor's line layout.
    const bool hideEditor=editor&&!EditingStep();
    if(hideEditor)ShowWindow(editor,SW_HIDE);
    const bool accepted=ChooseColorW(&choose)!=FALSE;
    if(selectedMark>=0)annotations[selectedMark].style.*member=originalMarkColor;
    styles[tool].*member=accepted?choose.rgbResult:original;
    if(accepted&&choose.rgbResult!=original)ApplyStyle(member);
    else Compose(false);
    if(hideEditor&&editor)ShowWindow(editor,SW_SHOWNA);
    SetFocus(editor?editor:owner);
    InvalidateRect(GetDlgItem(owner,property),nullptr,FALSE);
}
