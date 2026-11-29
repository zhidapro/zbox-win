// Test-only binary: even accidental click/Enter cannot open the system clipboard.
#include <windows.h>
#include <cstdio>
#include <iterator>
BOOL WINAPI RefuseClipboard(HWND) { return FALSE; }
int WINAPI TraceHintText(HDC dc,LPCWSTR text,int length,LPRECT rect,UINT flags) {
    RECT before=*rect,clip{};GetClipBox(dc,&clip);TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
    int result=DrawTextW(dc,text,length,rect,flags);
    wchar_t path[32768]{};DWORD count=GetEnvironmentVariableW(L"ZBOX_COLORPICKER_LAYOUT_LOG",path,static_cast<DWORD>(std::size(path)));
    if(count&&count<std::size(path)){
        HANDLE file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file!=INVALID_HANDLE_VALUE){char line[300]{};int n=std::snprintf(line,sizeof(line),"calc=%d before=%ld,%ld,%ld,%ld after=%ld,%ld,%ld,%ld clip=%ld,%ld,%ld,%ld fontheight=%ld result=%d\n",(flags&DT_CALCRECT)!=0,before.left,before.top,before.right,before.bottom,rect->left,rect->top,rect->right,rect->bottom,clip.left,clip.top,clip.right,clip.bottom,metrics.tmHeight,result);DWORD written{};if(n>0&&n<static_cast<int>(sizeof(line)))WriteFile(file,line,static_cast<DWORD>(n),&written,nullptr);CloseHandle(file);}
    }
    return result;
}
#define OpenClipboard RefuseClipboard
#define DrawTextW TraceHintText
#include "../src/colorpicker.cpp"
