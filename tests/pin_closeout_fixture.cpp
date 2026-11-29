// Synthetic pixels and the actual product window procedures; no clipboard or user data.
#define wWinMain pin_original_entry
#include "../src/pin.cpp"
#undef wWinMain

namespace {
void FixtureImage(){Image image(160,100);for(size_t i=0;i<image.pixels.size();i+=4){image.pixels[i]=160;image.pixels[i+1]=90;image.pixels[i+2]=30;image.pixels[i+3]=255;}OpenImage(std::move(image),0);}
LRESULT CALLBACK FixtureProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_CREATE){CreateWindowW(L"BUTTON",L"Hide / show images + toolbars",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,15,15,290,32,hwnd,reinterpret_cast<HMENU>(1),GetModuleHandleW(nullptr),nullptr);CreateWindowW(L"BUTTON",L"Add synthetic image",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,15,58,290,32,hwnd,reinterpret_cast<HMENU>(2),GetModuleHandleW(nullptr),nullptr);return 0;}
    if(msg==WM_COMMAND&&HIWORD(wp)==BN_CLICKED){if(LOWORD(wp)==1)SetPinsHidden(!hidden);if(LOWORD(wp)==2)FixtureImage();return 0;}
    // Keep this test controller open when its final synthetic image is closed.
    if(msg==PinIdle)return 0;
    return ControllerProc(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    try{ComApartment com;INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES};InitCommonControlsEx(&common);
        WNDCLASSW cls{};cls.hInstance=instance;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpfnWndProc=PinProc;cls.lpszClassName=L"ZboxPin";if(!RegisterClassW(&cls))return 1;
        cls.lpfnWndProc=PinToolbarProc;cls.lpszClassName=L"ZboxPinToolbar";if(!RegisterClassW(&cls))return 2;
        cls.lpfnWndProc=FixtureProc;cls.lpszClassName=L"zBox.PinCloseoutFixture";if(!RegisterClassW(&cls))return 3;
        controller=CreateWindowW(cls.lpszClassName,L"zBox product pin closeout fixture",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,500,350,340,145,nullptr,nullptr,instance,nullptr);if(!controller)return 4;
        ShowWindow(controller,SW_SHOWNORMAL);FixtureImage();ShowWindow(controller,SW_SHOWNORMAL);auto result=PinMessageLoop();ui::ClearImages();return result;
    }catch(...){return 5;}
}
