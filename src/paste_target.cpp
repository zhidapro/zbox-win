#include "paste_target.hpp"
#include <ole2.h>
#include <uiautomationclient.h>
#include <wrl/client.h>
namespace zbox::clipboard {
namespace {
bool SafeField(HWND focus,std::vector<int>& identity){
    if(!focus)return false;wchar_t type[64]{};GetClassNameW(focus,type,64);if(_wcsicmp(type,L"Edit")==0&&(GetWindowLongPtrW(focus,GWL_STYLE)&ES_PASSWORD))return false;
    Microsoft::WRL::ComPtr<IUIAutomation> automation;Microsoft::WRL::ComPtr<IUIAutomationElement> field;
    if(FAILED(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&automation)))||FAILED(automation->GetFocusedElement(&field))||!field)return false;
    BOOL password=TRUE;if(FAILED(field->get_CurrentIsPassword(&password))||password)return false;SAFEARRAY* raw=nullptr;if(FAILED(field->GetRuntimeId(&raw))||!raw)return false;std::unique_ptr<SAFEARRAY,decltype(&SafeArrayDestroy)> cleanup(raw,SafeArrayDestroy);LONG first{},last{};if(SafeArrayGetDim(raw)!=1||FAILED(SafeArrayGetLBound(raw,1,&first))||FAILED(SafeArrayGetUBound(raw,1,&last))||last<first||last-first>128)return false;identity.clear();for(LONG i=first;i<=last;++i){int value{};if(FAILED(SafeArrayGetElement(raw,&i,&value)))return false;identity.push_back(value);}return !identity.empty();
}
bool Same(const PasteTarget& target){DWORD pid{};auto thread=GetWindowThreadProcessId(target.window,&pid);return target.window&&IsWindow(target.window)&&pid==target.pid&&thread==target.thread&&target.pid!=GetCurrentProcessId();}
bool OriginalFocus(const PasteTarget& target){
    GUITHREADINFO info{sizeof(info)};
    return GetForegroundWindow()==target.window&&GetGUIThreadInfo(target.thread,&info)&&info.hwndFocus==target.focus;
}
bool ShortcutReleased(){
    return GetAsyncKeyState(VK_CONTROL)>=0&&GetAsyncKeyState(VK_MENU)>=0&&
        GetAsyncKeyState(VK_SHIFT)>=0&&GetAsyncKeyState(VK_RETURN)>=0;
}
}
PasteTarget CaptureTarget(){auto w=GetForegroundWindow();DWORD pid{};auto thread=GetWindowThreadProcessId(w,&pid);if(!thread||pid==GetCurrentProcessId())return {};GUITHREADINFO info{sizeof(info)};std::vector<int> field;if(!GetGUIThreadInfo(thread,&info)||!info.hwndFocus||!SafeField(info.hwndFocus,field)||GetForegroundWindow()!=w)return {};return {w,info.hwndFocus,pid,thread,std::move(field)};}
bool PasteOnce(const PasteTarget& target){
    if(!Same(target))return false;ComApartment com;if(IsIconic(target.window))ShowWindowAsync(target.window,SW_RESTORE);SetForegroundWindow(target.window);
    // Window activation can precede both native focus restoration and the UI Automation focus update.
    const auto deadline=GetTickCount64()+900;
    std::vector<int> field;
    for(;;){
        if(!Same(target))return false;
        if(OriginalFocus(target)&&ShortcutReleased()&&SafeField(target.focus,field)&&field==target.field&&
            OriginalFocus(target)&&Same(target)&&ShortcutReleased())break;
        if(GetTickCount64()>=deadline)return false;
        Sleep(20);
    }
    INPUT keys[4]{};for(auto& key:keys)key.type=INPUT_KEYBOARD;keys[0].ki.wVk=VK_CONTROL;keys[1].ki.wVk='V';keys[2].ki.wVk='V';keys[2].ki.dwFlags=KEYEVENTF_KEYUP;keys[3].ki.wVk=VK_CONTROL;keys[3].ki.dwFlags=KEYEVENTF_KEYUP;
    auto sent=SendInput(4,keys,sizeof(INPUT));if(sent>0&&sent<4){INPUT release[2]={keys[2],keys[3]};SendInput(2,release,sizeof(INPUT));}return sent==4;
}
}
