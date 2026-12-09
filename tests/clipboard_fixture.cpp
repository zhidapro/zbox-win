#include "image.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include <fstream>
using namespace zbox;
namespace {
HWND target{},source{},password{},rememberedFocus{};std::filesystem::path folder;HFONT font{};
bool delayedFocus=false;
void Put(HWND owner,UINT format,const void* bytes,size_t count){auto memory=GlobalAlloc(GMEM_MOVEABLE,count);Check(memory!=nullptr,"allocate");auto p=GlobalLock(memory);memcpy(p,bytes,count);GlobalUnlock(memory);if(!OpenClipboard(owner)){GlobalFree(memory);throw std::runtime_error("clipboard busy");}EmptyClipboard();if(!SetClipboardData(format,memory)){CloseClipboard();GlobalFree(memory);throw std::runtime_error("clipboard write");}CloseClipboard();}
LRESULT CALLBACK Proc(HWND w,UINT m,WPARAM wp,LPARAM lp){try{
    if(m==WM_ACTIVATE){
        KillTimer(w,1);
        if(LOWORD(wp)==WA_INACTIVE)rememberedFocus=GetFocus();
        else if(IsChild(w,rememberedFocus)){
            if(delayedFocus){SetFocus(w);SetTimer(w,1,220,nullptr);}
            else SetFocus(rememberedFocus);
        }
        return 0;
    }
    if(m==WM_TIMER&&wp==1){KillTimer(w,1);if(GetFocus()==w)SetFocus(rememberedFocus);return 0;}
    if(m==WM_CREATE){
        delayedFocus=Argument(L"--delayed-focus")==L"1";
        source=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"zBox Clipboard QA — 中文文本 A\r\nSecond line: 12345",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL,20,40,660,90,w,reinterpret_cast<HMENU>(101),nullptr,nullptr);
        target=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,20,210,660,150,w,reinterpret_cast<HMENU>(102),nullptr,nullptr);
        password=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_PASSWORD,20,405,420,30,w,reinterpret_cast<HMENU>(103),nullptr,nullptr);
        font=Font(14);for(auto edit:{source,target,password})SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
        Button(w,1,L"Copy text A",20,145,110,34);Button(w,2,L"Copy text B",140,145,110,34);Button(w,3,L"Copy image",260,145,110,34);Button(w,4,L"Copy files",380,145,110,34);Button(w,5,L"Reset target",500,145,110,34);Button(w,6,L"Move test file",460,405,150,34);return 0;
    }
    if(m==WM_COMMAND){switch(LOWORD(wp)){
        case 1:case 2:{auto value=LOWORD(wp)==1?L"zBox Clipboard QA — 中文文本 A\r\nSecond line: 12345":L"zBox Clipboard QA — 文本 B";Put(w,CF_UNICODETEXT,value,(wcslen(value)+1)*sizeof(wchar_t));break;}
        case 3:{Image picture(640,360);for(UINT y=0;y<picture.height;++y)for(UINT x=0;x<picture.width;++x){auto p=&picture.pixels[(size_t(y)*picture.width+x)*4];p[0]=x<320?235:35;p[1]=x<320?130:195;p[2]=x<320?35:245;p[3]=y<180?255:128;}Check(CopyImage(w,picture),"copy image");break;}
        case 4:{std::wstring paths=(folder/L"original.txt").wstring()+L'\0'+(folder/L"original-folder").wstring()+L'\0'+L'\0';std::vector<BYTE> data(sizeof(DROPFILES)+paths.size()*2);auto drop=reinterpret_cast<DROPFILES*>(data.data());drop->pFiles=sizeof(DROPFILES);drop->fWide=TRUE;memcpy(data.data()+sizeof(DROPFILES),paths.data(),paths.size()*2);Put(w,CF_HDROP,data.data(),data.size());break;}
        case 5:SetWindowTextW(target,L"");SetFocus(target);break;
        case 6:if(std::filesystem::exists(folder/L"original.txt"))std::filesystem::rename(folder/L"original.txt",folder/L"moved.txt");break;
    }return 0;}
    if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);RECT r{};GetClientRect(w,&r);Fill(dc,r,RGB(247,249,252));Text(dc,L"Synthetic source text",{20,8,680,36});Text(dc,L"Paste target (never auto-send)",{20,180,680,210});Text(dc,L"Synthetic password field — no real credentials",{20,370,680,400});EndPaint(w,&ps);return 0;}
    if(m==WM_DESTROY){PostQuitMessage(0);return 0;}
}catch(const std::exception& e){MessageBoxW(w,Wide(e.what()).c_str(),L"Fixture error",MB_OK);}return DefWindowProcW(w,m,wp,lp);}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){ComApartment com;folder=ExeDirectory()/L"fixtures/clipboard-ui-input";std::filesystem::create_directories(folder/L"original-folder");std::ofstream(folder/L"original.txt")<<"Synthetic clipboard acceptance file";WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=L"ZBox.Clipboard.OwnedFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);auto w=CreateWindowExW(0,cls.lpszClassName,L"zBox Clipboard QA — synthetic data",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,720,500,nullptr,nullptr,instance,nullptr);ShowWindow(w,SW_SHOW);auto result=MessageLoop();DeleteObject(font);return result;}
