#include "host_bootstrap.hpp"
#include "habit_core.hpp"
#include "light_app_titlebar.hpp"
#include <iostream>
using namespace zbox;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void CheckScrollBarPaintDoesNotQueuePaint(){
    WNDCLASSW cls{};
    cls.lpfnWndProc=DefWindowProcW;
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=L"Zbox.ScrollPaintTest";
    Check(RegisterClassW(&cls)!=0,"Scroll paint fixture class");
    const auto parent=CreateWindowExW(WS_EX_COMPOSITED|WS_EX_TOOLWINDOW,cls.lpszClassName,L"",WS_POPUP,
        0,0,100,200,nullptr,nullptr,cls.hInstance,nullptr);
    Check(parent!=nullptr,"Scroll paint fixture");
    const auto bar=CreateWindowExW(0,L"SCROLLBAR",nullptr,WS_CHILD|WS_VISIBLE|SBS_VERT,
        0,0,16,200,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(bar!=nullptr,"Scroll paint fixture scrollbar");
    ui::ThemeScrollBar(bar,ui::White,ui::Link);
    ShowWindow(parent,SW_SHOWNOACTIVATE);
    RedrawWindow(bar,nullptr,nullptr,RDW_UPDATENOW);
    ValidateRect(bar,nullptr);
    SendMessageW(bar,WM_NCPAINT,1,0);
    const bool repaint=GetUpdateRect(bar,nullptr,FALSE)!=FALSE;
    DestroyWindow(parent);
    Require(!repaint,"non-client paint must not schedule a new scrollbar client paint");
}
void CheckEditorThumb(HWND bar,const ui::ThemePalette& palette,bool visible){
    RECT rect{};
    GetClientRect(bar,&rect);
    auto dc=GetDC(bar);
    auto image=CreateCompatibleBitmap(dc,rect.right,rect.bottom);
    auto memory=CreateCompatibleDC(dc);
    auto old=SelectObject(memory,image);
    const bool printed=PrintWindow(bar,memory,PW_CLIENTONLY|PW_RENDERFULLCONTENT)!=FALSE;
    int width=0;
    const int y=Scale(bar,36);
    for(int x=0;x<rect.right;++x)
        if(GetPixel(memory,x,y)==palette.secondary)++width;
    const auto background=GetPixel(memory,0,y);
    SelectObject(memory,old);
    DeleteDC(memory);
    DeleteObject(image);
    ReleaseDC(bar,dc);
    const bool expectedWidth=visible?std::abs(width-Scale(bar,4))<=1:width==0;
    if(!printed||!expectedWidth||background!=palette.surface)
        throw std::runtime_error("Editor scrollbar paint: width="+std::to_string(width)+", background="+std::to_string(background));
}
HWND HabitControl(HWND window,int id){
    if(auto control=GetDlgItem(window,id))return control;
    auto viewport=FindWindowExW(window,nullptr,L"zBox.Habit.Viewport",nullptr);
    return viewport?GetDlgItem(viewport,id):nullptr;
}
void CheckCaptionButtons(const ui::ReminderContext& context){
    auto window=CreateWindowExW(0,L"STATIC",L"",WS_OVERLAPPEDWINDOW,0,0,640,400,
        nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Require(window!=nullptr,"caption fixture window");
    ui::LightAppTitleBar bar;
    bar.Attach(window,{});
    bar.SetAppearance(context);
    auto dc=GetDC(window),memory=CreateCompatibleDC(dc);
    auto bitmap=CreateCompatibleBitmap(dc,64,32);
    auto old=SelectObject(memory,bitmap);
    const auto sample=[&](int id,UINT state,bool hover=false){
        DRAWITEMSTRUCT item{};
        item.CtlType=ODT_BUTTON;item.CtlID=id;item.hwndItem=GetDlgItem(window,id);
        item.hDC=memory;item.rcItem={0,0,64,32};item.itemState=state;
        if(hover)SendMessageW(item.hwndItem,WM_MOUSEMOVE,0,MAKELPARAM(3,3));
        bar.Message(WM_DRAWITEM,id,reinterpret_cast<LPARAM>(&item));
        if(hover)SendMessageW(item.hwndItem,WM_MOUSELEAVE,0,0);
        return GetPixel(memory,3,3);
    };
    const auto surface=ui::Colors(context).surface;
    constexpr int maximize=0xE102,close=0xE103;
    const auto hover=sample(maximize,0,true);
    const bool focused=sample(close,ODS_FOCUS)==surface;
    const bool sameHover=hover!=surface&&sample(close,0,true)==hover;
    const bool samePress=sample(close,ODS_SELECTED)==sample(maximize,ODS_SELECTED);
    const bool idle=sample(close,0)==surface;
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);
    DestroyWindow(window);
    Require(focused&&idle,"close button uses the title bar background while idle or focused");
    Require(sameHover&&samePress,"close and maximize share hover and press feedback");
}
void CheckMainScrolling(InstalledNativeSession& session,const ui::ThemePalette& palette,bool closeReminder){
    Require(session.Call("open").result.ok,"open habit window");
    struct Search{DWORD pid;HWND main{};} search{session.Pid()};
    EnumWindows([](HWND window,LPARAM value)->BOOL{
        auto& match=*reinterpret_cast<Search*>(value);
        DWORD pid{};
        GetWindowThreadProcessId(window,&pid);
        wchar_t name[40]{};
        GetClassNameW(window,name,40);
        if(pid!=match.pid||std::wstring_view(name)!=L"zBox.Habit.Main"||!IsWindowVisible(window))return TRUE;
        match.main=window;
        return FALSE;
    },reinterpret_cast<LPARAM>(&search));
    auto main=search.main;
    Require(main&&(GetWindowLongPtrW(main,GWL_EXSTYLE)&WS_EX_COMPOSITED),"habit window composes its child controls");
    const auto send=[&](UINT message,WPARAM wp,LPARAM lp=0){
        DWORD_PTR result{};
        Require(SendMessageTimeoutW(main,message,wp,lp,SMTO_ABORTIFHUNG,5000,&result)!=0,"habit input dispatch");
    };
    send(WM_COMMAND,MAKEWPARAM(1002,BN_CLICKED));
    const auto tab=GetDlgItem(main,1002);
    auto bar=FindWindowExW(main,nullptr,L"ScrollBar",nullptr);
    Require(tab&&HabitControl(main,1021)&&bar&&IsWindowVisible(bar),"habits page has scrollable content");
    RECT client{};
    GetClientRect(main,&client);
    POINT point{client.right/2,client.bottom/2};
    ClientToScreen(main,&point);
    const auto wheel=[&](int delta){send(WM_MOUSEWHEEL,MAKEWPARAM(0,delta),MAKELPARAM(point.x,point.y));};
    wheel(-WHEEL_DELTA/2);
    Require(GetScrollPos(bar,SB_CTL)==30&&GetDlgItem(main,1002)==tab,"partial wheel delta scrolls without rebuilding the tab");
    send(WM_COMMAND,MAKEWPARAM(1002,BN_CLICKED));
    Require(GetScrollPos(bar,SB_CTL)==30&&GetDlgItem(main,1002)==tab,"reselecting the current tab preserves scroll and controls");
    send(WM_VSCROLL,MAKEWPARAM(SB_PAGEDOWN,0),reinterpret_cast<LPARAM>(bar));
    Require(GetScrollPos(bar,SB_CTL)>30,"scrollbar moves the same content");
    wheel(WHEEL_DELTA*20);
    Require(GetScrollPos(bar,SB_CTL)==0,"wheel clamps at the top");
    PostMessageW(main,WM_COMMAND,MAKEWPARAM(1004,BN_CLICKED),0);
    HWND sheet{};
    for(int i=0;i<200;++i){
        sheet=GetLastActivePopup(main);
        if(sheet!=main&&IsWindowVisible(sheet)&&GetDlgItem(sheet,1))break;
        Sleep(10);
    }
    Require(sheet!=main&&GetDlgItem(sheet,1),"new habit editor opened");
    auto editorBar=FindWindowExW(sheet,nullptr,L"ScrollBar",nullptr);
    Require(editorBar&&!(GetWindowLongPtrW(sheet,GWL_STYLE)&WS_VSCROLL),"editor uses a body scrollbar");
    RECT frame{},save{},track{};
    GetWindowRect(sheet,&frame);
    const auto resizeEditor=[&](int height){
        const int heightPx=Scale(sheet,height);
        Require(SetWindowPos(sheet,nullptr,0,0,frame.right-frame.left,heightPx,
            SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS)!=FALSE,"queue editor resize");
        for(int i=0;i<200&&IsWindow(sheet);++i){
            RECT resized{};
            GetWindowRect(sheet,&resized);
            if(resized.bottom-resized.top==heightPx){
                DWORD_PTR result{};
                Require(SendMessageTimeoutW(sheet,WM_NULL,0,0,SMTO_ABORTIFHUNG,1500,&result)!=0,
                    "editor finishes resizing");
                return;
            }
            Sleep(10);
        }
        RECT resized{};
        GetWindowRect(sheet,&resized);
        throw std::runtime_error("Habit editor resize requested "+std::to_string(heightPx)+
            " px, observed "+std::to_string(resized.bottom-resized.top)+" px");
    };
    constexpr int shortEditorHeight=580;
    resizeEditor(shortEditorHeight);
    GetWindowRect(GetDlgItem(sheet,1),&save);
    GetWindowRect(editorBar,&track);
    Require(IsWindowVisible(editorBar)&&track.bottom<=save.top&&track.top>frame.top+Scale(sheet,95),
        "editor scrollbar stays between the heading and the footer");
    CheckEditorThumb(editorBar,palette,false);
    const auto scrollEditorTo=[&](int value){
        SetScrollPos(editorBar,SB_CTL,value,FALSE);
        SendMessageW(sheet,WM_VSCROLL,SB_THUMBTRACK,reinterpret_cast<LPARAM>(editorBar));
    };
    const auto viewport=FindWindowExW(sheet,nullptr,L"zBox.Habit.Viewport",nullptr);
    const auto tile=HabitControl(sheet,10),date=HabitControl(sheet,108);
    Require(viewport&&tile&&date&&GetParent(tile)==viewport&&GetParent(date)==viewport,
        "scrollable controls belong to a child viewport");
    Require(GetParent(GetDlgItem(sheet,1))==sheet,"save button belongs to the fixed window");
    RECT viewportBounds{};
    GetWindowRect(viewport,&viewportBounds);
    Require(viewportBounds.top==track.top&&viewportBounds.bottom==track.bottom&&viewportBounds.right==track.left,
        "viewport and scrollbar share body bounds");
    Require(GetNextDlgTabItem(sheet,tile,FALSE)==HabitControl(sheet,11),"tab navigation reaches viewport controls");
    RECT dateBounds{};
    SendMessageW(sheet,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA/2),MAKELPARAM(track.left-40,track.top+40));
    Require(GetScrollPos(editorBar,SB_CTL)==30,"mouse wheel scrolls the editor by a partial step");
    RECT tileBounds{};
    GetWindowRect(tile,&tileBounds);
    Require(IsWindowVisible(tile)&&tileBounds.top<viewportBounds.top&&tileBounds.bottom>viewportBounds.top,
        "template crosses the top edge while the parent viewport clips it");
    scrollEditorTo(90);
    Require(!IsWindowVisible(tile),"template leaves tab navigation when it is fully outside the viewport");
    scrollEditorTo(155);
    GetWindowRect(date,&dateBounds);
    Require(IsWindowVisible(date),"date field enters the viewport");
    const int halfVisible=GetScrollPos(editorBar,SB_CTL)+
        MulDiv((dateBounds.top+dateBounds.bottom)/2-track.bottom,96,GetDpiForWindow(sheet));
    scrollEditorTo(halfVisible);
    GetWindowRect(date,&dateBounds);
    Require(IsWindowVisible(date)&&dateBounds.top<viewportBounds.bottom&&dateBounds.bottom>viewportBounds.bottom,
        "native date field crosses the bottom edge while the parent viewport clips it");
    for(int position:{0,30,90,15,210,0,30,0})scrollEditorTo(position);
    RECT restored{},viewportAfter{};
    GetWindowRect(tile,&restored);
    GetWindowRect(viewport,&viewportAfter);
    Require(IsWindowVisible(tile)&&restored.top>=viewportBounds.top&&EqualRect(&viewportBounds,&viewportAfter),
        "rapid reversals restore the template inside the unchanged viewport");
    const int x=Scale(editorBar,8), start=Scale(editorBar,36), end=start+Scale(editorBar,70);
    const auto pointer=[&](UINT message,WPARAM flags,int y){
        DWORD_PTR result{};
        Require(SendMessageTimeoutW(editorBar,message,flags,MAKELPARAM(x,y),SMTO_ABORTIFHUNG,1500,&result)!=0,
            "scrollbar pointer must not start a nested message loop");
    };
    pointer(WM_LBUTTONDOWN,MK_LBUTTON,start);
    pointer(WM_MOUSEMOVE,MK_LBUTTON,end);
    const int dragged=GetScrollPos(editorBar,SB_CTL);
    Require(dragged>0,"thumb scrolls the editor while held");
    pointer(WM_MOUSEMOVE,0,start);
    Require(GetScrollPos(editorBar,SB_CTL)==dragged,"pointer motion without the button cannot move the thumb");
    pointer(WM_MOUSEMOVE,MK_LBUTTON,start);
    Require(GetScrollPos(editorBar,SB_CTL)==0,"thumb can drag back to the top");
    pointer(WM_LBUTTONUP,0,start);
    pointer(WM_MOUSEMOVE,0,end);
    Require(GetScrollPos(editorBar,SB_CTL)==0,"thumb stops tracking after release");
    CheckEditorThumb(editorBar,palette,true);
    Sleep(1050);
    CheckEditorThumb(editorBar,palette,false);
    RECT editorTrack{};
    GetClientRect(editorBar,&editorTrack);
    const int page=editorTrack.bottom-Scale(editorBar,36);
    pointer(WM_LBUTTONDOWN,MK_LBUTTON,page);
    pointer(WM_LBUTTONUP,0,page);
    RECT after{};
    GetWindowRect(GetDlgItem(sheet,1),&after);
    Require(GetScrollPos(editorBar,SB_CTL)>0&&EqualRect(&save,&after),"editor scrolls with a fixed save button");
    SCROLLINFO content{sizeof(content),SIF_RANGE|SIF_PAGE};
    Require(GetScrollInfo(editorBar,SB_CTL,&content)!=FALSE,"editor scroll extent");
    resizeEditor(shortEditorHeight+content.nMax-content.nMin+1-static_cast<int>(content.nPage)+8);
    Require(!IsWindowVisible(editorBar)&&GetScrollPos(editorBar,SB_CTL)==0,"editor hides its scrollbar when the form fits");
    // Change the template and close the editor through its normal close path.
    SendMessageW(sheet,WM_COMMAND,MAKEWPARAM(11,BN_CLICKED),reinterpret_cast<LPARAM>(HabitControl(sheet,11)));
    Require(PostMessageW(sheet,WM_CLOSE,0,0)!=FALSE,"post editor close to its message loop");
    if(closeReminder){
        HWND prompt=nullptr;
        for(int i=0;i<200&&!prompt;++i){
            auto candidate=GetLastActivePopup(main);
            if(GetWindow(candidate,GW_OWNER)==sheet&&GetDlgItem(candidate,IDCANCEL)&&IsWindowVisible(candidate))prompt=candidate;
            else Sleep(10);
        }
        Require(prompt!=nullptr,"opted-in discard reminder opens over the habit editor");
        PostMessageW(GetDlgItem(prompt,IDOK),BM_CLICK,0,0);
    }
    for(int i=0;i<200&&(IsWindow(sheet)||!IsWindowEnabled(main));++i)Sleep(10);
    Require(!IsWindow(sheet)&&IsWindowEnabled(main),"modal message loop restores the main window");
    send(WM_COMMAND,MAKEWPARAM(1003,BN_CLICKED));
    Require(HabitControl(main,1302)&&!HabitControl(main,1021),"switch to insights");
    send(WM_COMMAND,MAKEWPARAM(1001,BN_CLICKED));
    Require(HabitControl(main,1012)&&!HabitControl(main,1302),"switch back to calendar");
}
void SeedReminders(const std::filesystem::path& data,std::wstring_view scenario){
    Require(scenario==L"short"||scenario==L"long"||scenario==L"missed","unknown reminder fixture");
    const auto now=time(nullptr);
    const auto scheduled=scenario==L"missed"?now/60*60-240:(now+20)/60*60+60;
    tm local{};
    Require(localtime_s(&local,&scheduled)==0,"fixture local time");
    char at[8]{};
    sprintf_s(at,"%02d:%02d",local.tm_hour,local.tm_min);
    const auto day=habit::Day(double(scheduled));
    habit::Store store(data/L"business"/Wide(habit::ID));
    auto first=habit::Template(0);
    first.id="visual-first";
    first.startDay=day;
    first.duration=1;
    first.times={at};
    if(scenario==L"long"){
        first.name="Afternoon water break";
        first.note="Take a few minutes to stretch, breathe and drink a glass of water. Then return to your work at a comfortable pace. This is a scheduled test reminder.";
    }
    store.Save(first,double(scheduled)-60);
    if(scenario==L"long"){
        auto second=first;
        second.id="visual-second";
        second.name="Another habit is ready";
        second.note.clear();
        store.Save(second,double(scheduled)-60);
    }
    SaveLightAppSettings(data,habit::ID,{{"backgroundReminders","true"},{"quietEnabled","false"},{"sound","false"}});
    std::cout<<"Scheduled "<<day<<' '<<at<<" (Unix "<<scheduled<<")\n";
}
int wmain(int argc,wchar_t** argv){try{SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);ComApartment com;
    if((argc==3||argc==4)&&std::wstring_view(argv[1])==L"--fixture"){
        auto base=std::filesystem::absolute(argv[2]);Require(!std::filesystem::exists(base),"fixture must be new");auto local=base/L"Local",staging=base/L"zBox-Staging";std::filesystem::create_directories(local);std::filesystem::create_directory(staging);HostInstanceGuard guard;std::vector<PreparedPlugin> packages;std::vector<std::reference_wrapper<const PreparedPlugin>> refs;for(auto&b:WindowsBundles())packages.push_back(PreparePluginPackage(b.archive,staging,WindowsHost,PackageSource::Bundled));for(auto&p:packages)refs.push_back(std::cref(p));auto data=InitializeFormalRoot(guard,local,staging,WindowsHost,refs);Require(PluginInstaller::Read(data,habit::ID).has_value(),"habit is included in fresh installation");PluginInstaller::SetEnabled(data,habit::ID,true);auto prefs=ReadHostPreferences(data);prefs.menuBar=false;prefs.background=false;prefs.language="zh-CN";prefs.skin="clear-sky";prefs.theme="light";
        if(argc==4){
            if(std::wstring_view(argv[3])==L"long"){prefs.language="en";prefs.theme="dark";}
            SeedReminders(data,argv[3]);
        }
        SaveHostPreferences(data,prefs);
        std::wcout<<data.wstring()<<L'\n';return 0;
    }
    CheckScrollBarPaintDoesNotQueuePaint();
    auto base=std::filesystem::temp_directory_path()/(L"zbox-habit-session-"+Wide(habit::NewID()));auto data=base/L"data",staging=base/L"staging";std::filesystem::create_directories(data);std::filesystem::create_directory(staging);auto package=PreparePluginPackage(ExeDirectory()/L"Bundled/official.daily-reminder.zhplugin",staging,WindowsHost,PackageSource::Bundled);
    const auto& manifest=package.Manifest();
    Require(ComparePluginVersions(manifest.version,"1.0.26")>=0,"habit package predates the 1.0.2 release");
    Require(manifest.id==habit::ID&&manifest.runtime=="native"&&manifest.preparesClose&&manifest.background&&
        manifest.background->action=="reminders.start"&&manifest.background->enabledSetting=="backgroundReminders","habit manifest");
    auto installed=PluginInstaller::Install(package,data,WindowsHost,InstallIntent::Install);Require(!installed.enabled,"install remains disabled");bool rejected=false;try{InstalledNativeSession::Start(data,habit::ID,WindowsHost);}catch(...){rejected=true;}Require(rejected,"disabled invocation rejected");PluginInstaller::SetEnabled(data,habit::ID,true);
    auto session=InstalledNativeSession::Start(data,habit::ID,WindowsHost,{{"dataRoot",Utf8(data.wstring())},{"skin","clear-sky"},{"theme","light"},{"language","zh-CN"}},5000);Require(session->Call("reminders.start").result.ok,"background disabled native start");for(int attempt=0;attempt<100&&session->Pid();++attempt)Sleep(10);Require(!session->Pid(),"idle native app exits without background authorization");session.reset();
    {
        habit::Store store(data/L"business"/Wide(habit::ID));
        for(int i=0;i<20;++i)store.Save(habit::Template(0));
    }
    for(const auto theme:{"light","dark"}){
        const bool closeReminder=std::string_view(theme)=="dark";
        if(closeReminder)SaveLightAppSettings(data,habit::ID,{{"closeReminder","true"}});
        const std::map<std::string,std::string> settings{{"dataRoot",Utf8(data.wstring())},{"skin","clear-sky"},
            {"theme",theme},{"language","zh-CN"}};
        session=InstalledNativeSession::Start(data,habit::ID,WindowsHost,settings,5000);
        const auto context=ui::ContextFromValues(settings);
        CheckCaptionButtons(context);
        CheckMainScrolling(*session,ui::Colors(context),closeReminder);
        session->BeginPrepareClose();
        Require(session->WaitPrepareClose()==ClosePreparation::Allowed,"scrolling fixture close preparation");
        session->Stop();
        session.reset();
    }
    {habit::Store store(data/L"business"/Wide(habit::ID));store.Clear();}
    SaveLightAppSettings(data,habit::ID,{{"backgroundReminders","true"},{"quietEnabled","false"},{"sound","false"}});session=InstalledNativeSession::Start(data,habit::ID,WindowsHost,{{"dataRoot",Utf8(data.wstring())},{"skin","minimal"},{"theme","dark"},{"language","en"}},5000);Require(session->Call("reminders.start").result.ok,"background started");Require(session->Call("reminders.pauseToday").result.ok,"pause today");{habit::Store store(data/L"business"/Wide(habit::ID));Require(store.Metadata("pausedDay")==habit::Day(),"pause persisted");}Require(session->Call("reminders.resume").result.ok,"resume");Require(session->Call("settings").result.ok,"settings reload");session->BeginPrepareClose();Require(session->WaitPrepareClose()==ClosePreparation::Allowed,"close preparation");session->Stop();session.reset();{habit::Store store(data/L"business"/Wide(habit::ID));auto h=habit::Template(0);store.Save(h);}
    PluginInstaller::Uninstall(data,habit::ID);{habit::Store store(data/L"business"/Wide(habit::ID));Require(store.Habits().size()==1,"uninstall preserves habit data");}auto reinstalled=PluginInstaller::Install(package,data,WindowsHost,InstallIntent::Install);Require(!reinstalled.enabled,"reinstall remains disabled");std::cout<<"Habit package, explicit enable, native background actions, settings, stop and data retention passed\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
