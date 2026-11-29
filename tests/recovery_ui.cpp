#include "recovery_ui.hpp"
#include "initialization_ui.hpp"
#include "image.hpp"
#include <functional>
#include <iostream>
#include <objbase.h>
#include <imm.h>

using namespace zbox;
namespace {
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::function<void(HWND)> action;std::string failure;unsigned ticks=0,activationAttempts=0;UINT_PTR timer=0;HWND owner{},observedDialog{};
BOOL CALLBACK Find(HWND window,LPARAM out){wchar_t name[100]{};GetClassNameW(window,name,100);if(std::wstring(name)==ui::RecoveryWindowClass){*reinterpret_cast<HWND*>(out)=window;return FALSE;}return TRUE;}
void CALLBACK Tick(HWND,UINT,UINT_PTR, DWORD){
    HWND window{};EnumThreadWindows(GetCurrentThreadId(),Find,reinterpret_cast<LPARAM>(&window));
    if(!window||!IsWindowVisible(window))return;
    // ShowWindow can dispatch this timer before Show finishes assigning focus.
    // Observe once, then check on the next timer; a persistent bad focus still fails.
    if(observedDialog!=window){observedDialog=window;return;}
    try{if(GetActiveWindow()!=window){if(++activationAttempts>50)throw std::runtime_error("dialog activation unavailable");SetActiveWindow(window);return;}if(++ticks>50)throw std::runtime_error("dialog automation timeout");action(window);}
    catch(const std::exception& e){failure=e.what();PostMessageW(window,WM_CLOSE,0,0);}
}
void Arm(std::function<void(HWND)> next){action=std::move(next);failure.clear();ticks=0;activationAttempts=0;observedDialog=nullptr;timer=SetTimer(nullptr,0,30,Tick);Require(timer!=0,"timer");}
void Done(){KillTimer(nullptr,timer);Require(failure.empty(),failure.c_str());}
void UserWindows(const char* phase){std::cout<<"USER_WINDOWS "<<phase;EnumThreadWindows(GetCurrentThreadId(),[](HWND window,LPARAM)->BOOL{wchar_t name[128]{};GetClassNameW(window,name,128);std::cout<<" "<<Utf8(name);return TRUE;},0);for(HWND window=FindWindowExW(HWND_MESSAGE,nullptr,nullptr,nullptr);window;window=FindWindowExW(HWND_MESSAGE,window,nullptr,nullptr)){DWORD pid=0;GetWindowThreadProcessId(window,&pid);if(pid==GetCurrentProcessId()){wchar_t name[128]{};GetClassNameW(window,name,128);std::cout<<" [message:"<<Utf8(name)<<"]";}}std::cout<<'\n';}
std::pair<DWORD,DWORD> SettledGui(){auto sample=[] {return std::pair{GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS),GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS)};};auto minimum=sample(),maximum=minimum;auto start=GetTickCount64();while(GetTickCount64()-start<1000){Sleep(10);MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}auto next=sample();minimum.first=std::min(minimum.first,next.first);minimum.second=std::min(minimum.second,next.second);maximum.first=std::max(maximum.first,next.first);maximum.second=std::max(maximum.second,next.second);}std::cout<<"GUI_DRAIN window_ms=1000 gdi="<<minimum.first<<".."<<maximum.first<<" user="<<minimum.second<<".."<<maximum.second<<'\n';return minimum;}
RECT Rect(HWND window){RECT r{};GetWindowRect(window,&r);return r;}
void Capture(HWND window,const std::filesystem::path& path){
    auto r=Rect(window);Image image(r.right-r.left,r.bottom-r.top);HDC dc=GetDC(window),memory=CreateCompatibleDC(dc);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=image.width;info.bmiHeader.biHeight=-static_cast<LONG>(image.height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* pixels{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);auto old=SelectObject(memory,bitmap);bool painted=PrintWindow(window,memory,0)!=0;
    if(painted){memcpy(image.pixels.data(),pixels,image.pixels.size());for(size_t i=3;i<image.pixels.size();i+=4)image.pixels[i]=255;}
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);Require(painted,"PrintWindow");SavePng(image,path);
    const auto pixel=[&](int x,int y){
        const auto* p=&image.pixels[4*(y*image.width+x)];
        return RGB(p[2],p[1],p[0]);
    };
    int width=image.width,height=image.height;
    const auto edge=pixel(width/2,0),surface=pixel(width/2,10);
    Require(GetRValue(edge)==GetGValue(edge)&&GetGValue(edge)==GetBValue(edge)&&edge!=surface,"visible neutral gray dialog frame");
    for(int inset=0;inset<=1;++inset){
        const auto expected=inset?surface:edge;
        Require(pixel(width/2,inset)==expected&&pixel(width/2,height-1-inset)==expected&&
            pixel(inset,height/2)==expected&&pixel(width-1-inset,height/2)==expected,"uniform one-pixel dialog frame");
    }
    for(int id:{IDOK,IDCANCEL})if(auto button=GetDlgItem(window,id)){
        auto b=Rect(button);OffsetRect(&b,-r.left,-r.top);
        int y=(b.top+b.bottom)/2;
        auto fill=pixel(b.left+Scale(window,9),y);
        for(int x=0;x<Scale(window,9);++x)
            Require(pixel(b.left+x,y)==fill&&pixel(b.right-1-x,y)==fill,"flat button edges and focus");
    }
}
void Layout(HWND window,bool statusOnly=false){
    auto safe=GetDlgItem(window,IDCANCEL),danger=GetDlgItem(window,IDOK);Require(GetFocus()==safe,"initial focus is safe");Require(!IsWindowEnabled(owner),"owner disabled during modal");auto client=Rect(window),a=Rect(safe);
    if(!statusOnly){auto b=Rect(danger);Require(b.right<a.left&&a.right-a.left==b.right-b.left&&a.bottom-a.top==b.bottom-b.top,"equal buttons with safe right");}
    Require(a.right<client.right&&a.bottom<client.bottom,"buttons inside");
    auto previous=Rect(GetDlgItem(window,101));for(int id=102;id<=103;++id){auto r=Rect(GetDlgItem(window,id));Require(r.top>previous.bottom&&r.right<=client.right&&r.bottom<a.top,"wrapped labels do not overlap");previous=r;}
    if(IsWindowVisible(owner)&&!IsIconic(owner)){auto base=Rect(owner);Require(abs((client.left+client.right)-(base.left+base.right))<=2,"horizontal center");Require(abs((client.top+client.bottom)/2-(base.top+(base.bottom-base.top)/3))<=1,"owner one-third position");}
    else {MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor);auto base=monitor.rcWork;Require(abs((client.top+client.bottom)-(base.top+base.bottom))<=2,"screen center");}
}
}
int wmain(int argc,wchar_t** argv){
    if(argc!=2&&argc!=3)return 2;bool isolated=argc==3&&std::wstring(argv[2])==L"--isolated-ime";if(argc==3&&!isolated)return 2;
    // Resource fixture has buttons/static text only. Exclude third-party IME UI
    // objects in this validation process; the product and user's input method are unchanged.
    if(isolated&&!ImmDisableIME(static_cast<DWORD>(-1)))return 2;
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);std::cout<<std::unitbuf<<"UI_ENVIRONMENT isolated_ime="<<isolated<<'\n';int passed=0,failed=0;
    auto output=std::filesystem::path(argv[1]);std::filesystem::create_directories(output);
    owner=CreateWindowExW(0,L"STATIC",L"zBox recovery validation fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,180,100,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    auto test=[&](const std::string& name,auto body){try{body();Require(IsWindowEnabled(owner),"owner restored");++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){KillTimer(nullptr,timer);++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
    for(int skin=0;skin<6;++skin)for(int appearance=0;appearance<3;++appearance)for(bool en:{false,true}){
        std::string name="skin-"+std::to_string(skin)+"-appearance-"+std::to_string(appearance)+(en?"-en":"-zh");
        test(name,[&]{ui::ReminderContext context{static_cast<ui::Skin>(skin),static_cast<ui::Appearance>(appearance),en};
            Arm([&](HWND window){Layout(window);Capture(window,output/(name+".png"));PostMessageW(GetDlgItem(window,IDCANCEL),WM_KEYDOWN,VK_RETURN,0);});
            Require(!ui::ConfirmRecovery(owner,en?L"Screenshot":L"屏幕截图",context),"Enter keeps");Done();});
    }
    test("activating reminder root redirects focus to safe button",[&]{Arm([](HWND window){SetFocus(window);Require(GetFocus()==GetDlgItem(window,IDCANCEL),"root focus redirects safely");PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"keep");Done();});
    test("Enter on destructive focus remains safe",[&]{Arm([](HWND window){if(ticks==1){SetFocus(GetDlgItem(window,IDOK));PostMessageW(GetFocus(),WM_KEYDOWN,VK_RETURN,0);}});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"danger Enter keeps");Done();});
    test("Escape after tab remains safe",[&]{Arm([](HWND window){if(ticks==1)PostMessageW(GetFocus(),WM_KEYDOWN,VK_TAB,0);else {Require(GetFocus()==GetDlgItem(window,IDOK),"Tab reaches secondary");PostMessageW(GetFocus(),WM_KEYDOWN,VK_ESCAPE,0);}});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"Escape keeps");Done();});
    test("Space on explicit destructive button confirms",[&]{Arm([](HWND window){if(ticks==1){SetFocus(GetDlgItem(window,IDOK));PostMessageW(GetFocus(),WM_KEYDOWN,VK_SPACE,0);PostMessageW(GetFocus(),WM_KEYUP,VK_SPACE,0);}});Require(ui::ConfirmRecovery(owner,L"屏幕截图"),"Space confirms");Done();});
    test("window close keeps",[&]{Arm([](HWND window){PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"close keeps");Done();});
    test("Keep restores original owner control focus",[&]{auto button=CreateWindowExW(0,L"BUTTON",L"fixture focus",WS_CHILD|WS_VISIBLE|WS_TABSTOP,20,20,120,32,owner,nullptr,GetModuleHandleW(nullptr),nullptr);SetFocus(button);Arm([](HWND window){PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"keep");Done();auto restored=GetFocus()==button;DestroyWindow(button);Require(restored,"owner control focus restored");});
    test("button click dispatch confirms only destructive button",[&]{Arm([](HWND window){SendMessageW(GetDlgItem(window,IDOK),BM_CLICK,0,0);});Require(ui::ConfirmRecovery(owner,L"屏幕截图"),"click confirms");Done();Arm([](HWND window){SendMessageW(GetDlgItem(window,IDCANCEL),BM_CLICK,0,0);});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"safe click keeps");Done();});
    test("live context changes do not replace dialog or focus",[&]{Arm([](HWND window){auto button=GetFocus();ui::ReminderContext changed{ui::Skin::Lavender,ui::Appearance::Dark,true};SendMessageW(window,ui::ReminderContextChanged,0,reinterpret_cast<LPARAM>(&changed));Require(GetFocus()==button&&IsWindow(window),"context keeps identity/focus");Layout(window);PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"Screenshot"),"context keeps");Done();});
    test("long text grows before positioning on compact owner",[&]{SetWindowPos(owner,nullptr,180,100,560,420,SWP_NOZORDER);int shortHeight=0;
        Arm([&](HWND window){shortHeight=Rect(window).bottom-Rect(window).top;PostMessageW(window,WM_CLOSE,0,0);});
        ui::ConfirmRecovery(owner,L"Screenshot",{ui::Skin::Warm,ui::Appearance::Light,true});Done();
        Arm([&](HWND window){Layout(window);Require(Rect(window).bottom-Rect(window).top>shortHeight,"long text grows");Capture(window,output/L"long-en.png");PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"A long light app name with several words to verify line wrapping and vertical growth without cutting any explanation or buttons",{ui::Skin::Warm,ui::Appearance::Light,true}),"long keeps");Done();});
    test("hidden owner uses screen center",[&]{ShowWindow(owner,SW_HIDE);Arm([](HWND window){Layout(window);PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"hidden keeps");Done();ShowWindow(owner,SW_SHOW);});
    test("minimized owner uses screen center",[&]{ShowWindow(owner,SW_MINIMIZE);Arm([](HWND window){Layout(window);PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmRecovery(owner,L"屏幕截图"),"minimized keeps");Done();ShowWindow(owner,SW_RESTORE);});
    test("state not saved has only safe action",[&]{Arm([&](HWND window){Layout(window,true);Require(!GetDlgItem(window,IDOK),"no danger on status");Capture(window,output/L"state-not-saved.png");PostMessageW(GetFocus(),WM_KEYDOWN,VK_RETURN,0);});ui::RecoveryStateNotSaved(owner);Done();});
    test("30 reminders release GDI and USER resources after warmup",[&]{auto cycle=[&]{Arm([](HWND window){PostMessageW(window,WM_CLOSE,0,0);});ui::ConfirmRecovery(owner,L"屏幕截图");Done();};for(int i=0;i<3;++i)cycle();UserWindows("before");auto [gdi,user]=SettledGui();for(int i=0;i<30;++i){cycle();std::cout<<"USER_SAMPLE immediate "<<i<<" "<<GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS)<<'\n';}auto [ga,ua]=SettledGui();UserWindows("after");std::cout<<"UI_CYCLES minimum_after_1000ms_drain count=30 gdi_before="<<gdi<<" gdi_after="<<ga<<" user_before="<<user<<" user_after="<<ua<<'\n';Require(ga<=gdi&&ua<=user,"GUI resource growth");});
    for(int skin=0;skin<6;++skin)for(int appearance=0;appearance<3;++appearance)for(bool en:{false,true})test("initialization theme and language safe default",[&]{InitializationPlan plan{};ui::ReminderContext context{static_cast<ui::Skin>(skin),static_cast<ui::Appearance>(appearance),en};Arm([&](HWND window){Layout(window);Capture(window,output/(L"initialization-"+std::to_wstring(skin)+L"-"+std::to_wstring(appearance)+(en?L"-en.png":L"-zh.png")));PostMessageW(GetDlgItem(window,IDOK),WM_KEYDOWN,VK_RETURN,0);});Require(!ui::ConfirmInitialization(owner,plan,context),"default preserves");Done();});
    test("initialization explicit button confirms while escape preserves",[&]{InitializationPlan plan{};Arm([](HWND window){SendMessageW(window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(window,IDOK)));});Require(ui::ConfirmInitialization(owner,plan),"explicit consent");Done();Arm([](HWND){PostMessageW(GetFocus(),WM_KEYDOWN,VK_ESCAPE,0);});Require(!ui::ConfirmInitialization(owner,plan),"escape preserves");Done();});
    test("initialization failure has only a safe action",[&]{InitializationPlan plan{{{"official.pin",PayloadReadiness::Missing}}};Arm([&](HWND window){Layout(window,true);Require(!GetDlgItem(window,IDOK),"no destructive choice");Capture(window,output/L"initialization-incomplete.png");PostMessageW(window,WM_CLOSE,0,0);});Require(!ui::ConfirmInitialization(owner,plan),"unavailable bundle blocks initialization");Done();});
    test("optional reminder detail is hidden without an empty text row",[&]{Arm([&](HWND window){Require(!IsWindowVisible(GetDlgItem(window,103)),"no empty detail");PostMessageW(window,WM_CLOSE,0,0);});ui::ConfirmReminder(owner,{{L"提示",L"说明",L"",L"",L"返回"},{L"Notice",L"Description",L"",L"",L"Back"}});Done();});
    DestroyWindow(owner);CoUninitialize();std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
