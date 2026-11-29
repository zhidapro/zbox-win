#include "../src/pin_adjustment.hpp"
#include <windows.h>
#include <string>
double zoom=1;int opacity=255;
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_MOUSEWHEEL){auto delta=GET_WHEEL_DELTA_WPARAM(wp);if(GetKeyState(VK_CONTROL)<0)opacity=zbox::pin::Opacity(opacity,delta);else zoom=zbox::pin::Zoom(zoom,delta);InvalidateRect(window,nullptr,TRUE);return 0;}
    if(message==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);RECT area{};GetClientRect(window,&area);auto text=L"滚轮：缩放    Ctrl+滚轮：透明度\n缩放："+std::to_wstring(static_cast<int>(zoom*100+0.5))+L"%\n不透明度："+std::to_wstring(static_cast<int>(opacity*100.0/255+0.5))+L"% ("+std::to_wstring(opacity)+L"/255)";DrawTextW(dc,text.c_str(),-1,&area,DT_CENTER|DT_VCENTER|DT_WORDBREAK);EndPaint(window,&ps);return 0;}
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(window,message,wp,lp);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=WindowProc;wc.lpszClassName=L"ZBoxPinAdjustmentFixture";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);if(!RegisterClassW(&wc))return 1;auto window=CreateWindowW(wc.lpszClassName,L"贴图范围隔离验证",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,520,260,nullptr,nullptr,instance,nullptr);if(!window)return 2;ShowWindow(window,show);MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}return 0;}
