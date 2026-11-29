#include "input_source_core.hpp"
#include "input_source_editor.hpp"
#include <imm.h>
#include <wrl/client.h>
#include <fstream>
#include <sstream>
#include <iomanip>
using namespace zbox;
using Microsoft::WRL::ComPtr;
namespace {
HWND edit,profileLabel;HKL original{},temporary{};bool loaded=false;DWORD loadError=0;
ComPtr<ITfInputProcessorProfileMgr> profiles;TF_INPUTPROCESSORPROFILE originalProfile{};bool hadOriginalProfile=false;
std::vector<inputsource::Source> sources;
std::string ProfileID(const TF_INPUTPROCESSORPROFILE& value){if(value.dwProfileType!=TF_PROFILETYPE_INPUTPROCESSOR)return {};wchar_t clsid[40]{},guid[40]{};StringFromGUID2(value.clsid,clsid,40);StringFromGUID2(value.guidProfile,guid,40);std::ostringstream text;text<<"tip:"<<std::hex<<std::setw(8)<<std::setfill('0')<<value.langid<<":"<<Utf8(clsid)<<":"<<Utf8(guid);return text.str();}
std::string ReadProfile(){TF_INPUTPROCESSORPROFILE current{};return profiles&&profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&current)==S_OK?ProfileID(current):std::string{};}
void Update(HWND w){
    auto id=ReadProfile();auto layout=GetKeyboardLayout(GetCurrentThreadId());
    auto found=std::find_if(sources.begin(),sources.end(),[&](const auto& source){return source.id==id&&source.language==LOWORD(reinterpret_cast<UINT_PTR>(layout));});
    std::wstring name=found==sources.end()?L"键盘布局":found->name;
    wchar_t title[512]{};swprintf_s(title,L"输入法验收 · %08X · %s",static_cast<unsigned>(reinterpret_cast<UINT_PTR>(layout)),name.c_str());SetWindowTextW(w,title);
    auto info=L"目标线程 TSF："+Wide(id.empty()?"(none)":id)+L"\r\n目标线程 HKL："+std::to_wstring(reinterpret_cast<UINT_PTR>(layout))+L" · 布局载入错误："+std::to_wstring(loadError);
    SetWindowTextW(profileLabel,info.c_str());
}
void Restore(DWORD flags){if(hadOriginalProfile&&originalProfile.dwProfileType==TF_PROFILETYPE_INPUTPROCESSOR)profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,originalProfile.langid,originalProfile.clsid,originalProfile.guidProfile,nullptr,flags|TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);ActivateKeyboardLayout(original,0);}
LRESULT CALLBACK Proc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_CREATE){
        original=GetKeyboardLayout(0);hadOriginalProfile=profiles&&profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&originalProfile)==S_OK;
        profileLabel=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE,24,48,1020,76,w,reinterpret_cast<HMENU>(10),GetModuleHandleW(nullptr),nullptr);
        edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL,24,140,1020,260,w,reinterpret_cast<HMENU>(1),GetModuleHandleW(nullptr),nullptr);
        Button(w,2,L"临时载入美式键盘",24,420,220,32);Button(w,3,L"本窗口恢复原输入源",254,420,230,32);
        Button(w,4,L"本窗口手动选搜狗",494,420,230,32);Button(w,5,L"本窗口手动选微软拼音",734,420,300,32);
        SetTimer(w,1,150,nullptr);return 0;
    }
    if(m==WM_COMMAND){
        if(LOWORD(wp)==2){SetFocus(edit);auto count=GetKeyboardLayoutList(0,nullptr);std::vector<HKL> before(count);GetKeyboardLayoutList(count,before.data());SetLastError(0);temporary=LoadKeyboardLayoutW(L"00000409",KLF_NOTELLSHELL);loadError=temporary?0:GetLastError();loaded=loaded||(temporary&&std::find(before.begin(),before.end(),temporary)==before.end());if(temporary)ActivateKeyboardLayout(temporary,0);}
        if(LOWORD(wp)==3){SetFocus(edit);Restore(TF_IPPMF_FORPROCESS);}
        if(LOWORD(wp)==4||LOWORD(wp)==5){auto fragment=LOWORD(wp)==4?L"搜狗":L"微软";auto found=std::find_if(sources.begin(),sources.end(),[&](const auto& source){return source.tip&&source.name.find(fragment)!=std::wstring::npos;});if(found!=sources.end()&&profiles){SetFocus(edit);profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,found->language,found->clsid,found->profile,nullptr,TF_IPPMF_FORPROCESS|TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);}}
        Update(w);return 0;
    }
    if(m==WM_TIMER||m==WM_INPUTLANGCHANGE){Update(w);return 0;}
    if(m==WM_SETFOCUS){SetFocus(edit);return 0;}
    if(m==WM_CLOSE){
        Restore(TF_IPPMF_FORPROCESS);bool unloaded=!loaded||UnloadKeyboardLayout(temporary)!=FALSE;
        std::ofstream report(ExeDirectory()/L"input-source-fixture-report.json");report<<"{\"originalLayout\":"<<reinterpret_cast<UINT_PTR>(original)<<",\"restoredLayout\":"<<reinterpret_cast<UINT_PTR>(GetKeyboardLayout(0))<<",\"originalProfile\":\""<<(hadOriginalProfile?ProfileID(originalProfile):"")<<"\",\"restoredProfile\":\""<<ReadProfile()<<"\",\"temporaryLayoutOwned\":"<<(loaded?"true":"false")<<",\"temporaryLayoutUnloaded\":"<<(unloaded?"true":"false")<<"}\n";
        DestroyWindow(w);return 0;
    }
    if(m==WM_DESTROY){PostQuitMessage(0);return 0;}
    if(m==WM_PAINT){PAINTSTRUCT ps;auto dc=BeginPaint(w,&ps);RECT r{24,10,1040,42};Text(dc,L"隔离测试：独立读取目标线程 TSF 身份；关闭时恢复原输入源。",r,14);EndPaint(w,&ps);return 0;}
    return DefWindowProcW(w,m,wp,lp);
}}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    if(auto root=Argument(L"--editor-root");!root.empty()){
        ComApartment com;auto rules=inputsource::LoadRules(root);if(rules.empty())return 2;
        ui::ReminderContext context;context.skin=ui::Skin::ClearSky;context.appearance=ui::Appearance::Light;
        // Exact production editor, unowned so Computer Use can address the modal itself.
        bool saved=inputsource::EditRule(nullptr,root,rules.front(),false,context);
        std::ofstream report(std::filesystem::path(root)/L"editor-result.json");report<<"{\"saved\":"<<(saved?"true":"false")<<"}\n";
        return 0;
    }
    ComApartment com;ComPtr<ITfThreadMgr> threadManager;TfClientId client{};
    if(SUCCEEDED(CoCreateInstance(CLSID_TF_ThreadMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&threadManager))))threadManager->Activate(&client);
    CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles));sources=inputsource::Catalog();
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=L"ZBox.InputSource.Acceptance";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hbrBackground=GetSysColorBrush(COLOR_WINDOW);RegisterClassW(&cls);
    auto w=CreateWindowExW(0,cls.lpszClassName,L"输入法验收",WS_OVERLAPPEDWINDOW,100,100,1100,560,nullptr,nullptr,instance,nullptr);ShowWindow(w,SW_SHOW);SetFocus(edit);MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}if(threadManager)threadManager->Deactivate();profiles.Reset();return 0;
}
