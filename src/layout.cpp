#include "native_endpoint.hpp"
#include "layout_hover.hpp"
#include "host_preferences.hpp"
#include "recovery_ui.hpp"
#include "light_app_titlebar.hpp"
#include <commctrl.h>
#include <charconv>
#include <sstream>
using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+1,ParentClosed=WM_APP+2;
constexpr int Header=ui::LightAppTitleBar::Height;
ui::LightAppTitleBar titleBar;
HWND controller{},panel{};std::unique_ptr<NativeEndpoint> endpoint;std::unique_ptr<layout::Arranger> arranger;std::unique_ptr<layout::Hover> hover;
ui::ReminderContext context;PluginManifest manifest;std::filesystem::path root;layout::Target selected,lastExternal;bool hoverEnabled=false;std::wstring status;std::string statusCode;std::vector<HWND> buttons;
RECT normalPanel{};
uint64_t executions=0;
void CALLBACK WindowDestroyed(HWINEVENTHOOK,DWORD,HWND window,LONG object,LONG child,DWORD,DWORD){if(object==OBJID_WINDOW&&child==0&&arranger){arranger->Forget(window);hover->Forget(window);}}
void SavePlacement(){if(!panel||normalPanel.right<=normalPanel.left)return;std::ostringstream out;out<<"1 "<<normalPanel.left<<' '<<normalPanel.top<<' '<<normalPanel.right-normalPanel.left<<' '<<normalPanel.bottom-normalPanel.top;SaveLightAppDocument(root,"official.layout","window.txt",out.str());}
std::optional<RECT> SavedPlacement(){try{auto bytes=ReadLightAppDocument(root,"official.layout","window.txt");if(bytes.empty())return {};std::istringstream in(bytes);int schema{},x{},y{},width{},height{};std::string extra;if(!(in>>schema>>x>>y>>width>>height)||in>>extra||schema!=1||width<300||height<300||width>16000||height>16000||x< -100000||x>100000||y< -100000||y>100000)return {};RECT r{x,y,x+width,y+height};MONITORINFO monitor{sizeof(monitor)};if(!GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONEAREST),&monitor))return {};width=std::min(width,static_cast<int>(monitor.rcWork.right-monitor.rcWork.left));height=std::min(height,static_cast<int>(monitor.rcWork.bottom-monitor.rcWork.top));x=std::clamp(x,static_cast<int>(monitor.rcWork.left),static_cast<int>(monitor.rcWork.right)-width);y=std::clamp(y,static_cast<int>(monitor.rcWork.top),static_cast<int>(monitor.rcWork.bottom)-height);return RECT{x,y,x+width,y+height};}catch(const std::exception&){return {};}}
std::wstring Tr(const wchar_t* zh,const wchar_t* en){return context.english?en:zh;}
void Refresh(){status=statusCode=="arranged"?Tr(L"已完成排列",L"Layout applied"):statusCode=="selected"?Tr(L"已选择目标窗口",L"Target window selected"):statusCode.empty()?L"":layout::Explain(statusCode,context.english);if(panel){SetWindowTextW(panel,Tr(L"桌面排列",L"Desktop layout").c_str());ui::ThemeWindow(panel,context);ui::UseLightAppIcon(ExeDirectory()/ui::ManifestIcon(manifest,context));ui::ApplyLightAppIcon(panel,context);titleBar.SetAppearance(context);for(size_t i=0;i<13&&i<buttons.size();++i){SetWindowTextW(buttons[i],context.english?layout::Actions[i].en:layout::Actions[i].zh);EnableWindow(buttons[i],i==10?arranger->CanRestore(selected):i>=11?layout::Monitors().size()>1:TRUE);}InvalidateRect(panel,nullptr,FALSE);}hover->Configure(hoverEnabled,context);}
UINT hoverInterval=50;
void Configure(){auto settings=ReadLightAppSettings(root,"official.layout");hoverEnabled=settings.contains("hoverEnabled")&&settings.at("hoverEnabled")=="true";if(hoverEnabled)SetTimer(controller,1,hoverInterval=50,nullptr);else KillTimer(controller,1);Refresh();}
bool Arrange(layout::Target target,std::string_view action){
    if(!arranger->Apply(target,action))return false;
    endpoint->Performed(++executions);
    return true;
}
void Apply(layout::Target target,std::string_view action,bool fromHover){try{statusCode=Arrange(target,action)?"arranged":"";}catch(const layout::Error& e){statusCode=e.what();if(fromHover)ui::ConfirmReminder(IsWindowVisible(panel)?panel:nullptr,{{L"无法排列窗口",layout::Explain(e.what(),false),L"",L"",L"返回"},{L"Cannot arrange window",layout::Explain(e.what(),true),L"",L"",L"Back"}},context);}Refresh();}
void PositionButtons(){RECT r{};GetClientRect(panel,&r);int width=MulDiv(r.right,96,GetDpiForWindow(panel));int cell=(width-48-24)/3;for(int i=0;i<13;++i)SetWindowPos(buttons[i],nullptr,Scale(panel,24+(i%3)*(cell+12)),Scale(panel,Header+114+(i/3)*58),Scale(panel,cell),Scale(panel,48),SWP_NOZORDER|SWP_NOACTIVATE);}
LRESULT CALLBACK PanelProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(auto result=titleBar.Message(m,wp,lp))return *result;
    if(m==WM_CREATE){panel=w;for(int i=0;i<13;++i)buttons.push_back(Button(w,100+i,L"",0,0,0,0,BS_OWNERDRAW|WS_TABSTOP));return 0;}
    if(m==WM_GETMINMAXINFO){auto info=reinterpret_cast<MINMAXINFO*>(lp);info->ptMinTrackSize={Scale(w,720),Scale(w,516)};return 0;}
    if((m==WM_SIZE||m==WM_MOVE)&&!IsZoomed(w)&&!IsIconic(w))GetWindowRect(w,&normalPanel);
    if(m==WM_SIZE&&buttons.size()==13){PositionButtons();return 0;}
    if(m==WM_DPICHANGED){auto r=reinterpret_cast<RECT*>(lp);SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);PositionButtons();return 0;}
    if(m==WM_SETTINGCHANGE){Refresh();return 0;}
    if(m==WM_ACTIVATE&&LOWORD(wp)!=WA_INACTIVE){Refresh();return 0;}
    if(m==WM_ERASEBKGND)return 1;
    if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);RECT r{};GetClientRect(w,&r);auto colors=ui::Colors(context);Fill(dc,r,colors.canvas);auto rect=[&](int x,int y,int right,int bottom){return RECT{Scale(w,x),Scale(w,Header+y),Scale(w,right),Scale(w,Header+bottom)};};int width=MulDiv(r.right,96,GetDpiForWindow(w));Text(dc,Tr(L"桌面排列",L"Desktop layout"),rect(24,22,width-24,59),type::pageTitle,colors.ink);Text(dc,Tr(L"将当前窗口排列到指定位置，或移动到另一显示器。",L"Arrange the selected window or move it to another display."),rect(24,70,width-24,110),type::detail,colors.secondary,DT_WORDBREAK);Text(dc,status,rect(24,410,width-24,MulDiv(r.bottom,96,GetDpiForWindow(w))-Header-24),type::detail,colors.secondary,DT_WORDBREAK);titleBar.Paint(dc);EndPaint(w,&ps);return 0;}
    if(m==WM_DRAWITEM){auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lp);auto colors=ui::Colors(context);bool enabled=IsWindowEnabled(item->hwndItem);Fill(item->hDC,item->rcItem,colors.canvas);auto fill=ui::ButtonFill(*item,item->itemState&ODS_SELECTED?colors.soft:colors.surface,colors.ink);ui::Box(item->hDC,item->rcItem,fill,fill,Scale(w,8));int id=item->CtlID;if(id>=100&&id<113){auto a=layout::Actions[id-100];auto rect=item->rcItem;layout::DrawLayoutGlyph(item->hDC,a.id,{rect.left+Scale(w,16),rect.top+Scale(w,17),rect.left+Scale(w,38),rect.top+Scale(w,31)},enabled?colors.accent:colors.secondary,colors.surface);rect.left+=Scale(w,52);Text(item->hDC,context.english?a.en:a.zh,rect,type::control,enabled?colors.ink:colors.secondary);}return TRUE;}
    if(m==WM_COMMAND){int id=LOWORD(wp);if(id>=100&&id<113)Apply(selected,layout::Actions[id-100].id,false);return 0;}
    if(m==WM_CLOSE){try{SavePlacement();}catch(const std::exception&){statusCode="placement_failed";}ShowWindow(w,SW_HIDE);endpoint->Usage("main",false);if(!hoverEnabled)PostQuitMessage(0);return 0;}
    return DefWindowProcW(w,m,wp,lp);
}
layout::Target TargetFrom(const ControlMessage& request){
    if(!request.values.contains("window")&&!request.values.contains("pid"))return layout::Valid(lastExternal,endpoint->ParentPid())?lastExternal:layout::Target{};
    auto number=[&](const char* key){auto value=request.values.at(key);uint64_t n{};auto [end,ec]=std::from_chars(value.data(),value.data()+value.size(),n);if(ec!=std::errc{}||end!=value.data()+value.size())throw layout::Error("target_unavailable");return n;};
    const auto window=reinterpret_cast<HWND>(static_cast<UINT_PTR>(number("window")));
    const auto pid=number("pid");
    const auto excluded=endpoint->ParentPid();
    if(!pid||pid>MAXDWORD||pid==excluded)throw layout::Error("target_unavailable");
    Handle process(OpenProcess(SYNCHRONIZE,FALSE,static_cast<DWORD>(pid)));
    if(!process)throw layout::Error("target_unavailable");
    struct Search {DWORD pid,excluded;layout::Target target;};
    const auto deadline=GetTickCount64()+500;
    do{
        if(WaitForSingleObject(process.get(),0)!=WAIT_TIMEOUT)break;
        for(auto candidate:{window,GetForegroundWindow()}){
            auto target=layout::Identify(candidate,excluded);
            const auto rect=target.window?layout::Frame(candidate):RECT{};
            if(target.pid==pid&&!IsRectEmpty(&rect))return target;
        }
        Search search{static_cast<DWORD>(pid),excluded,{}};
        EnumWindows([](HWND candidate,LPARAM value)->BOOL{
            auto& search=*reinterpret_cast<Search*>(value);
            DWORD candidatePid{};
            GetWindowThreadProcessId(candidate,&candidatePid);
            if(candidatePid!=search.pid||!(GetWindowLongPtrW(candidate,GWL_STYLE)&WS_THICKFRAME))return TRUE;
            auto target=layout::Identify(candidate,search.excluded);
            const auto rect=target.window?layout::Frame(candidate):RECT{};
            if(!target.window||IsRectEmpty(&rect))return TRUE;
            search.target=target;return FALSE;
        },reinterpret_cast<LPARAM>(&search));
        if(search.target.window)return search.target;
        Sleep(50);
    }while(GetTickCount64()<deadline);
    throw layout::Error("target_unavailable");
}
void Open(layout::Target target){selected=target;statusCode=layout::Valid(target,endpoint->ParentPid())?"selected":"target_unavailable";if(!panel){auto dpi=GetDpiForSystem();RECT r{0,0,MulDiv(860,dpi,96),MulDiv(620,dpi,96)};AdjustWindowRectExForDpi(&r,WS_OVERLAPPEDWINDOW,FALSE,0,dpi);r.bottom+=MulDiv(Header,dpi,96)-GetSystemMetricsForDpi(SM_CYCAPTION,dpi);panel=CreateWindowExW(WS_EX_TOOLWINDOW,L"ZBox.Layout.Panel",L"",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);Check(panel!=nullptr,"Desktop layout panel");titleBar.Attach(panel,[]{endpoint->OpenSettings();});if(auto saved=SavedPlacement())SetWindowPos(panel,nullptr,saved->left,saved->top,saved->right-saved->left,saved->bottom-saved->top,SWP_NOZORDER|SWP_NOACTIVATE);}bool shown=IsWindowVisible(panel);Refresh();ShowWindow(panel,SW_RESTORE);SetForegroundWindow(panel);if(!shown)endpoint->Usage("main",true);}
LRESULT CALLBACK ControllerProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_TIMER){
        static HWND previousForeground{};
        auto foreground=GetForegroundWindow();
        if(foreground!=previousForeground){previousForeground=foreground;auto t=layout::Identify(foreground,endpoint->ParentPid());if(t.window)lastExternal=t;}
        hover->Tick();auto interval=hover->Interval();
        if(interval!=hoverInterval)SetTimer(controller,1,hoverInterval=interval,nullptr);
        return 0;
    }
    if(m==ParentClosed){PostQuitMessage(0);return 0;}
    if(m==Request){auto request=endpoint->Take(lp);try{
        if(request->action=="context"){context=ui::ContextFromValues(request->values);root=Wide(request->values.at("dataRoot"));Configure();}
        else if(request->action=="prepareClose")endpoint->PreparedClose(*request,true);
        else if(request->action=="stop"){SavePlacement();hover->Configure(false,context);if(endpoint->Reply(*request))PostQuitMessage(0);}
        else if(request->action=="select-target"){lastExternal=TargetFrom(*request);endpoint->Reply(*request,{{"status","selected"}});}
        else if(request->action=="open"){Open(TargetFrom(*request));endpoint->Reply(*request,{{"status","opened"}});}
        else if(request->action=="listen"||request->action=="settings"){Configure();endpoint->Reply(*request,{{"status",hoverEnabled?"listening":"idle"}});if(!hoverEnabled&&!IsWindowVisible(panel))PostQuitMessage(0);}
        else if(request->action=="layout"){bool applied=Arrange(TargetFrom(*request),request->values.at("action"));endpoint->Reply(*request,{{"status",applied?"arranged":"skipped"}});Refresh();}
        else endpoint->Reject(*request,"unknown_action","Unknown action");
    }catch(const layout::Error&e){endpoint->Reject(*request,e.what(),Utf8(layout::Explain(e.what(),context.english)));}catch(const std::exception&){endpoint->Reject(*request,"layout_failed",Utf8(Tr(L"无法完成排列，请重试。",L"Could not arrange the window. Please retry.")));}return 0;}
    return DefWindowProcW(w,m,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{
    if(!NativeEndpoint::Requested())return 1;ComApartment com;SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);manifest=ReadOwnNativeManifest();
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=ControllerProc;cls.lpszClassName=L"ZBox.Layout.Controller";RegisterClassW(&cls);controller=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);
    cls.lpfnWndProc=PanelProc;cls.lpszClassName=L"ZBox.Layout.Panel";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
    endpoint=std::make_unique<NativeEndpoint>(controller,Request,ParentClosed,manifest);arranger=std::make_unique<layout::Arranger>(endpoint->ParentPid());hover=std::make_unique<layout::Hover>(nullptr,endpoint->ParentPid(),*arranger,[](bool shown){endpoint->Usage("hover",shown);},[](auto target,auto action){Apply(target,action,true);});
    auto destruction=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_DESTROY,nullptr,WindowDestroyed,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){if(panel&&IsWindowVisible(panel)&&IsDialogMessageW(panel,&msg))continue;TranslateMessage(&msg);DispatchMessageW(&msg);}if(destruction)UnhookWinEvent(destruction);KillTimer(controller,1);hover.reset();if(panel)DestroyWindow(panel);endpoint.reset();DestroyWindow(controller);ui::ClearImages();return 0;
}catch(...){return 1;}}
