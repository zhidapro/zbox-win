#include "input_source_thread.hpp"
#include <wrl/client.h>

namespace zbox::inputsource::thread {
using Microsoft::WRL::ComPtr;
namespace {
Identity Read(ITfInputProcessorProfileMgr* manager){
    Identity value;value.layout=reinterpret_cast<UINT_PTR>(GetKeyboardLayout(0));value.language=LOWORD(value.layout);
    TF_INPUTPROCESSORPROFILE profile{};
    if(manager&&manager->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&profile)==S_OK&&profile.langid==value.language){value.type=profile.dwProfileType;value.clsid=profile.clsid;value.profile=profile.guidProfile;}
    return value;
}
}
void Execute(Packet& p){
    auto window=reinterpret_cast<HWND>(p.window);DWORD pid{};auto tid=GetWindowThreadProcessId(window,&pid);
    if(p.magic!=Magic||p.size!=sizeof(Packet)||p.select>1||p.tid!=GetCurrentThreadId()||p.pid!=GetCurrentProcessId()||tid!=p.tid||pid!=p.pid||GetTickCount64()>p.deadline){p.result=E_INVALIDARG;return;}
    if(p.select&&((p.wanted.type!=TF_PROFILETYPE_INPUTPROCESSOR&&p.wanted.type!=TF_PROFILETYPE_KEYBOARDLAYOUT)||(p.wanted.type==TF_PROFILETYPE_KEYBOARDLAYOUT&&!p.wanted.layout)||(p.wanted.type==TF_PROFILETYPE_INPUTPROCESSOR&&(p.wanted.clsid==CLSID_NULL||p.wanted.profile==GUID_NULL)))){p.result=E_INVALIDARG;return;}
    const auto apartment=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(apartment)&&apartment!=RPC_E_CHANGED_MODE){p.result=apartment;return;}
    ComPtr<ITfInputProcessorProfileMgr> manager;
    CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&manager));
    p.before=Read(manager.Get());p.after=p.before;p.result=S_OK;
    if(p.select&&!Matches(p.before,p.wanted)){
        auto foreground=GetForegroundWindow();
        if(!foreground||(window!=foreground&&GetAncestor(window,GA_ROOT)!=foreground)||GetTickCount64()>p.deadline)p.result=E_ABORT;
        else if(p.wanted.type==TF_PROFILETYPE_INPUTPROCESSOR){
            p.result=manager?manager->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,p.wanted.language,p.wanted.clsid,p.wanted.profile,nullptr,TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE):E_NOINTERFACE;
            // The profile may be pending a different installed language's HKL.
            if(p.result==S_OK&&LOWORD(reinterpret_cast<UINT_PTR>(GetKeyboardLayout(0)))!=p.wanted.language&&p.wanted.layout)
                if(!ActivateKeyboardLayout(reinterpret_cast<HKL>(p.wanted.layout),0))p.result=E_FAIL;
        }else p.result=ActivateKeyboardLayout(reinterpret_cast<HKL>(p.wanted.layout),0)?S_OK:E_FAIL;
        p.after=Read(manager.Get());
        if(p.result==S_OK&&!Matches(p.after,p.wanted))p.result=E_FAIL;
    }
    manager.Reset();if(SUCCEEDED(apartment))CoUninitialize();
}
}

#ifdef ZBOX_INPUT_SOURCE_HOOK
extern "C" __declspec(dllexport) LRESULT CALLBACK InputSourceThreadHook(int code,WPARAM wp,LPARAM lp){
    using namespace zbox::inputsource::thread;
    if(code==HC_ACTION){
        const auto& message=*reinterpret_cast<const CWPSTRUCT*>(lp);
        if(message.message==RegisterWindowMessageW(MessageName)&&message.wParam){
            auto packet=static_cast<Packet*>(MapViewOfFile(reinterpret_cast<HANDLE>(message.wParam),FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Packet)));
            if(packet){
                if(packet->magic==Magic&&packet->size==sizeof(Packet)&&packet->nonce==static_cast<uint64_t>(message.lParam)&&packet->window==reinterpret_cast<UINT_PTR>(message.hwnd)&&!packet->done){Execute(*packet);InterlockedExchange(&packet->done,1);}
                UnmapViewOfFile(packet);
            }
        }
    }
    return CallNextHookEx(nullptr,code,wp,lp);
}
BOOL WINAPI DllMain(HINSTANCE,DWORD,LPVOID){return TRUE;}
#endif
