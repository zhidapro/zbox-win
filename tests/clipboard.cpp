#include "clipboard_history.hpp"
#include "clipboard_pointer.hpp"
#include "plugin_session.hpp"
#include "initialization_plan.hpp"
#include <fstream>
#include <iostream>
#include <string_view>
#include <winsqlite/winsqlite3.h>
using namespace zbox;
namespace fs=std::filesystem;
using namespace zbox::clipboard;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class F> void Reject(F action,const char* message){bool failed=false;try{action();}catch(...){failed=true;}Require(failed,message);}
void CheckPointerEvents(){
    RAWINPUT event{};
    event.header.dwType=RIM_TYPEMOUSE;
    constexpr DWORD panel=100,other=200;
    for(auto button:{RI_MOUSE_LEFT_BUTTON_DOWN,RI_MOUSE_RIGHT_BUTTON_DOWN,RI_MOUSE_MIDDLE_BUTTON_DOWN,
                     RI_MOUSE_BUTTON_4_DOWN,RI_MOUSE_BUTTON_5_DOWN}){
        event.data.mouse.usButtonFlags=static_cast<USHORT>(button);
        Require(!OutsidePress(event,panel,[&]{return panel;}),"click in the clipboard process keeps history open");
        Require(OutsidePress(event,panel,[&]{return other;}),"outside press dismisses history without activation");
    }
    bool hitTest=false;
    auto resolve=[&]{hitTest=true;return other;};
    for(auto flags:{0,RI_MOUSE_LEFT_BUTTON_UP,RI_MOUSE_RIGHT_BUTTON_UP,RI_MOUSE_MIDDLE_BUTTON_UP,
                    RI_MOUSE_BUTTON_4_UP,RI_MOUSE_BUTTON_5_UP,RI_MOUSE_WHEEL,RI_MOUSE_HWHEEL}){
        event.data.mouse.usButtonFlags=static_cast<USHORT>(flags);
        Require(!OutsidePress(event,panel,resolve),"motion, scrolling or release must not close history");
    }
    event.header.dwType=RIM_TYPEKEYBOARD;
    event.data.mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_DOWN;
    Require(!OutsidePress(event,panel,resolve)&&!hitTest,"no hit testing on unrelated input");
}
HWND CheckHistoryScrolling(DWORD pid){
    struct Search {DWORD pid;HWND panel{};} search{pid};
    EnumWindows([](HWND window,LPARAM param)->BOOL{
        auto& state=*reinterpret_cast<Search*>(param);
        DWORD pid{};
        GetWindowThreadProcessId(window,&pid);
        wchar_t name[64]{};
        GetClassNameW(window,name,64);
        if(pid!=state.pid||std::wstring_view(name)!=L"ZBox.Clipboard.Panel"||!IsWindowVisible(window))return TRUE;
        state.panel=window;
        return FALSE;
    },reinterpret_cast<LPARAM>(&search));
    Require(search.panel!=nullptr,"clipboard history panel is visible");
    Require((GetWindowLongPtrW(search.panel,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_APPWINDOW))==WS_EX_TOOLWINDOW,
        "clipboard history has no taskbar button");
    auto bar=FindWindowExW(search.panel,nullptr,L"ScrollBar",nullptr);
    Require(bar&&IsWindowVisible(bar)&&!(GetWindowLongPtrW(search.panel,GWL_STYLE)&WS_HSCROLL),
        "clipboard history uses a themed child scrollbar");
    RECT track{};
    GetClientRect(bar,&track);
    const int start=Scale(bar,36),end=start+Scale(bar,80);
    const auto pointer=[&](UINT message,WPARAM buttons,int x){
        DWORD_PTR result{};
        Require(SendMessageTimeoutW(bar,message,buttons,MAKELPARAM(x,track.bottom/2),
            SMTO_ABORTIFHUNG,1500,&result)!=0,"clipboard scrollbar mouse message");
    };
    pointer(WM_LBUTTONDOWN,MK_LBUTTON,start);
    pointer(WM_MOUSEMOVE,MK_LBUTTON,end);
    Require(GetScrollPos(bar,SB_CTL)>0,"dragging the history thumb scrolls horizontally");
    pointer(WM_MOUSEMOVE,MK_LBUTTON,start);
    pointer(WM_LBUTTONUP,0,start);
    pointer(WM_MOUSEMOVE,0,end);
    Require(GetScrollPos(bar,SB_CTL)==0,"history thumb returns to zero and stops on release");
    const int page=track.right-Scale(bar,36);
    pointer(WM_LBUTTONDOWN,MK_LBUTTON,page);
    pointer(WM_LBUTTONUP,0,page);
    Require(GetScrollPos(bar,SB_CTL)>0,"clicking the history track pages horizontally");
    return search.panel;
}
void CheckPanelSearch(HWND panel){
    auto edit=GetDlgItem(panel,1),bar=FindWindowExW(panel,nullptr,L"ScrollBar",nullptr);
    Require(edit&&bar&&IsWindowVisible(bar),"visible history search and scrollbar");
    auto setQuery=[&](const wchar_t* query){
        DWORD_PTR result{};
        Require(SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(query),SMTO_ABORTIFHUNG,2000,&result)
                &&result&&IsWindowVisible(panel),"typing in history does not dismiss the panel");
    };
    setQuery(L"Scroll test 21");
    Require(!IsWindowVisible(bar),"one matching record fits without scrolling");
    setQuery(L"");
    Require(IsWindowVisible(bar)&&GetScrollPos(bar,SB_CTL)==0,"clearing search restores full history at the start");
}
void CheckOutsideClick(HWND panel){
    WNDCLASSW cls{};
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=L"ZBox.Clipboard.NoActivateFixture";
    cls.lpfnWndProc=[](HWND w,UINT m,WPARAM wp,LPARAM lp)->LRESULT{
        if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(m==WM_LBUTTONDOWN)SetWindowLongPtrW(w,GWLP_USERDATA,1);
        return DefWindowProcW(w,m,wp,lp);
    };
    Require(RegisterClassW(&cls)!=0,"register non-activating click target");
    POINT cursor{};
    Require(GetCursorPos(&cursor),"save cursor");
    RECT bounds{};
    Require(GetWindowRect(panel,&bounds),"history bounds");
    auto outside=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,cls.lpszClassName,L"",
        WS_POPUP,bounds.left+24,bounds.top-12,24,12,nullptr,nullptr,cls.hInstance,nullptr);
    Require(outside!=nullptr,"create non-activating click target");
    struct Cleanup{HWND w;POINT p;~Cleanup(){DestroyWindow(w);SetCursorPos(p.x,p.y);}} cleanup{outside,cursor};
    const auto click=[](HWND target){
        RECT rect{};
        Require(GetWindowRect(target,&rect),"click target bounds");
        POINT point{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
        Check(SetCursorPos(point.x,point.y),"position cursor on clipboard fixture");
        Require(WindowFromPoint(point)==target,"click lands on fixture");
        INPUT input[2]{};
        input[0].type=input[1].type=INPUT_MOUSE;
        input[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
        input[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
        Require(SendInput(2,input,sizeof(INPUT))==2,"send mouse click");
    };
    auto search=GetDlgItem(panel,1);
    click(search);
    GUITHREADINFO info{sizeof(info)};
    const auto thread=GetWindowThreadProcessId(panel,nullptr);
    const auto focusDeadline=GetTickCount64()+2000;
    while(GetTickCount64()<focusDeadline&&GetGUIThreadInfo(thread,&info)&&info.hwndFocus!=search)Sleep(10);
    Require(info.hwndFocus==search&&IsWindowVisible(panel),"inside click focuses search without closing history");
    ShowWindow(outside,SW_SHOWNOACTIVATE);
    click(outside);
    const auto deadline=GetTickCount64()+2000;
    while(GetTickCount64()<deadline&&(IsWindowVisible(panel)||!GetWindowLongPtrW(outside,GWLP_USERDATA))){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))DispatchMessageW(&msg);
        Sleep(10);
    }
    Require(GetWindowLongPtrW(outside,GWLP_USERDATA)&&GetForegroundWindow()!=outside,"outside click delivered without activation");
    Require(!IsWindowVisible(panel),"click without a foreground change dismisses history");
}
void TestSearch(){
    std::vector<Record> records;
    for(int i=0;i<1000;++i){
        Record item{std::to_string(i),"text",std::string(1600,'x'),"",std::string(64,'a')};
        if(i%5==0)item.text+="匹配 Search";
        records.push_back(std::move(item));
    }
    records.push_back({"file","files","","",std::string(64,'b'),"",{"C:\\Private\\Search.txt"}});
    SearchIndex index;
    auto hits=index.Filter(records,"all",L"sEarCH");
    Require(hits.size()==201&&hits.back()==1000,"large mixed search");
    for(size_t i=0;i<200;++i)Require(hits[i]==i*5,"search preserves history order");
    Require(index.Filter(records,"text",L"匹配").size()==200,"Unicode cached text search");
    Require(index.Filter(records,"files",L"Private").empty(),"folder name not searched");
    Require(index.Filter(records,"files",L"txt")==std::vector<size_t>{1000},"filename search");
    records.back().files={"C:\\Private\\Changed.png"};
    records.back().digest=std::string(64,'c');
    Require(index.Filter(records,"files",L"txt").empty(),"relinked files invalidate cache");
    Require(index.Filter(records,"files",L"png").size()==1,"relinked files found");
    index.Clear();
    Require(index.Filter(records,"all",L"").size()==1001,"clear and empty query");
    Require(index.Filter(records,"image",L"").empty(),"category with no rows");
}
int main(int argc,char** argv){try{
    const bool logicOnly=argc==2&&std::string_view(argv[1])=="--logic";
    if(argc!=1&&!logicOnly)return 2;
    TestSearch();
    CheckPointerEvents();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ComApartment com;auto root=fs::temp_directory_path()/(L"zbox-clipboard-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));fs::create_directories(root/L"data");fs::create_directory(root/L"staging");
    auto now=Now();Record text{NewID(),"text","Chinese 中文\nquotes \" \\ tab\t","",std::string(64,'a'),"C:\\Test.exe",{},now};
    auto decoded=Decode(Encode({text}));Require(decoded.size()==1&&decoded[0].text==text.text,"Unicode serialization");
    Reject([&]{Decode(Encode({text,text}));},"duplicate ID rejection");auto invalid=text;invalid.kind="unknown";Reject([&]{Decode(Encode({invalid}));},"unknown kind rejection");invalid.kind="image";invalid.image="../outside.png";Reject([&]{Decode(Encode({invalid}));},"cache traversal rejection");
    auto old=text;old.id=NewID();old.date=now-8ull*86400000;auto picture=text;picture.id=NewID();picture.kind="image";picture.image=picture.id+".png";auto second=picture;second.id=NewID();second.image=second.id+".png";
    auto kept=Retain({picture,second,text,old},{7,100,1},now,{{picture.image,700000},{second.image,700000}});Require(kept.size()==2&&kept[1].id==text.id,"age and cache quota preserve text");Require(Retain({text,old},{30,1,512},now,{}).size()==1,"record count limit");Require(Retain({picture,text},{30,100,512},now,{}).size()==1,"missing image pruning");
    Require(Blocked("c:\\test.exe",{"C:\\Test.exe"})&&!Blocked("c:\\other.exe",{"C:\\Test.exe"})&&Blocked("",{"C:\\Test.exe"}),"blacklist boundary");Require(Option({{"days","invalid"}},"days",30,{7,30})==30,"invalid setting default");
    auto storage=root/L"data/business/official.clipboard";
    fs::create_directories(storage/L"images");
    auto historyFile=storage/L"history.sqlite",legacyFile=storage/L"history.json";
    auto imagePath=storage/L"images"/Wide(picture.image);
    Image image(32,16);
    for(size_t i=0;i<image.pixels.size();i+=4){image.pixels[i]=20;image.pixels[i+1]=80;image.pixels[i+2]=160;image.pixels[i+3]=127;}
    SavePng(image,imagePath);
    std::ofstream(legacyFile,std::ios::binary)<<Encode({picture,text,old});
    {
        History history(root/L"data");
        Require(history.Snapshot()->size()==3&&fs::exists(historyFile)&&!fs::exists(legacyFile),"legacy JSON migrates once");
        auto thumb=Thumbnail(imagePath,16);
        Require(thumb.width==16&&thumb.height==8&&thumb.pixels[3]==127,"thumbnail size and alpha");
        history.Remove(picture.id);
        Require(!fs::exists(imagePath),"owned image cache removed");
        history.Used(old.id);
        Require(history.Snapshot()->front().id==old.id,"used record reorders");
    }
    std::shared_ptr<const std::vector<Record>> expectedReload;
    {
        History history(root/L"data");
        auto before=history.Snapshot();
        Require(before->size()==2&&before->front().id==old.id,"durable history reload");
        sqlite3* concurrent{};
        Require(sqlite3_open_v2(Utf8(historyFile.wstring()).c_str(),&concurrent,SQLITE_OPEN_READWRITE,nullptr)==SQLITE_OK,"test index connection");
        std::unique_ptr<sqlite3,decltype(&sqlite3_close)> lock(concurrent,sqlite3_close);
        Require(sqlite3_exec(lock.get(),"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)==SQLITE_OK,"test index lock");
        Captured sample;sample.record=text;sample.record.id=NewID();sample.record.text="new captured text";
        Reject([&]{history.Insert(sample);},"locked insert must fail");
        Reject([&]{history.Remove(text.id);},"locked persistence must fail");
        Require(history.Snapshot()==before,"failed write preserves the visible history");
        sqlite3_exec(lock.get(),"ROLLBACK",nullptr,nullptr,nullptr);
        history.Remove(text.id);
        Require(history.Snapshot()->size()==1,"retry commits after the competing writer releases");
        history.Insert(sample);
        auto inserted=history.Snapshot();
        Require(inserted->size()==2&&inserted->front().id==sample.record.id,"retry inserts at front");
        sample.record.id=NewID();sample.record.date+=1;sample.record.source="changed";
        history.Insert(sample);
        auto repeated=history.Snapshot();
        Require(repeated->size()==2&&repeated->front().id==inserted->front().id&&
                repeated->front().source=="changed"&&repeated->front().date==inserted->front().date+1&&
                inserted->front().source!=repeated->front().source,"duplicate updates only its metadata and preserves earlier snapshot");
        expectedReload=repeated;
    }
    {
        History reopened(root/L"data");
        Require(*reopened.Snapshot()==*expectedReload,"insert and repeat survive reload");
    }
    auto sentinel=root/L"data/business/official.clipboard/images/user-original.txt";std::ofstream(sentinel)<<"preserve";
    {History history(root/L"data");history.Clear();Require(history.Snapshot()->empty()&&fs::exists(sentinel),"clear preserves non-cache files");}
    HostCompatibility host{"0.1.0","windows-x86_64",1};auto package=PreparePluginPackage(ExeDirectory()/L"Bundled/official.clipboard.zhplugin",root/L"staging",host,PackageSource::Bundled);const auto& manifest=package.Manifest();Require(manifest.id==ID&&manifest.background&&manifest.background->action=="listen"&&manifest.background->enabledSetting=="collectionEnabled","background manifest");for(auto& action:manifest.actions)Require(!action.agentCallable,"clipboard is not agent callable");
    auto plan=PlanInitialization({std::cref(package)},host);Require(std::any_of(plan.apps.begin(),plan.apps.end(),[](const auto& app){return app.id==ID&&app.payload==PayloadReadiness::Compatible;}),"fresh initialization includes the clipboard payload");
    auto installed=PluginInstaller::Install(package,root/L"data",host,InstallIntent::Install);Require(!installed.enabled,"install does not enable collection");Reject([&]{InstalledNativeSession::Start(root/L"data",ID,host);},"disabled launch denied");
    {
        History seed(root/L"data");
        for(int i=0;i<22;++i){
            Captured row;row.record=text;
            row.record.id=NewID();
            row.record.text="Scroll test "+std::to_string(i);
            row.record.date=Now()+i;
            seed.Insert(row);
        }
    }
    PluginInstaller::SetEnabled(root/L"data",ID,true);InstalledNativeSupervisor supervisor(root/L"data",host);auto pid=supervisor.Start(ID,{{"language","zh-CN"},{"skin","clear-sky"},{"theme","light"},{"dataRoot",Utf8((root/L"data").wstring())}});Require(pid!=0,"native process startup");Require(!supervisor.Call(ID,"open").result.ok,"open before listener rejected");Require(supervisor.Call(ID,"listen").result.ok&&supervisor.Call(ID,"listen").result.ok,"repeat listener registration");Require(supervisor.Call(ID,"settings").result.ok,"settings reload");
    Require(supervisor.Call(ID,"open").result.ok,"open clipboard fixture");
    auto panel=CheckHistoryScrolling(pid);
    CheckPanelSearch(panel);
    Require(supervisor.Call(ID,"open").result.ok&&!IsWindowVisible(panel),"toggle closes history");
    Require(supervisor.Call(ID,"open").result.ok&&IsWindowVisible(panel),"toggle reopens history");
    std::cout<<"PASS synthetic pointer decisions, native panel search, clear, close and reopen\n";
    std::exception_ptr outsideClickError;
    if(!logicOnly){
        try{
            CheckOutsideClick(panel);
            Require(supervisor.Call(ID,"open").result.ok&&IsWindowVisible(panel),"reopen after outside click");
            std::cout<<"PASS desktop click inside and outside the clipboard panel\n";
        }catch(...){outsideClickError=std::current_exception();}
    }
    supervisor.UpdateContext(ID,{{"language","en"},{"skin","minimal"},{"theme","dark"},{"dataRoot",Utf8((root/L"data").wstring())}});Require(!supervisor.Disable(ID).state.enabled,"disable stops native collector");PluginInstaller::Uninstall(root/L"data",ID);Require(fs::exists(sentinel)&&fs::exists(historyFile),"uninstall retains history and originals");
    if(outsideClickError){
        std::cout<<"PASS history, native listener, panel scrolling, disable and uninstall retention before reporting click failure\n";
        std::rethrow_exception(outsideClickError);
    }
    std::cout<<"PASS clipboard serialization, validation, retention, cache quota, blacklist, durable writes, failure preservation, package, disabled launch, native listener, settings, context, disable and uninstall retention\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
