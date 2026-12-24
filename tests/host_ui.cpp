#include "host_bootstrap.hpp"
#include "image.hpp"
#include "product_catalog.hpp"
#include "host_tray_resource.h"
#include "host_autostart.hpp"
#include "switch_targets.hpp"
#include "usage_store.hpp"
#include <atomic>
#include <fstream>
#include <iostream>
#include <tlhelp32.h>
#include <psapi.h>
#include <commctrl.h>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
#ifdef ZBOX_VALIDATION_WINDOW_CLASS
constexpr auto HostWindowClass = ZBOX_VALIDATION_WINDOW_CLASS;
#else
constexpr auto HostWindowClass = L"ZboxHostPreview";
#endif
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Child {Handle process;DWORD pid{};~Child(){if(process&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT){EnumWindows([](HWND window,LPARAM param)->BOOL{DWORD owner{};GetWindowThreadProcessId(window,&owner);if(owner!=static_cast<DWORD>(param))return TRUE;wchar_t title[2048]{};GetWindowTextW(window,title,2048);std::cout<<"HOST_WINDOW "<<Utf8(title)<<" visible="<<IsWindowVisible(window)<<" enabled="<<IsWindowEnabled(window)<<'\n';EnumChildWindows(window,[](HWND child,LPARAM)->BOOL{wchar_t name[80]{},text[2048]{};GetClassNameW(child,name,80);if(std::wstring_view(name)==L"Static"){GetWindowTextW(child,text,2048);std::cout<<"HOST_TEXT "<<Utf8(text)<<'\n';}std::cout<<"HOST_CONTROL class="<<Utf8(name)<<" id="<<GetDlgCtrlID(child)<<" hwnd="<<child<<std::endl;return TRUE;},0);return TRUE;},pid);TerminateProcess(process.get(),91);WaitForSingleObject(process.get(),5000);}}};
fs::path busyTracePath;
std::unique_ptr<Child> StartValidationHost(const fs::path& local,const std::wstring& options){
    auto result=std::make_unique<Child>();
    const auto exe=ExeDirectory()/L"zbox-host-validation.exe";
    auto command=L"\""+exe.wstring()+L"\" --validation-local \""+local.wstring()+L"\" "+options;
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
    Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process),"Validation host");
    result->process=Handle(process.hProcess);Handle thread(process.hThread);result->pid=process.dwProcessId;
    return result;
}
std::unique_ptr<Child> Start(const fs::path& local,bool trace=false,bool usageFixture=false,bool updateFixture=false,bool background=false,bool defaultAutostart=false){
    busyTracePath.clear();
    if(trace){
        // ValidationBusyTrace only creates new files. Preserve each process's trace before a restart.
        busyTracePath=local/L"busy-trace.csv";
        if(fs::exists(busyTracePath)){
            static unsigned sequence=0;
            fs::path archive;
            do{archive=local/(L"busy-trace-launch-"+std::to_wstring(++sequence)+L".csv");}while(fs::exists(archive));
            fs::rename(busyTracePath,archive);
        }
    }
    return StartValidationHost(local,std::wstring(L"--preview 1")+(trace?L" --validation-busy-trace 1":L"")+(usageFixture?L" --validation-usage-fixture 1":L"")+(updateFixture?L" --validation-update-progress 1":L"")+(background?L" --background 1":L"")+(defaultAutostart?L" --validation-default-autostart 1":L""));
}
std::vector<DWORD> Children(DWORD parent){std::vector<DWORD> result;Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));PROCESSENTRY32W entry{sizeof(entry)};if(Process32FirstW(snapshot.get(),&entry))do{if(entry.th32ParentProcessID==parent)result.push_back(entry.th32ProcessID);}while(Process32NextW(snapshot.get(),&entry));return result;}
HWND Find(const std::vector<DWORD>& pids,const wchar_t* name,bool visible=true){struct Search{const std::vector<DWORD>& pids;const wchar_t* name;bool visible;HWND found=nullptr;}search{pids,name,visible};EnumWindows([](HWND window,LPARAM param)->BOOL{auto& search=*reinterpret_cast<Search*>(param);DWORD pid{};GetWindowThreadProcessId(window,&pid);wchar_t name[160]{};GetClassNameW(window,name,160);if(std::find(search.pids.begin(),search.pids.end(),pid)!=search.pids.end()&&std::wstring_view(name)==search.name&&(!search.visible||IsWindowVisible(window))){search.found=window;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&search));return search.found;}
template<class F> void Wait(F predicate,const char* reason){auto end=GetTickCount64()+10000;while(GetTickCount64()<end){try{if(predicate())return;}catch(const InstallError&){}Sleep(20);}throw std::runtime_error(reason);}
HWND Await(DWORD parent,const wchar_t* name,bool child=false){HWND window{};Wait([&]{window=Find(child?Children(parent):std::vector<DWORD>{parent},name);return window!=nullptr;} ,"window timeout");return window;}
void Command(HWND window,int id){DWORD_PTR result{};Require(SendMessageTimeoutW(window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),0,SMTO_ABORTIFHUNG,10000,&result)!=0,"command dispatch");}
HWND Control(HWND owner,int id){struct FindControl{int id;HWND found{};} search{id};EnumChildWindows(owner,[](HWND window,LPARAM value)->BOOL{auto& search=*reinterpret_cast<FindControl*>(value);if(GetDlgCtrlID(window)==search.id){search.found=window;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&search));return search.found;}
HWND PageScrollBar(HWND pane){return FindWindowExW(pane,nullptr,L"ScrollBar",nullptr);}
int CatalogControl(std::string_view id){
    auto app=std::find_if(Catalog.begin(),Catalog.end(),[&](const auto& value){return value.id==id;});
    Require(app!=Catalog.end(),"stable catalog ID");
    return 1000+static_cast<int>(app-Catalog.begin());
}
bool TraceReady(){
    if(busyTracePath.empty())return true;
    std::ifstream input(busyTracePath);if(!input)return false;
    std::string line;unsigned long long latest=0,done=0,enabled=0;
    while(std::getline(input,line)){
        if(line=="truncated")throw std::runtime_error("busy trace truncated");
        unsigned long long tick{},operation{};unsigned command{},busy{};int control{};char event[32]{};
        if(sscanf_s(line.c_str(),"%llu,%llu,%31[^,],%u,%u,%d",&tick,&operation,event,static_cast<unsigned>(_countof(event)),&command,&busy,&control)!=6)continue;
        if(std::string_view(event)=="begin")latest=operation;
        if(std::string_view(event)=="work_done")done=operation;
        if(std::string_view(event)=="control"&&command==200&&!busy&&control==1)enabled=operation;
    }
    return latest==0||(latest==done&&latest==enabled);
}
void Ready(HWND owner,int id){Wait([&]{DWORD_PTR result{};if(!SendMessageTimeoutW(owner,WM_NULL,0,0,SMTO_ABORTIFHUNG,1000,&result))return false;auto control=Control(owner,id);return IsWindowEnabled(owner)&&control&&IsWindowEnabled(control)&&TraceReady();},"host operation completion");if(busyTracePath.empty())Sleep(100);}
void OpenDetails(HWND window,std::string_view app){
    Command(window,201);
    Command(window,CatalogControl(app));
    Ready(window,292);
}
void ToggleFromDetails(HWND window){
    SendMessageW(Control(window,292),BM_CLICK,0,0);
    Ready(window,292);
}
LRESULT CALLBACK FixtureProc(HWND window,UINT message,WPARAM wp,LPARAM lp){if(message==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);RECT r{};GetClientRect(window,&r);auto brush=CreateSolidBrush(RGB(32,96,160));FillRect(dc,&r,brush);DeleteObject(brush);EndPaint(window,&ps);return 0;}return DefWindowProcW(window,message,wp,lp);}
struct Fixture {HWND window{};POINT cursor{};Fixture(){GetCursorPos(&cursor);WNDCLASSW cls{};cls.lpfnWndProc=FixtureProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"zBox.HostTestFixture";RegisterClassW(&cls);window=CreateWindowExW(WS_EX_TOPMOST,cls.lpszClassName,L"P1 owned capture sample",WS_POPUP,0,0,500,400,nullptr,nullptr,cls.hInstance,nullptr);Require(window!=nullptr,"fixture window");ShowWindow(window,SW_SHOW);UpdateWindow(window);SetCursorPos(180,200);DwmFlush();}~Fixture(){DestroyWindow(window);SetCursorPos(cursor.x,cursor.y);}};
void Choose(HWND owner,int id,int index){std::cout<<"CHOOSE "<<id<<"="<<index<<std::endl;auto control=Control(owner,id);Require(control!=nullptr,"selector exists");SendMessageW(control,CB_SETCURSEL,index,0);DWORD_PTR result{};Require(SendMessageTimeoutW(owner,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),reinterpret_cast<LPARAM>(control),SMTO_ABORTIFHUNG,2000,&result)!=0,"selector command");Ready(owner,200);}
struct Resources{DWORD handles,gdi,user;SIZE_T privateBytes;};
void HandleInventory(HANDLE process,const fs::path& path){
    struct Entry{HANDLE value;ULONG_PTR handleCount,pointerCount;ULONG access,type,attributes,reserved;};
    struct Table{ULONG_PTR count,reserved;Entry entries[1];};
    using Query=LONG(NTAPI*)(HANDLE,ULONG,void*,ULONG,ULONG*);
    auto module=GetModuleHandleW(L"ntdll.dll");auto query=reinterpret_cast<Query>(GetProcAddress(module,"NtQueryInformationProcess"));auto object=reinterpret_cast<Query>(GetProcAddress(module,"NtQueryObject"));
    Require(query&&object,"handle inventory API");std::vector<BYTE> bytes(1024*1024);ULONG needed{};
    Require(query(process,51,bytes.data(),static_cast<ULONG>(bytes.size()),&needed)>=0,"owned process handle inventory");auto table=reinterpret_cast<Table*>(bytes.data());Require(table->count<(bytes.size()-sizeof(ULONG_PTR)*2)/sizeof(Entry),"handle inventory bounds");
    std::ofstream output(path);output<<"handle,type,access\n";
    for(size_t i=0;i<table->count;++i){const auto& entry=table->entries[i];HANDLE duplicate{};std::string name="unavailable";
        if(DuplicateHandle(process,entry.value,GetCurrentProcess(),&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS)){Handle owned(duplicate);std::vector<BYTE> info(16384);if(object(duplicate,2,info.data(),static_cast<ULONG>(info.size()),&needed)>=0){struct Name{USHORT length,maximum;PWSTR buffer;};auto type=reinterpret_cast<Name*>(info.data());name=Utf8(std::wstring(type->buffer,type->length/sizeof(wchar_t)));}}
        output<<reinterpret_cast<ULONG_PTR>(entry.value)<<','<<name<<','<<entry.access<<'\n';
    }
}
Resources Sample(HANDLE process){DWORD handles{};Check(GetProcessHandleCount(process,&handles),"host handles");PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);Check(GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)),"host memory");return {handles,GetGuiResources(process,GR_GDIOBJECTS),GetGuiResources(process,GR_USEROBJECTS),memory.PrivateUsage};}
void Shot(HWND window,const fs::path& path,bool desktop=false){RECT rect{};GetWindowRect(window,&rect);Image image(rect.right-rect.left,rect.bottom-rect.top);auto dc=GetDC(window),memory=CreateCompatibleDC(dc);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(image.width),-static_cast<LONG>(image.height),1,32,BI_RGB};void* pixels{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);auto old=SelectObject(memory,bitmap);bool painted=false;if(desktop){auto screen=GetDC(nullptr);painted=BitBlt(memory,0,0,image.width,image.height,screen,rect.left,rect.top,SRCCOPY|CAPTUREBLT)!=0;ReleaseDC(nullptr,screen);}else painted=PrintWindow(window,memory,0)!=0;if(painted){memcpy(image.pixels.data(),pixels,image.pixels.size());for(size_t i=3;i<image.pixels.size();i+=4)image.pixels[i]=255;}SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);Require(painted,"host PrintWindow");SavePng(image,path);}
std::vector<COLORREF> ScrollBarPixels(HWND window,bool native=false){
    RECT bounds{};GetWindowRect(window,&bounds);
    RECT track{0,0,bounds.right-bounds.left,bounds.bottom-bounds.top};
    if(native){
        SCROLLBARINFO bar{sizeof(bar)};
        Require(GetScrollBarInfo(window,OBJID_VSCROLL,&bar)!=FALSE,"native scrollbar bounds");
        track=bar.rcScrollBar;
        OffsetRect(&track,-bounds.left,-bounds.top);
    }
    RedrawWindow(window,nullptr,nullptr,RDW_FRAME|RDW_INVALIDATE|RDW_UPDATENOW);
    DwmFlush();
    auto dc=GetWindowDC(window);
    Require(dc!=nullptr,"scrollbar window DC");
    std::vector<COLORREF> pixels;
    for(int y=track.top;y<track.bottom;y+=4)pixels.push_back(GetPixel(dc,(track.left+track.right)/2,y));
    ReleaseDC(window,dc);
    Require(std::any_of(pixels.begin(),pixels.end(),[](auto color){return color!=CLR_INVALID;}),"scrollbar paint samples available");
    return pixels;
}
void CheckHomeShortcut(HWND window,const fs::path& path,bool visible){
    Shot(window,path);
    const auto image=LoadImageFile(path);
    RECT frame{},card{};
    Require(GetWindowRect(window,&frame)&&GetWindowRect(Control(window,10),&card),"screenshot card bounds");
    OffsetRect(&card,-frame.left,-frame.top);
    Require(card.left>=0&&card.top>=0&&card.bottom-card.top==Scale(window,68)&&
            card.right<=static_cast<LONG>(image.width)&&card.bottom<=static_cast<LONG>(image.height),
            "shortcut sample fits host image");
    // Owner-drawn buttons expose just their title. Check the text bands in the
    // captured card against its own background, excluding the icon and border.
    const auto hasText=[&](int top,int bottom){
        for(int y=card.top+Scale(window,top);y<card.top+Scale(window,bottom);++y){
            const auto* row=image.pixels.data()+4*y*image.width;
            const auto* background=row+4*(card.right-Scale(window,5));
            for(int x=card.left+Scale(window,64);x<card.right-Scale(window,9);++x)
                for(int c=0;c<3;++c)if(std::abs(row[4*x+c]-background[c])>40)return true;
        }
        return false;
    };
    if(visible)Require(hasText(12,28)&&hasText(43,57),"name above a visible shortcut");
    else Require(hasText(28,40)&&!hasText(45,57),"name centered without the shortcut");
}
void CheckHomeDrag(HWND window,const fs::path& data,const fs::path& output){
    struct CursorRestore {
        DPI_AWARENESS_CONTEXT dpi=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        POINT point{};
        CursorRestore(){GetCursorPos(&point);}
        ~CursorRestore(){SetCursorPos(point.x,point.y);SetThreadDpiAwarenessContext(dpi);}
    } restore;
    const auto source=Control(window,11),target=Control(window,10);
    auto bounds=[](HWND tile){RECT r{};GetWindowRect(tile,&r);return r;};
    const RECT original=bounds(source),destination=bounds(target);
    Require(original.top==destination.top&&original.left>destination.right,"drag starts from the next column");
    const auto before=ReadHostPreferences(data).order;
    POINT grip{20,20},pointer{(destination.left+destination.right)/2,(destination.top+destination.bottom)/2};
    auto mouse=[&](UINT message,POINT screen){
        SetCursorPos(screen.x,screen.y);ScreenToClient(source,&screen);
        SendMessageW(source,message,message==WM_LBUTTONUP?0:MK_LBUTTON,MAKELPARAM(screen.x,screen.y));
    };
    auto drag=[&]{
        mouse(WM_LBUTTONDOWN,{original.left+grip.x,original.top+grip.y});mouse(WM_MOUSEMOVE,pointer);
        auto moving=bounds(source),shifted=bounds(target);
        Require(moving.left==pointer.x-grip.x&&moving.top==pointer.y-grip.y,"card follows pointer with its grab offset");
        Require(EqualRect(&shifted,&original),"other card fills the vacated column before release");
        Require(ReadHostPreferences(data).order==before,"drag preview does not save preferences");
    };
    auto cancelled=[&]{
        auto a=bounds(source),b=bounds(target);
        Require(EqualRect(&a,&original)&&EqualRect(&b,&destination)&&ReadHostPreferences(data).order==before,"cancel restores positions and saved order");
    };
    SetForegroundWindow(window);
    auto tileColor=[&]{
        RedrawWindow(source,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
        auto dc=GetDC(source);
        auto color=GetPixel(dc,(original.right-original.left)/2,Scale(source,8));
        ReleaseDC(source,dc);
        Require(color!=CLR_INVALID,"tile background is readable");
        return color;
    };
    SetCursorPos(original.left-2,original.top);
    SendMessageW(source,WM_MOUSELEAVE,0,0);
    auto normal=tileColor();
    mouse(WM_LBUTTONDOWN,{original.left+grip.x,original.top+grip.y});
    Require(tileColor()!=normal,"pressed tile has a distinct background");
    mouse(WM_LBUTTONUP,{original.left-2,original.top});
    Require(tileColor()==normal,"release outside restores the focused tile background");
    drag();SendMessageW(source,WM_KEYDOWN,VK_ESCAPE,0);cancelled();
    drag();POINT outside{original.left,0};mouse(WM_LBUTTONUP,outside);cancelled();
    drag();Shot(window,output/L"home-drag-preview.png");mouse(WM_LBUTTONUP,pointer);
    Wait([&]{auto placed=bounds(Control(window,11));return EqualRect(&placed,&destination);},"drop matches preview slot");
    Require(ReadHostPreferences(data).order!=before,"drop saves the new order");
}

}
int wmain(int argc,wchar_t** argv){
    if(argc!=2&&argc!=3)return 2;bool gdiTrend=argc==3&&std::wstring_view(argv[2])==L"--gdi-trend";bool gdiDiagnostic=gdiTrend||(argc==3&&std::wstring_view(argv[2])==L"--gdi-diagnostic");std::cout<<std::unitbuf;ComApartment com;auto root=fs::absolute(argv[1]);if(fs::exists(root))return 2;fs::create_directories(root/L"Local");auto local=root/L"Local",data=local/L"zBox";
    try{
        const bool startupDefaultFixture=argc==3&&std::wstring_view(argv[2])==L"--autostart-default";
        constexpr auto startupPath=L"Software\\zBox\\Validation\\Startup";
        const auto startupCommand=AutostartCommand((ExeDirectory()/L"ZBox.exe").wstring());
        struct StartupCleanup{
            const wchar_t* path;
            bool owned=false;
            ~StartupCleanup(){if(owned)RegDeleteKeyValueW(HKEY_CURRENT_USER,path,L"zBox");}
        } startupCleanup{startupPath};
        if(startupDefaultFixture){
            Require(ReadAutostart(HKEY_CURRENT_USER,startupPath,startupCommand)==AutostartState::Off,"isolated startup entry must be empty");
            startupCleanup.owned=true;
        }
        bool trayFixture=argc==3&&std::wstring_view(argv[2])==L"--tray-startup-regression";
        if(trayFixture){fs::create_directories(local/L"ZhidaToolsPrototype");std::ofstream(local/L"ZhidaToolsPrototype/settings.ini")<<"malformed legacy data must be ignored";}
        if(!startupDefaultFixture){
            auto first=Start(local);
            const auto welcome=Await(first->pid,HostWindowClass);
            Ready(welcome,30500);
            Require(PluginInstaller::InstalledIDs(data).empty(),"first use creates a profile without preinstalling light apps");
            Command(welcome,299);
            Require(WaitForSingleObject(first->process.get(),5000)==WAIT_OBJECT_0,"exit before choosing");
            Require(PluginInstaller::InstalledIDs(data).empty(),"closing Welcome installs nothing");
            auto prefs=ReadHostPreferences(data);
            // Keep capture fixtures in the first visible rows even on small displays.
            prefs.order={"official.screenshot","official.pin","official.capture-pin","official.json"};
            for(auto id:CatalogOrder)if(std::find(prefs.order.begin(),prefs.order.end(),id)==prefs.order.end())prefs.order.push_back(id);
            SaveHostPreferences(data,prefs);
        }
        bool usageFixture=argc==3&&std::wstring_view(argv[2])==L"--usage-retirement-regression";
        const bool usageActionsFixture=argc==3&&std::wstring_view(argv[2])==L"--usage-actions";
        bool statisticsFixture=argc==3&&std::wstring_view(argv[2])==L"--statistics-regression";
        bool managementFixture=argc==3&&std::wstring_view(argv[2])==L"--management";
        bool settingsFixture=argc==3&&std::wstring_view(argv[2])==L"--settings-regression";
        bool windowChromeFixture=argc==3&&std::wstring_view(argv[2])==L"--window-chrome";
        const bool detailsFixture=argc==3&&std::wstring_view(argv[2])==L"--app-details-regression";
        bool redrawFixture=argc==3&&(std::wstring_view(argv[2])==L"--navigation-redraw-regression"||std::wstring_view(argv[2])==L"--discovery-regression"||detailsFixture);
        redrawFixture=redrawFixture||windowChromeFixture;
        bool pickerFocusFixture=argc==3&&std::wstring_view(argv[2])==L"--colorpicker-focus-regression";
        const bool updateFixture=argc==3&&std::wstring_view(argv[2])==L"--update-progress";
        const bool singleInstanceFixture=argc==3&&std::wstring_view(argv[2])==L"--single-instance";
        auto host=Start(local,argc==2||gdiDiagnostic||redrawFixture||managementFixture||settingsFixture||statisticsFixture||pickerFocusFixture,usageFixture||statisticsFixture,updateFixture||trayFixture,false,startupDefaultFixture);
        auto window=Await(host->pid,HostWindowClass);
        Ready(window,30500);
        const auto repeatLaunch=[&]{
            auto duplicate=Start(local);
            Require(WaitForSingleObject(duplicate->process.get(),5000)==WAIT_OBJECT_0,"duplicate host exits without a startup dialog");
            DWORD code{};
            Require(GetExitCodeProcess(duplicate->process.get(),&code)&&code==0,"duplicate host exits successfully");
        };
        if(singleInstanceFixture){
            repeatLaunch();
            Require(IsWindowVisible(window)&&PluginInstaller::InstalledIDs(data).empty(),"first-use welcome remains open without installs");
        }
        Shot(window,root/L"first-use.png");
        Require(!Control(window,200),"Welcome has no navigation shortcuts around package selection");
        Command(window,30502);
        Require(!IsWindowEnabled(Control(window,30501)),"empty selection cannot start an install");
        Command(window,30503);
        Require(IsWindowEnabled(Control(window,30501)),"recommendations restore an installable selection");
        Command(window,30502);
        Command(window,30600);
        const auto selectStarted=GetTickCount64();
        for(int i=0;i<static_cast<int>(Catalog.size());++i){
            const auto checkbox=Control(window,30400+i);
            Require(checkbox&&IsWindowEnabled(checkbox),"all catalog entries available from Welcome");
            SendMessageW(checkbox,BM_CLICK,0,0);
        }
        Require(PluginInstaller::InstalledIDs(data).empty(),"selection alone must never download or install");
        Shot(window,root/L"welcome-all.png");
        Require(IsWindowEnabled(Control(window,30501)),"market install can be started");
        const auto installationStarted=GetTickCount64();
        Command(window,30501);
        while(!Control(window,200)&&GetTickCount64()-installationStarted<120000){
            if(Control(window,30505))throw std::runtime_error("market batch reported a package failure");
            Sleep(50);
        }
        Ready(window,200);
        std::cout<<"PASS explicit market batch count="<<Catalog.size()<<" choose_ms="<<installationStarted-selectStarted
                 <<" install_ms="<<GetTickCount64()-installationStarted<<"\n";
        auto waitForStartupSync=[&]{Wait([&]{std::ifstream input(busyTracePath);std::string line;while(std::getline(input,line))if(line.find(",begin,")!=std::string::npos)return TraceReady();return false;},"startup background synchronization completes before inspecting installer state");};
        if(startupDefaultFixture){
            const auto state=[&]{return ReadAutostart(HKEY_CURRENT_USER,startupPath,startupCommand);};
            Require(state()==AutostartState::On,"first use writes the background startup command");
            Command(window,203);Ready(window,302);
            SendMessageW(Control(window,302),BM_CLICK,0,0);
            Require(state()==AutostartState::Off,"startup switch can turn the default off");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"first-use host exits");
            host=Start(local,true,false,false,false,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            Command(window,203);Ready(window,302);
            Require(state()==AutostartState::Off,"a restart preserves the user's opt-out");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"restarted host exits");
            std::cout<<"PASS first-use startup default, safe cancellation and persisted opt-out\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--layout-restrictions"){
            std::atomic<unsigned> layouts{};
            InstalledNativeSupervisor runtime(data,WindowsHost);
            runtime.Start("official.layout",{{"dataRoot",Utf8(data.wstring())}},5000,[&](const auto& message){
                if(message.action=="usage.performed")++layouts;
            });
            const auto targetWindow=window;
            std::map<std::string,std::string> layoutRequest{
                {"window",std::to_string(reinterpret_cast<UINT_PTR>(targetWindow))},{"pid",std::to_string(host->pid)},{"action","center"}};
            auto normal=runtime.Call("official.layout","layout",layoutRequest).result;
            Require(normal.ok&&normal.values.at("status")=="arranged","resizable window still arranges");
            const auto style=GetWindowLongPtrW(targetWindow,GWL_STYLE);
            Require(SetWindowLongPtrW(targetWindow,GWL_STYLE,style&~WS_THICKFRAME)!=0,"make the fixture fixed-size");
            Require(SetWindowPos(targetWindow,nullptr,42,54,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED),"position the fixed-size fixture");
            RECT before{},after{};
            GetWindowRect(targetWindow,&before);
            layoutRequest["action"]="left";
            auto skipped=runtime.Call("official.layout","layout",layoutRequest).result;
            GetWindowRect(targetWindow,&after);
            Require(skipped.ok&&skipped.values.at("status")=="skipped"&&EqualRect(&before,&after),"fixed-size split is silently skipped");
            layoutRequest["action"]="center";
            auto centered=runtime.Call("official.layout","layout",layoutRequest).result;
            GetWindowRect(targetWindow,&after);
            Require(centered.ok&&centered.values.at("status")=="arranged"&&!EqualRect(&before,&after)&&
                before.right-before.left==after.right-after.left&&before.bottom-before.top==after.bottom-after.top,"fixed-size centering moves without resizing");
            layoutRequest["action"]="restore";
            auto restored=runtime.Call("official.layout","layout",layoutRequest).result;
            GetWindowRect(targetWindow,&after);
            Require(restored.ok&&restored.values.at("status")=="arranged"&&EqualRect(&before,&after),"fixed-size centering can be undone");
            MONITORINFO monitor{sizeof(monitor)};
            Require(GetMonitorInfoW(MonitorFromWindow(targetWindow,MONITOR_DEFAULTTONEAREST),&monitor),"fixture monitor bounds");
            SetWindowLongPtrW(targetWindow,GWL_STYLE,style);
            SetWindowPos(targetWindow,nullptr,75,84,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
            MINMAXINFO limits{};
            SendMessageW(targetWindow,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&limits));
            unsigned expectedLayouts=3;
            if(limits.ptMinTrackSize.x>(monitor.rcWork.right-monitor.rcWork.left)/2+20){
                GetWindowRect(targetWindow,&before);
                layoutRequest["action"]="topLeft";
                auto partial=runtime.Call("official.layout","layout",layoutRequest).result;
                GetWindowRect(targetWindow,&after);
                Require(partial.ok&&partial.values.at("status")=="skipped"&&!EqualRect(&before,&after),"partial layout moves without claiming success");
                layoutRequest["action"]="restore";
                auto undo=runtime.Call("official.layout","layout",layoutRequest).result;
                GetWindowRect(targetWindow,&after);
                Require(undo.ok&&undo.values.at("status")=="arranged"&&EqualRect(&before,&after),"partial layout restores original placement");
                ++expectedLayouts;
                std::cout<<"PASS constrained quarter layout and restore\n";
            }
            SetWindowLongPtrW(targetWindow,GWL_STYLE,WS_POPUP|WS_VISIBLE);
            auto bounds=monitor.rcMonitor;
            Require(SetWindowPos(targetWindow,nullptr,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,
                SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED),"cover monitor with the fixture");
            layoutRequest["action"]="center";
            auto fullscreen=runtime.Call("official.layout","layout",layoutRequest).result;
            Require(fullscreen.ok&&fullscreen.values.at("status")=="skipped","full-screen layout is silently skipped");
            Require(layouts==expectedLayouts,"only completed layouts count as usage");
            runtime.Stop("official.layout");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"layout fixture host exits");
            std::cout<<"PASS fixed-size split, center, restore, full-screen skip and usage counts\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--reply-paste-regression"){
            SaveLightAppDocument(data,"official.reply","phrases.json",
                R"({"groups":[{"id":"g","name":"Test"}],"phrases":[{"id":"p","group":"g","title":"Test","text":"test phrase"}]})");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"preview host exits");
            auto prefs=ReadHostPreferences(data);
            for(auto& entry:prefs.windowsShortcuts)entry.second=0;
            prefs.windowsShortcuts["official.reply"]=MAKEWORD(VK_F24,HOTKEYF_CONTROL|HOTKEYF_ALT);
            SaveHostPreferences(data,prefs);
            busyTracePath=local/L"busy-trace.csv";
            host=StartValidationHost(local,L"--validation-busy-trace 1");
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            const auto exe=ExeDirectory()/L"zbox-clipboard-owned-fixture.exe";
            std::wstring args=L"\""+exe.wstring()+L"\" --delayed-focus 1";
            STARTUPINFOW startup{sizeof(startup)};
            PROCESS_INFORMATION process{};
            Check(CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process),"paste target fixture");
            Child target{Handle(process.hProcess),process.dwProcessId};
            Handle thread(process.hThread);
            const auto app=Await(target.pid,L"ZBox.Clipboard.OwnedFixture");
            const auto edit=Control(app,102),password=Control(app,103);
            for(auto field:{edit,edit,password}){
                SetWindowPos(app,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                POINT previous{},point{4,4};GetCursorPos(&previous);ClientToScreen(field,&point);
                SetCursorPos(point.x,point.y);
                Require(WindowFromPoint(point)==field,"fixture field at click location");
                INPUT click[2]{};
                click[0].type=click[1].type=INPUT_MOUSE;
                click[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;click[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
                Require(SendInput(2,click,sizeof(INPUT))==2,"focus fixture input");
                Wait([&]{GUITHREADINFO info{sizeof(info)};return GetForegroundWindow()==app&&
                    GetGUIThreadInfo(process.dwThreadId,&info)&&info.hwndFocus==field;},"fixture input has focus");
                SetCursorPos(previous.x,previous.y);
                SetWindowPos(app,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""));
                INPUT chord[6]{};
                const WORD keys[]={VK_CONTROL,VK_MENU,VK_F24,VK_F24,VK_MENU,VK_CONTROL};
                for(size_t i=0;i<6;++i){
                    chord[i].type=INPUT_KEYBOARD;chord[i].ki.wVk=keys[i];
                    if(i>=3)chord[i].ki.dwFlags=KEYEVENTF_KEYUP;
                }
                Require(SendInput(6,chord,sizeof(INPUT))==6,"invoke global quick reply shortcut");
                const auto panel=Await(host->pid,L"ZBox.QuickReplies",true);
                Wait([&]{return GetForegroundWindow()==panel;},"quick reply panel has focus");
                PostMessageW(Control(panel,100),WM_KEYDOWN,'1',0);
                PostMessageW(Control(panel,100),WM_KEYUP,'1',0);
                Wait([&]{return !IsWindowVisible(panel);},"phrase selected by number");
                if(field==edit){
                    Wait([&]{return SendMessageW(edit,WM_GETTEXTLENGTH,0,0)>0;},"paste after delayed input focus");
                    wchar_t value[64]{};
                    SendMessageW(edit,WM_GETTEXT,64,reinterpret_cast<LPARAM>(value));
                    Require(std::wstring_view(value)==L"test phrase","phrase pasted exactly once");
                }else{
                    const auto notice=Await(host->pid,ui::RecoveryWindowClass,true);
                    Require(!SendMessageW(password,WM_GETTEXTLENGTH,0,0),"password input stays empty");
                    Command(notice,IDCANCEL);
                }
                Ready(window,200);
            }
            PostMessageW(app,WM_CLOSE,0,0);
            Require(WaitForSingleObject(target.process.get(),5000)==WAIT_OBJECT_0,"paste target exits");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"reply fixture host exits");
            std::cout<<"PASS delayed reply paste and password rejection\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--reply-editor-regression"){
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            Command(window,21);
            for(int appearance:{1,2}){
                Command(window,203);Choose(window,501,appearance);Command(window,21);
                PostMessageW(window,WM_COMMAND,27003,0);
                auto dialog=Await(host->pid,L"zBox.ReplyEditor");
                const auto title=Control(dialog,100),body=Control(dialog,102),scroll=Control(dialog,108);
                Require(title&&body&&scroll,"phrase editing controls");
                const auto dpi=GetDpiForWindow(dialog);
                const auto scale=[&](int size){return MulDiv(size,dpi,96);};
                RECT titleRect{};GetWindowRect(title,&titleRect);
                MapWindowPoints(nullptr,dialog,reinterpret_cast<POINT*>(&titleRect),2);
                Require(abs(titleRect.top+titleRect.bottom-2*scale(45)-scale(30))<=1&&
                    LOWORD(SendMessageW(title,EM_GETMARGINS,0,0))>=scale(8),"title text field is centered and inset");
                const auto checkPadding=[&](HWND edit){
                    RECT area{},client{};GetClientRect(edit,&client);
                    SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&area));
                    std::cout<<"DPI "<<dpi<<" EDIT "<<GetDlgCtrlID(edit)<<" PAD "<<area.left<<','<<area.top<<','<<client.right-area.right<<','<<client.bottom-area.bottom<<'\n';
                    Require(area.left>=scale(10)-1&&abs(area.top-scale(8))<=1&&client.right-area.right>=scale(10)-1&&
                        client.bottom-area.bottom>=scale(8)-1,"multiline text has four-sided padding");
                };
                checkPadding(body);
                Require(!(GetWindowLongPtrW(body,GWL_STYLE)&WS_VSCROLL),
                    "the standalone scrollbar is the only scrollbar in the editor");
                const auto top=[&]{return SendMessageW(body,EM_GETFIRSTVISIBLELINE,0,0);};
                const auto thumb=[&]{SCROLLINFO info{sizeof(info),SIF_ALL};GetScrollInfo(scroll,SB_CTL,&info);return info;};
                Require(thumb().nMax==0,"empty body has no scroll range");
                std::wstring text;
                for(int line=1;line<=25;++line){if(line>1)text+=L"\r\n";text+=L"Line "+std::to_wstring(line)+L" · 快捷回复滚动检查";}
                SendMessageW(title,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"快捷回复滚动检查"));
                SendMessageW(body,WM_SETTEXT,0,reinterpret_cast<LPARAM>(text.c_str()));
                Require(thumb().nMax==24&&thumb().nPage>1&&top()==0,"long text updates the scroll range");
                SendMessageW(body,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
                Require(top()>0&&thumb().nPos==top(),"mouse wheel moves text and thumb together");
                SendMessageW(body,WM_MOUSEWHEEL,MAKEWPARAM(0,-30*WHEEL_DELTA),0);
                Require(top()==thumb().nMax-static_cast<int>(thumb().nPage)+1&&thumb().nPos==top(),
                    "mouse wheel stops with the last page visible");
                SendMessageW(body,EM_LINESCROLL,0,-top());
                RECT lane{};GetClientRect(scroll,&lane);
                const int x=lane.right/2,y=lane.bottom*2/3;
                SendMessageW(scroll,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
                SendMessageW(scroll,WM_LBUTTONUP,0,MAKELPARAM(x,y));
                Require(top()>0&&thumb().nPos==top(),"track click scrolls a page");
                SendMessageW(body,EM_LINESCROLL,0,-top());
                const int grip=GetSystemMetricsForDpi(SM_CYVSCROLL,dpi)+1;
                SendMessageW(scroll,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,grip));
                SendMessageW(scroll,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,y));
                Require(top()>0&&thumb().nPos==top(),"thumb drag updates text before release");
                SendMessageW(scroll,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,grip));
                SendMessageW(scroll,WM_LBUTTONUP,0,MAKELPARAM(x,grip));
                Require(top()==0&&thumb().nPos==0,"reverse drag returns to the first line");
                SendMessageW(body,EM_SETSEL,text.size(),text.size());
                SendMessageW(body,EM_SCROLLCARET,0,0);
                Require(top()>0&&thumb().nPos==top(),"caret scrolling updates the thumb");
                SendMessageW(body,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"short"));
                Require(thumb().nMax==0&&top()==0,"shortening text clears the scroll range");
                SendMessageW(body,WM_SETTEXT,0,reinterpret_cast<LPARAM>(text.c_str()));
                Shot(dialog,root/(L"reply-editor-"+std::to_wstring(appearance)+L".png"));
                Command(dialog,IDOK);Wait([&]{return !IsWindow(dialog);},"phrase saved");
                Ready(window,27008);Command(window,27008);
                auto panel=Await(host->pid,L"ZBox.QuickReplies",true);
                auto preview=Control(panel,105);
                Require(preview&&SendMessageW(preview,WM_GETTEXTLENGTH,0,0)==static_cast<LRESULT>(text.size()),"saved phrase is visible in the quick preview");
                checkPadding(preview);
                Shot(panel,root/(L"reply-preview-"+std::to_wstring(appearance)+L".png"));
                RECT panelBounds{};GetWindowRect(panel,&panelBounds);
                SetWindowPos(panel,nullptr,0,0,panelBounds.right-panelBounds.left,panelBounds.bottom-panelBounds.top-scale(70),
                    SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
                checkPadding(preview);
                PostMessageW(panel,WM_CLOSE,0,0);
                Wait([&]{return !IsWindowVisible(panel);},"quick panel closes");
            }
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"reply fixture host exits");
            std::cout<<"PASS reply editor and preview padding, wheel, track clicks, thumb dragging, and caret scrolling in light and dark\n";return 0;
        }
        if(usageActionsFixture){
            usage::HistoryIndex history(data/L"usage-history.dat");
            const auto record=[&](const std::string& id){
                const auto rows=history.Load(INT64_MIN);
                auto found=rows.find(id);
                return found==rows.end()?usage::StoredRecord{}:found->second;
            };
            Command(window,15);
            Require(record("official.switch").opens.empty()&&Children(host->pid).empty(),
                "opening App switch settings does not count or start it");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"settings host exits");

            const auto targetPath=root/L"usage-owned-target.exe";
            fs::copy_file(ExeDirectory()/L"zbox-switch-owned-fixture.exe",targetPath);
            appswitch::SaveTargets(data,{}, {appswitch::ResolveSelection(targetPath.wstring())});
            host=Start(local,true,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            Ready(window,200);
            Command(window,400);
            Wait([&]{return GetForegroundWindow()==window;},"validation host is foreground");
            STARTUPINFOW startup{sizeof(startup)};
            startup.dwFlags=STARTF_USESHOWWINDOW;
            startup.wShowWindow=SW_SHOWNOACTIVATE;
            PROCESS_INFORMATION process{};
            Check(CreateProcessW(targetPath.c_str(),nullptr,nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process),"owned usage target");
            Child target{Handle(process.hProcess),process.dwProcessId};
            Handle targetThread(process.hThread);
            auto targetWindow=Await(target.pid,L"zBox.SwitchOwnedFixture");
            Command(window,400);
            Wait([&]{return GetForegroundWindow()==window;},"host keeps foreground before switching");
            Require(SendMessageW(window,WM_APP+30,4,0)==1,"dispatch the configured switch shortcut action");
            Wait([&]{return GetForegroundWindow()==targetWindow&&record("official.switch").opens.size()==1;},
                "successful switch reaches today's usage store");
            Require(record("official.switch").intervals.empty(),"switch adds no visible-window time");

            std::atomic<unsigned> layouts{},layoutWindows{};
            InstalledNativeSupervisor runtime(data,WindowsHost);
            runtime.Start("official.layout",{{"dataRoot",Utf8(data.wstring())}},5000,[&](const auto& message){
                if(message.action=="usage.performed")++layouts;
                if(message.action=="usage.opened")++layoutWindows;
            });
            const std::map<std::string,std::string> layoutTarget{
                {"window",std::to_string(reinterpret_cast<UINT_PTR>(targetWindow))},{"pid",std::to_string(target.pid)}};
            auto layoutRequest=layoutTarget;
            layoutRequest["action"]="center";
            Require(runtime.Call("official.layout","layout",layoutRequest).result.ok,"arrange the owned window");
            layoutRequest["action"]="next";
            layoutRequest["window"]="0";
            layoutRequest["pid"]="0";
            Require(!runtime.Call("official.layout","layout",layoutRequest).result.ok&&layouts==1&&layoutWindows==0,
                "successful arrangement counts once, failure adds neither use nor open");
            runtime.BeginPrepareClose("official.layout");
            Require(runtime.WaitPrepareClose("official.layout")==ClosePreparation::Allowed,"layout allows stop");
            runtime.Stop("official.layout");
            PostMessageW(targetWindow,WM_CLOSE,0,0);
            Require(WaitForSingleObject(target.process.get(),5000)==WAIT_OBJECT_0,"owned target exits");

            Ready(window,200);
            Command(window,21);
            HWND reply{};
            for(unsigned i=1;i<=2;++i){
                Command(window,27008);
                auto opened=Await(host->pid,L"ZBox.QuickReplies",true);
                Require(i==1||opened==reply,"quick reply panel uses the same native window");
                reply=opened;
                Wait([&]{return record("official.reply").opens.size()==i;},"each actual open is persisted");
                PostMessageW(reply,WM_CLOSE,0,0);
                Wait([&]{return !IsWindowVisible(reply);},"quick reply panel closes");
                Ready(window,27008);
            }
            Command(window,206);Ready(window,807);
            Shot(window,root/L"usage-actions.png");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"usage fixture host exits");
            std::cout<<"PASS switch, layout, reusable reply panel and statistics page\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--autostart-recovery"){
            constexpr auto path=L"Software\\zBox\\Validation\\Startup";
            const auto command=AutostartCommand((ExeDirectory()/L"ZBox.exe").wstring());
            Require(ReadAutostart(HKEY_CURRENT_USER,path,command)==AutostartState::Off,"isolated startup entry must be empty");
            struct Cleanup{~Cleanup(){RegDeleteKeyValueW(HKEY_CURRENT_USER,L"Software\\zBox\\Validation\\Startup",L"zBox");}} cleanup;
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"initial validation host exits");
            WriteAutostart(HKEY_CURRENT_USER,path,AutostartCommand(L"D:\\Old Build\\zBox.exe"),true);
            host=Start(local,false,false,false,true);
            Wait([&]{
                window=Find({host->pid},HostWindowClass,false);
                DWORD_PTR reply{};
                return window&&SendMessageTimeoutW(window,WM_NULL,0,0,SMTO_ABORTIFHUNG,250,&reply);
            },"background host reaches its message loop");
            Require(!IsWindowVisible(window),"background launch keeps the main window hidden");
            PostMessageW(window,WM_APP+12,0,0);
            Wait([&]{return IsWindowVisible(window);},"wake shows the same host");
            Ready(window,200);
            Command(window,203);Ready(window,302);
            const auto click=[&]{SendMessageW(Control(window,302),BM_CLICK,0,0);};
            click();
            Require(ReadAutostart(HKEY_CURRENT_USER,path,command)==AutostartState::On,"switch replaces old path with the current background command");
            click();
            Require(ReadAutostart(HKEY_CURRENT_USER,path,command)==AutostartState::Off,"switch removes the current command");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"background validation host exits");
            std::cout<<"PASS stale startup path recovery, switch toggling and hidden background startup\n";return 0;
        }
        if(singleInstanceFixture){
            PostMessageW(window,WM_CLOSE,0,0);
            Wait([&]{return !IsWindowVisible(window);},"host hides to the tray");
            repeatLaunch();
            Wait([&]{return IsWindowVisible(window);},"duplicate launch shows the original host");
            Ready(window,200);
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"original host exits");
            host=Start(local,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            Ready(window,200);
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"host can restart after exiting");
            std::cout<<"PASS duplicate launch during first use, tray wake and restart\n";
            return 0;
        }
        Require(Control(window,10)&&Control(window,11)&&Control(window,12),"enabled light apps appear on initial home");
        for(const auto& bundle:WindowsBundles()){auto state=PluginInstaller::Read(data,bundle.id);Require(state&&state->installed&&state->enabled,"all explicitly selected market apps start enabled");}
        Require(Children(host->pid).empty(),"initialization launches no light app");
        Shot(window,root/L"home.png");
        if(argc==3&&std::wstring_view(argv[2])==L"--default-shortcuts"){
            const struct {const char* id;WORD key;} expected[]{
                {"official.daily-reminder",0x044c},{"official.calendar",0x045a},
                {"official.wechat-editor",0x0457},{"official.screenshot",0x0641},
                {"official.image-workbench",0x0450},{"official.recording",0x0456},
                {"official.translator",0x0454},{"official.capture-pin",0x0453},
                {"official.colorpicker",0x0443},{"official.clipboard",0x0458},
                {"official.diff",0x0444},{"official.json",0x044a},{"official.reply",0x044b}
            };
            auto prefs=ReadHostPreferences(data);
            for(const auto& [id,key]:expected)Require(prefs.windowsShortcuts.at(id)==key,id);
            for(const auto* id:{"official.pin","official.input-source","official.recorder","official.switch","official.layout"})
                Require(!prefs.windowsShortcuts.contains(id),"no default app-wide shortcut for unconfigured or action-based light apps");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"initial shortcut host exits");
            prefs.windowsShortcuts["official.screenshot"]=0x0653;
            prefs.windowsShortcuts["official.daily-reminder"]=0;
            prefs.windowsShortcuts.erase("official.calendar");
            prefs.windowsShortcuts.erase("official.wechat-editor");
            prefs.windowsShortcuts["official.pin"]=0x0457;
            SaveHostPreferences(data,prefs);
            host=Start(local,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            const auto keys=ReadHostPreferences(data).windowsShortcuts;
            Require(keys.at("official.screenshot")==0x0653&&keys.at("official.daily-reminder")==0&&
                keys.at("official.calendar")==0x045a&&keys.at("official.wechat-editor")==0&&keys.at("official.pin")==0x0457,
                "startup adds missing defaults while retaining saved and conflicting shortcuts");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"shortcut upgrade host exits");
            std::cout<<"PASS home default shortcuts and preservation of saved shortcuts\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--sidebar-tabs"){
            const auto dpi=GetDpiForWindow(window);
            RECT frame{},client{};
            GetWindowRect(window,&frame);GetClientRect(window,&client);
            SetWindowPos(window,nullptr,0,0,frame.right-frame.left-client.right+Scale(window,890),
                         frame.bottom-frame.top-client.bottom+Scale(window,580),SWP_NOMOVE|SWP_NOZORDER);
            const auto checkLabel=[&](HWND control,TextStyle style,int inset){
                RECT bounds{};wchar_t text[256]{};
                Require(GetClientRect(control,&bounds)&&SendMessageW(control,WM_GETTEXT,ARRAYSIZE(text),reinterpret_cast<LPARAM>(text))>0,"localized label present");
                auto dc=GetDC(window);auto face=Font(style,dpi);auto old=SelectObject(dc,face);
                SIZE size{};
                const auto measured=GetTextExtentPoint32W(dc,text,lstrlenW(text),&size);
                SelectObject(dc,old);DeleteObject(face);ReleaseDC(window,dc);
                Require(measured&&size.cx<=bounds.right-Scale(window,inset),Utf8(text).c_str());
                return size.cx;
            };
            static_assert(type::headline.size>type::detail.size&&type::detail.size>type::caption.size);
            for(int theme:{1,2})for(int language:{1,2}){
                Command(window,203);Choose(window,501,theme);Choose(window,502,language);
                checkLabel(Control(window,204),type::control,26);
                for(int id=250;id<=253;++id){
                    Command(window,id);
                    checkLabel(Control(window,id),type::rowTitle,49);
                }
                int homeTextWidth=0;
                for(int page:{200,201,206,202}){
                    Command(window,page);Ready(window,page);
                    if(page==200){
                        RECT tile{};
                        Require(GetClientRect(Control(window,23),&tile),"first Home tile at minimum width");
                        // The narrow English card reserves 154 DIP for text. Chinese reserves 140.
                        homeTextWidth=std::min<int>(tile.right-Scale(window,46),Scale(window,language==2?154:140));
                    }
                    if(page==201)for(const auto& app:Catalog){
                        const auto width=checkLabel(Control(window,CatalogControl(app.id)),type::headline,68);
                        Require(width<=homeTextWidth,app.id);
                    }
                    RECT previous{};int columns=0;
                    for(int id:{200,201,206,202}){
                        RECT current{};GetWindowRect(Control(window,id),&current);
                        if(columns++)Require(current.top==previous.top&&current.left>previous.right,"navigation tabs share a row without overlap");
                        previous=current;
                    }
                    RECT about{};GetWindowRect(Control(window,207),&about);
                    Require(previous.right<about.left,"navigation clears right-hand controls");
                }
            }
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"navigation fixture exits");
            std::cout<<"PASS navigation, selected settings groups and Home/Discover names at minimum width, light/dark, Chinese/English, DPI "<<dpi<<"\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--habit-foreground"){
            constexpr int habitTile=18;
            POINT previous{};GetCursorPos(&previous);
            struct RestoreCursor{POINT point;~RestoreCursor(){SetCursorPos(point.x,point.y);}} restore{previous};
            const auto openAndClose=[&]{
                Command(window,400);Ready(window,habitTile);
                Wait([&]{return GetForegroundWindow()==window;},"host is foreground before clicking");
                auto tile=Control(window,habitTile);
                RECT bounds{};GetWindowRect(tile,&bounds);
                POINT center{(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2};
                SetCursorPos(center.x,center.y);
                Require(WindowFromPoint(center)==tile,"habit tile is under the pointer");
                INPUT click[2]{};click[0].type=click[1].type=INPUT_MOUSE;
                click[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;click[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
                Require(SendInput(2,click,sizeof(INPUT))==2,"click the habit tile");
                auto habit=Await(host->pid,L"zBox.Habit.Main",true);
                Ready(window,habitTile);
                Require(GetForegroundWindow()==habit,"habit window has foreground after the host completes open");
                Require(!(GetWindowLongPtrW(habit,GWL_EXSTYLE)&WS_EX_TOPMOST),"habit window keeps normal stacking");
                PostMessageW(habit,WM_CLOSE,0,0);
                Wait([&]{return !IsWindowVisible(habit);},"habit window closes");
            };
            openAndClose();
            Wait([&]{return Children(host->pid).empty();},"on-demand habit process exits after closing");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"first-use host exits");
            SaveLightAppSettings(data,"official.daily-reminder",{{"backgroundReminders","true"},{"sound","false"}});
            host=Start(local,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            Require(!Find(Children(host->pid),L"zBox.Habit.Main"),"background startup leaves the habit window hidden");
            openAndClose();
            Sleep(GetDoubleClickTime()+1);
            openAndClose();
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"habit foreground host exits");
            std::cout<<"PASS first and repeated foreground opens after background startup\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--about-brand"){
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            for(int language:{1,2}){
                Command(window,203);Choose(window,502,language);Command(window,207);Ready(window,204);
                wchar_t title[64]{};GetWindowTextW(window,title,64);
                Require(std::wstring_view(title)==L"ZBox","host window uses the ZBox brand");
                std::vector<RECT> fields;
                HWND field=nullptr;
                while((field=FindWindowExW(window,field,L"EDIT",nullptr))){
                    wchar_t value[128]{};GetWindowTextW(field,value,128);
                    Require(GetWindowLongPtrW(field,GWL_STYLE)&ES_READONLY,"selectable contact text");
                    RECT rect{};GetWindowRect(field,&rect);
                    auto dc=GetDC(field);auto previous=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(field,WM_GETFONT,0,0)));
                    SIZE size{};GetTextExtentPoint32W(dc,value,lstrlenW(value),&size);
                    SelectObject(dc,previous);ReleaseDC(field,dc);
                    Require(size.cx>0&&size.cx<=rect.right-rect.left,"contact text fits");
                    fields.push_back(rect);
                }
                Require(fields.size()==3,"three About contacts");
                std::sort(fields.begin(),fields.end(),[](const RECT& a,const RECT& b){return a.left<b.left;});
                for(size_t i=1;i<fields.size();++i)
                    Require(fields[i].left-fields[i-1].right==Scale(window,12),"compact contact spacing");
                Shot(window,root/(language==1?L"about-zh.png":L"about-en.png"));
            }
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"About fixture exits");
            std::cout<<"PASS About branding and compact contacts in both languages\n";return 0;
        }
        if(updateFixture){
            auto requireBorderless=[](HWND popup){
                RECT frame{},client{};GetWindowRect(popup,&frame);GetClientRect(popup,&client);
                Require(frame.right-frame.left==client.right&&frame.bottom-frame.top==client.bottom,"update dialog has no nonclient border");
            };
            RECT button{};GetWindowRect(Control(window,404),&button);
            Require(button.right-button.left==Scale(window,32)&&button.bottom-button.top==Scale(window,32),"compact square update button");
            RECT about{},wechat{},gitee{},github{};
            Require(GetWindowRect(Control(window,207),&about)&&button.right<=about.left&&button.top==about.top,
                    "the update action precedes About on the top navigation row");
            Command(window,207);Ready(window,204);
            Require(GetWindowRect(Control(window,209),&wechat)&&GetWindowRect(Control(window,218),&gitee)&&
                    GetWindowRect(Control(window,219),&github),"About page contains repository and WeChat links");
            Require(wechat.right<gitee.left&&gitee.right<github.left&&gitee.top==github.top&&
                    gitee.bottom==github.bottom&&gitee.top>button.bottom,
                    "the About footer links do not overlap");
            std::cout<<"ABOUT_FOOTER_DPI "<<GetDpiForWindow(window)<<'\n';
            Command(window,403);
            auto offer=Await(host->pid,ui::RecoveryWindowClass);requireBorderless(offer);
            Shot(offer,root/L"update-offer.png");
            PostMessageW(GetDlgItem(offer,IDCANCEL),WM_KEYDOWN,VK_TAB,0);
            auto updateNow=GetDlgItem(offer,IDOK);
            Wait([&]{GUITHREADINFO info{sizeof(info)};return GetGUIThreadInfo(GetWindowThreadProcessId(offer,nullptr),&info)&&info.hwndFocus==updateNow;},"Tab focuses update action");
            Shot(offer,root/L"update-offer-focused.png");
            PostMessageW(updateNow,BM_CLICK,0,0);
            auto dialog=Await(host->pid,L"#32770");
            requireBorderless(dialog);
            auto waitPercent=[&](unsigned value){
                Wait([&]{return SendDlgItemMessageW(dialog,IDC_UPDATE_BAR,PBM_GETPOS,0,0)==static_cast<LRESULT>(value);},"download progress");
            };
            waitPercent(25);
            Require(IsWindowEnabled(window)&&GetWindow(dialog,GW_OWNER)==window,"modeless host-owned progress");
            PostMessageW(dialog,WM_COMMAND,IDC_CANCEL_DOWNLOAD,0);
            auto notice=Await(host->pid,ui::RecoveryWindowClass);requireBorderless(notice);Command(notice,IDCANCEL);
            Ready(window,404);Command(window,404);dialog=Await(host->pid,L"#32770");waitPercent(25);
            Shot(dialog,root/L"update-progress.png");
            Command(dialog,IDOK);
            Require(!IsWindow(dialog),"background button dismisses progress");
            std::ofstream(data/L"continue-25")<<"continue";
            Command(window,208);Ready(window,404);
            Command(window,404);dialog=Await(host->pid,L"#32770");waitPercent(75);
            Choose(window,502,2);Choose(window,501,2);
            wchar_t caption[96]{};
            GetWindowTextW(dialog,caption,ARRAYSIZE(caption));
            Require(std::wstring_view(caption)==L"Software update","open progress follows the host language");
            Shot(window,root/L"footer-en-dark.png");
            Shot(dialog,root/L"update-progress-en-dark.png");
            PostMessageW(GetDlgItem(dialog,IDOK),WM_KEYDOWN,VK_ESCAPE,0);
            Wait([&]{return !IsWindow(dialog);},"Escape backgrounds the update");
            std::ofstream(data/L"continue-75")<<"continue";
            Wait([&]{return fs::exists(data/L"applying.txt");},"hidden download reached installation");
            Require(!Find({host->pid},L"#32770"),"handoff keeps progress hidden");
            Ready(window,404);Command(window,404);dialog=Await(host->pid,L"#32770");
            Require(!IsWindowVisible(GetDlgItem(dialog,IDC_CANCEL_DOWNLOAD)),"install phase has no download cancel action");
            Command(dialog,IDOK);
            PostMessageW(window,WM_CLOSE,0,0);
            Wait([&]{return !IsWindowVisible(window);},"main window hidden to tray");
            std::ofstream(data/L"finish-update")<<"continue";
            Require(WaitForSingleObject(host->process.get(),15000)==WAIT_OBJECT_0,"background update completed host handoff");
            std::string mode;std::ifstream(data/L"update-handoff.txt")>>mode;
            Require(mode=="background","installer received background mode");
            std::cout<<"PASS compact update button, cancellation, progress, background, reopen and installer handoff\n";
            return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--home-grid"){
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"first-run host exits");
            auto prefs=ReadHostPreferences(data);
            prefs.order={"official.screenshot","official.pin","official.capture-pin","official.json","official.colorpicker"};
            for(const auto& app:WindowsBundles())
                if(app.id!="official.sql"&&std::find(prefs.order.begin(),prefs.order.end(),app.id)==prefs.order.end())
                    prefs.order.push_back(app.id);
            prefs.language="en";
            SaveHostPreferences(data,prefs);
            // Keep the grid fixture independent of the input method background process.
            SaveLightAppSettings(data,"official.input-source",{{"automaticSwitching","false"}});
            host=Start(local,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            Ready(window,200);
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            const auto dpi=GetDpiForWindow(window);
            const auto scale=[&](int n){return MulDiv(n,dpi,96);};
            const auto resize=[&](int width,int height){
                RECT frame{},client{};
                GetWindowRect(window,&frame);GetClientRect(window,&client);
                // Exercise small work areas without changing the display settings.
                Require(SetWindowPos(window,nullptr,0,0,scale(width)+frame.right-frame.left-client.right,
                    scale(height)+frame.bottom-frame.top-client.bottom,SWP_NOMOVE|SWP_NOZORDER|SWP_NOSENDCHANGING),
                    "resize home fixture");
                Ready(window,200);
                GetClientRect(window,&client);
                Require(client.right==scale(width)&&client.bottom==scale(height),"requested home client size");
            };
            const auto tileBounds=[&](HWND tile){
                RECT card{},client{};
                Require(tile&&IsWindowVisible(tile)&&GetWindowRect(tile,&card),"tile on upgraded home");
                MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&card),2);
                GetClientRect(window,&client);
                Require(card.left>=scale(32)-1&&card.top>=scale(150)-1&&card.right<=client.right-scale(32)+1&&
                        card.bottom<=client.bottom-scale(59)+1,"complete tile fits between header and footer");
                Require(card.bottom-card.top==scale(68),"fixed home card height");
                POINT center{(card.left+card.right)/2,(card.top+card.bottom)/2};
                Require(ChildWindowFromPointEx(window,center,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED)==tile,"tile is clickable at its center");
                return card;
            };
            constexpr std::array firstRow{10,11,12,13};
            const auto checkSpacing=[&]{
                RECT client{};GetClientRect(window,&client);
                auto first=tileBounds(Control(window,firstRow.front())),previous=first;
                Require(first.left==scale(32)&&first.top==scale(150),"grid begins directly below the title bar");
                for(size_t column=1;column<firstRow.size();++column){
                    const auto card=tileBounds(Control(window,firstRow[column]));
                    Require(card.top==first.top&&std::abs(card.left-previous.right-scale(8))<=1,"four cards with equal column gaps");
                    Require(std::abs((card.right-card.left)-(first.right-first.left))<=1,"equal widths within rounding");
                    previous=card;
                }
                Require(std::abs(client.right-previous.right-scale(32))<=1,"fourth column meets the right inset");
                const auto second=tileBounds(Control(window,28));
                Require(second.left==first.left&&second.right==first.right&&std::abs(second.top-first.top-scale(78))<=1,
                        "fifth card starts a new row with fixed spacing");
                std::cout<<"HOME_GRID dpi="<<dpi<<" client="<<client.right<<'x'<<client.bottom
                         <<" cardHeight="<<first.bottom-first.top<<" pitch="<<second.top-first.top<<'\n';
            };
            const auto byTitle=[&](const wchar_t* title){return FindWindowExW(window,nullptr,L"Button",title);};
            const auto edit=FindWindowExW(window,nullptr,L"Edit",nullptr);
            Require(edit&&SendMessageW(edit,WM_GETTEXTLENGTH,0,0)==0,"home starts with an empty search");
            for(int width:{1040,890,1201}){
                resize(width,700);
                checkSpacing();
                Require(!IsWindowVisible(PageScrollBar(window)),"six rows fit the normal height");
                const auto last=tileBounds(byTitle(L"SQL Assistant"));
                const auto above=tileBounds(Control(window,firstRow[prefs.order.size()%firstRow.size()]));
                Require(last.left==above.left&&last.right==above.right&&
                        std::abs(last.top-above.top-scale(78*static_cast<int>(prefs.order.size()/firstRow.size())))<=1,
                        "appended SQL card follows the saved order on a left-aligned last row");
                Shot(window,root/(L"home-grid-"+std::to_wstring(width)+L".png"));
            }
            resize(1040,480);
            checkSpacing();
            const auto bar=PageScrollBar(window);
            Require(IsWindowVisible(bar)&&!IsWindowVisible(byTitle(L"SQL Assistant")),"short home viewport has overflow");
            SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),0);
            Require(GetScrollPos(bar,SB_CTL)>0,"wheel scrolls home rows");
            SendMessageW(window,WM_VSCROLL,SB_BOTTOM,reinterpret_cast<LPARAM>(bar));
            tileBounds(byTitle(L"SQL Assistant"));
            Shot(window,root/L"home-grid-bottom.png");
            for(const auto& [term,caption]:std::initializer_list<std::pair<const wchar_t*,const wchar_t*>>{
                {L"hotnews",L"Trending News"},{L"IPv6",L"Network Assistant"},
                {L"tishiciku",L"Prompt Library"},{L"日期时间转换",L"Unix Timestamp"},{L"SQL",L"SQL Assistant"}}){
                SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(term));
                Wait([&]{return !IsWindowVisible(bar)&&IsWindowVisible(byTitle(caption));},"home search by alias");
                Ready(window,200);
                const auto result=tileBounds(byTitle(caption));
                Require(result.left==scale(32)&&result.top==scale(186),"search starts in the first column below Installed");
            }
            SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""));
            Wait([&]{return IsWindowVisible(Control(window,10));},"clearing search restores other tiles");
            Ready(window,200);
            Require(IsWindowVisible(bar)&&GetScrollPos(bar,SB_CTL)==0,"cleared search restores unfiltered first row");
            checkSpacing();
            RECT track{};GetClientRect(bar,&track);
            const auto scrollMouse=[&](UINT message,int y){
                SendMessageW(bar,message,message==WM_LBUTTONUP?0:MK_LBUTTON,MAKELPARAM(track.right/2,y));
            };
            scrollMouse(WM_LBUTTONDOWN,track.bottom*3/4);
            scrollMouse(WM_LBUTTONUP,track.bottom*3/4);
            tileBounds(byTitle(L"SQL Assistant"));
            scrollMouse(WM_LBUTTONDOWN,track.bottom*3/4);
            scrollMouse(WM_MOUSEMOVE,0);
            Require(GetScrollPos(bar,SB_CTL)==0,"thumb returns to the first row");
            scrollMouse(WM_MOUSEMOVE,track.bottom-1);
            scrollMouse(WM_LBUTTONUP,track.bottom-1);
            tileBounds(byTitle(L"SQL Assistant"));
            SendMessageW(byTitle(L"SQL Assistant"),WM_KEYDOWN,VK_HOME,0);
            Require(GetScrollPos(bar,SB_CTL)==0,"keyboard can return to first row");
            const auto pin=Control(window,11);
            const auto slot=tileBounds(pin);
            SendMessageW(pin,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(20,20));
            SendMessageW(pin,WM_KEYDOWN,VK_ESCAPE,0);
            SendMessageW(pin,WM_KEYDOWN,VK_NEXT,0);
            GUITHREADINFO focus{sizeof(focus)};
            Require(GetGUIThreadInfo(GetWindowThreadProcessId(window,nullptr),&focus)&&focus.hwndFocus!=pin,"page down moves keyboard focus");
            const auto focused=tileBounds(focus.hwndFocus);
            Require(EqualRect(&slot,&focused),"focus follows its column on the next page");
            SendMessageW(focus.hwndFocus,WM_KEYDOWN,VK_PRIOR,0);
            Require(GetScrollPos(bar,SB_CTL)==0,"page up restores the first row");
            resize(1040,700);
            Require(!IsWindowVisible(bar),"enlarging home removes overflow");
            checkSpacing();
            tileBounds(byTitle(L"SQL Assistant"));
            Require(ReadHostPreferences(data).order==prefs.order,"layout preserves saved order");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"home grid fixture exits");
            std::cout<<"PASS four columns, fixed spacing, wheel, thumb, track, focus, search and appended SQL card\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--recording-selection"){
            Fixture fixture;
            Command(window,26);
            Await(host->pid,L"zBox.Recording.Selection",true);
            POINT point{180,200};
            auto overlay=WindowFromPoint(point);
            wchar_t name[64]{};
            GetClassNameW(overlay,name,ARRAYSIZE(name));
            DWORD owner{};GetWindowThreadProcessId(overlay,&owner);
            auto children=Children(host->pid);
            Require(std::wstring_view(name)==L"zBox.Recording.Selection"&&
                    std::find(children.begin(),children.end(),owner)!=children.end(),"fixture host owns selection overlay");
            ScreenToClient(overlay,&point);
            auto position=MAKELPARAM(point.x,point.y);
            SendMessageW(overlay,WM_LBUTTONDOWN,MK_LBUTTON,position);
            SendMessageW(overlay,WM_LBUTTONUP,0,position);
            auto panel=Await(host->pid,L"zBox.Recording.Panel",true);
            for(auto target:{overlay,panel})
                Require((GetWindowLongPtrW(target,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_APPWINDOW))==WS_EX_TOOLWINDOW,
                    "recording selection and controls have no taskbar buttons");
            Require(IsWindowVisible(GetDlgItem(panel,1)),"single click offers Start");
            RECT frame{},toolbar{},screen{};
            GetWindowRect(fixture.window,&frame);GetWindowRect(panel,&toolbar);GetWindowRect(overlay,&screen);
            int gap=Scale(overlay,8);
            if(frame.bottom+gap+toolbar.bottom-toolbar.top+Scale(overlay,12)<=screen.bottom)
                Require(toolbar.top==frame.bottom+gap,"toolbar is anchored to the clicked window");
            PostMessageW(overlay,WM_KEYDOWN,VK_ESCAPE,0);
            Wait([&]{return !IsWindow(overlay);},"Escape dismisses selection");
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"recording fixture exits");
            std::cout<<"PASS single click selects fixture window and Escape cancels\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--home-drag"){
            CheckHomeDrag(window,data,root);
            Require(Children(host->pid).empty(),"drag never launches a light app");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"drag fixture exits");
            std::cout<<"PASS live home reorder, Escape, outside release and saved drop\n";return 0;
        }
        if(windowChromeFixture){
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            const auto dpi=GetDpiForWindow(window);
            auto scale=[&](int value){return MulDiv(value,dpi,96);};
            auto hit=[&](POINT point){
                ClientToScreen(window,&point);
                return SendMessageW(window,WM_NCHITTEST,0,MAKELPARAM(point.x,point.y));
            };
            auto click=[&](int id){
                auto button=Control(window,id);Require(button&&IsWindowEnabled(button),"header button enabled");
                SendMessageW(button,BM_CLICK,0,0);
            };
            auto maximizeLabel=[&]{
                wchar_t text[32]{};
                SendDlgItemMessageW(window,220,WM_GETTEXT,ARRAYSIZE(text),reinterpret_cast<LPARAM>(text));
                return std::wstring(text);
            };
            RECT frame{},client{},settings{},minimize{},maximize{},close{};
            GetWindowRect(window,&frame);GetClientRect(window,&client);
            MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTOPRIMARY),&monitor);
            const auto work=monitor.rcWork;
            Require(std::abs(frame.left+frame.right-work.left-work.right)<=1&&
                    std::abs(frame.top+frame.bottom-work.top-work.bottom)<=1,"first launch centered in work area");
            POINT origin{};ClientToScreen(window,&origin);
            Require(origin.y==frame.top,"client header begins at the top of the window");
            Require(client.right>=scale(1040)&&client.bottom>=scale(700),"minimum client size is preserved");
            GetWindowRect(Control(window,208),&settings);
            GetWindowRect(Control(window,216),&minimize);
            GetWindowRect(Control(window,220),&maximize);
            GetWindowRect(Control(window,217),&close);
            Require(settings.right<minimize.left&&minimize.right<maximize.left&&maximize.right<close.left&&
                    settings.top==minimize.top&&minimize.top==maximize.top&&maximize.top==close.top,"window controls follow settings on one row");
            Require(hit({client.right/2,scale(20)})==HTCAPTION,"empty header is draggable");
            Require(hit({client.right/2,scale(2)})==HTTOP&&hit({-1,client.bottom/2})==HTLEFT&&hit({client.right/2,client.bottom})==HTBOTTOM,"resize edges are available");
            Require(hit({close.left-origin.x+scale(16),close.top-origin.y+scale(16)})==HTCLIENT,"close button is outside the drag area");
            Require(hit({maximize.left-origin.x+scale(16),maximize.top-origin.y+scale(16)})==HTCLIENT,"maximize button is outside the drag area");
            const auto maximizeText=maximizeLabel();
            click(220);Wait([&]{return IsZoomed(window);},"header button maximizes the window");
            const auto restoreText=maximizeLabel();
            Require(!maximizeText.empty()&&!restoreText.empty()&&maximizeText!=restoreText,"maximize button changes to restore");
            RECT zoomedClient{};GetClientRect(window,&zoomedClient);
            Require(hit({scale(100),scale(2)})==HTCAPTION,"maximized header is not a resize edge");
            click(220);Wait([&]{return !IsZoomed(window);},"header button restores the window");
            RECT normal{};GetWindowRect(window,&normal);
            Require(EqualRect(&frame,&normal)&&maximizeLabel()==maximizeText,"restore returns to the original bounds and button label");
            click(216);Wait([&]{return IsIconic(window);},"header button minimizes to taskbar");
            SendMessageW(window,WM_APP+10,1,WM_LBUTTONUP);
            Wait([&]{return IsWindowVisible(window)&&!IsIconic(window);},"tray single click restores the minimized host");
            auto requireHidden=[&]{
                Wait([&]{return !IsWindowVisible(window);},"close hides main window");
                Require(IsWindow(window)&&!IsIconic(window)&&WaitForSingleObject(host->process.get(),0)==WAIT_TIMEOUT,"hidden host stays running");
            };
            click(217);requireHidden();
            SendMessageW(window,WM_APP+10,1,WM_LBUTTONUP);
            Wait([&]{return IsWindowVisible(window);},"tray single click shows the hidden host");
            // Maximizing can change the window state without changing the client size.
            SetWindowPos(window,nullptr,work.left,work.top,zoomedClient.right+frame.right-frame.left-client.right,
                         zoomedClient.bottom+frame.bottom-frame.top-client.bottom,SWP_NOZORDER);
            SendMessageW(window,WM_SYSCOMMAND,SC_MAXIMIZE,0);
            Require(maximizeLabel()==restoreText,"system maximize updates the button even for a work-area-sized client");
            SendMessageW(window,WM_APP+10,1,WM_LBUTTONUP);
            Require(IsWindowVisible(window)&&IsZoomed(window),"tray single click preserves the maximized host");
            SendMessageW(window,WM_SYSCOMMAND,SC_RESTORE,0);
            click(208);Ready(window,301);
            Require(!Control(window,300),"obsolete background toggle is absent");
            click(301);
            auto legacy=ReadHostPreferences(data);Require(!legacy.menuBar,"tray preference is saved");
            legacy.background=false;SaveHostPreferences(data,legacy);
            const auto width=std::min(frame.right-frame.left+scale(30),work.right-work.left);
            const auto height=std::min(frame.bottom-frame.top+scale(20),work.bottom-work.top);
            SetWindowPos(window,nullptr,work.left,work.top,width,height,SWP_NOZORDER);
            GetWindowRect(window,&frame);
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"tray quit exits host");
            int launch=1;
            auto restart=[&]{
                fs::rename(busyTracePath,local/(L"busy-trace-"+std::to_wstring(launch++)+L".csv"));
                host=Start(local,true);window=Await(host->pid,HostWindowClass);Ready(window,200);waitForStartupSync();
            };
            restart();
            RECT restored{};GetWindowRect(window,&restored);
            Require(EqualRect(&frame,&restored),"relaunch restores the moved and resized window");
            click(217);requireHidden();
            Ready(window,200);
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"tray quit exits hidden host with legacy settings");
            restart();
            SendMessageW(window,WM_SYSCOMMAND,SC_MAXIMIZE,0);
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"quit while maximized");
            restart();
            Require(IsZoomed(window),"relaunch restores maximized state");
            SendMessageW(window,WM_SYSCOMMAND,SC_RESTORE,0);GetWindowRect(window,&restored);
            Require(EqualRect(&frame,&restored),"unmaximize returns to saved normal bounds");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"host exits after placement check");
            std::cout<<"PASS custom header, minimize, hide, tray wake and explicit quit with legacy settings\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--settings-regression"){
            auto label=[&](int id){wchar_t text[256]{};GetWindowTextW(Control(window,id),text,256);return std::wstring(text);};
            auto searchFor=[&](const wchar_t* text){auto edit=FindWindowExW(window,nullptr,L"EDIT",nullptr);Require(edit,"settings search exists");SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(text));Sleep(350);DWORD_PTR result{};Require(SendMessageTimeoutW(window,WM_NULL,0,0,SMTO_ABORTIFHUNG,5000,&result),"search completes without Enter");};
            auto layout=[&]{auto pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);Require(pane,"settings pane exists");RECT viewport{};GetClientRect(pane,&viewport);struct Bounds{HWND pane;RECT viewport;bool valid=true;} bounds{pane,viewport};EnumChildWindows(pane,[](HWND child,LPARAM value)->BOOL{auto& b=*reinterpret_cast<Bounds*>(value);if(IsWindowVisible(child)){RECT r{};GetWindowRect(child,&r);MapWindowPoints(nullptr,b.pane,reinterpret_cast<POINT*>(&r),2);if(r.left<0||r.right>b.viewport.right)b.valid=false;}return TRUE;},reinterpret_cast<LPARAM>(&bounds));Require(bounds.valid,"settings controls fit narrow viewport");};
            Command(window,402);Choose(window,502,1);Choose(window,501,1);Command(window,250);layout();
            Require(label(250)==L"启动与后台"&&label(251)==L"通用快捷键"&&label(252)==L"系统权限"&&label(253)==L"外观与语言"&&!Control(window,254),"general settings group names and order");
            Require(Control(window,30620)&&Control(window,30621),"microphone and camera permission links");
            Shot(window,root/L"general-zh.png");
            Command(window,253);
            auto generalPane=GetParent(Control(window,502));
            SCROLLINFO generalScroll{sizeof(generalScroll),SIF_ALL};
            Require(GetScrollInfo(PageScrollBar(generalPane),SB_CTL,&generalScroll)&&generalScroll.nPos==generalScroll.nMax-static_cast<int>(generalScroll.nPage)+1,"last settings group uses the natural scroll limit");
            RECT lastControl{},viewport{};GetWindowRect(Control(window,343),&lastControl);GetWindowRect(generalPane,&viewport);
            Require(lastControl.top>=viewport.top&&lastControl.bottom<=viewport.bottom&&viewport.bottom-lastControl.bottom<MulDiv(80,GetDpiForWindow(window),96),"no blank page after the last setting");
            Command(window,250);
            auto beforePrefs=ReadHostPreferences(data);Command(window,301);Require(ReadHostPreferences(data).menuBar!=beforePrefs.menuBar,"tray toggle saved");Command(window,301);Command(window,343);Require(ReadHostPreferences(data).showHomeShortcuts!=beforePrefs.showHomeShortcuts,"home shortcut switch saved");Command(window,343);
            Command(window,251);auto editor=Control(window,600);auto pane=GetParent(editor);SCROLLINFO position{sizeof(position),SIF_POS};GetScrollInfo(PageScrollBar(pane),SB_CTL,&position);auto oldPosition=position.nPos;RECT original{},after{};GetWindowRect(window,&original);auto saved=ReadHostPreferences(data).windowsShortcuts.at("host");
            SendMessageW(editor,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));
            auto requireCenteredCaret=[&]{
                GUITHREADINFO info{sizeof(info)};RECT field{};
                Require(GetGUIThreadInfo(GetWindowThreadProcessId(editor,nullptr),&info)&&info.hwndCaret==editor&&GetClientRect(editor,&field),"recording shows the native caret");
                Require(std::abs(info.rcCaret.top+info.rcCaret.bottom-field.bottom)<=1,"recording caret is vertically centered");
            };
            requireCenteredCaret();
            SendMessageW(editor,HKM_SETHOTKEY,MAKEWORD(VK_F20,HOTKEYF_CONTROL|HOTKEYF_ALT),0);
            requireCenteredCaret();
            SendMessageW(editor,WM_KEYDOWN,VK_ESCAPE,0);Require(ReadHostPreferences(data).windowsShortcuts.at("host")==saved&&SendMessageW(editor,HKM_GETHOTKEY,0,0)==saved,"Esc cancels recording without changing shortcut");
            SendMessageW(editor,WM_SETFOCUS,0,0);SendMessageW(editor,HKM_SETHOTKEY,MAKEWORD(VK_F19,HOTKEYF_CONTROL|HOTKEYF_ALT),0);auto clear=Control(window,670);SendMessageW(clear,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));SendMessageW(clear,WM_LBUTTONUP,0,MAKELPARAM(10,10));Require(ReadHostPreferences(data).windowsShortcuts.at("host")==saved&&SendMessageW(editor,HKM_GETHOTKEY,0,0)==saved,"x cancels recording");
            auto wanted=MAKEWORD(VK_F21,HOTKEYF_CONTROL|HOTKEYF_ALT);SendMessageW(editor,WM_SETFOCUS,0,0);SendMessageW(editor,HKM_SETHOTKEY,wanted,0);SendMessageW(editor,WM_KEYUP,VK_F21,0);Require(ReadHostPreferences(data).windowsShortcuts.at("host")==wanted,"recording saves without a save button");Require(!Control(window,650)&&!Control(window,660)&&Control(window,670),"compact shortcut controls");
            GetWindowRect(window,&after);GetScrollInfo(PageScrollBar(pane),SB_CTL,&position);Require(EqualRect(&original,&after)&&position.nPos==oldPosition,"recording retains geometry and scroll");Shot(window,root/L"general-shortcut.png");Command(window,670);Require(ReadHostPreferences(data).windowsShortcuts.at("host")==0,"x clears saved shortcut");GetScrollInfo(PageScrollBar(pane),SB_CTL,&position);Require(position.nPos==oldPosition,"clearing retains scroll");SendMessageW(editor,WM_SETFOCUS,0,0);auto altKey=MAKEWORD(VK_F20,HOTKEYF_ALT);SendMessageW(editor,HKM_SETHOTKEY,altKey,0);SendMessageW(editor,WM_SYSKEYUP,VK_F20,0);Require(ReadHostPreferences(data).windowsShortcuts.at("host")==altKey,"Alt system-key recording saves");Command(window,670);
            searchFor(L"中文系统");Require(Control(window,502)&&!Control(window,501)&&!Control(window,302)&&!Control(window,251),"search filters individual rows");Shot(window,root/L"settings-search.png");searchFor(L"no-match-settings-test");Require(!Control(window,250)&&!Control(window,502)&&!PageScrollBar(FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr)),"unmatched search needs no categories or scrollbar");Shot(window,root/L"settings-empty.png");searchFor(L"");
            for(auto page:{210,211,214}){Command(window,page);layout();int enabled=page==210?310:page==211?320:330;int action=page==210?311:page==211?321:331;Command(window,enabled);Ready(window,enabled);Require(Control(window,enabled)&&!IsWindowEnabled(Control(window,action)),"disabled app retains settings and disables business action");Require(Children(host->pid).empty(),"settings does not launch business");Shot(window,root/(L"app-disabled-"+std::to_wstring(page)+L".png"));Command(window,enabled);Ready(window,enabled);Require(IsWindowEnabled(Control(window,action)),"enabling refreshes action availability");}
            struct ShortcutFixture {const char* app;int editor,clear;};
            for(const auto& fixture:{ShortcutFixture{"official.colorpicker",6015,6115},ShortcutFixture{"official.recording",6014,6114}}){
                const auto app=std::find_if(Catalog.begin(),Catalog.end(),[&](const auto& item){return std::string_view(item.id)==fixture.app;});
                Require(app!=Catalog.end(),"light app exists in catalog");
                Command(window,202);
                int card=30700+static_cast<int>(app-Catalog.begin());
                Require(Control(window,card)&&label(card)==app->name,"light app has a My settings row");
                Command(window,card);
                auto field=Control(window,fixture.editor);
                Require(field&&Control(window,fixture.clear),"light app shortcut editor and clear control exist");
                SendMessageW(field,WM_SETFOCUS,0,0);
                SendMessageW(field,HKM_SETHOTKEY,wanted,0);
                SendMessageW(field,WM_KEYUP,VK_F21,0);
                Require(ReadHostPreferences(data).windowsShortcuts.at(fixture.app)==wanted,"light app shortcut saved on key release");
                Command(window,fixture.clear);
                Require(ReadHostPreferences(data).windowsShortcuts.at(fixture.app)==0&&SendMessageW(field,HKM_GETHOTKEY,0,0)==0,
                    "light app shortcut cleared in preferences and editor");
            }
            Command(window,211);Require(label(250)==L"基础设置"&&label(251)==L"应用提醒"&&label(252)==L"外观界面"&&label(253)==L"应用快捷键"&&!Control(window,254),"light app groups follow Mac order without empty data group");Command(window,253);layout();Shot(window,root/L"pin-shortcuts.png");Command(window,252);auto scrollPane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);SendMessageW(scrollPane,WM_VSCROLL,SB_TOP,0);SCROLLINFO scroll{sizeof(scroll),SIF_POS};GetScrollInfo(scrollPane,SB_VERT,&scroll);Require(scroll.nPos==0,"scroll can return to first section");
            for(int theme=1;theme<=2;++theme){Command(window,402);Choose(window,501,theme);Choose(window,502,theme);Command(window,253);layout();Shot(window,root/(L"appearance-"+std::to_wstring(theme)+L".png"));}
            for(auto page:{210,211,214}){Command(window,page);layout();Shot(window,root/(L"app-en-"+std::to_wstring(page)+L".png"));}
            Command(window,402);Choose(window,501,1);Choose(window,502,1);auto dpi=GetDpiForWindow(window);SetWindowPos(window,nullptr,0,0,MulDiv(1060,dpi,96),MulDiv(760,dpi,96),SWP_NOMOVE|SWP_NOZORDER);Command(window,253);layout();Shot(window,root/L"settings-narrow.png");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"settings fixture exits cooperatively");
            fs::rename(busyTracePath,local/L"busy-trace-before-restart.csv");
            host=Start(local,true);window=Await(host->pid,HostWindowClass);Ready(window,200);waitForStartupSync();Require(ReadHostPreferences(data).windowsShortcuts.at("host")==0,"cleared shortcut survives restart");Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"settings restart exits");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS settings row search, groups, compact shortcut save/cancel/clear, state preservation, disabled apps, themes and layout\n";return 0;
        }
        if(trayFixture){
            Require(HasInitializedFormalRoot(local),"fresh root initializes beside the prototype directory");Require(!fs::exists(data/L"settings.ini")&&!fs::exists(data/L"legacy"),"prototype settings and directory are not copied");
            Command(window,402);Require(Control(window,501),"tray preferences opens general settings");PostMessageW(window,WM_COMMAND,403,0);
            auto offer=Await(host->pid,ui::RecoveryWindowClass);
            Shot(offer,root/L"tray-updates.png");Command(offer,IDCANCEL);Ready(window,403);Command(window,200);
            auto menuShot=[&](const wchar_t* filename){PostMessageW(window,WM_APP+10,1,WM_RBUTTONUP);auto menu=Await(host->pid,L"#32768");Sleep(200);Shot(menu,root/filename,true);PostMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);Wait([&]{return !IsWindow(menu);},"tray dismisses");};
            menuShot(L"tray-zh.png");Command(window,402);Choose(window,502,2);Choose(window,501,2);menuShot(L"tray-en-dark.png");
            OpenDetails(window,"official.input-source");ToggleFromDetails(window);
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"fresh host exits");
            auto transaction=data/L"plugins/.transactions/official.screenshot";fs::create_directories(transaction);std::ofstream(transaction/L"journal.json")<<"{broken";
            host=Start(local,true);window=Await(host->pid,HostWindowClass);waitForStartupSync();Ready(window,200);Require(!Control(window,10)&&Control(window,11)&&Control(window,12),"failed app isolated from healthy entries");
            Command(window,12);Require(Control(window,330),"disabled settings entry remains usable");Require(Children(host->pid).empty(),"settings opens no business");Shot(window,root/L"startup-recovered.png");
            std::map<std::string,std::string> failures;auto ids=PluginInstaller::InstalledIDs(data,&failures);Require(ids.size()+1==WindowsBundles().size()&&failures.contains("official.screenshot"),"tolerant inventory reports failure");bool rejected=false;try{PluginInstaller::InstalledIDs(data);}catch(const InstallError&){rejected=true;}Require(rejected,"strict installer still rejects broken transaction");
            std::ifstream legacy(local/L"ZhidaToolsPrototype/settings.ini"),journal(transaction/L"journal.json");Require(std::string(std::istreambuf_iterator<char>(legacy),{})=="malformed legacy data must be ignored","legacy bytes retained");Require(std::string(std::istreambuf_iterator<char>(journal),{})=="{broken","failed transaction retained");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"recovered host exits");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS no legacy migration, tray rendering/navigation, isolated broken transaction and preserved data\n";return 0;
        }
        if(statisticsFixture){
            Command(window,203);Choose(window,502,1);Choose(window,501,1);Command(window,206);Ready(window,807);
            for(int id=800;id<=807;++id)Require(Control(window,id)!=nullptr,"statistics controls present");Shot(window,root/L"statistics-empty.png");
            DWORD_PTR result{};Require(SendMessageTimeoutW(window,WM_APP+30,1,0,SMTO_ABORTIFHUNG,3000,&result)&&result==1,"seed isolated usage fixture");Sleep(1100);SendMessageW(window,WM_TIMER,75,0);Ready(window,807);Shot(window,root/L"statistics-today.png");
            for(int range=0;range<6;++range){Command(window,800+range);Ready(window,807);Shot(window,root/(L"statistics-range-"+std::to_wstring(range)+L".png"));}
            Choose(window,806,1);Shot(window,root/L"statistics-filter.png");auto pane=Control(window,807);SendMessageW(pane,WM_VSCROLL,SB_PAGEDOWN,0);Shot(window,root/L"statistics-details.png");SCROLLINFO before{sizeof(before),SIF_POS};GetScrollInfo(PageScrollBar(pane),SB_CTL,&before);SendMessageW(window,WM_TIMER,75,0);SCROLLINFO after{sizeof(after),SIF_POS};GetScrollInfo(PageScrollBar(pane),SB_CTL,&after);Require(before.nPos==after.nPos,"refresh preserves statistics scroll");
            for(int theme=1;theme<=2;++theme){Command(window,203);Choose(window,501,theme);Choose(window,502,theme);Command(window,206);Ready(window,807);SendMessageW(Control(window,807),WM_KEYDOWN,VK_HOME,0);Shot(window,root/(L"statistics-skin-"+std::to_wstring(theme)+L".png"));}
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"statistics host exits");Require(fs::file_size(data/L"usage-history.sqlite")>0,"statistics persisted separately from business data");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS statistics ranges, picker, scroll refresh, light and dark appearances and durable history\n";return 0;
        }
        if(usageFixture){
            auto invoke=[&](WPARAM command){DWORD_PTR value{};Require(SendMessageTimeoutW(window,WM_APP+30,command,0,SMTO_ABORTIFHUNG,3000,&value)!=0,"usage fixture message dispatched");return value;};
            Require(invoke(1)==1,"two synthetic sessions opened");Require(invoke(3)==1,"new session initially open");Require(invoke(2)==1,"old session retirement completed");Require(invoke(3)==1,"retiring old session must retain new session window");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"usage fixture cooperative exit");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS old-session retirement preserves new session\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--focus-notify-regression"){
            auto focusNotifications=[&](int id){auto control=Control(window,id);Require(control,"focus test button exists");for(auto code:{BN_SETFOCUS,BN_KILLFOCUS}){DWORD_PTR result{};Require(SendMessageTimeoutW(window,WM_COMMAND,MAKEWPARAM(id,code),reinterpret_cast<LPARAM>(control),SMTO_ABORTIFHUNG,2000,&result)!=0,"focus notification dispatch");Require(IsWindow(control),"focus notification must not rebuild or navigate");}Require(Children(host->pid).empty(),"focus notification must not start business");};
            for(auto id:{10,11,12,200,201,202})focusNotifications(id);
            Command(window,12);Require(Control(window,330),"actual home click opens capture-pin settings");Command(window,200);Ready(window,10);
            Command(window,201);Require(Control(window,1000),"discovery card exists");focusNotifications(1000);Command(window,1000);Require(Control(window,204),"actual discovery click opens detail");
            Command(window,202);Require(Control(window,29300+CatalogControl("official.capture-pin")),"my capture-pin row exists");focusNotifications(29300+CatalogControl("official.capture-pin"));Command(window,29300+CatalogControl("official.capture-pin"));Require(Control(window,330),"actual my card click opens settings");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"focus test cooperative exit");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS focus notifications preserve page; clicks retain routing\n";return 0;
        }
        if(pickerFocusFixture){
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"initial host exits before fixture setup");
            PluginInstaller::SetEnabled(data,"official.colorpicker",true);
            fs::rename(busyTracePath,local/L"busy-trace-first-run.csv");
            host=Start(local,true);
            window=Await(host->pid,HostWindowClass);
            waitForStartupSync();
            Ready(window,200);
            Command(window,203);
            auto appearance=Control(window,501);
            Require(appearance!=nullptr,"appearance dropdown exists");
            Command(window,28);
            Require(PostMessageW(window,WM_COMMAND,MAKEWPARAM(501,CBN_KILLFOCUS),reinterpret_cast<LPARAM>(appearance))!=FALSE,
                "dropdown notification dispatched during picker launch");
            auto picker=Await(host->pid,L"zBox.ColorPicker",true);
            Require((GetWindowLongPtrW(picker,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_APPWINDOW))==WS_EX_TOOLWINDOW,
                "color picker has no taskbar button");
            Ready(window,200);
            Require(!Find({host->pid},ui::RecoveryWindowClass),"passive dropdown notification never opens a busy dialog");
            std::ifstream trace(busyTracePath);
            const std::string commands{std::istreambuf_iterator<char>(trace),{}};
            Require(commands.find(",command,501,1,")!=std::string::npos,"dropdown notification arrived while the host was busy");
            DWORD pickerPid{};
            GetWindowThreadProcessId(picker,&pickerPid);
            Handle pickerProcess(OpenProcess(SYNCHRONIZE,FALSE,pickerPid));
            Require(static_cast<bool>(pickerProcess),"picker process is available");
            PostMessageW(picker,WM_KEYDOWN,VK_ESCAPE,0);
            Require(WaitForSingleObject(pickerProcess.get(),5000)==WAIT_OBJECT_0,"picker exits after cancellation");
            Ready(window,200);
            Command(window,299);
            Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"picker focus fixture exits cooperatively");
            std::ofstream(root/L"result.txt")<<"passed\n";
            std::cout<<"PASS color picking tolerates focus notifications while busy\n";
            return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--four-fixes-regression"){
            auto enter=[&](const wchar_t* value){auto edit=FindWindowExW(window,nullptr,L"EDIT",nullptr);Require(edit!=nullptr,"search editor exists");SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(value));};
            Command(window,203);Choose(window,502,1);Choose(window,501,1);
            for(int theme:{1,2}){Command(window,203);Choose(window,501,theme);for(int page:{200,201,202}){Command(window,page);Ready(window,200);Shot(window,root/(L"icons-"+std::to_wstring(theme)+L"-"+std::to_wstring(page)+L".png"));}}
            Command(window,200);enter(L"屏幕截图");Wait([&]{return IsWindowVisible(Control(window,10))&&!IsWindowVisible(Control(window,11))&&!IsWindowVisible(Control(window,12));},"home searches without Enter");enter(L"");Wait([&]{return IsWindowVisible(Control(window,11))&&IsWindowVisible(Control(window,12));},"home clear restores entries");
            Command(window,201);enter(L"数字精度");Wait([&]{return Control(window,CatalogControl("official.json"))&&!Control(window,1000);},"discovery searches without Enter");
            Command(window,203);enter(L"没有此设置");Wait([&]{return !Control(window,301);},"settings search filters without Enter");enter(L"");Wait([&]{return Control(window,301);},"settings clear restores rows");Shot(window,root/L"search-centered.png");
            PluginInstaller::Uninstall(data,"official.pin");PluginInstaller::Uninstall(data,"official.capture-pin");
            Command(window,203);Command(window,341);Ready(window,200);Require(PluginInstaller::Read(data,"official.screenshot")->enabled,"only screenshot enabled");
            Fixture fixture;Command(window,200);Command(window,10);auto overlay=Await(host->pid,L"ZboxScreenshot",true);Sleep(150);
            PostMessageW(overlay,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(100,120));PostMessageW(overlay,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(260,220));PostMessageW(overlay,WM_LBUTTONUP,0,MAKELPARAM(260,220));PostMessageW(overlay,WM_COMMAND,109,0);
            auto pin=Await(host->pid,L"zBox.CapturePin",true);Ready(window,10);Require(!PluginInstaller::Read(data,"official.pin")->installed&&!PluginInstaller::Read(data,"official.capture-pin")->installed,"other apps stay uninstalled");Require(Children(host->pid).size()==1,"screenshot owns pin without another process");
            Command(window,10);overlay=Await(host->pid,L"ZboxScreenshot",true);PostMessageW(overlay,WM_KEYDOWN,VK_ESCAPE,0);Ready(window,10);Require(IsWindow(pin),"cancel preserves the existing pin and re-enables capture");
            PostMessageW(pin,WM_CLOSE,0,0);Wait([&]{return Children(host->pid).empty();},"last screenshot pin reclaims process");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"regression host exits");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS light and dark icon pages, live searches, standalone screenshot pin, cancel retention and cleanup\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--idle-fixture"){Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"idle fixture initialization exit");std::ofstream(root/L"result.txt")<<"passed\n";return 0;}
        if(argc==3&&std::wstring_view(argv[2])==L"--h06-regression"){
            constexpr auto path=L"Software\\zBox\\Validation\\Startup";HKEY startup{};
            auto opened=RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_QUERY_VALUE|KEY_SET_VALUE,nullptr,&startup,nullptr);Require(opened==ERROR_SUCCESS,"isolated startup fixture key");
            struct RegistryGuard{HKEY key;bool owned=false;~RegistryGuard(){if(owned)RegDeleteValueW(key,L"zBox");RegCloseKey(key);}} guard{startup};
            DWORD bytes=0;Require(RegQueryValueExW(startup,L"zBox",nullptr,nullptr,nullptr,&bytes)==ERROR_FILE_NOT_FOUND,"isolated startup fixture must be empty");guard.owned=true;
            auto click=[&](int id){auto control=Control(window,id);Require(control&&IsWindowEnabled(control),"H06 control present and enabled");SendMessageW(control,BM_CLICK,0,0);};
            auto label=[&](int id){wchar_t value[256]{};GetWindowTextW(Control(window,id),value,256);return std::wstring(value);};
            Command(window,203);Ready(window,302);click(302);Require(label(302).find(L"开启")!=std::wstring::npos,"startup on label");
            auto editor=Control(window,600);Require(editor!=nullptr,"host shortcut editor");RECT viewport{},before{},after{};GetWindowRect(GetParent(editor),&viewport);GetWindowRect(editor,&before);Require(before.bottom>viewport.bottom,"shortcut editor begins below viewport");SendMessageW(editor,WM_SETFOCUS,0,0);GetWindowRect(editor,&after);Require(after.top>=viewport.top&&after.bottom<=viewport.bottom,"keyboard focus scrolls shortcut editor into view");
            auto oldKey=ReadHostPreferences(data).windowsShortcuts.at("host"),candidate=MAKEWORD(VK_F22,HOTKEYF_CONTROL|HOTKEYF_ALT);SendMessageW(editor,HKM_SETHOTKEY,candidate,0);auto pane=GetParent(editor);SCROLLINFO position{sizeof(position),SIF_POS};GetScrollInfo(PageScrollBar(pane),SB_CTL,&position);auto oldPosition=position.nPos;
            auto thread=GetWindowThreadProcessId(window,nullptr);Require(AttachThreadInput(GetCurrentThreadId(),thread,TRUE)!=FALSE,"attach for focus fixture");SetFocus(editor);AttachThreadInput(GetCurrentThreadId(),thread,FALSE);GUITHREADINFO gui{sizeof(gui)};GetGUIThreadInfo(thread,&gui);Require(gui.hwndFocus==editor,"candidate editor has focus");
            SendMessageW(window,WM_SETTINGCHANGE,0,0);Ready(window,600);editor=Control(window,600);pane=GetParent(editor);position={sizeof(position),SIF_POS};GetScrollInfo(PageScrollBar(pane),SB_CTL,&position);GetGUIThreadInfo(thread,&gui);Require(SendMessageW(editor,HKM_GETHOTKEY,0,0)==candidate&&ReadHostPreferences(data).windowsShortcuts.at("host")==oldKey,"same-page redraw keeps candidate without saving");Require(position.nPos==oldPosition&&gui.hwndFocus==editor,"same-page redraw keeps scroll and focus");SendMessageW(editor,WM_KEYDOWN,VK_ESCAPE,0);Require(SendMessageW(editor,HKM_GETHOTKEY,0,0)==oldKey,"cancel after redraw restores saved shortcut");
            SendMessageW(editor,HKM_SETHOTKEY,candidate,0);Command(window,200);Ready(window,200);Command(window,203);Ready(window,600);editor=Control(window,600);Require(SendMessageW(editor,HKM_GETHOTKEY,0,0)==oldKey,"leaving the page discards unsaved candidate");
            auto wanted=MAKEWORD(VK_F21,HOTKEYF_CONTROL|HOTKEYF_ALT);SendMessageW(editor,WM_SETFOCUS,0,0);SendMessageW(editor,HKM_SETHOTKEY,wanted,0);SendMessageW(editor,WM_KEYUP,VK_F21,0);Require(ReadHostPreferences(data).windowsShortcuts.at("host")==wanted,"shortcut saved to isolated data");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"H06 restart fixture exits");host=Start(local);window=Await(host->pid,HostWindowClass);Ready(window,200);Command(window,203);Ready(window,302);
            Require(label(302).find(L"开启")!=std::wstring::npos,"startup survives process restart");Require(SendMessageW(Control(window,600),HKM_GETHOTKEY,0,0)==wanted,"shortcut survives process restart");
            for(int theme=0;theme<3;++theme)for(int language=1;language<3;++language){Choose(window,501,theme);Choose(window,502,language);Require(label(302).find(language==2?L"on":L"开启")!=std::wstring::npos,"startup label in appearance/language");Require(Control(window,600)&&!Control(window,660)&&Control(window,670),"shortcut controls remain available after context change");}
            Choose(window,502,2);click(302);Require(label(302).find(L"off")!=std::wstring::npos,"English off label");click(670);Require(ReadHostPreferences(data).windowsShortcuts.at("host")==0,"clear persisted in isolated data");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"H06 fixture exits cooperatively");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS H06 startup and shortcut restart persistence, six theme/language states and clear\n";return 0;
        }
        if(detailsFixture){
            const auto read=[](HWND control){
                Require(control!=nullptr,"detail control exists");
                wchar_t text[512]{};
                SendMessageW(control,WM_GETTEXT,_countof(text),reinterpret_cast<LPARAM>(text));
                return std::wstring(text);
            };
            const auto open=[&](std::string_view id){OpenDetails(window,id);};
            Command(window,203);Choose(window,501,1);Choose(window,502,1);
            for(const auto& app:Catalog){
                open(app.id);
                const auto installed=PluginInstaller::Read(data,app.id);
                Require(read(Control(window,292))==L"停用轻应用","enabled app offers Disable");
                Require(read(Control(window,294))==L"已启用","enabled detail badge matches state");
                Require(read(Control(window,28100))==Wide(installed->version),"version follows the selected manifest");
                Require(read(Control(window,28103))==L"windows-x86_64","supported platform is shown");
                Require((GetWindowLongPtrW(Control(window,28100),GWL_STYLE)&ES_READONLY)!=0,"manifest values are selectable read-only fields");
                Require(Control(window,28106)&&!read(Control(window,28106)).empty()&&!Control(window,28107),"matching versions show the download size without a redundant version row");
            }
            open("official.diff");
            Shot(window,root/L"details-text-diff.png");
            Command(window,204);
            Require(Control(window,CatalogControl("official.diff"))!=nullptr,"back returns to Discover");
            open("official.screenshot");
            const auto pane=GetParent(Control(window,292));
            // The signed screenshot adds a roughly 600-point image after the text and actions.
            // Its asynchronous completion must preserve the manifest controls and selection.
            const auto version=Control(window,28100);
            SendMessageW(version,EM_SETSEL,0,2);
            Wait([&]{
                SCROLLINFO extent{sizeof(extent),SIF_RANGE};
                return GetScrollInfo(PageScrollBar(pane),SB_CTL,&extent)&&extent.nMax>1400;
            },"verified screenshot preview extends the detail page");
            Require(version==Control(window,28100)&&SendMessageW(version,EM_GETSEL,0,0)==MAKELONG(0,2),
                    "asynchronous preview keeps the selected version text intact");
            Shot(window,root/L"details-screenshot.png");
            SCROLLINFO info{sizeof(info),SIF_POS};
            SendMessageW(pane,WM_VSCROLL,SB_BOTTOM,0);
            Require(GetScrollInfo(PageScrollBar(pane),SB_CTL,&info)&&info.nPos>0,"long details scroll to the screenshot preview");
            Shot(window,root/L"details-screenshot-scroll.png");
            SendMessageW(pane,WM_VSCROLL,SB_TOP,0);
            ToggleFromDetails(window);
            Require(read(Control(window,292))==L"启用轻应用"&&!PluginInstaller::Read(data,"official.screenshot")->enabled,
                "Disable keeps details open, updates the action and persists the state");
            Require(read(Control(window,294))==L"已停用","detail badge changes after disabling");
            Shot(window,root/L"details-screenshot-disabled.png");
            Command(window,204);Shot(window,root/L"discover-mixed-states.png");
            Command(window,200);Require(!Control(window,10),"disabled light app leaves Home");
            open("official.screenshot");ToggleFromDetails(window);
            Require(read(Control(window,292))==L"停用轻应用"&&PluginInstaller::Read(data,"official.screenshot")->enabled,
                "Enable keeps details open and persists the state");
            Command(window,200);Require(Control(window,10),"enabled light app returns to Home");
            open("official.capture-pin");ToggleFromDetails(window);Command(window,29300+CatalogControl("official.capture-pin"));
            Require(Control(window,330)&&!IsWindowEnabled(Control(window,331)),"disabled settings-type app retains access to settings");
            open("official.input-source");ToggleFromDetails(window);
            Command(window,203);Choose(window,501,2);Choose(window,502,2);
            open("official.calendar");
            Require(read(Control(window,292))==L"Disable light app"&&read(Control(window,28104))==L"Web app · Local offline interface","English Web details");
            ToggleFromDetails(window);
            Require(read(Control(window,292))==L"Enable light app","disabled Web app offers Enable in English");
            Shot(window,root/L"details-calendar-dark-en.png");
            Require(Children(host->pid).empty(),"browsing and toggling these apps opens no light app");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"details fixture exits");
            fs::rename(busyTracePath,local/L"busy-trace-first-run.csv");
            host=Start(local,true);window=Await(host->pid,HostWindowClass);waitForStartupSync();
            open("official.calendar");
            Require(read(Control(window,292))==L"Enable light app"&&!PluginInstaller::Read(data,"official.calendar")->enabled,
                "disabled state persists across host restart");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"details restart exits");
            std::ofstream(root/L"result.txt")<<"passed\n";
            std::cout<<"PASS default enabled states, native and Web details, bilingual toggles, and restart persistence\n";
            return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--discovery-regression"){
            std::map<int,RECT> anchored;for(int id:{200,201,206,202,207,208})GetWindowRect(Control(window,id),&anchored[id]);
            Require(std::string_view(DiscoveryOrder[0])=="official.screenshot"&&std::string_view(DiscoveryOrder[1])=="official.pin"&&std::string_view(DiscoveryOrder[2])=="official.switch","discovery follows Mac tool order, not build/runtime grouping");
            auto cardLayout=[&]{
                auto pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);
                Require(pane!=nullptr,"discovery pane exists");
                RECT viewport{};GetWindowRect(pane,&viewport);
                const auto dpi=GetDpiForWindow(window);
                int chipRight=viewport.left-1;
                for(int id=260;id<=264;++id){
                    RECT chip{};GetWindowRect(Control(window,id),&chip);
                    Require(chip.left>chipRight&&chip.right<=viewport.right&&chip.bottom<=viewport.top,"localized categories fit");
                    Require(chip.bottom-chip.top==MulDiv(35,dpi,96),"segmented category height");chipRight=chip.right;
                }
                std::map<LONG,std::vector<RECT>> rows;
                for(int index=0;index<static_cast<int>(Catalog.size());++index){
                    auto& app=Catalog[index];
                    Require(*app.summary&&*app.englishSummary,"localized summary present");
                    auto detail=Control(window,1000+index),action=Control(window,30000+index);
                    Require(detail&&action&&GetParent(detail)==pane&&GetParent(action)==pane,"separate details and action controls");
                    RECT d{},a{};GetWindowRect(detail,&d);GetWindowRect(action,&a);
                    Require(d.left>=viewport.left&&a.right<=viewport.right&&d.right<a.left,"detail and action fit");
                    Require(d.top<a.top&&a.bottom<d.bottom&&d.bottom-d.top==MulDiv(87,dpi,96),"action vertically contained");
                    rows[d.top].push_back({d.left,d.top,a.right,d.bottom});
                }
                Require(rows.size()==(Catalog.size()+1)/2,"two-column market");
                for(auto& [y,row]:rows)if(row.size()==2)Require(row[0].right<row[1].left||row[1].right<row[0].left,"market columns have a gutter");
            };
            auto fixedChrome=[&]{RECT client{};GetClientRect(window,&client);for(auto [id,before]:anchored){auto control=Control(window,id);Require(control&&IsWindowVisible(control)&&IsWindowEnabled(control),"navigation/header remains visible and enabled");RECT after{};GetWindowRect(control,&after);if(!EqualRect(&before,&after))std::cout<<"MOVED_CHROME id="<<id<<" before="<<before.left<<','<<before.top<<" after="<<after.left<<','<<after.top<<std::endl;Require(EqualRect(&before,&after),"page/scroll must not move host chrome");MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&after),2);Require(after.left>=0&&after.top>=0&&after.right<=client.right&&after.bottom<=client.bottom,"chrome within client bounds");}};
            SendMessageW(Control(window,201),BM_CLICK,0,0);Ready(window,200);Shot(window,root/L"discover-initial.png");fixedChrome();auto pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);RECT viewport{};GetWindowRect(pane,&viewport);for(int id=260;id<=264;++id){auto control=Control(window,id);RECT bounds{};GetWindowRect(control,&bounds);Require(bounds.top>=anchored[200].bottom&&bounds.bottom<=viewport.top,"categories between header and app list");}
            cardLayout();for(int i=0;i<5;++i){SendMessageW(pane,WM_VSCROLL,SB_BOTTOM,0);fixedChrome();SendMessageW(pane,WM_VSCROLL,SB_TOP,0);fixedChrome();}Shot(window,root/L"discover-scrolled.png");Command(window,203);Ready(window,200);fixedChrome();Command(window,201);Ready(window,200);fixedChrome();
            for(int category=0;category<5;++category){Command(window,260+category);Ready(window,200);fixedChrome();for(size_t i=0;i<Catalog.size();++i)Require((Control(window,1000+static_cast<int>(i))!=nullptr)==(!category||Catalog[i].category==category),"category shows only matching stable IDs");}Command(window,260);Ready(window,200);
            auto search=FindWindowExW(window,nullptr,L"EDIT",nullptr);SendMessageW(search,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"数字精度"));Wait([&]{return Control(window,CatalogControl("official.json"))&&!Control(window,1000);},"live discovery search includes Mac descriptions");Ready(window,200);fixedChrome();search=FindWindowExW(window,nullptr,L"EDIT",nullptr);Sleep(650);std::cout<<"IDLE_SEARCH before="<<search<<" after="<<FindWindowExW(window,nullptr,L"EDIT",nullptr)<<std::endl;Require(IsWindow(search)&&search==FindWindowExW(window,nullptr,L"EDIT",nullptr),"idle search must not repeatedly rebuild controls");SendMessageW(search,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"zbox-no-match-fixture"));Wait([&]{return !Control(window,CatalogControl("official.json"));},"no-result discovery search");Ready(window,200);fixedChrome();Shot(window,root/L"discover-empty.png");search=FindWindowExW(window,nullptr,L"EDIT",nullptr);SendMessageW(search,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""));Wait([&]{return Control(window,1000)&&Control(window,CatalogControl(DiscoveryOrder.back()));},"clearing search restores catalog");Ready(window,200);cardLayout();
            for(int theme=0;theme<3;++theme)for(int language=1;language<3;++language){
                Command(window,203);Choose(window,501,theme);Choose(window,502,language);
                // English navigation buttons are wider. Within a locale they must stay anchored.
                for(auto& [id,bounds]:anchored)GetWindowRect(Control(window,id),&bounds);
                Command(window,201);Ready(window,200);fixedChrome();cardLayout();
                Shot(window,root/(L"discover-"+std::to_wstring(theme)+L"-"+std::to_wstring(language)+L".png"));
            }
            cardLayout();RECT frame{};GetWindowRect(window,&frame);auto dpi=GetDpiForWindow(window);SetWindowPos(window,nullptr,0,0,frame.right-frame.left+MulDiv(240,dpi,96),frame.bottom-frame.top+MulDiv(100,dpi,96),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);Ready(window,200);cardLayout();for(auto& [id,bounds]:anchored)GetWindowRect(Control(window,id),&bounds);pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);SendMessageW(pane,WM_VSCROLL,SB_BOTTOM,0);fixedChrome();Shot(window,root/L"discover-large-bottom.png");SetWindowPos(window,nullptr,0,0,frame.right-frame.left,frame.bottom-frame.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);Ready(window,200);cardLayout();Command(window,203);Choose(window,501,1);Choose(window,502,1);Command(window,201);Ready(window,200);Shot(window,root/L"discover-final.png");
            Require(Children(host->pid).empty(),"discovery inspection starts no business");Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"discovery fixture exits");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS discovery navigation bounds, fixed chrome across scroll/settings, Mac order and descriptions, resize, three appearances, two languages\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--navigation-redraw-regression"){
            auto partialPaints=[&](bool reset){return SendMessageW(window,WM_APP+31,reset,0);};
            partialPaints(true);
            for(int repeat=0;repeat<20;++repeat){
                for(int id:{200,201,202,203,206,201}){
                    Command(window,id);Require(IsWindowVisible(window),"navigation preserves visible host");Ready(window,200);
                    Require(Control(window,200)&&Control(window,201)&&Control(window,202),"navigation controls survive rebuild");
                    if(id==201)for(size_t i=0;i<Catalog.size();++i){auto card=Control(window,1000+static_cast<int>(i));Require(card&&IsWindowVisible(card)&&IsWindowEnabled(card),"complete enabled discovery catalog after switch");}
                }
            }
            auto paints=partialPaints(false);std::cout<<"INCOMPLETE_PAGE_PAINTS "<<paints<<std::endl;
            Require(paints==0,"page controls must not paint while rebuild is incomplete");
            ShowWindow(window,SW_HIDE);Command(window,200);Require(!IsWindowVisible(window),"hidden host stays hidden on refresh");Command(window,201);Require(!IsWindowVisible(window),"hidden host stays hidden on navigation");ShowWindow(window,SW_SHOW);Ready(window,200);
            auto pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);Require(pane,"discovery restored after hidden rebuild");SendMessageW(pane,WM_VSCROLL,SB_BOTTOM,0);SendMessageW(pane,WM_VSCROLL,SB_TOP,0);Shot(window,root/L"navigation-final.png");
            Require(Children(host->pid).empty(),"navigation starts no business");Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"navigation fixture exits");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS 120 page switches without partial control paints, hidden navigation and scrolling\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--parity-pages"){
            Command(window,201);for(int i=260;i<=264;++i)Require(Control(window,i)!=nullptr,"five Mac catalog categories");auto pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);Require(pane!=nullptr,"catalog scroll container");for(size_t i=0;i<Catalog.size();++i)Require(Control(window,1000+static_cast<int>(i)),"all catalog cards share one scroll document");SendMessageW(pane,WM_VSCROLL,SB_BOTTOM,0);RECT last{},viewport{};GetWindowRect(Control(window,CatalogControl(DiscoveryOrder.back())),&last);GetWindowRect(pane,&viewport);std::cout<<"BOTTOM_CARD top="<<last.top<<" bottom="<<last.bottom<<" viewport="<<viewport.top<<","<<viewport.bottom<<std::endl;Require(last.bottom<=viewport.bottom&&last.top>=viewport.top,"last catalog row scrolls into view");Shot(window,root/L"catalog-bottom.png");
            auto details=[&](const char* id){Command(window,201);Command(window,CatalogControl(id));};
            details("official.screenshot");Require(Control(window,292),"available native details toggle");Shot(window,root/L"details-screenshot.png");Command(window,204);Require(Control(window,260),"details return to discover");details("official.json");Require(Control(window,292),"available Web details toggle");Shot(window,root/L"details-json.png");
            details("official.reply");ToggleFromDetails(window);Command(window,29300+CatalogControl("official.reply"));Require(Control(window,27000),"disabled quick reply exposes phrase settings");
            details("official.input-source");ToggleFromDetails(window);Command(window,29300+CatalogControl("official.input-source"));Require(Control(window,590),"disabled input source exposes input switching settings");
            Require(std::none_of(Catalog.begin(),Catalog.end(),[](const auto& app){return std::string_view(app.id)=="official.notes-export";}),"Windows catalog excludes Export Notes");
            Command(window,203);Choose(window,502,2);Command(window,213);Require(Control(window,282)&&Control(window,283)&&Control(window,281),"feedback fields have stable IDs");PostMessageW(window,WM_COMMAND,281,0);auto warning=Await(host->pid,ui::RecoveryWindowClass);PostMessageW(warning,WM_COMMAND,IDCANCEL,0);Wait([&]{return !IsWindow(warning);},"empty feedback is safely rejected");Require(!fs::exists(local/L"Outputs"),"blank feedback creates no output");
            std::wstring description=L"反馈样本\r\nsecond line",contact=L"local@example.invalid";SendMessageW(Control(window,282),WM_SETTEXT,0,reinterpret_cast<LPARAM>(description.c_str()));SendMessageW(Control(window,283),WM_SETTEXT,0,reinterpret_cast<LPARAM>(contact.c_str()));auto type=FindWindowExW(window,nullptr,WC_COMBOBOXW,nullptr);SendMessageW(type,CB_SETCURSEL,1,0);Shot(window,root/L"feedback-draft.png");
            PostMessageW(window,WM_COMMAND,281,0);auto dialog=Await(host->pid,L"#32770");auto filename=Control(dialog,1148);if(!filename)filename=Control(dialog,1152);if(!filename)filename=Control(dialog,1001);Require(filename,"system save filename control");HWND edit{};wchar_t className[64]{};GetClassNameW(filename,className,64);if(std::wstring_view(className)==L"Edit")edit=filename;else EnumChildWindows(filename,[](HWND child,LPARAM out)->BOOL{wchar_t name[64]{};GetClassNameW(child,name,64);if(std::wstring_view(name)==L"Edit"){*reinterpret_cast<HWND*>(out)=child;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&edit));Require(edit,"save picker edit");auto output=root/L"saved-feedback.txt";Require(SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(output.c_str()))!=0,"save path entered");auto save=GetDlgItem(dialog,IDOK);if(!save)save=Control(dialog,IDOK);Require(save,"system Save button");PostMessageW(save,BM_CLICK,0,0);Wait([&]{return !IsWindow(dialog);},"feedback save picker completes");Ready(window,200);std::ifstream file(output,std::ios::binary);std::string saved{std::istreambuf_iterator<char>(file),{}};Require(saved==Utf8(L"Feature request\n\n反馈样本\nsecond line\n\nlocal@example.invalid"),"actual host saves full UTF-8 draft");
            PostMessageW(window,WM_COMMAND,281,0);dialog=Await(host->pid,L"#32770");PostMessageW(dialog,WM_COMMAND,IDCANCEL,0);Wait([&]{return !IsWindow(dialog);},"save picker cancellation");wchar_t retained[256]{};SendMessageW(Control(window,282),WM_GETTEXT,256,reinterpret_cast<LPARAM>(retained));Require(description==retained,"cancel preserves draft input");Require(Children(host->pid).empty(),"host pages start no light app");Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"page fixture exits cooperatively");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS five categories, scrolling, stable-ID details/availability, feedback validation/save/cancel and no business launches\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--parity-foundation"){
            Wait([&]{return Control(window,206)&&Control(window,207)&&Control(window,208);},"four navigation items and Mac header actions");
            RECT client{};GetClientRect(window,&client);auto dpi=GetDpiForWindow(window);Require(MulDiv(client.right,96,dpi)==1040&&MulDiv(client.bottom,96,dpi)==700,"Mac 1040x700 logical content baseline");
            OpenDetails(window,"official.input-source");ToggleFromDetails(window);
            OpenDetails(window,"official.capture-pin");ToggleFromDetails(window);
            Command(window,202);Command(window,30612);Require(Control(window,29300+CatalogControl("official.capture-pin")),"My lists disabled capture-pin");Command(window,30610);
            OpenDetails(window,"official.capture-pin");Command(window,29300+CatalogControl("official.capture-pin"));Require(Control(window,330)&&Children(host->pid).empty(),"disabled capture-pin settings stay accessible through Discover");
            Command(window,200);Require(Control(window,12),"disabled settings-type capture-pin remains configurable from Home");
            OpenDetails(window,"official.capture-pin");ToggleFromDetails(window);Command(window,200);Ready(window,12);
            Command(window,12);Require(Control(window,330)&&Children(host->pid).empty(),"Home settings entry starts no business");Command(window,204);Ready(window,200);Require(Control(window,10)&&Control(window,12),"settings return to Home source");
            auto searchInput=FindWindowExW(window,nullptr,L"EDIT",nullptr);Require(searchInput!=nullptr,"home search input");SendMessageW(searchInput,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"Pinned images"));Wait([&]{return IsWindowVisible(Control(window,11))&&!IsWindowVisible(Control(window,10))&&!IsWindowVisible(Control(window,12));},"live search without Enter");Ready(window,200);searchInput=FindWindowExW(window,nullptr,L"EDIT",nullptr);SendMessageW(searchInput,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""));Wait([&]{return IsWindowVisible(Control(window,10))&&IsWindowVisible(Control(window,11))&&IsWindowVisible(Control(window,12));},"live search clear");Ready(window,200);
            CheckHomeDrag(window,data,root);
            const auto ordered=ReadHostPreferences(data).order;
            CheckHomeShortcut(window,root/L"home-reordered-shortcuts.png",true);
            Command(window,203);Command(window,343);Ready(window,200);
            Require(!ReadHostPreferences(data).showHomeShortcuts,"home shortcut visibility saved");
            Command(window,200);Ready(window,10);
            CheckHomeShortcut(window,root/L"home-reordered-no-shortcuts.png",false);
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"restart fixture exit");
            host=Start(local,true);window=Await(host->pid,HostWindowClass);waitForStartupSync();Ready(window,200);
            Require(ReadHostPreferences(data).order==ordered&&!ReadHostPreferences(data).showHomeShortcuts,"order and shortcut visibility survive restart");
            RECT a{},b{};
            Require(GetWindowRect(Control(window,11),&a)&&GetWindowRect(Control(window,10),&b)&&a.top==b.top&&a.right<b.left,
                    "pin precedes screenshot in the restored first row");
            for(int theme=0;theme<3;++theme)for(int language=1;language<3;++language){Command(window,203);Choose(window,501,theme);Choose(window,502,language);Command(window,200);Shot(window,root/(L"home-"+std::to_wstring(theme)+L"-"+std::to_wstring(language)+L".png"));Command(window,202);Shot(window,root/(L"my-"+std::to_wstring(theme)+L"-"+std::to_wstring(language)+L".png"));}
            Command(window,200);auto resourceBefore=Sample(host->process.get());for(int i=0;i<30;++i){Command(window,202);Command(window,200);}auto resourceAfter=Sample(host->process.get());std::cout<<"HOST_NAV_SHORT count=30 handles="<<resourceBefore.handles<<"->"<<resourceAfter.handles<<" gdi="<<resourceBefore.gdi<<"->"<<resourceAfter.gdi<<" user="<<resourceBefore.user<<"->"<<resourceAfter.user<<" private="<<resourceBefore.privateBytes<<"->"<<resourceAfter.privateBytes<<std::endl;
            Command(window,206);Shot(window,root/L"statistics.png");Command(window,207);Require(Control(window,204),"header about navigation");Command(window,208);Require(Control(window,501)&&!Control(window,500),"header settings navigation and simplified appearance");Require(Children(host->pid).empty(),"host navigation starts no business");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"parity fixture cooperative exit");std::ofstream(root/L"result.txt")<<"passed\n";std::cout<<"PASS host parity foundation, all language/appearance combinations, header/navigation and no business side effects\n";return 0;
        }
        if(argc==3&&std::wstring_view(argv[2])==L"--management"){
            Command(window,203);Choose(window,502,1);
            auto myPane=[&]{
                auto pane=FindWindowExW(window,nullptr,L"ZboxSettingsPane",nullptr);
                Require(pane,"My has a page viewport");
                return pane;
            };
            auto myTitle=[&]{
                wchar_t title[64]{};
                SendMessageW(myPane(),WM_GETTEXT,_countof(title),reinterpret_cast<LPARAM>(title));
                return std::wstring(title);
            };
            auto bounds=[](HWND control){RECT rect{};Require(GetWindowRect(control,&rect)!=FALSE,"control bounds");return rect;};
            const auto original=bounds(window);
            const auto dpi=GetDpiForWindow(window);
            auto resize=[&](int height){
                Require(SetWindowPos(window,nullptr,0,0,original.right-original.left,height,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE)!=FALSE,"resize host");
                Ready(window,202);
            };
            const int shortHeight=MulDiv(740,dpi,96);
            resize(shortHeight);
            for(int appearance:{1,2}){
                Command(window,203);Choose(window,501,appearance);Command(window,202);
                auto pane=myPane(),bar=PageScrollBar(pane);
                Require(bar&&!FindWindowExW(pane,bar,L"ScrollBar",nullptr)&&!(GetWindowLongPtrW(pane,GWL_STYLE)&WS_VSCROLL),"My uses one page scrollbar");
                auto general=Control(window,203),discover=Control(window,205),firstApp=Control(window,29700+CatalogControl("official.screenshot"));
                Require(GetParent(general)==window&&GetParent(discover)==window&&GetParent(firstApp)==pane,"header and footer stay outside the app viewport");
                const auto nav=bounds(Control(window,202)),header=bounds(Control(window,208));
                const auto startGeneral=bounds(general),startDiscover=bounds(discover),startApp=bounds(firstApp);
                const auto idle=ScrollBarPixels(bar);
                SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA/2)),0);
                const int delta=startApp.top-bounds(firstApp).top;
                Require(delta>0&&startDiscover.top==bounds(discover).top&&startGeneral.top==bounds(general).top,"wheel moves rows within a fixed header and footer");
                Require(ScrollBarPixels(bar)!=idle,"scrolling reveals the page scrollbar");
                SendMessageW(general,WM_KEYDOWN,VK_END,0);
                SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};
                Require(GetScrollInfo(bar,SB_CTL,&info)&&info.nPos==info.nMax-static_cast<int>(info.nPage)+1,"End scrolls the page to the bottom");
                const auto bottom=bounds(pane).bottom;
                for(auto child=GetWindow(pane,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
                    if(child!=bar)Require(bounds(child).bottom<=bottom,"last card fully fits at the bottom");
                const auto afterNav=bounds(Control(window,202)),afterHeader=bounds(Control(window,208));
                Require(EqualRect(&nav,&afterNav)&&EqualRect(&header,&afterHeader),"navigation and title bar stay fixed while scrolling");
                SendMessageW(window,WM_KEYDOWN,VK_HOME,0);
                Require(GetScrollPos(bar,SB_CTL)==0&&bounds(firstApp).top==startApp.top,"Home returns all rows to their initial positions");
                Wait([&]{return ScrollBarPixels(bar)==idle;},"page scrollbar hides after scrolling stops");

                Command(window,213);
                auto feedback=Control(window,282);
                Require(feedback!=nullptr,"feedback edit exists");
                std::wstring content;
                for(int line=0;line<40;++line)content+=L"Scrollbar regression text\r\n";
                SendMessageW(feedback,WM_SETTEXT,0,reinterpret_cast<LPARAM>(content.c_str()));
                const auto idleEdit=ScrollBarPixels(feedback,true);
                SendMessageW(feedback,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),0);
                Require(SendMessageW(feedback,EM_GETFIRSTVISIBLELINE,0,0)>0&&ScrollBarPixels(feedback,true)!=idleEdit,"scrolling reveals the native edit scrollbar");
                Wait([&]{return ScrollBarPixels(feedback,true)==idleEdit;},"native edit scrollbar hides after scrolling stops");
                Command(window,202);
            }
            const auto shortPane=bounds(myPane());
            resize(shortHeight+MulDiv(80,dpi,96));
            const auto tallPane=bounds(myPane());
            Require(tallPane.bottom-tallPane.top>shortPane.bottom-shortPane.top,"the page viewport follows the host height");
            resize(original.bottom-original.top);
            Command(window,203);Choose(window,501,1);
            std::cout<<"PASS My page scroll geometry in light and dark at DPI "<<dpi<<'\n';
            for(const auto& app:Catalog){OpenDetails(window,app.id);ToggleFromDetails(window);}
            Command(window,202);
            Require(myTitle()==L"我的轻应用","My uses the installed apps heading");
            Command(window,30612);
            for(const auto& app:Catalog)Require(Control(window,29300+CatalogControl(app.id)),"disabled filter contains all disabled apps");
            Command(window,30611);
            Require(!FindWindowExW(myPane(),nullptr,L"ScrollBar",nullptr),"My hides scrollbar for empty updates");
            Require(!Control(window,29300+CatalogControl("official.pin")),"My updates empty for current versions");
            Shot(window,root/L"my-empty.png");Command(window,30610);
            Command(window,201);Shot(window,root/L"discover-disabled.png");
            OpenDetails(window,"official.pin");ToggleFromDetails(window);
            Command(window,202);Command(window,29300+CatalogControl("official.pin"));
            Require(!ReadLightAppData(data,"official.pin").closeReminder,"pin reminder defaults off");
            Command(window,342);Ready(window,320);Require(ReadLightAppData(data,"official.pin").closeReminder,"opt-in reminder preference saved");
            Require(Control(window,320)&&!Control(window,326),"pin settings has enable and omits uninstall");
            Require(PluginInstaller::Read(data,"official.pin")->enabled,"enable is explicit");
            Command(window,201);Shot(window,root/L"discover-enabled.png");
            Command(window,200);Require(Control(window,11),"enabled pin appears on Home");
            Command(window,202);
            const int pinSettings=29300+CatalogControl("official.pin");
            Require(Control(window,pinSettings),"My includes enabled pin");Command(window,30612);
            Require(!Control(window,pinSettings),"disabled filter excludes enabled pin");Command(window,30610);
            Shot(window,root/L"my-apps.png");
            Command(window,pinSettings);Command(window,320);Ready(window,320);
            auto pin=PluginInstaller::Read(data,"official.pin");
            Require(pin&&pin->installed&&!pin->enabled&&ReadLightAppData(data,"official.pin").closeReminder,"disable keeps registration and preferences");
            Command(window,200);Require(!Control(window,11),"disabled pin leaves Home");
            Command(window,202);Command(window,30612);Require(Control(window,pinSettings),"disabled pin appears in My disabled filter");Command(window,30610);

            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"close before writing legacy tombstone");
            PluginInstaller::Uninstall(data,"official.pin");
            host=Start(local,true);window=Await(host->pid,HostWindowClass);waitForStartupSync();Ready(window,200);
            Require(!PluginInstaller::Read(data,"official.pin")->installed,"restart does not restore old tombstones");
            Command(window,201);Command(window,CatalogControl("official.pin"));
            const int install=29000+CatalogControl("official.pin");
            Require(!PluginInstaller::Read(data,"official.pin")->installed&&!Control(window,292)&&Control(window,install),"browsing details does not restore old tombstones");
            Command(window,install);Ready(window,292);
            pin=PluginInstaller::Read(data,"official.pin");
            Require(pin&&pin->installed&&pin->enabled&&ReadLightAppData(data,"official.pin").closeReminder,"explicit install restores a market app with its saved settings");
            Require(Children(host->pid).empty(),"preparing, enabling and disabling a window app does not open it");
            Shot(window,root/L"management.png");
            Command(window,203);Choose(window,502,2);Command(window,202);
            Require(myTitle()==L"My light apps"&&Control(window,pinSettings),"My retains the enabled app and translates the heading");
            Shot(window,root/L"my-apps-en.png");
            Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"management cooperative exit");std::cout<<"PASS explicit enable and disable, settings retention and older-profile support\n";std::ofstream(root/L"result.txt")<<"passed\n";return 0;
        }
        if(argc==3&&!gdiDiagnostic){
            auto archive=fs::absolute(argv[2]);const std::string imported="example.p1-pin";
            auto import=[&](const fs::path& file){Command(window,202);PostMessageW(window,WM_COMMAND,30508,0);auto dialog=Await(host->pid,L"#32770");auto edit=Control(dialog,1148);if(!edit)edit=Control(dialog,1152);Require(edit!=nullptr,"system import filename input");HWND input{};wchar_t kind[80]{};GetClassNameW(edit,kind,80);if(std::wstring_view(kind)==L"Edit")input=edit;else EnumChildWindows(edit,[](HWND child,LPARAM value)->BOOL{wchar_t name[80]{};GetClassNameW(child,name,80);if(std::wstring_view(name)==L"Edit"){*reinterpret_cast<HWND*>(value)=child;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&input));Require(input!=nullptr,"file picker nested edit");SetWindowTextW(input,file.c_str());wchar_t value[32768]{};GetWindowTextW(input,value,32768);Require(std::wstring(value)==file.wstring(),"file picker path entered");HWND openButton{};EnumChildWindows(dialog,[](HWND child,LPARAM value)->BOOL{wchar_t name[80]{},text[256]{};GetClassNameW(child,name,80);if(std::wstring_view(name)==L"Button"){GetWindowTextW(child,text,256);std::cout<<"PICKER_BUTTON id="<<GetDlgCtrlID(child)<<" text="<<Utf8(text)<<std::endl;std::wstring label=text;if(label.find(L"打开")!=label.npos||label.find(L"Open")!=label.npos){*reinterpret_cast<HWND*>(value)=child;return FALSE;}}return TRUE;},reinterpret_cast<LPARAM>(&openButton));Require(openButton!=nullptr,"system Open button");PostMessageW(openButton,BM_CLICK,0,0);Wait([&]{return !IsWindow(dialog);},"system file picker completion");
                auto confirmation=Await(host->pid,ui::RecoveryWindowClass);
                Require(!IsWindowEnabled(window),"import asks for trust before installing local code");
                Command(confirmation,IDOK);Wait([&]{return !IsWindow(confirmation);},"trusted fixture import confirmed");
                Ready(window,200);
            };
            auto importedSlot=[&]{
                for(int slot=0;slot<100;++slot)if(Control(window,34000+slot))return slot;
                throw std::runtime_error("imported entry appears in My");
            };
            import(archive);auto installed=PluginInstaller::Read(data,imported);Require(installed&&installed->installed&&installed->enabled&&installed->version=="1.0.0","approved local import installs and enables the selected app");Require(Children(host->pid).empty(),"import does not execute business");
            Command(window,202);Command(window,33000+importedSlot());auto empty=Await(host->pid,L"zBox.PinEmpty",true);Ready(window,200);Require(ReadLightAppData(data,imported).opens==1,"generic usage follows imported ID");Shot(empty,root/L"imported-window.png");
            import(archive.parent_path()/L"import-update.zbox");installed=PluginInstaller::Read(data,imported);Require(installed&&installed->enabled&&installed->version=="1.1.0"&&!IsWindow(empty),"running imported update cooperatively closes and preserves enabled state");Require(ReadLightAppData(data,imported).opens==1,"update keeps statistics");
            Command(window,202);Command(window,34000+importedSlot());Require(!Control(window,355),"imported app settings omit uninstall");Command(window,350);Ready(window,350);installed=PluginInstaller::Read(data,imported);Require(installed&&installed->installed&&!installed->enabled&&ReadLightAppData(data,imported).opens==1,"disable preserves imported registration and data");
            std::cout<<"PASS real host system-picker import, generic entry, running update, disable and data retention\n";Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"import test cooperative exit");std::ofstream(root/L"result.txt")<<"passed\n";return 0;
        }
        auto searchText=[&](const wchar_t* text){auto edit=FindWindowExW(window,nullptr,L"EDIT",nullptr);Require(edit!=nullptr,"search input");Require(SendMessageW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(text))!=0,"search text entry");wchar_t entered[256]{};SendMessageW(edit,WM_GETTEXT,256,reinterpret_cast<LPARAM>(entered));Require(std::wstring(entered)==text,"search text readback");Sleep(300);Ready(window,200);};
        searchText(L"Capture and pin");Shot(window,root/L"search-diagnostic.png");Require(IsWindowVisible(Control(window,12))&&!IsWindowVisible(Control(window,10))&&!IsWindowVisible(Control(window,11)),"English search keeps entry classification");Require(Children(host->pid).empty(),"search does not launch business");Shot(window,root/L"search-entry.png");searchText(L"unmatched-p1-sample");Require(!IsWindowVisible(Control(window,10))&&!IsWindowVisible(Control(window,11))&&!IsWindowVisible(Control(window,12)),"empty search results");Shot(window,root/L"search-empty.png");searchText(L"");
        RECT full{};GetWindowRect(window,&full);auto dpi=GetDpiForWindow(window);std::cout<<"HOST_DPI "<<dpi<<std::endl;SetWindowPos(window,nullptr,0,0,MulDiv(1100,static_cast<int>(dpi),96),MulDiv(760,static_cast<int>(dpi),96),SWP_NOMOVE|SWP_NOZORDER);Sleep(100);Shot(window,root/L"minimum-window.png");SendMessageW(window,WM_SETTINGCHANGE,0,0);SendMessageW(window,WM_THEMECHANGED,0,0);Require(Children(host->pid).empty(),"system appearance messages do not launch business");SetWindowPos(window,nullptr,full.left,full.top,full.right-full.left,full.bottom-full.top,SWP_NOZORDER);Sleep(100);
        Command(window,203);Require(!Control(window,340),"no user import entry");Command(window,200);
        Command(window,12);Sleep(100);Require(Children(host->pid).empty(),"settings entry does not start capture");Shot(window,root/L"capture-pin-settings.png");
        Fixture fixture;std::cout<<"RUN home capture with default enabled state\n";Command(window,200);Sleep(50);Command(window,10);auto overlay=Await(host->pid,L"ZboxScreenshot",true);std::cout<<"RUN copy capture and explicitly pin clipboard\n";Sleep(150);PostMessageW(overlay,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(100,120));PostMessageW(overlay,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(260,220));PostMessageW(overlay,WM_LBUTTONUP,0,MAKELPARAM(260,220));PostMessageW(overlay,WM_COMMAND,107,0);Ready(window,200);Command(window,321);auto pin=Await(host->pid,L"ZboxPin",true);
        Wait([&]{return ReadLightAppData(data,"official.pin").opens==1;},"pin usage persisted");Require(ReadLightAppData(data,"official.screenshot").opens==1,"capture opens persisted");
        std::cout<<"PASS actual host install/explicit enable/home capture/pin/usage chain\n";
        Ready(window,200);DWORD pinPid{};GetWindowThreadProcessId(pin,&pinPid);Handle retainedPin(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pinPid));RECT pinBefore{};GetWindowRect(pin,&pinBefore);std::cout<<"RUN three appearances / two languages in the real host\n";
        for(int theme=0;theme<3;++theme)for(int language=1;language<3;++language){Command(window,203);Choose(window,501,theme);Choose(window,502,language);Shot(window,root/(L"host-theme-"+std::to_wstring(theme)+L"-"+std::to_wstring(language)+L".png"));if(language==1){Command(window,200);Shot(window,root/(L"home-icons-"+std::to_wstring(theme)+L".png"));Command(window,202);Shot(window,root/(L"my-icons-"+std::to_wstring(theme)+L".png"));Command(window,201);Shot(window,root/(L"catalog-icons-"+std::to_wstring(theme)+L".png"));}if(!IsWindow(pin)){DWORD exit{};GetExitCodeProcess(retainedPin.get(),&exit);std::cout<<"PIN_EXIT_CODE "<<exit<<std::endl;}Require(IsWindow(pin),"theme must retain pinned image window");RECT current{};GetWindowRect(pin,&current);Require(EqualRect(&pinBefore,&current),"theme must retain image geometry");}
        Command(window,203);Choose(window,501,0);Choose(window,502,1);std::cout<<"PASS six host appearance/language combinations preserve the same live pin\n";
        Command(window,201);Shot(window,root/L"catalog.png");Command(window,271);Shot(window,root/L"catalog-page-2.png");Command(window,271);Shot(window,root/L"catalog-page-3.png");
        Ready(window,200);Command(window,211);Command(window,342);Ready(window,320);Command(window,320);auto reminder=Await(host->pid,ui::RecoveryWindowClass,true);Shot(reminder,root/L"close-reminder.png");PostMessageW(reminder,WM_KEYDOWN,VK_ESCAPE,0);Wait([&]{return !IsWindow(reminder);},"cancel close");Ready(window,320);Require(IsWindow(pin)&&PluginInstaller::Read(data,"official.pin")->enabled,"cancel preserves image and state");
        Command(window,320);reminder=Await(host->pid,ui::RecoveryWindowClass,true);Command(reminder,IDOK);Ready(window,320);Require(!PluginInstaller::Read(data,"official.pin")->enabled&&!IsWindow(pin),"confirmed disable");Wait([&]{return Children(host->pid).empty();},"all light app processes reclaimed");
        std::cout<<"PASS actual host disable cancellation and confirmed close recycle\n";
        Command(window,320);Ready(window,320);Command(window,342);Ready(window,320);
        std::ofstream phases;if(gdiDiagnostic){phases.open(root/L"gdi-phases.csv");Require(bool(phases),"open phase samples");phases<<"cycle,phase,sample,tick,handles,gdi,user,private_bytes\n";}
        unsigned activation=0;auto phase=[&](unsigned cycle,const char* name){if(!gdiDiagnostic)return;if(gdiTrend&&std::string_view(name)=="closed"){auto values=Sample(host->process.get());phases<<cycle<<",closed_immediate,0,"<<GetTickCount64()<<','<<values.handles<<','<<values.gdi<<','<<values.user<<','<<values.privateBytes<<'\n';}DWORD_PTR result{};Require(SendMessageTimeoutW(window,WM_NULL,0,0,SMTO_ABORTIFHUNG,2000,&result)!=0,"phase UI message barrier");int count=gdiTrend?5:3;for(int sample=0;sample<count;++sample){auto values=Sample(host->process.get());phases<<cycle<<','<<name<<','<<sample<<','<<GetTickCount64()<<','<<values.handles<<','<<values.gdi<<','<<values.user<<','<<values.privateBytes<<'\n';phases.flush();if(sample+1<count)Sleep(50);}};
        auto cycle=[&]{Command(window,200);Ready(window,10);auto index=activation+1;phase(index,"home");auto began=GetTickCount64();auto method=activation++%3;if(method==0)Command(window,10);else {auto control=Control(window,10);Require(control!=nullptr,"home entry control");auto thread=GetWindowThreadProcessId(window,nullptr);SetForegroundWindow(window);Require(AttachThreadInput(GetCurrentThreadId(),thread,TRUE)!=0,"attach keyboard focus");SetFocus(control);GUITHREADINFO focus{sizeof(focus)};auto focused=GetGUIThreadInfo(thread,&focus)&&focus.hwndFocus==control;AttachThreadInput(GetCurrentThreadId(),thread,FALSE);Require(focused,"keyboard activation targets focused entry");auto key=method==1?VK_RETURN:VK_SPACE;PostMessageW(control,WM_KEYDOWN,key,0);PostMessageW(control,WM_KEYUP,key,0);}auto capture=Await(host->pid,L"ZboxScreenshot",true);auto ready=GetTickCount64();phase(index,"capture");PostMessageW(capture,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(100,120));PostMessageW(capture,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(260,220));PostMessageW(capture,WM_LBUTTONUP,0,MAKELPARAM(260,220));PostMessageW(capture,WM_COMMAND,107,0);Ready(window,200);Command(window,321);auto image=Await(host->pid,L"ZboxPin",true);auto shown=GetTickCount64();Ready(window,200);phase(index,"pin_received");Command(window,211);Ready(window,324);phase(index,"pin_settings");Command(window,324);Ready(window,200);Wait([&]{return Children(host->pid).empty()&&!IsWindow(image);},"cycle resources released");phase(index,"closed");return std::pair{ready-began,shown-began};};
        if(gdiDiagnostic){for(int i=0;i<(gdiTrend?33:13);++i)cycle();Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"diagnostic cooperative exit");std::ofstream(root/L"result.txt")<<"phase samples captured; resource acceptance not evaluated\n";std::cout<<"PASS diagnostic phases captured; no resource acceptance claim\n";return 0;}
        for(int i=0;i<3;++i)cycle();HandleInventory(host->process.get(),root/L"handles-before.csv");auto before=Sample(host->process.get());std::ofstream samples(root/L"host-cycles.csv");samples<<"round,overlay_ms,pin_ms,handles,gdi,user,private_bytes\n";
        for(int i=0;i<30;++i){auto [overlayMs,pinMs]=cycle();auto resources=Sample(host->process.get());if(i%5==4)std::cout<<"CYCLE "<<i+1<<" handles="<<resources.handles<<" user="<<resources.user<<std::endl;samples<<i+1<<','<<overlayMs<<','<<pinMs<<','<<resources.handles<<','<<resources.gdi<<','<<resources.user<<','<<resources.privateBytes<<'\n';}
        auto after=Sample(host->process.get());HandleInventory(host->process.get(),root/L"handles-after.csv");std::cout<<"HOST_CYCLES count=30 warmups=3 handles="<<before.handles<<"->"<<after.handles<<" gdi="<<before.gdi<<"->"<<after.gdi<<" user="<<before.user<<"->"<<after.user<<" private="<<before.privateBytes<<"->"<<after.privateBytes<<'\n';        if(after.handles>before.handles||after.gdi>before.gdi||after.user>before.user){
            std::cout<<"RESOURCE_DIAGNOSTIC second block of 30; first block growth remains recorded\n";auto secondBefore=after;
            for(int i=0;i<30;++i){auto [overlayMs,pinMs]=cycle();auto resources=Sample(host->process.get());samples<<i+31<<','<<overlayMs<<','<<pinMs<<','<<resources.handles<<','<<resources.gdi<<','<<resources.user<<','<<resources.privateBytes<<'\n';if(i%5==4)std::cout<<"DIAGNOSTIC_CYCLE "<<i+31<<" handles="<<resources.handles<<" user="<<resources.user<<std::endl;}
            auto settled=Sample(host->process.get());std::cout<<"SECOND_BLOCK handles="<<secondBefore.handles<<"->"<<settled.handles<<" gdi="<<secondBefore.gdi<<"->"<<settled.gdi<<" user="<<secondBefore.user<<"->"<<settled.user<<std::endl;
        }
        Require(after.handles<=before.handles&&after.gdi<=before.gdi&&after.user<=before.user,"host cycle resource growth");
        Command(window,320);Ready(window,320);Command(window,210);Command(window,310);Ready(window,310);std::cout<<"PASS 30 real host cycles and all business disabled for idle baseline\n";
        Command(window,299);Require(WaitForSingleObject(host->process.get(),10000)==WAIT_OBJECT_0,"host cooperative exit");DWORD code{};GetExitCodeProcess(host->process.get(),&code);Require(code==0,"host exit code");Require(Children(host->pid).empty(),"no child remains");std::ofstream(root/L"result.txt")<<"passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';std::ofstream(root/L"result.txt")<<"failed: "<<e.what()<<'\n';return 1;}
}
