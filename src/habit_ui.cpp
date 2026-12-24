#include "habit_ui.hpp"
#include <uxtheme.h>
#include <commdlg.h>
namespace zbox::habitapp {
namespace {std::vector<Surface*> modals;
void DrawHabitGlyph(HDC dc, HWND window, const std::string& name, RECT bounds) {
    const auto p=ui::Colors(context);
    COLORREF tint=p.accent;
    if(!ui::IsDark(context)&&context.skin!=ui::Skin::Minimal&&context.skin!=ui::Skin::Rose){
        if(name=="stand"||name=="meditate")tint=RGB(36,151,145);
        if(name=="run"||name=="book")tint=RGB(199,138,47);
        if(name=="words")tint=RGB(117,93,186);
    }
    const auto fill=Mix(p.surface,tint,10);
    ui::Box(dc,bounds,fill,fill,Scale(window,10));
    InflateRect(&bounds,-(bounds.right-bounds.left)/6,-(bounds.bottom-bounds.top)/6);
    ui::ImageFile(dc,ExeDirectory()/L"glyphs"/(Wide(name)+L".png"),bounds,tint,fill);
}

void DrawSurfaceButton(HWND window,const Surface& surface,const DRAWITEMSTRUCT& item) {
    const auto p=ui::Colors(context);
    const auto found=surface.buttons.find(item.CtlID);
    const ButtonAppearance basic{};
    const auto& appearance=found==surface.buttons.end()?basic:found->second;
    const auto look=appearance.look;
    const bool primary=surface.primary.contains(item.CtlID);
    const bool pressed=(item.itemState&ODS_SELECTED)!=0;
    const bool enabled=IsWindowEnabled(item.hwndItem);
    const auto background=appearance.background!=CLR_INVALID?appearance.background:surface.plain?p.surface:p.canvas;
    const bool flat=look==ButtonLook::Tab||look==ButtonLook::Link||look==ButtonLook::Date;
    auto ink=primary?ui::PrimaryInk(context):appearance.ink!=CLR_INVALID?appearance.ink:
        (appearance.selected||look==ButtonLook::Link)?p.accent:look==ButtonLook::Tab?p.secondary:p.ink;
    if(!enabled)ink=Mix(background,ink,45);
    auto fill=primary?p.accent:appearance.fill!=CLR_INVALID?appearance.fill:
        (pressed||(appearance.selected&&look!=ButtonLook::Tab))?p.soft:flat?background:p.surface;
    fill=ui::ButtonFill(item,fill,ink);
    RECT bounds=item.rcItem;
    Fill(item.hDC,bounds,background);
    if(fill!=background)ui::Box(item.hDC,bounds,fill,fill,Scale(window,8));
    if(look==ButtonLook::Tab&&appearance.selected)
        Fill(item.hDC,{bounds.left,bounds.bottom-Scale(window,2),bounds.right,bounds.bottom},p.accent);
    std::wstring label(size_t(GetWindowTextLengthW(item.hwndItem))+1,L'\0');
    GetWindowTextW(item.hwndItem,label.data(),int(label.size()));
    label.resize(wcslen(label.c_str()));
    if(appearance.iconOnly)label.clear();
    RECT text=bounds;
    if(look==ButtonLook::Template){
        const int iconSize=Scale(window,32),x=(bounds.left+bounds.right-iconSize)/2,y=bounds.top+Scale(window,8);
        DrawHabitGlyph(item.hDC,window,appearance.glyph,{x,y,x+iconSize,y+iconSize});
        text.top=y+iconSize;
    }else if(look==ButtonLook::Filter){
        const int iconSize=Scale(window,14),x=bounds.left+Scale(window,7),y=(bounds.top+bounds.bottom-iconSize)/2;
        const auto boxFill=appearance.selected?p.accent:p.surface;
        RECT checkbox{x,y,x+iconSize,y+iconSize};
        ui::Box(item.hDC,checkbox,boxFill,appearance.selected?p.accent:p.line,Scale(window,3));
        if(appearance.selected){InflateRect(&checkbox,-Scale(window,2),-Scale(window,2));ui::Icon(item.hDC,L"check",checkbox,false,false,ui::PrimaryInk(context));}
        text.left=x+iconSize+Scale(window,4);
    }else if(appearance.icon){
        const int iconSize=Scale(window,16),gap=label.empty()?0:Scale(window,6);
        const int labelWidth=std::min<int>(MeasureText(window,label,appearance.style).cx+Scale(window,2),bounds.right-bounds.left-iconSize-gap-Scale(window,8));
        const int x=(bounds.left+bounds.right-iconSize-gap-std::max(0,labelWidth))/2;
        const int y=(bounds.top+bounds.bottom-iconSize)/2;
        ui::Icon(item.hDC,appearance.icon,{x,y,x+iconSize,y+iconSize},false,false,ink);
        text.left=x+iconSize+gap;
        text.right=std::max<LONG>(text.left,text.left+labelWidth);
    }
    if(look==ButtonLook::Date){
        text.bottom-=Scale(window,appearance.dateDots?7:0);
        const COLORREF colors[]={p.accent,ui::IsDark(context)?RGB(102,183,154):RGB(34,135,108),p.secondary};
        int dots=0;for(int i=0;i<3;++i)if(appearance.dateDots&(1u<<i))++dots;
        int x=(bounds.left+bounds.right-Scale(window,dots*5-2))/2;
        const int y=bounds.bottom-Scale(window,8),size=Scale(window,3);
        for(int i=0;i<3;++i)if(appearance.dateDots&(1u<<i)){
            const auto color=primary?ui::PrimaryInk(context):colors[i];
            ui::Box(item.hDC,{x,y,x+size,y+size},color,color,size/2+1);
            x+=Scale(window,5);
        }
    }
    const UINT alignment=look==ButtonLook::Filter?DT_LEFT:DT_CENTER;
    Text(item.hDC,label,text,appearance.style,ink,alignment|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX,GetDpiForWindow(window));
}

void PaintDarkComboArrow(HWND window){auto palette=ui::Colors(context);
    COMBOBOXINFO info{sizeof(info)};if(!GetComboBoxInfo(window,&info))return;auto dc=GetDC(window);if(!dc)return;RECT r=info.rcButton;Fill(dc,r,palette.surface);
    int x=(r.left+r.right)/2,y=(r.top+r.bottom)/2,s=std::max(3,Scale(window,4));POINT points[]={{x-s,y-s/2},{x+s,y-s/2},{x,y+s/2}};auto brush=CreateSolidBrush(palette.ink);auto old=SelectObject(dc,brush),pen=SelectObject(dc,GetStockObject(NULL_PEN));Polygon(dc,points,3);SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(brush);ReleaseDC(window,dc);
}
LRESULT CALLBACK ThemeChromeProc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(msg==WM_NCDESTROY){RemoveWindowSubclass(window,ThemeChromeProc,id);return DefSubclassProc(window,msg,wp,lp);}
    auto result=DefSubclassProc(window,msg,wp,lp);if(!ui::IsDark(context))return result;
    if(msg==WM_PAINT)PaintDarkComboArrow(window);
    return result;
}
}

