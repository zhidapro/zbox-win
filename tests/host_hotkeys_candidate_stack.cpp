#include "../src/host_hotkeys_candidate.hpp"
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace zbox::hotkeys::candidate;
std::size_t FreeStack(){ULONG_PTR low=0,high=0;GetCurrentThreadStackLimits(&low,&high);char marker{};auto current=reinterpret_cast<ULONG_PTR>(&marker);if(current<low||current>=high)throw std::runtime_error("stack range unavailable");return static_cast<std::size_t>(current-low);}
struct Fake final:Api {
    std::array<bool,0xC000> active{};std::size_t lowest=static_cast<std::size_t>(-1);
    void Sample()noexcept{try{auto value=FreeStack();if(value<lowest)lowest=value;}catch(...){lowest=0;}}
    bool Register(HWND,int token,UINT,UINT,DWORD& error)noexcept override{Sample();active[static_cast<std::size_t>(token)]=true;error=0;return true;}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{Sample();active[static_cast<std::size_t>(token)]=false;error=0;return true;}
};
__declspec(noinline) Result PressuredApply(HostHotkeys& keys,const std::map<std::string,WORD>& desired,const std::function<Commit()>& callback){
    volatile unsigned char simulatedHostFrames[128*1024]{};simulatedHostFrames[0]=1;simulatedHostFrames[sizeof(simulatedHostFrames)-1]=2;
    auto result=keys.Apply(desired,callback);if(simulatedHostFrames[0]+simulatedHostFrames[sizeof(simulatedHostFrames)-1]!=3)throw std::runtime_error("stack pressure corrupted");return result;
}
__declspec(noinline) Result PressuredReconcile(HostHotkeys& keys,const std::map<std::string,WORD>& desired){
    volatile unsigned char simulatedHostFrames[128*1024]{};simulatedHostFrames[0]=1;simulatedHostFrames[sizeof(simulatedHostFrames)-1]=2;
    auto result=keys.Reconcile(desired);if(simulatedHostFrames[0]+simulatedHostFrames[sizeof(simulatedHostFrames)-1]!=3)throw std::runtime_error("stack pressure corrupted");return result;
}
int main(){try{
    auto fake=std::make_unique<Fake>();auto keys=std::make_unique<HostHotkeys>(nullptr,*fake);WORD a=static_cast<WORD>((2u<<8)|'A'),b=static_cast<WORD>((2u<<8)|'B');std::size_t callbackFree=0;
    std::map<std::string,WORD> first{{"target",a}},second{{"target",b}};std::function<Commit()> commit=[&]{callbackFree=FreeStack();return Commit::Committed;};
    auto initial=PressuredApply(*keys,first,commit);if(initial.commit!=Commit::Committed||!callbackFree)throw std::runtime_error("apply failed");auto minimumApply=(std::min)(callbackFree,fake->lowest);
    fake->lowest=static_cast<std::size_t>(-1);auto changed=PressuredReconcile(*keys,second);if(changed.registrationFailed||fake->lowest==0)throw std::runtime_error("reconcile failed");auto minimumReconcile=fake->lowest;
    if(minimumApply<128*1024||minimumReconcile<128*1024)throw std::runtime_error("less than 128KiB stack left in controlled harness");
    std::cout<<"PASS 1MiB default stack with 128KiB synthetic caller pressure; minimum free at Apply="<<minimumApply<<" bytes, Reconcile="<<minimumReconcile<<" bytes\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
