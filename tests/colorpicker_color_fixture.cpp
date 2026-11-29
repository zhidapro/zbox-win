// Synthetic color swatches. No clipboard, capture, persistence or network access.
#include <windows.h>

LRESULT CALLBACK FixtureProc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_PAINT) {
        PAINTSTRUCT paint{};HDC dc=BeginPaint(window,&paint);RECT client{};GetClientRect(window,&client);
        const int middleX=client.right/2,middleY=client.bottom/2;
        const RECT cells[]={{0,0,middleX,middleY},{middleX,0,client.right,middleY},{0,middleY,middleX,client.bottom},{middleX,middleY,client.right,client.bottom}};
        const COLORREF colors[]={RGB(255,0,0),RGB(0,255,0),RGB(0,0,255),RGB(18,52,86)};
        const wchar_t* labels[]={L"#FF0000  rgb(255, 0, 0)",L"#00FF00  rgb(0, 255, 0)",L"#0000FF  rgb(0, 0, 255)",L"#123456  rgb(18, 52, 86)"};
        SetBkMode(dc,TRANSPARENT);
        for(int i=0;i<4;++i){auto brush=CreateSolidBrush(colors[i]);FillRect(dc,&cells[i],brush);DeleteObject(brush);
            RECT label=cells[i];label.left+=16;label.top+=16;label.right-=16;SetTextColor(dc,i==1?RGB(0,0,0):RGB(255,255,255));
            DrawTextW(dc,labels[i],-1,&label,DT_TOP|DT_LEFT|DT_SINGLELINE|DT_NOPREFIX);}
        EndPaint(window,&paint);return 0;
    }
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=FixtureProc;cls.lpszClassName=L"zBox.ColorFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls))return 1;
    auto window=CreateWindowExW(0,cls.lpszClassName,L"zBox color fixture",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,600,440,nullptr,nullptr,instance,nullptr);
    if(!window)return 1;ShowWindow(window,show);UpdateWindow(window);
    MSG message{};int result=0;while((result=GetMessageW(&message,nullptr,0,0))>0){TranslateMessage(&message);DispatchMessageW(&message);}return result<0?1:static_cast<int>(message.wParam);
}