std::wstring Tr(const wchar_t* zh,const wchar_t* en){return context.english?en:zh;}
SIZE MeasureText(HWND window,const std::wstring& label,TextStyle style,int wrapWidth){
    auto dc=GetDC(window);
    auto font=Font(style,GetDpiForWindow(window));
    auto previous=SelectObject(dc,font);
    RECT rect{0,0,Scale(window,wrapWidth),0};
    DrawTextW(dc,label.c_str(),static_cast<int>(label.size()),&rect,DT_CALCRECT|DT_NOPREFIX|(wrapWidth?DT_WORDBREAK:DT_SINGLELINE));
    SelectObject(dc,previous);
    DeleteObject(font);
    ReleaseDC(window,dc);
    return {rect.right,rect.bottom};
}
COLORREF Mix(COLORREF base,COLORREF tint,int percent){
    const auto channel=[percent](int from,int to){return (from*(100-percent)+to*percent)/100;};
    return RGB(channel(GetRValue(base),GetRValue(tint)),channel(GetGValue(base),GetGValue(tint)),channel(GetBValue(base),GetBValue(tint)));
}
bool Confirm(HWND owner,const wchar_t* tz,const wchar_t* te,const wchar_t* bz,const wchar_t* be,const wchar_t* az,const wchar_t* ae){return ui::ConfirmReminder(owner,{{tz,bz,L"",az,L"保留并返回"},{te,be,L"",ae,L"Keep and return"}},context);}
void ErrorMessage(HWND owner,const std::exception& e){auto text=Wide(e.what());auto split=text.find(L" / ");auto zh=split==text.npos?text:text.substr(0,split),en=split==text.npos?text:text.substr(split+3);ui::ConfirmReminder(owner,{{L"无法完成操作",zh,L"",L"",L"返回"},{L"Cannot complete action",en,L"",L"",L"Back"}},context);}
Surface::Surface(){}Surface::~Surface(){if(window&&IsWindow(window))DestroyWindow(window);if(font)DeleteObject(font);if(readingFont)DeleteObject(readingFont);if(brush)DeleteObject(brush);}
RECT Surface::R(RECT r)const{return {Scale(window,r.left),Scale(window,r.top+topInset),Scale(window,r.right),Scale(window,r.bottom+topInset)};}
void Surface::Label(std::wstring t,int x,int y,int w,int h,TextStyle style,COLORREF color,UINT flags){draw.push_back({{x,y,x+w,y+h},std::move(t),style,color,flags});}
void Surface::Card(int x,int y,int w,int h){Draw d;d.rect={x,y,x+w,y+h};d.card=true;draw.push_back(d);}
void Surface::Block(int x,int y,int w,int h,COLORREF fill,int radius){Draw d;d.rect={x,y,x+w,y+h};d.card=true;d.fill=fill;d.radius=radius;draw.push_back(d);}
void Surface::Glyph(const std::string& name,int x,int y,int size){Draw d;d.rect={x,y,x+size,y+size};d.glyph=name;draw.push_back(d);}
HWND Surface::Btn(int id,const wchar_t* zh,const wchar_t* en,int x,int y,int w,int h,bool filled,bool foot){auto handle=Button(ControlParent(y,foot),id,Tr(zh,en).c_str(),x,y,w,h,BS_OWNERDRAW);controls[id]={handle,{x,y,x+w,y+h},foot,zh,en};if(filled)primary.insert(id);return handle;}
HWND Surface::Edit(int id,const std::string& value,int x,int y,int w,int h,bool multi,int limit,int leading){
    Card(x,y,w,h);draw.back().radius=8;
    const int inset=multi?7:std::max(2,(h-20)/2);
    const int fieldTop=y+inset,fieldHeight=h-2*inset;
    const auto style=WS_CHILD|WS_VISIBLE|WS_TABSTOP|(multi?ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL:ES_AUTOHSCROLL);
    auto handle=CreateWindowExW(0,L"EDIT",Wide(value).c_str(),style,Scale(window,x+10+leading),Scale(window,fieldTop),
        Scale(window,w-20-leading),Scale(window,fieldHeight),ControlParent(fieldTop),reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
    if(multi)ui::ThemeNativeScrollControl(handle,context);
    SendMessageW(handle,EM_SETLIMITTEXT,limit,0);
    const bool reading=!multi&&window!=mainWindow;
    SendMessageW(handle,WM_SETFONT,reinterpret_cast<WPARAM>(reading?readingFont:font),TRUE);
    controls[id]={.window=handle,.rect={x+10+leading,fieldTop,x+w-10,fieldTop+fieldHeight},.reading=reading};
    return handle;
}
HWND Surface::Choice(int id,const std::vector<std::wstring>& options,int selected,int x,int y,int w,int h){auto handle=CreateWindowExW(0,L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,Scale(window,x),Scale(window,y),Scale(window,w),Scale(window,320),ControlParent(y),reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);SetWindowSubclass(handle,ThemeChromeProc,2,0);ui::ThemeNativeScrollControl(handle,context);SendMessageW(handle,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),Scale(window,h-6));SendMessageW(handle,CB_SETITEMHEIGHT,0,Scale(window,28));for(auto&t:options)SendMessageW(handle,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(t.c_str()));SendMessageW(handle,CB_SETCURSEL,selected,0);SendMessageW(handle,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);controls[id]={handle,{x,y,x+w,y+h}};return handle;}
void Surface::Set(int id,const std::string& s){SetWindowTextW(controls.at(id).window,Wide(s).c_str());}std::string Surface::Get(int id)const{auto w=controls.at(id).window;std::wstring s(size_t(GetWindowTextLengthW(w))+1,L'\0');GetWindowTextW(w,s.data(),int(s.size()));s.resize(wcslen(s.c_str()));return Utf8(s);}int Surface::Selected(int id)const{return int(SendMessageW(controls.at(id).window,CB_GETCURSEL,0,0));}
void Surface::Clear(){for(auto&[id,c]:controls)DestroyWindow(c.window);controls.clear();draw.clear();primary.clear();buttons.clear();}
void Surface::Arrange(bool scrolling){
    RECT client{};
    GetClientRect(window,&client);
    const auto dpi=GetDpiForWindow(window);
    width=MulDiv(client.right,96,dpi);
    height=MulDiv(client.bottom,96,dpi)-topInset;
    const int bottom=height-footer;
    const bool canScroll=contentScroll!=nullptr;
    scroll=canScroll?std::clamp(scroll,0,std::max(0,contentHeight-bottom)):0;
    leftScroll=canScroll?std::clamp(leftScroll,0,std::max(0,leftHeight-bottom)):0;
    const RECT body{0,Scale(window,topInset+bodyTop),client.right,client.bottom-Scale(window,footer)};
    const bool showScroll=canScroll&&contentHeight>bottom;
    struct Placement {HWND window;int x,y,width,height;UINT flags;};
    std::vector<Placement> fixed,children;
    const auto place=[&](auto& placements,HWND child,int x,int y,int w,int h,bool visible){
        const bool shown=(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)!=0;
        if(scrolling&&!visible&&!shown)return;
        UINT flags=SWP_NOZORDER|SWP_NOACTIVATE;
        if(scrolling)flags|=SWP_NOSIZE|SWP_NOREDRAW|SWP_NOCOPYBITS;
        if(visible!=shown)flags|=visible?SWP_SHOWWINDOW:SWP_HIDEWINDOW;
        placements.push_back({child,x,y,w,h,flags});
    };
    for(auto&[id,c]:controls){
        const auto r=c.rect;
        const bool inBody=!c.footer&&r.top>=bodyTop;
        if(scrolling&&!inBody)continue;
        const int offset=!inBody?0:splitX&&r.left<splitX?leftScroll:scroll;
        const int y=c.footer?bottom+r.top:r.top-offset;
        const int top=Scale(window,y+topInset);
        const int displayHeight=Scale(window,r.bottom-r.top);
        bool combo=false;
        if(!scrolling){
            wchar_t cls[32]{};
            GetClassNameW(c.window,cls,32);
            combo=_wcsicmp(cls,L"COMBOBOX")==0;
        }
        const bool visible=!inBody||(body.bottom>body.top&&top<body.bottom&&top+displayHeight>body.top);
        const bool child=inBody&&bodyViewport;
        place(child?children:fixed,c.window,Scale(window,r.left),top-(child?body.top:0),
            Scale(window,r.right-r.left),combo?Scale(window,320):displayHeight,visible);
    }
    if(bodyViewport&&!scrolling){
        const int barWidth=GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
        const int bodyHeight=std::max(0L,body.bottom-body.top);
        const int viewportWidth=std::max(0L,client.right-(showScroll?barWidth:0));
        place(fixed,bodyViewport,0,body.top,viewportWidth,bodyHeight,true);
        place(fixed,contentScroll,viewportWidth,body.top,barWidth,bodyHeight,showScroll);
    }
    const auto move=[](const std::vector<Placement>& placements){
        if(placements.empty())return;
        auto batch=BeginDeferWindowPos(static_cast<int>(placements.size()));
        for(const auto& p:placements){
            if(!batch)break;
            batch=DeferWindowPos(batch,p.window,nullptr,p.x,p.y,p.width,p.height,p.flags);
        }
        if(!batch||!EndDeferWindowPos(batch)){
            for(const auto& p:placements)SetWindowPos(p.window,nullptr,p.x,p.y,p.width,p.height,p.flags);
        }
    };
    move(fixed);
    move(children);
    if(canScroll){
        const int origin=bodyTop;
        SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS,0,std::max(0,contentHeight-origin-1),
            UINT(std::max(1,bottom-origin)),scroll};
        SetScrollInfo(contentScroll,SB_CTL,&info,FALSE);
    }
    // A child viewport clips every native control throughout the move and repaint.
    if(scrolling){
        RedrawWindow(bodyViewport,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        InvalidateRect(contentScroll,nullptr,FALSE);
    }else RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void Surface::ScrollTo(int value,bool left){
    if(!contentScroll)return;
    auto& offset=left?leftScroll:scroll;
    value=std::clamp(value,0,std::max(0,(left?leftHeight:contentHeight)-(height-footer)));
    if(value==offset)return;
    offset=value;
    Arrange(true);
    if(!left)ui::RevealScrollBar(contentScroll);
}
void Surface::CreateScrollingBody(){
    bodyViewport=CreateWindowExW(WS_EX_CONTROLPARENT,L"zBox.Habit.Viewport",nullptr,
        WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),this);
    Check(bodyViewport!=nullptr,"Habit body viewport");
    contentScroll=CreateWindowExW(0,L"SCROLLBAR",nullptr,WS_CHILD|SBS_VERT,0,0,0,0,
        window,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(contentScroll!=nullptr,"Habit content scrollbar");
}
void Surface::Theme(){
    english=context.english;skin=context.skin;dark=ui::IsDark(context);
    auto p=ui::Colors(context);
    if(brush)DeleteObject(brush);
    brush=CreateSolidBrush(p.surface);
    if(font)DeleteObject(font);
    if(readingFont)DeleteObject(readingFont);
    font=Font(type::body,GetDpiForWindow(window));
    readingFont=Font(type::reading,GetDpiForWindow(window));
    ui::ThemeWindow(window,context);
    if(contentScroll)ui::ThemeScrollBar(contentScroll,plain?p.surface:p.canvas,p.secondary);
    for(auto&[id,c]:controls){
        SendMessageW(c.window,WM_SETFONT,reinterpret_cast<WPARAM>(c.reading?readingFont:font),TRUE);
        if(GetWindowLongPtrW(c.window,GWL_STYLE)&WS_VSCROLL)ui::ThemeNativeScrollControl(c.window,context);
        else SetWindowTheme(c.window,dark?L"DarkMode_Explorer":L"Explorer",nullptr);
        if(!c.zh.empty())SetWindowTextW(c.window,Tr(c.zh.c_str(),c.en.c_str()).c_str());
    }
    InvalidateRect(window,nullptr,TRUE);
    if(bodyViewport)InvalidateRect(bodyViewport,nullptr,FALSE);
}
void Surface::PaintItems(HDC dc,bool fixed){
    const auto p=ui::Colors(context);
    for(const auto& d:draw){
        if((d.rect.top<bodyTop)!=fixed)continue;
        auto rect=d.rect;
        if(!fixed)OffsetRect(&rect,0,-(splitX&&rect.left<splitX?leftScroll:scroll));
        const auto r=R(rect);
        if(!RectVisible(dc,&r))continue;
        if(d.card){
            if(d.fill!=CLR_INVALID&&!d.radius)Fill(dc,r,d.fill);
            else ui::Box(dc,r,d.fill==CLR_INVALID?p.surface:d.fill,d.fill==CLR_INVALID?p.line:d.fill,Scale(window,d.radius?d.radius:12));
        }else if(!d.glyph.empty())DrawHabitGlyph(dc,window,d.glyph,r);
        else Text(dc,d.text,r,d.style,d.color==CLR_INVALID?p.ink:d.color,d.flags|DT_NOPREFIX,GetDpiForWindow(window));
    }
}

void Surface::PaintBody(HDC dc){
    const bool inViewport=bodyViewport!=nullptr;
    RECT area{};
    GetClientRect(inViewport?bodyViewport:window,&area);
    const int top=Scale(window,topInset+bodyTop);
    const int saved=SaveDC(dc);
    if(inViewport){
        const auto p=ui::Colors(context);
        Fill(dc,area,plain?p.surface:p.canvas);
        SetViewportOrgEx(dc,0,-top,nullptr);
    }else IntersectClipRect(dc,0,top,area.right,area.bottom-Scale(window,footer));
    PaintItems(dc,false);
    for(int id:invalid){
        const auto control=controls.find(id);
        if(control==controls.end()||!IsWindowVisible(control->second.window))continue;
        RECT rect{};
        GetWindowRect(control->second.window,&rect);
        MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&rect),2);
        InflateRect(&rect,2,2);
        auto pen=CreatePen(PS_SOLID,Scale(window,1),RGB(190,50,65));
        auto oldPen=SelectObject(dc,pen),oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
        Rectangle(dc,rect.left,rect.top,rect.right,rect.bottom);
        SelectObject(dc,oldPen);
        SelectObject(dc,oldBrush);
        DeleteObject(pen);
    }
    RestoreDC(dc,saved);
}

