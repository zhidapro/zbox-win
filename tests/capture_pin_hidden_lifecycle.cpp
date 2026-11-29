// Exercise the production window procedure using hidden, synthetic windows only.
#define ZBOX_CAPTURE_PIN_TESTING
#define wWinMain capture_pin_unused_entry
#include "../src/screenshot.cpp"
#undef wWinMain
#include <iostream>

void RequireFixture(bool value,const char* message){if(!value)throw std::runtime_error(message);}
HWND NewFixturePin(){
    auto hwnd=CreateWindowExW(0,L"zBox.CapturePin.HiddenFixture",L"",WS_POPUP,0,0,8,8,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    RequireFixture(hwnd!=nullptr,"create hidden pin");
    auto pin=std::make_unique<CapturePinImage>();pin->image=Image(8,8);pin->usage="test";
    SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(pin.release()));capturePins.push_back(hwnd);return hwnd;
}
void ExerciseScreenshotEditor(){
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=OverlayProc;cls.lpszClassName=L"zBox.Screenshot.HiddenFixture";RequireFixture(RegisterClassW(&cls)!=0,"register editor fixture");
    capturePin=false;hasSelection=false;finishing=false;stopping=true;screen=Image(1024,768);monitorRect={0,0,1024,768};
    auto window=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,1024,768,nullptr,nullptr,cls.hInstance,nullptr);RequireFixture(window&&!IsWindowVisible(window),"hidden editor");
    SelectArea({100,100,800,430});ChooseTool(RectTool);Annotation rect{RectTool,{30,30},{150,100}};rect.style=Defaults(RectTool);Add(rect);RequireFixture(applied==1&&!undoStates.empty(),"add history");
    SendMessageW(window,WM_COMMAND,105,0);RequireFixture(applied==0&&!redoStates.empty(),"undo add");SendMessageW(window,WM_COMMAND,106,0);RequireFixture(applied==1,"redo add");
    selectedMark=0;styles[RectTool].size=8;ApplyStyle();RequireFixture(annotations[0].style.size==8,"selected style");SendMessageW(window,WM_COMMAND,105,0);RequireFixture(annotations[0].style.size==2,"undo style");
    selectedMark=0;SendMessageW(window,WM_COMMAND,123,0);RequireFixture(applied==0,"delete mark");SendMessageW(window,WM_COMMAND,105,0);RequireFixture(applied==1,"undo delete");
    RequireFixture(annotationBar.top>selection.bottom&&hintBar.top>=propertyBar.bottom,"toolbar and hint below selection");
    for(auto control:propertyControls){RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&r),2);RequireFixture(r.left>=annotationBar.left&&r.right<=annotationBar.right,"properties remain inside toolbar");}
    DestroyWindow(window);MSG quit{};while(PeekMessageW(&quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE)){}stopping=false;hasSelection=false;ClearHistory();
}
int wmain(int argc,wchar_t**){
    try{
        ComApartment com;INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES|ICC_WIN95_CLASSES};InitCommonControlsEx(&common);ExerciseScreenshotEditor();
        WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=CapturePinProc;cls.lpszClassName=L"zBox.CapturePin.HiddenFixture";
        RequireFixture(RegisterClassW(&cls)!=0,"register pin class");
        cls.lpfnWndProc=ControllerProc;cls.lpszClassName=L"zBox.CapturePin.HiddenController";
        RequireFixture(RegisterClassW(&cls)!=0,"register controller class");
        controller=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);
        RequireFixture(controller!=nullptr,"create controller");capturePin=argc==1;
        cls.lpfnWndProc=CapturePinProc;cls.lpszClassName=L"zBox.CapturePin";
        RequireFixture(RegisterClassW(&cls)!=0,"register production pin class");
        screen=Image(8,8);composed=Image(8,8);monitorRect={0,0,8,8};selection={0,0,8,8};
        capturePinTestUsageFailure=true;bool rejected=false;
        try{OpenCapturePin();}catch(const std::runtime_error&){rejected=true;}
        RequireFixture(rejected,"open usage failure was not injected");
        RequireFixture(capturePins.empty()&&capturePinTestDestroyed==1,"open usage failure retained an orphan image/window");
        capturePinTestUsageFailure=false;capturePinTestDestroyed=0;
        MSG idle{};while(PeekMessageW(&idle,controller,CapturePinIdle,CapturePinIdle,PM_REMOVE)){}
        auto first=NewFixturePin(),second=NewFixturePin();
        RequireFixture(!IsWindowVisible(first)&&!IsWindowVisible(second),"fixture must remain hidden");
        SendMessageW(first,WM_CLOSE,0,0);
        RequireFixture(capturePins.size()==1&&capturePins.front()==second&&IsWindow(second),"first close changed remaining pin");
        MSG message{};RequireFixture(!PeekMessageW(&message,controller,CapturePinIdle,CapturePinIdle,PM_REMOVE),"premature idle");
        RequireFixture(capturePinTestDestroyed==1,"first image not destroyed");
        capturePinTestUsageFailure=true;
        SendMessageW(second,WM_CLOSE,0,0);
        RequireFixture(!IsWindow(second)&&capturePins.empty()&&capturePinTestDestroyed==2,"usage failure prevented pin cleanup");
        RequireFixture(PeekMessageW(&message,controller,CapturePinIdle,CapturePinIdle,PM_REMOVE)!=FALSE,"missing idle message");
        overlay=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,1,1,nullptr,nullptr,cls.hInstance,nullptr);
        RequireFixture(overlay!=nullptr&&!IsWindowVisible(overlay),"create hidden active overlay sentinel");
        DispatchMessageW(&message);RequireFixture(IsWindow(controller),"idle interrupted active overlay");
        DestroyWindow(overlay);overlay=nullptr;PostMessageW(controller,CapturePinIdle,0,0);
        RequireFixture(PeekMessageW(&message,controller,CapturePinIdle,CapturePinIdle,PM_REMOVE)!=FALSE,"missing final idle");
        DispatchMessageW(&message);RequireFixture(!IsWindow(controller),"idle did not destroy controller");
        std::cout<<"PASS editor undo/redo/delete/style history and hidden toolbar geometry; open usage failure rollback, hidden window close ownership, destroy usage failure cleanup, active-overlay idle guard, controller exit\n";
        std::cout<<"NOT TESTED rendering, user input, capture, menu reentrancy or Computer Use\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
