#include "recovery_ui.hpp"
#include <array>
#include <uxtheme.h>

namespace zbox::ui {
void DrawReminderButton(HWND window,const DRAWITEMSTRUCT& item,const ReminderContext& context,bool primary){
    const auto colors=Colors(context);
    const auto fill=ButtonFill(item,primary?colors.accent:colors.soft,primary?PrimaryInk(context):colors.ink);
    Fill(item.hDC,item.rcItem,colors.surface);
    Box(item.hDC,item.rcItem,fill,fill,Scale(window,6));
    wchar_t label[128]{};
    GetWindowTextW(item.hwndItem,label,ARRAYSIZE(label));
    auto rect=item.rcItem;
    if(item.itemState&ODS_SELECTED)OffsetRect(&rect,0,Scale(window,1));
    const auto ink=(item.itemState&ODS_DISABLED)?colors.secondary:primary?PrimaryInk(context):colors.ink;
    Text(item.hDC,label,rect,type::control,ink,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
}
namespace {
using Palette=ThemePalette;
struct Dialog {
    HWND window{},owner{},primary{},secondary{},checkbox{};ReminderOption* option=nullptr;std::array<HWND,3> labels{};std::array<HFONT,4> fonts{};
    ReminderContext context;std::wstring app;const ReminderContent* custom=nullptr;bool statusOnly=false,done=false,confirmed=false;UINT dpi=96;HBRUSH brush{};Palette colors{};
    ~Dialog(){for(auto font:fonts)if(font)DeleteObject(font);if(brush)DeleteObject(brush);}
    int S(int x)const{return MulDiv(x,dpi,96);}
    void Layout(){
        dpi=GetDpiForWindow(window);colors=Colors(context);if(brush)DeleteObject(brush);brush=CreateSolidBrush(colors.surface);
        const bool en=context.english;std::array<std::wstring,3> text;
        if(statusOnly)text=en?std::array<std::wstring,3>{L"Disable state was not saved",L"The light app has ended, but its disabled state could not be saved.",L"Saved data is kept. Retry disabling this same light app; it will not be restarted."}:
            std::array<std::wstring,3>{L"停用状态未保存",L"轻应用已结束，但停用状态未能保存。",L"已保存的数据仍保留。请重试停用此轻应用，不会重新启动它。"};
        else text=en?std::array<std::wstring,3>{L"End this light app?",app+L" cannot communicate. Ending its process will close its windows. Unsaved work may be lost.",L"The light app will then be disabled. Saved data and installed files will be kept."}:
            std::array<std::wstring,3>{L"结束此轻应用？",app+L"通信异常。结束进程会关闭其窗口，未保存的内容可能丢失。",L"随后将停用此轻应用。已保存的数据和安装文件会保留。"};
        SetWindowTextW(window,text[0].c_str());SetWindowTextW(primary,statusOnly?(en?L"Back":L"返回"):(en?L"Keep app running":L"保留轻应用"));
        if(secondary)SetWindowTextW(secondary,en?L"End and disable":L"结束并停用");
        if(custom){const auto& copy=en?custom->english:custom->chinese;text={copy.title,copy.body,copy.detail};SetWindowTextW(window,copy.title.c_str());SetWindowTextW(primary,copy.safe.c_str());if(secondary)SetWindowTextW(secondary,copy.action.c_str());}
        constexpr TextStyle styles[]={type::sectionTitle,type::detail,type::caption,type::control};
        for(size_t i=0;i<fonts.size();++i){if(fonts[i])DeleteObject(fonts[i]);fonts[i]=Font(styles[i],dpi);}
        for(size_t i=0;i<labels.size();++i){SendMessageW(labels[i],WM_SETFONT,reinterpret_cast<WPARAM>(fonts[i]),FALSE);SetWindowTextW(labels[i],text[i].c_str());}
        SendMessageW(primary,WM_SETFONT,reinterpret_cast<WPARAM>(fonts[3]),FALSE);if(secondary)SendMessageW(secondary,WM_SETFONT,reinterpret_cast<WPARAM>(fonts[3]),FALSE);
        HDC dc=GetDC(window);auto old=SelectObject(dc,fonts[3]);int buttonWidth=S(112);
        for(auto button:{primary,secondary})if(button){wchar_t caption[128]{};GetWindowTextW(button,caption,128);SIZE size{};GetTextExtentPoint32W(dc,caption,lstrlenW(caption),&size);buttonWidth=std::max(buttonWidth,static_cast<int>(size.cx)+S(24));}
        int width=std::max(S(400),S(48)+(secondary?2*buttonWidth+S(10):buttonWidth)),y=S(24);
        for(size_t i=0;i<labels.size();++i){ShowWindow(labels[i],text[i].empty()?SW_HIDE:SW_SHOW);if(text[i].empty())continue;if(i)y+=S(8);SelectObject(dc,fonts[i]);RECT r{0,0,width-S(48),0};DrawTextW(dc,text[i].c_str(),-1,&r,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);MoveWindow(labels[i],S(24),y,width-S(48),r.bottom,TRUE);y+=r.bottom;}y+=S(20);
        if(checkbox){SetWindowTextW(checkbox,(en?option->english:option->chinese).c_str());SendMessageW(checkbox,WM_SETFONT,reinterpret_cast<WPARAM>(fonts[1]),FALSE);RECT r{0,0,width-S(72),0};SelectObject(dc,fonts[1]);DrawTextW(dc,(en?option->english:option->chinese).c_str(),-1,&r,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);int height=std::max(S(24),static_cast<int>(r.bottom));MoveWindow(checkbox,S(24),y-S(8),width-S(48),height,TRUE);y+=height+S(12);}
        SelectObject(dc,old);ReleaseDC(window,dc);
        MoveWindow(primary,width-S(24)-buttonWidth,y,buttonWidth,S(32),TRUE);if(secondary)MoveWindow(secondary,width-S(34)-2*buttonWidth,y,buttonWidth,S(32),TRUE);
        RECT frame{0,0,width,y+S(56)};
        AdjustWindowRectExForDpi(&frame,static_cast<DWORD>(GetWindowLongW(window,GWL_STYLE)),FALSE,static_cast<DWORD>(GetWindowLongW(window,GWL_EXSTYLE)),dpi);
        int w=frame.right-frame.left,h=frame.bottom-frame.top;RECT anchor{};auto anchorOwner=owner?GetAncestor(owner,GA_ROOTOWNER):nullptr;bool visible=anchorOwner&&IsWindowVisible(anchorOwner)&&!IsIconic(anchorOwner);
        if(visible)GetWindowRect(anchorOwner,&anchor);else {MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor);anchor=monitor.rcWork;}
        SetWindowPos(window,nullptr,anchor.left+(anchor.right-anchor.left-w)/2,anchor.top+(anchor.bottom-anchor.top)/(visible?3:2)-h/2,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
    }
};
LRESULT CALLBACK Procedure(HWND window,UINT message,WPARAM w,LPARAM l){
    auto d=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){d=static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);d->window=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(d));}
    if(!d)return DefWindowProcW(window,message,w,l);
    switch(message){
    case WM_ACTIVATE:if(LOWORD(w)!=WA_INACTIVE&&d->primary)SetFocus(d->primary);return 0;
    case WM_SETFOCUS:if(d->primary)SetFocus(d->primary);return 0;
    case WM_CLOSE:d->done=true;return 0;
    case WM_COMMAND:if(HIWORD(w)==BN_CLICKED&&(LOWORD(w)==IDOK||LOWORD(w)==IDCANCEL)){d->confirmed=LOWORD(w)==IDOK&&!d->statusOnly;d->done=true;}return 0;
    case WM_CTLCOLORBTN:case WM_CTLCOLORSTATIC:{auto dc=reinterpret_cast<HDC>(w);SetBkColor(dc,d->colors.surface);SetTextColor(dc,(reinterpret_cast<HWND>(l)==d->labels[1]||reinterpret_cast<HWND>(l)==d->labels[2])?d->colors.secondary:d->colors.ink);return reinterpret_cast<LRESULT>(d->brush);}
    case WM_ERASEBKGND:PaintDialogBackground(window,reinterpret_cast<HDC>(w),d->context);return 1;
    case WM_DRAWITEM:{
        const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        DrawReminderButton(window,item,d->context,item.CtlID==IDCANCEL);
        return TRUE;
    }
    case ReminderContextChanged:if(l){d->context=*reinterpret_cast<const ReminderContext*>(l);d->Layout();}return 0;
    case WM_SETTINGCHANGE:case WM_THEMECHANGED:case WM_DPICHANGED:if(d->primary)d->Layout();return 0;
    }
    return DefWindowProcW(window,message,w,l);
}
bool Show(HWND owner,const std::wstring& app,const ReminderContext& context,bool statusOnly,const ReminderContent* custom=nullptr,ReminderOption* option=nullptr){
    auto previousFocus=GetFocus();
    WNDCLASSW wc{};wc.lpfnWndProc=Procedure;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=RecoveryWindowClass;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)Check(FALSE,"Register recovery reminder");
    Dialog d;d.owner=owner;d.app=app;d.context=context;d.statusOnly=statusOnly;d.custom=custom;d.option=option;
    // An ownerless light-app alert must not create its own taskbar button.
    const DWORD exStyle=!owner&&!Argument(L"--zbox-control-pipe").empty()?WS_EX_TOOLWINDOW:0;
    auto window=CreateWindowExW(exStyle,RecoveryWindowClass,L"",WS_POPUP,0,0,400,250,owner,nullptr,wc.hInstance,&d);Check(window!=nullptr,"Create recovery reminder");
    for(size_t i=0;i<d.labels.size();++i)d.labels[i]=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT|SS_NOPREFIX,0,0,1,1,window,reinterpret_cast<HMENU>(101+i),wc.hInstance,nullptr);
    if(option){d.checkbox=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX|BS_MULTILINE,0,0,1,1,window,reinterpret_cast<HMENU>(104),wc.hInstance,nullptr);SetWindowTheme(d.checkbox,L"",L"");SendMessageW(d.checkbox,BM_SETCHECK,option->checked?BST_CHECKED:BST_UNCHECKED,0);}
    if(!statusOnly)d.secondary=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(IDOK),wc.hInstance,nullptr);
    d.primary=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(IDCANCEL),wc.hInstance,nullptr);
    bool ownerEnabled=owner&&IsWindowEnabled(owner);if(ownerEnabled)EnableWindow(owner,FALSE);
    d.Layout();ShowWindow(window,SW_SHOW);SetActiveWindow(window);SetFocus(d.primary);MSG msg{};int quitCode=0;bool quit=false;
    while(!d.done){auto got=GetMessageW(&msg,nullptr,0,0);if(got<=0){quit=got==0;quitCode=static_cast<int>(msg.wParam);break;}
        if(msg.message==WM_KEYDOWN&&(msg.hwnd==window||IsChild(window,msg.hwnd))){
            if(msg.wParam==VK_ESCAPE||msg.wParam==VK_RETURN){d.done=true;continue;}
            if(msg.wParam==VK_TAB){std::vector<HWND> order;if(d.checkbox)order.push_back(d.checkbox);if(d.secondary)order.push_back(d.secondary);order.push_back(d.primary);auto found=std::find(order.begin(),order.end(),GetFocus());int index=found==order.end()?0:static_cast<int>(found-order.begin());int step=GetKeyState(VK_SHIFT)<0?-1:1;SetFocus(order[(index+step+order.size())%order.size()]);continue;}
        }
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    if(option&&d.confirmed)option->checked=SendMessageW(d.checkbox,BM_GETCHECK,0,0)==BST_CHECKED;
    DestroyWindow(window);if(ownerEnabled&&IsWindow(owner)){EnableWindow(owner,TRUE);if(IsWindowVisible(owner)&&!IsIconic(owner))SetFocus(IsWindow(previousFocus)&&(previousFocus==owner||IsChild(owner,previousFocus))?previousFocus:owner);}if(quit)PostQuitMessage(quitCode);return d.confirmed;
}
}
bool ConfirmRecovery(HWND owner,const std::wstring& appName,const ReminderContext& context){return Show(owner,appName,context,false);}
void RecoveryStateNotSaved(HWND owner,const ReminderContext& context){Show(owner,L"",context,true);}
bool ConfirmReminder(HWND owner,const ReminderContent& content,const ReminderContext& context,ReminderOption* option){
    if(content.chinese.action.empty()!=content.english.action.empty()||content.chinese.safe.empty()||content.english.safe.empty())throw std::invalid_argument("invalid_reminder_content");
    return Show(owner,L"",context,content.chinese.action.empty(),&content,option);
}
}
