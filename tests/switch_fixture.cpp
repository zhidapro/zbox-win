#include <windows.h>
#include <string>
LRESULT CALLBACK FixtureProc(HWND window,UINT message,WPARAM wp,LPARAM lp){if(message==WM_TIMER&&wp==1){DestroyWindow(window);return 0;}if(message==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(window,message,wp,lp);}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=FixtureProc;cls.lpszClassName=L"zBox.SwitchOwnedFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);if(!RegisterClassW(&cls))return 2;
    auto title=L"zBox isolated switch fixture · "+std::to_wstring(GetCurrentProcessId());auto window=CreateWindowExW(0,cls.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,420,240,nullptr,nullptr,instance,nullptr);if(!window)return 3;
    SetTimer(window,1,180000,nullptr);ShowWindow(window,SW_SHOW);UpdateWindow(window);MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}return static_cast<int>(message.wParam);
}
