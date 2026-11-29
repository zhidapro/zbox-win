// Run each mode in a fresh process. Windows remain hidden, including product toolbars.
#include <windows.h>
#include <iostream>
#include <string>
unsigned deletes=0,deleteFailures=0;
BOOL DiagnosticDelete(HGDIOBJ object){auto ok=DeleteObject(object);if(ok)++deletes;else ++deleteFailures;return ok;}
BOOL DiagnosticShow(HWND window,int){return ShowWindow(window,SW_HIDE);}
#define DeleteObject DiagnosticDelete
#define ShowWindow DiagnosticShow
#define wWinMain pin_original_entry
#include "../src/pin.cpp"
#undef wWinMain
#undef ShowWindow
#undef DeleteObject

DWORD Count(){GdiFlush();return GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);}
void RequireDiagnostic(bool value,const char* error){if(!value)throw std::runtime_error(error);}
int main(int argc,char** argv){
    try{
        RequireDiagnostic(argc==2,"mode required: brush/font/stock/empty/toolbar/resources");std::string mode=argv[1];
        RequireDiagnostic(mode=="brush"||mode=="font"||mode=="stock"||mode=="empty"||mode=="toolbar"||mode=="resources","unknown mode");
        std::cout<<"mode="<<mode<<" process="<<GetCurrentProcessId()<<" entry="<<Count()<<'\n';
        auto instance=GetModuleHandleW(nullptr);
        if(mode=="empty"||mode=="toolbar"){
            WNDCLASSW cls{};cls.hInstance=instance;cls.lpszClassName=L"zBox.PinGdiDiagnostic";cls.lpfnWndProc=mode=="toolbar"?PinProc:DefWindowProcW;
            RequireDiagnostic(RegisterClassW(&cls)!=0,"register owner");
            if(mode=="toolbar"){INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES};RequireDiagnostic(InitCommonControlsEx(&common)!=FALSE,"common controls");cls.lpszClassName=L"ZboxPinToolbar";cls.lpfnWndProc=PinToolbarProc;RequireDiagnostic(RegisterClassW(&cls)!=0,"register toolbar");}
        }
        closing=true;auto baseline=Count();DWORD plateau=0;bool stable=true;unsigned validAfterDelete=0;
        for(int i=0;i<31;++i){auto before=Count();DWORD live=0;
            if(mode=="brush"||mode=="font"){
                HGDIOBJ object=mode=="brush"?static_cast<HGDIOBJ>(CreateSolidBrush(RGB(1,2,3))):static_cast<HGDIOBJ>(CreateFontW(-12,0,0,0,0,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Arial"));
                RequireDiagnostic(object!=nullptr,"resource creation");live=Count();RequireDiagnostic(DiagnosticDelete(object)!=FALSE,"direct resource deletion");GdiFlush();auto type=GetObjectType(object);if(type)++validAfterDelete;std::cout<<"object="<<object<<" post_delete_type="<<type<<'\n';
            }else if(mode=="resources"){
                HGDIOBJ objects[4]{};for(int n=0;n<2;++n){objects[n*2]=CreateSolidBrush(RGB(1,2,3));objects[n*2+1]=CreateFontW(-12,0,0,0,0,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Arial");RequireDiagnostic(objects[n*2]&&objects[n*2+1],"bare resources");}live=Count();for(auto object:objects)RequireDiagnostic(DiagnosticDelete(object)!=FALSE,"bare resources deletion");GdiFlush();std::cout<<"post_delete_types=";for(auto object:objects){auto type=GetObjectType(object);if(type)++validAfterDelete;std::cout<<type<<',';}std::cout<<'\n';
            }else if(mode=="stock"){
                RequireDiagnostic(GetStockObject(DEFAULT_GUI_FONT)!=nullptr,"stock font");live=Count();
            }else{
                Pin* p=nullptr;if(mode=="toolbar"){p=new Pin;p->width=p->height=1;}
                auto window=CreateWindowW(L"zBox.PinGdiDiagnostic",L"",WS_OVERLAPPED,0,0,10,10,nullptr,nullptr,instance,p);
                RequireDiagnostic(window!=nullptr,"owner creation");HBRUSH brush{};HFONT font{};HWND toolbar{};
                if(p){windows.push_back(window);CreateControls(window,*p);brush=p->toolbarBrush;font=p->toolbarFont;toolbar=p->toolbar;RequireDiagnostic(toolbar&&brush&&font,"toolbar resources");RequireDiagnostic(!IsWindowVisible(toolbar),"toolbar became visible");}
                RequireDiagnostic(!IsWindowVisible(window),"owner became visible");live=Count();
                RequireDiagnostic(DestroyWindow(window)!=FALSE,"owner destruction");GdiFlush();
                RequireDiagnostic(!IsWindow(window)&&(!toolbar||!IsWindow(toolbar)),"window remains alive");
                if(brush&&GetObjectType(brush))++validAfterDelete;if(font&&GetObjectType(font))++validAfterDelete;RequireDiagnostic(windows.empty(),"product window registry not empty");
            }
            auto after=Count();if(i==0)plateau=after;else if(after!=plateau)stable=false;
            std::cout<<"round="<<i<<" before="<<before<<" live="<<live<<" after="<<after<<" deletes="<<deletes<<" deleteFailures="<<deleteFailures<<'\n';
        }
        RequireDiagnostic(stable,"post-destroy count changed after first iteration");RequireDiagnostic(deleteFailures==0,"product DeleteObject failure");
        std::cout<<"initial_baseline="<<baseline<<" first_retained="<<plateau<<" initial_delta="<<static_cast<int>(plateau)-static_cast<int>(baseline)<<" repeat_rounds=30 repeat_stable=true valid_after_delete="<<validAfterDelete<<'\n';
        std::cout<<"DIAGNOSTIC ONLY: first retained objects are reported, not classified as leak-free\n";
        if(validAfterDelete){std::cerr<<"FAIL strict invalid-handle check retained (including bare API controls)\n";return 2;}return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