void Surface::Paint(HDC dc){
    const auto p=ui::Colors(context);
    RECT client{};
    GetClientRect(window,&client);
    Fill(dc,client,plain?p.surface:p.canvas);
    if(cornerRadius)ui::Box(dc,client,p.surface,ui::DialogBorder(context),Scale(window,cornerRadius));
    if(!bodyViewport)PaintBody(dc);
    const int saved=SaveDC(dc);
    IntersectClipRect(dc,0,Scale(window,topInset),client.right,Scale(window,topInset+bodyTop));
    PaintItems(dc,true);
    RestoreDC(dc,saved);
    if(footer){
        const RECT r{0,client.bottom-Scale(window,footer),client.right,client.bottom};
        Fill(dc,r,window==mainWindow?p.canvas:p.surface);
        Fill(dc,{0,r.top,client.right,r.top+1},p.line);
        if(!footerError.empty())Text(dc,footerError,
            {Scale(window,24),r.top+Scale(window,10),client.right-Scale(window,24),r.top+Scale(window,44)},
            type::caption,dark?RGB(255,160,160):RGB(170,40,55),DT_WORDBREAK);
    }
}

bool Surface::Close(){if(canClose&&!canClose())return false;closing=true;ShowWindow(window,SW_HIDE);return true;}
LRESULT CALLBACK SurfaceProc(HWND w,UINT m,WPARAM wp,LPARAM lp){auto s=reinterpret_cast<Surface*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){s=static_cast<Surface*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);s->window=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(s));}if(!s)return DefWindowProcW(w,m,wp,lp);try{if(m==WM_ACTIVATE&&LOWORD(wp)==WA_INACTIVE){auto focus=GetFocus();if(IsChild(w,focus))s->lastFocus=focus;}if(m==WM_SETFOCUS){if(IsWindowEnabled(w)&&IsWindow(s->lastFocus)&&IsChild(w,s->lastFocus))SetFocus(s->lastFocus);return 0;}if(m==WM_ERASEBKGND)return 1;if(m==WM_PAINT){PAINTSTRUCT ps;auto dc=BeginPaint(w,&ps);s->Paint(dc);EndPaint(w,&ps);return 0;}if(m==WM_NOTIFY){auto notice=reinterpret_cast<NMHDR*>(lp);if(!s->loading&&s->command&&notice->code==DTN_DATETIMECHANGE)s->command(int(notice->idFrom),DTN_DATETIMECHANGE);return 0;}if(m==WM_COMMAND){if(!s->loading&&s->command)s->command(LOWORD(wp),HIWORD(wp));return 0;}if(m==WM_CLOSE){s->Close();return 0;}if(m==WM_SIZE){s->Arrange();return 0;}if(m==WM_DPICHANGED){auto r=reinterpret_cast<RECT*>(lp);SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);s->Theme();s->Arrange();return 0;}if(m==WM_SETTINGCHANGE){s->Theme();return 0;}if(m==WM_MOUSEWHEEL){
    POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    ScreenToClient(w,&point);
    const bool left=s->splitX&&point.x<Scale(w,s->splitX);
    const int offset=left?s->leftScroll:s->scroll;
    s->ScrollTo(offset-MulDiv(GET_WHEEL_DELTA_WPARAM(wp),60,WHEEL_DELTA),left);
    return 0;
}if(m==WM_VSCROLL){
    int value=s->scroll;
    switch(LOWORD(wp)){
        case SB_LINEUP:value-=32;break;
        case SB_LINEDOWN:value+=32;break;
        case SB_PAGEUP:value-=300;break;
        case SB_PAGEDOWN:value+=300;break;
        case SB_THUMBTRACK:
            value=GetScrollPos(s->contentScroll,SB_CTL);
            break;
        case SB_THUMBPOSITION:{
            SCROLLINFO info{sizeof(info),SIF_TRACKPOS};
            if(GetScrollInfo(s->contentScroll,SB_CTL,&info))
                value=info.nTrackPos;
            break;
        }
    }
    s->ScrollTo(value,false);
    return 0;
}if(m==WM_CTLCOLOREDIT||m==WM_CTLCOLORLISTBOX||m==WM_CTLCOLORSTATIC){auto p=ui::Colors(context);SetTextColor(reinterpret_cast<HDC>(wp),p.ink);SetBkColor(reinterpret_cast<HDC>(wp),p.surface);return reinterpret_cast<LRESULT>(s->brush);}if(m==WM_DRAWITEM){auto d=reinterpret_cast<DRAWITEMSTRUCT*>(lp);if(d->CtlType==ODT_COMBOBOX){auto p=ui::Colors(context);Fill(d->hDC,d->rcItem,d->itemState&ODS_SELECTED?p.soft:p.surface);if(d->itemID!=static_cast<UINT>(-1)){auto n=SendMessageW(d->hwndItem,CB_GETLBTEXTLEN,d->itemID,0);if(n>=0&&n<1024){std::wstring label(size_t(n)+1,L'\0');SendMessageW(d->hwndItem,CB_GETLBTEXT,d->itemID,reinterpret_cast<LPARAM>(label.data()));label.resize(size_t(n));auto r=d->rcItem;r.left+=Scale(w,6);Text(d->hDC,label,r,(d->itemState&ODS_COMBOBOXEDIT)?type::reading:type::body,p.ink,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX,GetDpiForWindow(w));}}return TRUE;}if(ui::DrawMenu(w,*d,context))return TRUE;DrawSurfaceButton(w,*s,*d);return TRUE;}if(m==WM_MEASUREITEM&&reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->CtlType==ODT_COMBOBOX){reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=Scale(w,28);return TRUE;}if(m==WM_MEASUREITEM&&ui::MeasureMenu(w,*reinterpret_cast<MEASUREITEMSTRUCT*>(lp)))return TRUE;}catch(const std::exception&e){ErrorMessage(w,e);}return DefWindowProcW(w,m,wp,lp);}
LRESULT CALLBACK ViewportProc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_NCCREATE){
        auto surface=reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(surface));
    }
    switch(msg){
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        auto surface=reinterpret_cast<Surface*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(window,&paint);
        try{
            surface->PaintBody(dc);
        }catch(const std::exception& e){
            EndPaint(window,&paint);
            ErrorMessage(surface->window,e);
            return 0;
        }
        EndPaint(window,&paint);
        return 0;
    }
    case WM_COMMAND: case WM_NOTIFY: case WM_DRAWITEM: case WM_MEASUREITEM:
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORSTATIC: case WM_MOUSEWHEEL:
        return SendMessageW(GetParent(window),msg,wp,lp);
    }
    return DefWindowProcW(window,msg,wp,lp);
}
void RegisterSurface(HINSTANCE i){
    WNDCLASSW c{};
    c.hInstance=i;c.lpfnWndProc=SurfaceProc;c.lpszClassName=L"zBox.Habit.Sheet";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    RegisterClassW(&c);
    c.lpfnWndProc=ViewportProc;c.lpszClassName=L"zBox.Habit.Viewport";
    RegisterClassW(&c);
}
bool RunModal(Surface& s,const wchar_t* zh,const wchar_t* en,int width,int height){s.titleZh=zh;s.titleEn=en;HWND owner=modals.empty()?mainWindow:modals.back()->window;auto dpi=GetDpiForWindow(owner);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor);height=std::min(height,MulDiv(monitor.rcWork.bottom-monitor.rcWork.top,96,dpi)-96);RECT r{0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96)};AdjustWindowRectExForDpi(&r,WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,FALSE,WS_EX_COMPOSITED,dpi);RECT parent{};GetWindowRect(owner,&parent);int x=(parent.left+parent.right-(r.right-r.left))/2,y=parent.top+(parent.bottom-parent.top)/3-(r.bottom-r.top)/2;x=std::clamp(x,int(monitor.rcWork.left),std::max(int(monitor.rcWork.left),int(monitor.rcWork.right)-int(r.right-r.left)));y=std::clamp(y,int(monitor.rcWork.top),std::max(int(monitor.rcWork.top),int(monitor.rcWork.bottom)-int(r.bottom-r.top)));s.window=CreateWindowExW(WS_EX_COMPOSITED,L"zBox.Habit.Sheet",Tr(zh,en).c_str(),WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,x,y,r.right-r.left,r.bottom-r.top,owner,nullptr,GetModuleHandleW(nullptr),&s);s.CreateScrollingBody();s.Theme();s.loading=true;if(s.layout)s.layout();s.loading=false;s.Arrange();modals.push_back(&s);EnableWindow(owner,FALSE);ShowWindow(s.window,SW_SHOW);SetForegroundWindow(s.window);if(!s.controls.empty())SetFocus(s.controls.begin()->second.window);MSG msg{};bool quit=false;while(!s.closing){auto read=GetMessageW(&msg,nullptr,0,0);if(read<=0){quit=read==0;break;}if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE){s.Close();continue;}if(IsDialogMessageW(s.window,&msg))continue;TranslateMessage(&msg);DispatchMessageW(&msg);}modals.pop_back();EnableWindow(owner,TRUE);SetForegroundWindow(owner);DestroyWindow(s.window);s.window=nullptr;if(quit)PostQuitMessage(int(msg.wParam));return s.accepted;}
bool CloseModals(){for(auto it=modals.rbegin();it!=modals.rend();++it)if(!(*it)->Close())return false;return true;}void ThemeModals(){for(auto*s:modals){const bool languageChanged=s->english!=context.english;const bool appearanceChanged=s->skin!=context.skin||s->dark!=ui::IsDark(context);s->Theme();if(languageChanged)SetWindowTextW(s->window,Tr(s->titleZh.c_str(),s->titleEn.c_str()).c_str());if((languageChanged||appearanceChanged)&&s->retranslate){s->loading=true;s->retranslate();s->loading=false;s->Arrange();}}EnumThreadWindows(GetCurrentThreadId(),[](HWND w,LPARAM)->BOOL{wchar_t cls[80]{};GetClassNameW(w,cls,80);if(std::wstring_view(cls)==ui::RecoveryWindowClass)SendMessageW(w,ui::ReminderContextChanged,0,reinterpret_cast<LPARAM>(&context));return TRUE;},0);}
std::filesystem::path PickFile(HWND owner,bool save,bool csv){wchar_t file[32768]{};if(save)wcscpy_s(file,csv?L"habit-statistics.csv":L"habits.zboxhabits");OPENFILENAMEW of{sizeof(of)};of.hwndOwner=owner;of.lpstrFilter=csv?L"CSV (*.csv)\0*.csv\0\0":L"ZBox habits (*.zboxhabits)\0*.zboxhabits\0\0";of.lpstrFile=file;of.nMaxFile=32768;of.lpstrDefExt=csv?L"csv":L"zboxhabits";of.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);return (save?GetSaveFileNameW(&of):GetOpenFileNameW(&of))?std::filesystem::path(file):std::filesystem::path{};}
void Backup(){auto file=PickFile(mainWindow,true,false);if(file.empty())return;store->Backup(file,settings);ui::ConfirmReminder(mainWindow,{{L"备份已保存",L"习惯、历史和设置已保存到所选文件。",L"",L"",L"完成"},{L"Backup saved",L"Habits, history and settings were saved to the selected file.",L"",L"",L"Done"}},context);}
void Restore(){auto file=PickFile(mainWindow,false,false);if(file.empty())return;if(!Confirm(mainWindow,L"恢复备份？",L"Restore backup?",L"当前数据将被替换，恢复前会自动保留一份本地备份。",L"This replaces current data. A local backup will be kept before restoring.",L"恢复",L"Restore"))return;auto next=store->Restore(file,settings);if(!next.empty())endpoint->PatchSettings(next);Refresh();ScheduleNext();}
}
