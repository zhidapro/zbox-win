#include "../src/host_hotkeys_candidate.hpp"
#include <commctrl.h>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace zbox::hotkeys::candidate;
void Require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
struct Fake final:Api {
    std::array<bool,0xC000> active{};unsigned registrations=0;
    bool Register(HWND,int token,UINT,UINT,DWORD& error)noexcept override{++registrations;active[static_cast<std::size_t>(token)]=true;error=0;return true;}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{active[static_cast<std::size_t>(token)]=false;error=0;return true;}
};
int main(){try{
    std::cout<<"SIZE HostHotkeys="<<sizeof(HostHotkeys)<<" Result="<<sizeof(Result)<<" CleanupIssue="<<sizeof(CleanupIssue)<<" maxActive="<<MaxBindings<<" maxPending="<<MaxPending<<" maxID="<<MaxActionBytes<<'\n';
    Fake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);std::map<std::string,WORD> old,next;
    for(unsigned i=0;i<512;++i){auto id="entry."+std::to_string(i);WORD vk=static_cast<WORD>(1+i%255);WORD group=static_cast<WORD>(i/255);old[id]=static_cast<WORD>(((group==0?2:group==1?4:6)<<8)|vk);next[id]=static_cast<WORD>(((group==0?3:group==1?5:7)<<8)|vk);}
    auto r=hotkeys->Reconcile(old);Require(!r.registrationFailed&&fake.registrations==512,"512 initial bindings");
    r=hotkeys->Apply(next,[]{return Commit::Committed;});Require(r.commit==Commit::Committed&&!r.registrationFailed&&fake.registrations==1024,"512 simultaneous replacements");
    auto tooMany=next;tooMany["overflow"]=static_cast<WORD>((2u<<8)|254u);auto calls=fake.registrations;r=hotkeys->Reconcile(tooMany);Require(r.registrationFailed&&r.registrationError==ERROR_INVALID_PARAMETER&&fake.registrations==calls,"513 targets accepted");
    Fake second;auto ids=std::make_unique<HostHotkeys>(nullptr,second);auto maxID=std::string(140,'x');r=ids->Reconcile({{maxID,static_cast<WORD>((2u<<8)|'K')}});Require(!r.registrationFailed&&ids->Action(100)==maxID,"140-byte id rejected");
    auto longID=std::string(141,'x');r=ids->Reconcile({{maxID,static_cast<WORD>((2u<<8)|'K')},{longID,static_cast<WORD>((2u<<8)|'L')}});Require(r.registrationFailed&&r.registrationError==ERROR_INVALID_PARAMETER,"141-byte id accepted");
    std::cout<<"PASS 512 initial/replacement, 513 rejected and ID byte boundaries\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
