#include "../src/host_hotkeys_candidate.hpp"
#include <commctrl.h>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <thread>

using namespace zbox::hotkeys::candidate;
void Require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
WORD Key(char value){return static_cast<WORD>((HOTKEYF_CONTROL<<8)|value);}
struct Fake final:Api {
    struct Binding{UINT mods,vk;};std::map<int,Binding> active;std::set<int> failRelease;UINT failKey=0;unsigned regCalls=0,releaseCalls=0;
    bool Register(HWND,int token,UINT mods,UINT vk,DWORD& error)noexcept override{++regCalls;if(vk==failKey){error=1234;return false;}for(const auto& [id,binding]:active){(void)id;if(binding.mods==mods&&binding.vk==vk){error=1235;return false;}}active.emplace(token,Binding{mods,vk});error=0;return true;}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{++releaseCalls;if(failRelease.contains(token)){error=4321;return false;}if(!active.erase(token)){error=4322;return false;}error=0;return true;}
};
int main(){try{
    auto yes=[] {return Commit::Committed;};auto no=[] {return Commit::NotCommitted;};
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);auto result=keys->Apply({{"old",Key('A')}},yes);Require(result.commit==Commit::Committed&&keys->Action(100)=="old", "initial committed");Require(fake.active.at(100).mods==(MOD_CONTROL|MOD_NOREPEAT)&&fake.active.at(100).vk=='A',"Win32 modifier conversion");
        fake.failKey='F';fake.failRelease.insert(101);bool called=false;result=keys->Apply({{"a.new",Key('B')},{"b.fail",Key('F')},{"old",Key('A')}},[&]{called=true;return Commit::Committed;});
        Require(result.commit==Commit::NotCommitted&&result.registrationFailed&&result.registrationError==1234&&!called&&result.pendingCount==1&&keys->PendingAt(0)->token==101&&keys->PendingAt(0)->error==4321&&keys->PendingAt(0)->attempted&&keys->Action(100)=="old"&&keys->Action(101).empty(),"register/rollback failure");
        result=keys->RetryCleanup();Require(result.pendingCount==1&&keys->PendingAt(0)->error==4321,"cleanup retry failure");fake.failRelease.clear();result=keys->RetryCleanup();Require(result.pendingCount==0&&!fake.active.contains(101),"cleanup retry success");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"old",Key('A')}},yes);fake.failRelease.insert(101);auto result=keys->Apply({{"new",Key('B')},{"old",Key('A')}},no);
        Require(result.commit==Commit::NotCommitted&&result.pendingCount==1&&keys->Action(100)=="old"&&keys->Action(101).empty(),"not committed rollback");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"target",Key('A')},{"untouched",Key('U')}},yes);fake.failRelease.insert(100);
        auto result=keys->Apply({{"target",Key('B')},{"untouched",Key('U')}},yes);Require(result.commit==Commit::Committed&&result.pendingCount==1&&keys->PendingAt(0)->token==100&&keys->PendingAt(0)->error==4321&&keys->Action(100).empty()&&keys->Action(102)=="target"&&keys->Action(101)=="untouched","committed but cleanup unknown");
        for(int i=0;i<3;++i)Require(keys->Action(100).empty(),"retired queued message");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Reconcile({{"disabled",Key('A')}});fake.failRelease.insert(100);fake.failKey='B';auto result=keys->Reconcile({{"other",Key('B')}});
        Require(result.commit==Commit::RuntimeOnly&&result.registrationFailed&&result.registrationError==1234&&result.pendingCount==1&&keys->Action(100).empty(),"disabled while another key fails");
        fake.failRelease.clear();Require(keys->RetryCleanup().pendingCount==0,"disabled cleanup");fake.failKey=0;result=keys->Reconcile({{"other",Key('B')}});Require(!result.registrationFailed&&keys->Action(102)=="other"&&keys->Action(100).empty(),"disabled reconciliation retry");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"target",Key('A')},{"untouched",Key('U')}},yes);auto result=keys->Apply({{"target",Key('B')},{"untouched",Key('U')}},[]()->Commit{throw std::runtime_error("fixture commit fault");});
        Require(result.commit==Commit::Unknown&&result.commitError&&result.pendingCount==1&&!keys->PendingAt(0)->attempted&&keys->Action(100).empty()&&keys->Action(102).empty()&&keys->Action(101)=="untouched","unknown commit isolation");
        bool original=false;try{std::rethrow_exception(result.commitError);}catch(const std::runtime_error& e){original=std::string(e.what())=="fixture commit fault";}Require(original,"lost original exception");
        auto beforeReg=fake.regCalls,beforeRelease=fake.releaseCalls;result=keys->RecoverFrom([]()->std::optional<std::map<std::string,WORD>>{throw std::runtime_error("snapshot failure");});
        Require(result.commit==Commit::Unknown&&result.commitError&&fake.regCalls==beforeReg&&fake.releaseCalls==beforeRelease,"failed snapshot modified state");
        fake.failRelease.insert(100);result=keys->RecoverFrom([]()->std::optional<std::map<std::string,WORD>>{return std::map<std::string,WORD>{{"target",Key('B')},{"untouched",Key('U')}};});Require(result.commit==Commit::Unknown&&result.pendingCount!=0&&keys->Action(100).empty(),"recovery release failure");
        fake.failRelease.clear();result=keys->RecoverFrom([]()->std::optional<std::map<std::string,WORD>>{return std::map<std::string,WORD>{{"target",Key('B')},{"untouched",Key('U')}};});Require(result.commit==Commit::RuntimeOnly&&result.pendingCount==0&&keys->Action(103)=="target"&&keys->Action(100).empty(),"verified recovery");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"target",Key('A')}},yes);keys->Apply({{"target",Key('B')}},[]{return Commit::Unknown;});fake.failKey='B';
        auto read=[]()->std::optional<std::map<std::string,WORD>>{return std::map<std::string,WORD>{{"target",Key('B')}};};auto result=keys->RecoverFrom(read);
        Require(result.commit==Commit::Unknown&&result.registrationFailed&&keys->Action(100).empty()&&keys->Action(101).empty(),"failed recovery must remain retryable and isolated");
        fake.failKey=0;result=keys->RecoverFrom(read);Require(result.commit==Commit::RuntimeOnly&&!result.registrationFailed&&keys->Action(103)=="target","registration recovery retry");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Reconcile({{"target",Key('A')}});Result other;std::string action;std::thread worker([&]{other=keys->Reconcile({});action=keys->Action(100);});worker.join();Require(other.wrongThread&&action.empty()&&fake.active.contains(100),"wrong thread operation");keys->Reconcile({});keys->Reconcile({{"target",Key('A')}});Require(keys->Action(100).empty()&&keys->Action(101)=="target","token reuse");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"target",Key('A')}},yes);bool nestedBusy=false,eventBlocked=false;
        auto result=keys->Apply({{"target",Key('B')}},[&]{nestedBusy=keys->Reconcile({}).busy;eventBlocked=keys->Action(100).empty();return Commit::Committed;});
        Require(result.commit==Commit::Committed&&nestedBusy&&eventBlocked&&keys->Action(100).empty()&&keys->Action(101)=="target","reentrant mutation or event allowed");}
    std::cout<<"PASS candidate Win32 API substitute, result/error semantics, event quarantine, recovery and thread guard\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
