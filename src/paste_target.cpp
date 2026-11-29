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
}
PasteTarget CaptureTarget(){auto w=GetForegroundWindow();DWORD pid{};auto thread=GetWindowThreadProcessId(w,&pid);if(!thread||pid==GetCurrentProcessId())return {};GUITHREADINFO info{sizeof(info)};std::vector<int> field;if(!GetGUIThreadInfo(thread,&info)||!info.hwndFocus||!SafeField(info.hwndFocus,field)||GetForegroundWindow()!=w)return {};return {w,info.hwndFocus,pid,thread,std::move(field)};}
bool PasteOnce(const PasteTarget& target){
    if(!Same(target))return false;ComApartment com;if(IsIconic(target.window))ShowWindowAsync(target.window,SW_RESTORE);SetForegroundWindow(target.window);
    for(int i=0;i<12;++i){if(!Same(target))return false;if(GetForegroundWindow()==target.window)break;Sleep(40);}
    if(GetForegroundWindow()!=target.window)return false;GUITHREADINFO info{sizeof(info)};std::vector<int> field;if(!GetGUIThreadInfo(target.thread,&info)||info.hwndFocus!=target.focus||!SafeField(info.hwndFocus,field)||field!=target.field)return false;
    // Wait for the invoking shortcut to be released; never release user-held keys.
    for(int i=0;i<20&&(GetAsyncKeyState(VK_CONTROL)<0||GetAsyncKeyState(VK_MENU)<0||GetAsyncKeyState(VK_SHIFT)<0||GetAsyncKeyState(VK_RETURN)<0);++i)Sleep(20);
    if(GetAsyncKeyState(VK_CONTROL)<0||GetAsyncKeyState(VK_MENU)<0||GetAsyncKeyState(VK_SHIFT)<0||GetAsyncKeyState(VK_RETURN)<0||GetForegroundWindow()!=target.window)return false;
    if(!GetGUIThreadInfo(target.thread,&info)||info.hwndFocus!=target.focus||!SafeField(info.hwndFocus,field)||field!=target.field||GetForegroundWindow()!=target.window||!Same(target))return false;
    INPUT keys[4]{};for(auto& key:keys)key.type=INPUT_KEYBOARD;keys[0].ki.wVk=VK_CONTROL;keys[1].ki.wVk='V';keys[2].ki.wVk='V';keys[2].ki.dwFlags=KEYEVENTF_KEYUP;keys[3].ki.wVk=VK_CONTROL;keys[3].ki.dwFlags=KEYEVENTF_KEYUP;
    auto sent=SendInput(4,keys,sizeof(INPUT));if(sent>0&&sent<4){INPUT release[2]={keys[2],keys[3]};SendInput(2,release,sizeof(INPUT));}return sent==4;
}
}
