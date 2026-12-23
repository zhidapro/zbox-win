#include "../src/host_hotkeys.hpp"
#include "../src/host_hotkey_preferences.hpp"
#include <commctrl.h>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <thread>

using namespace zbox;
using Commit=HostHotkeyCommit;using Result=HostHotkeyResult;using Api=HostHotkeyApi;
void Require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
WORD Key(char value){return static_cast<WORD>((HOTKEYF_CONTROL<<8)|value);}
struct Fake final:Api {
    struct Binding{UINT mods,vk;};std::map<int,Binding> active;std::set<int> failRelease;UINT failKey=0;unsigned regCalls=0,releaseCalls=0;
    bool Register(HWND,int token,UINT mods,UINT vk,DWORD& error)noexcept override{++regCalls;if(vk==failKey){error=1234;return false;}for(const auto& [id,binding]:active){(void)id;if(binding.mods==mods&&binding.vk==vk){error=1235;return false;}}active.emplace(token,Binding{mods,vk});error=0;return true;}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{++releaseCalls;if(failRelease.contains(token)){error=4321;return false;}if(!active.erase(token)){error=4322;return false;}error=0;return true;}
};
int main(){try{
    for(int id:{300,301,343,500,501,502,650,655,660,675}){
        Require(host_hotkey_preferences::BlockPreferenceCommand(true,id,false),"unknown state allowed preferences write");
        Require(!host_hotkey_preferences::BlockPreferenceCommand(false,id,false),"known state blocked preferences");
    }
    Require(host_hotkey_preferences::BlockPreferenceCommand(true,999,true)&&!host_hotkey_preferences::BlockPreferenceCommand(true,690,false)&&!host_hotkey_preferences::BlockPreferenceCommand(true,299,false),"reload/exit gate");
    auto yes=[] {return Commit::Committed;};auto no=[] {return Commit::NotCommitted;};
    {
        Fake fake;
        auto keys=std::make_unique<HostHotkeys>(nullptr,fake);
        const std::map<std::string,WORD> before{
            {"official.capture-pin",Key('P')},{"official.diff",Key('D')},{"official.json",Key('P')},
            {"official.reply",MAKEWORD('R',HOTKEYF_SHIFT)},{"official.screenshot",Key('S')}
        };
        auto result=keys->Reconcile(before);
        Require(result.registrationFailed&&result.failedKey==Key('P')&&fake.regCalls==2&&
            keys->Action(100)=="official.diff"&&keys->Action(101)=="official.screenshot",
            "persisted duplicates and invalid keys blocked independent shortcuts");
        auto next=before;
        next["official.screenshot"]=Key('W');
        result=keys->ApplyChanges(before,next,yes);
        Require(result.commit==Commit::Committed&&keys->Action(101).empty()&&keys->Action(102)=="official.screenshot",
            "editing screenshot retried unrelated invalid bindings");
        auto conflict=next;
        conflict["official.screenshot"]=Key('P')|MAKEWORD(0,HOTKEYF_EXT);
        Require(keys->ApplyChanges(next,conflict,yes).registrationFailed&&keys->Action(102)=="official.screenshot",
            "edit accepted a conflicting Win32 chord");
        auto resolved=next;
        resolved["official.capture-pin"]=0;
        Require(keys->ApplyChanges(next,resolved,yes).commit==Commit::Committed,"could not clear a conflicting binding");
        result=keys->Reconcile(resolved);
        Require(result.registrationFailed&&result.failedKey==MAKEWORD('R',HOTKEYF_SHIFT)&&keys->Action(103)=="official.json",
            "clearing one side did not reactivate the other side");
    }
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);fake.failKey='F';
        std::map<std::string,WORD> before{{"a.good",Key('G')},{"b.occupied",Key('F')},{"z.good",Key('Z')}};
        auto result=keys->Reconcile(before);
        Require(result.registrationFailed&&keys->Action(100)=="a.good"&&keys->Action(102)=="z.good","one occupied key disabled other startup bindings");
        Require(keys->IsActive("a.good",Key('G'))&&!keys->IsActive("b.occupied",Key('F'))&&
                !keys->IsActive("a.good",Key('Z'))&&keys->IsActive("z.good",Key('Z')),
                "home shortcuts must reflect the active action and key independently");
        auto next=before;next.emplace("switch",Key('K'));bool saved=false;
        result=keys->Apply(next,[&]{saved=true;return Commit::Committed;});Require(result.registrationFailed&&!saved,"regression fixture must reject full-map transaction");
        auto calls=fake.regCalls;result=keys->ApplyChanges(before,next,[&]{saved=true;return Commit::Committed;});
        Require(result.commit==Commit::Committed&&saved&&fake.regCalls==calls+1&&keys->Action(104)=="switch"&&keys->Action(100)=="a.good","unrelated unavailable key blocked edited shortcut");
        auto conflicting=next;conflicting["switch"]=Key('G');saved=false;
        result=keys->ApplyChanges(next,conflicting,[&]{saved=true;return Commit::Committed;});Require(result.registrationFailed&&!saved&&keys->Action(104)=="switch","duplicate shortcut lost previous binding");
        auto changed=next;changed["switch"]=Key('B');fake.failKey='B';result=keys->ApplyChanges(next,changed,yes);
        Require(result.registrationFailed&&keys->Action(104)=="switch","occupied replacement lost previous binding");fake.failKey='F';
        result=keys->ApplyChanges(next,changed,no);Require(result.commit==Commit::NotCommitted&&keys->Action(104)=="switch"&&keys->Action(106).empty(),"failed save did not roll back edited binding");
        keys.reset();keys=std::make_unique<HostHotkeys>(nullptr,fake);result=keys->Reconcile(next);
        Require(result.registrationFailed&&keys->Action(102)=="switch"&&keys->Action(103)=="z.good","saved shortcut unavailable after restart");
        auto cleared=next;cleared.erase("switch");calls=fake.regCalls;result=keys->ApplyChanges(next,cleared,yes);
        Require(result.commit==Commit::Committed&&fake.regCalls==calls&&keys->Action(102).empty()&&keys->Action(100)=="a.good","clear retried unrelated failed shortcut");
    }
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);auto result=keys->Apply({{"old",Key('A')}},yes);Require(result.commit==Commit::Committed&&keys->Action(100)=="old", "initial committed");Require(fake.active.at(100).mods==(MOD_CONTROL|MOD_NOREPEAT)&&fake.active.at(100).vk=='A',"Win32 modifier conversion");
        fake.failKey='F';fake.failRelease.insert(101);bool called=false;result=keys->Apply({{"a.new",Key('B')},{"b.fail",Key('F')},{"old",Key('A')}},[&]{called=true;return Commit::Committed;});
        Require(result.commit==Commit::NotCommitted&&result.registrationFailed&&result.registrationError==1234&&!called&&result.pendingCount==1&&keys->PendingAt(0)->token==101&&keys->PendingAt(0)->error==4321&&keys->PendingAt(0)->attempted&&keys->Action(100)=="old"&&keys->Action(101).empty(),"register/rollback failure");
        Require(result.failedKey==Key('F')&&std::string(result.failedAction.data())=="b.fail","conflicting binding diagnosis");
        result=keys->RetryCleanup();Require(result.pendingCount==1&&keys->PendingAt(0)->error==4321,"cleanup retry failure");fake.failRelease.clear();result=keys->RetryCleanup();Require(result.pendingCount==0&&!fake.active.contains(101),"cleanup retry success");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"old",Key('A')}},yes);fake.failRelease.insert(101);auto result=keys->Apply({{"new",Key('B')},{"old",Key('A')}},no);
        Require(result.commit==Commit::NotCommitted&&result.pendingCount==1&&keys->Action(100)=="old"&&keys->Action(101).empty(),"not committed rollback");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Apply({{"target",Key('A')},{"untouched",Key('U')}},yes);fake.failRelease.insert(100);
        auto result=keys->Apply({{"target",Key('B')},{"untouched",Key('U')}},yes);Require(result.commit==Commit::Committed&&result.pendingCount==1&&keys->PendingAt(0)->token==100&&keys->PendingAt(0)->error==4321&&keys->Action(100).empty()&&keys->Action(102)=="target"&&keys->Action(101)=="untouched","committed but cleanup unknown");
        for(int i=0;i<3;++i)Require(keys->Action(100).empty(),"retired queued message");}
    {Fake fake;auto keys=std::make_unique<HostHotkeys>(nullptr,fake);keys->Reconcile({{"disabled",Key('A')}});fake.failRelease.insert(100);fake.failKey='B';auto result=keys->Reconcile({{"other",Key('B')}});
        Require(result.commit==Commit::RuntimeOnly&&result.registrationFailed&&result.registrationError==1234&&result.pendingCount==1&&keys->Action(100).empty(),"disabled while another key fails");
        Require(result.failedKey==Key('B')&&std::string(result.failedAction.data())=="other","startup conflict diagnosis");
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
    std::cout<<"PASS product facade Win32 API substitute, result/error semantics, event quarantine, recovery and thread guard\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
