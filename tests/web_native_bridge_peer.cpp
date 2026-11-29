// Synthetic peer for the isolated WebView bridge fixture; no clipboard access.
#include "../src/native_endpoint.hpp"
#include "web_native_bridge_fixture.hpp"

using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+81,ParentClosed=WM_APP+82;
std::unique_ptr<NativeEndpoint> endpoint;
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==Request){
        auto request=endpoint->Take(lp);
        if(request->action=="context")return 0;
        if(request->action=="stop"){endpoint->Reply(*request);DestroyWindow(window);return 0;}
        if(request->action=="dirty"){Sleep(5000);endpoint->Reply(*request,{{"status","accepted"}});return 0;}
        if(request->action=="clipboard"){Sleep(5000);endpoint->Reject(*request,"fixture_clipboard_disabled","Synthetic clipboard disabled.");return 0;}
    }
    if(message==ParentClosed){DestroyWindow(window);return 0;}
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
}
int wmain(){
    try{
        if(!NativeEndpoint::Requested())return 2;
        WNDCLASSW cls{};cls.lpfnWndProc=WindowProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"zBox.WebNativeBridgePeer";
        if(!RegisterClassW(&cls))return 3;
        HWND window=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);if(!window)return 4;
        endpoint=std::make_unique<NativeEndpoint>(window,Request,ParentClosed,WebBridgeFixtureManifest());
        MSG message{};int result=0;while((result=GetMessageW(&message,nullptr,0,0))>0){TranslateMessage(&message);DispatchMessageW(&message);}
        endpoint.reset();return result<0?5:static_cast<int>(message.wParam);
    }catch(...){return 6;}
}
