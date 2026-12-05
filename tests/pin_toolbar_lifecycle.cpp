// Hidden, self-owned Win32 windows only; no user image, input or visible UI.
#include <windows.h>
#include <cstdio>
#include <vector>
#include <utility>
std::vector<std::pair<HWND,int>> visibility;
BOOL ProbeShowWindow(HWND window,int command){visibility.emplace_back(window,command);return ShowWindow(window,SW_HIDE);}
unsigned released=0,releaseFailures=0;
BOOL ProbeDeleteObject(HGDIOBJ object){auto result=DeleteObject(object);if(result)++released;else ++releaseFailures;return result;}
unsigned positionCalls=0;
BOOL ProbeSetWindowPos(HWND window,HWND order,int x,int y,int width,int height,UINT flags){
    ++positionCalls;return SetWindowPos(window,order,x,y,width,height,flags);
}
#define DeleteObject ProbeDeleteObject
#define ShowWindow ProbeShowWindow
#define SetWindowPos ProbeSetWindowPos
#define wWinMain pin_original_entry
#include "../src/pin.cpp"
#undef wWinMain
#undef DeleteObject
#undef ShowWindow
#undef SetWindowPos
#include <iostream>
int main(){
    WNDCLASSW ownerClass{};ownerClass.hInstance=GetModuleHandleW(nullptr);ownerClass.lpfnWndProc=DefWindowProcW;ownerClass.lpszClassName=L"zBox.N09.TestOwner";if(!RegisterClassW(&ownerClass)){std::cerr<<"RegisterClass owner failed: "<<GetLastError()<<'\n';return 1;}
    WNDCLASSW barClass{};barClass.hInstance=ownerClass.hInstance;barClass.lpfnWndProc=PinToolbarProc;barClass.lpszClassName=L"ZboxPinToolbar";if(!RegisterClassW(&barClass))return 2;
    Pin first,second;auto owner1=CreateWindowW(ownerClass.lpszClassName,L"",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,ownerClass.hInstance,nullptr);auto owner2=CreateWindowW(ownerClass.lpszClassName,L"",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,ownerClass.hInstance,nullptr);if(!owner1||!owner2)return 3;
    first.toolbar=CreateWindowW(barClass.lpszClassName,L"",WS_POPUP,0,0,10,10,owner1,nullptr,ownerClass.hInstance,&first);second.toolbar=CreateWindowW(barClass.lpszClassName,L"",WS_POPUP,0,0,10,10,owner2,nullptr,ownerClass.hInstance,&second);if(!first.toolbar||!second.toolbar)return 4;
    auto other=second.toolbar;DestroyWindow(owner1);if(first.toolbar||!IsWindow(other))return 5;DestroyWindow(other);if(second.toolbar)return 6;DestroyWindow(owner2);
    WNDCLASSW pinClass{};pinClass.hInstance=ownerClass.hInstance;pinClass.lpfnWndProc=PinProc;pinClass.lpszClassName=L"ZboxPin";if(!RegisterClassW(&pinClass))return 7;
    WNDCLASSW controllerClass{};controllerClass.hInstance=ownerClass.hInstance;controllerClass.lpfnWndProc=ControllerProc;controllerClass.lpszClassName=L"zBox.N09.TestController";if(!RegisterClassW(&controllerClass))return 8;
    controller=CreateWindowW(controllerClass.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,ownerClass.hInstance,nullptr);if(!controller)return 9;
    auto newHiddenPin=[&]{auto p=new Pin;p->width=p->height=1;auto window=CreateWindowW(pinClass.lpszClassName,L"",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,ownerClass.hInstance,p);if(window)windows.push_back(window);return window;};
    auto retired=newHiddenPin();if(!retired)return 15;DestroyWindow(retired);
    auto replacement=newHiddenPin();if(!replacement)return 16;
    MSG queued{};while(PeekMessageW(&queued,controller,0,0,PM_REMOVE))DispatchMessageW(&queued);
    if(!IsWindow(controller)||!IsWindow(replacement)||windows.size()!=1){std::cerr<<"FAIL stale last-window close destroyed replacement pin\n";return 17;}
    DestroyWindow(replacement);
    while(PeekMessageW(&queued,controller,0,0,PM_REMOVE))DispatchMessageW(&queued);
    if(IsWindow(controller)||!windows.empty()){std::cerr<<"FAIL final idle did not close controller\n";return 18;}
    while(PeekMessageW(&queued,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE)){}
    controller=CreateWindowW(controllerClass.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,ownerClass.hInstance,nullptr);if(!controller)return 19;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_BAR_CLASSES};
    if(!InitCommonControlsEx(&controls))return 21;
    WNDCLASSW emptyClass{};emptyClass.hInstance=ownerClass.hInstance;emptyClass.lpfnWndProc=EmptyProc;emptyClass.lpszClassName=L"zBox.PinEmpty";
    if(!RegisterClassW(&emptyClass))return 27;
    const auto fixture=std::filesystem::temp_directory_path()/
        (L"zbox-pin-placement-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if(!std::filesystem::create_directory(fixture))return 28;
    struct RemoveFixture {
        std::filesystem::path path;
        ~RemoveFixture(){std::error_code error;std::filesystem::remove_all(path,error);}
    } cleanup{fixture};
    dataRoot=fixture;
    lastPosition.reset();
    auto workFor=[](HWND window){
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor);
        return monitor.rcWork;
    };
    auto centered=[](const RECT& bounds,const RECT& work){
        return bounds.left==work.left+(work.right-work.left-(bounds.right-bounds.left))/2&&
            bounds.top==work.top+(work.bottom-work.top-(bounds.bottom-bounds.top))/2;
    };
    OpenEmpty();
    RECT emptyBounds{};GetWindowRect(emptyWindow,&emptyBounds);
    const auto work=workFor(emptyWindow);
    if(!centered(emptyBounds,work)){
        std::cerr<<"FAIL first empty pin window is not centered: window "<<emptyBounds.left<<','<<emptyBounds.top<<','<<emptyBounds.right<<','<<emptyBounds.bottom
            <<" work "<<work.left<<','<<work.top<<','<<work.right<<','<<work.bottom<<'\n';return 29;
    }
    const POINT movedTo{work.left+(work.right-work.left)/4,work.top+(work.bottom-work.top)/4};
    SetWindowPos(emptyWindow,nullptr,movedTo.x,movedTo.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    SendMessageW(emptyWindow,WM_EXITSIZEMOVE,0,0);
    DestroyWindow(emptyWindow);
    lastPosition.reset();
    LoadPosition();
    OpenEmpty();
    GetWindowRect(emptyWindow,&emptyBounds);
    if(emptyBounds.left!=movedTo.x||emptyBounds.top!=movedTo.y){std::cerr<<"FAIL empty pin position was not restored\n";return 30;}
    DestroyWindow(emptyWindow);
    OpenImage(Image(480,270),0);
    const auto zoomWindow=windows.back();
    const auto zoomPin=reinterpret_cast<Pin*>(GetWindowLongPtrW(zoomWindow,GWLP_USERDATA));
    if(!zoomPin->toolbar||!zoomPin->zoomSlider)return 22;
    RECT toolbarAnchor{},initial{};
    GetWindowRect(zoomPin->toolbar,&toolbarAnchor);GetWindowRect(zoomWindow,&initial);
    if(initial.left!=movedTo.x||initial.top!=movedTo.y){std::cerr<<"FAIL image pin did not use the last window position\n";return 31;}
    auto moveSlider=[&](int scale){
        SendMessageW(zoomPin->zoomSlider,TBM_SETPOS,FALSE,scale);
        SendMessageW(zoomPin->toolbar,WM_HSCROLL,TB_THUMBTRACK,reinterpret_cast<LPARAM>(zoomPin->zoomSlider));
    };
    for(int scale:{166,10,400,99,250,100}){
        moveSlider(scale);
        RECT bar{},image{};
        GetWindowRect(zoomPin->toolbar,&bar);GetWindowRect(zoomWindow,&image);
        if(!EqualRect(&bar,&toolbarAnchor)||image.top!=initial.top||
            image.left+(image.right-image.left)/2!=initial.left+(initial.right-initial.left)/2||
            zoomPin->zoom!=scale/100.0){std::cerr<<"FAIL slider moved its toolbar or image anchor at "<<scale<<"%\n";return 23;}
        const auto calls=positionCalls;
        moveSlider(scale);
        if(positionCalls!=calls){std::cerr<<"FAIL unchanged slider value resized a window\n";return 24;}
    }
    SetWindowPos(zoomWindow,nullptr,initial.left+40,initial.top+32,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    RECT moved{},afterZoom{};GetWindowRect(zoomPin->toolbar,&moved);
    if(moved.left-toolbarAnchor.left!=40||moved.top-toolbarAnchor.top!=32)return 25;
    SendMessageW(zoomWindow,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0);
    GetWindowRect(zoomPin->toolbar,&afterZoom);
    if(!EqualRect(&moved,&afterZoom)||SendMessageW(zoomPin->zoomSlider,TBM_GETPOS,0,0)!=105)return 26;
    ShowWindow(zoomWindow,SW_SHOWNOACTIVATE);
    ShowWindow(zoomPin->toolbar,SW_SHOWNOACTIVATE);
    SetWindowPos(zoomWindow,nullptr,initial.left,work.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    RECT topImage{},topBar{};
    GetWindowRect(zoomWindow,&topImage);
    GetWindowRect(zoomPin->toolbar,&topBar);
    if(topBar.top<work.top||topBar.bottom+Scale(zoomWindow,8)>topImage.top){
        std::cerr<<"FAIL top-edge toolbar: bar top="<<topBar.top<<" bottom="<<topBar.bottom
            <<" image top="<<topImage.top<<" work top="<<work.top<<'\n';return 34;
    }
    RECT finalPosition{};GetWindowRect(zoomWindow,&finalPosition);
    DestroyWindow(zoomWindow);
    lastPosition.reset();
    LoadPosition();
    if(!lastPosition||lastPosition->x!=finalPosition.left||lastPosition->y!=finalPosition.top){
        std::cerr<<"FAIL image pin did not save its last position\n";return 32;
    }
    lastPosition.reset();
    dataRoot.clear();
    OpenImage(Image(480,270),0);
    const auto firstImage=windows.back();
    RECT imageBounds{};GetWindowRect(firstImage,&imageBounds);
    if(!centered(imageBounds,workFor(firstImage))){
        std::cerr<<"FAIL first image pin is not centered\n";return 33;
    }
    DestroyWindow(firstImage);
    released=0;
    auto before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    HGDIOBJ resources[4]{};for(int i=0;i<2;++i){auto p=new Pin;p->width=p->height=1;p->toolbarBrush=CreateSolidBrush(RGB(1,2,3));p->toolbarFont=CreateFontW(-12,0,0,0,0,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Arial");resources[i*2]=p->toolbarBrush;resources[i*2+1]=p->toolbarFont;auto owner=CreateWindowW(pinClass.lpszClassName,L"",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,ownerClass.hInstance,p);if(!owner)return 10;windows.push_back(owner);p->toolbar=CreateWindowW(barClass.lpszClassName,L"",WS_POPUP,0,0,10,10,owner,nullptr,ownerClass.hInstance,p);if(!p->toolbar)return 11;}
    auto checkVisibility=[&](bool hide){visibility.clear();SetPinsHidden(hide);if(hidden!=hide)return false;for(auto window:windows){auto p=reinterpret_cast<Pin*>(GetWindowLongPtrW(window,GWLP_USERDATA));for(auto target:{window,p->toolbar})if(std::find(visibility.begin(),visibility.end(),std::pair{target,hide?SW_HIDE:SW_SHOWNOACTIVATE})==visibility.end())return false;}return true;};
    if(!checkVisibility(true)||!checkVisibility(false)){std::cerr<<"FAIL image and toolbar visibility diverged\n";return 20;}
    for(auto window:windows)ShowWindow(window,SW_HIDE);for(auto window:windows)if(IsWindowVisible(window))return 12;
    SendMessageW(controller,ParentClosed,0,0);MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){if(message.message==WM_QUIT)break;DispatchMessageW(&message);}
    GdiFlush();auto after=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);if(!windows.empty()||IsWindow(controller)){std::cerr<<"cleanup: windows="<<windows.size()<<" controller="<<IsWindow(controller)<<'\n';return 13;}if(released!=4||releaseFailures){std::cerr<<"DeleteObject success="<<released<<" failure="<<releaseFailures<<'\n';return 14;}std::cout<<"GDI process counts before="<<before<<" after="<<after<<"; four owned releases returned success; residual count unclassified\n";
    std::cout<<"PASS stale-idle restart, final-idle exit, image/toolbar visibility requests, hidden EOF cleanup and owned DeleteObject results\n";return 0;
}
