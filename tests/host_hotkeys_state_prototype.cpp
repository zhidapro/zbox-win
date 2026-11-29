#include "../src/host_hotkeys_state_prototype.hpp"
#include <iostream>
#include <set>
#include <stdexcept>

using namespace zbox::hotkeys::prototype;
void Require(bool value,const char* what){if(!value)throw std::runtime_error(what);}
std::uint16_t Key(char value){return static_cast<std::uint16_t>((2u<<8)|value);}
struct Fake final:Backend {
    std::map<int,std::uint16_t> active;std::set<int> failRemove;std::uint16_t failRegister=0;unsigned registerCalls=0,unregisterCalls=0;
    bool Register(int token,std::uint16_t key)override{++registerCalls;if(key==failRegister)return false;for(const auto& [other,value]:active){(void)other;if(value==key)return false;}return active.emplace(token,key).second;}
    bool Unregister(int token)override{++unregisterCalls;if(failRemove.contains(token))return false;return active.erase(token)>0;}
};
int main(){try{
    auto yes=[] {return Commit::Committed;};auto no=[] {return Commit::NotCommitted;};
    {Fake fake;State state(fake);Require(state.Apply({{"target",Key('A')}},{}).commit==Commit::RuntimeOnly,"runtime-only apply");
        auto calls=fake.registerCalls;Require(state.Apply({{"target",Key('A')}},{}).commit==Commit::RuntimeOnly&&fake.registerCalls==calls&&state.Action(100)=="target","unchanged binding re-registered");
        bool invoked=false;auto commit=[&]{invoked=true;return Commit::Committed;};auto result=state.Apply({{"one",Key('X')},{"two",Key('X')}},commit);
        Require(result.commit==Commit::NotCommitted&&result.registrationFailed&&!invoked&&fake.registerCalls==calls&&state.Action(100)=="target","duplicate rejected too late");
        fake.failRegister=Key('F');result=state.Apply({{"target",Key('A')},{"new",Key('F')}},commit);
        Require(result.commit==Commit::NotCommitted&&result.registrationFailed&&!invoked&&state.Action(100)=="target","registration failure called commit");}
    {Fake fake;State state(fake);state.Apply({{"disabled",Key('A')}},{});fake.failRegister=Key('B');fake.failRemove.insert(100);
        auto result=state.Apply({{"other",Key('B')}},{});
        Require(result.commit==Commit::RuntimeOnly&&result.registrationFailed&&result.cleanupPending&&fake.active.contains(100),"runtime reconciliation failure state");
        for(int i=0;i<3;++i)Require(state.Action(100).empty(),"queued disabled action routed");
        Require(!state.RetryCleanup(),"failed cleanup reported success");fake.failRemove.clear();Require(state.RetryCleanup(),"cleanup retry failed");fake.failRegister=0;
        result=state.Reconcile({{"other",Key('B')}});Require(result.commit==Commit::RuntimeOnly&&!result.registrationFailed&&state.Action(100).empty()&&state.Action(102)=="other","runtime reconciliation recovery");}
    {Fake fake;State state(fake);Require(state.Apply({{"old",Key('A')}},yes).commit==Commit::Committed,"baseline");fake.failRegister=Key('F');fake.failRemove.insert(101);
        auto result=state.Apply({{"a.new",Key('B')},{"b.fail",Key('F')},{"old",Key('A')}},yes);
        Require(result.commit==Commit::NotCommitted&&result.registrationFailed&&result.cleanupPending&&state.Action(100)=="old"&&state.Action(101).empty()&&fake.active.contains(101),"register rollback fault");
        for(int i=0;i<3;++i)Require(state.Action(101).empty(),"orphan event routed");Require(!state.RetryCleanup(),"failed retry claimed success");fake.failRemove.clear();Require(state.RetryCleanup()&&state.Pending()==0&&!fake.active.contains(101)&&state.Action(100)=="old","retry cleanup");}
    {Fake fake;State state(fake);state.Apply({{"old",Key('A')}},yes);fake.failRemove.insert(101);
        auto result=state.Apply({{"new",Key('B')},{"old",Key('A')}},no);Require(result.commit==Commit::NotCommitted&&result.cleanupPending&&state.Action(100)=="old"&&state.Action(101).empty(),"commit rejected state");}
    {Fake fake;State state(fake);state.Apply({{"target",Key('A')},{"unrelated",Key('U')}},yes);fake.failRemove.insert(100);
        auto result=state.Apply({{"target",Key('B')},{"unrelated",Key('U')}},yes);
        Require(result.commit==Commit::Committed&&result.cleanupPending&&state.Action(100).empty()&&state.Action(102)=="target"&&state.Action(101)=="unrelated","committed replacement state");
        for(int i=0;i<3;++i)Require(state.Action(100).empty(),"retired event routed");fake.failRemove.clear();Require(state.RetryCleanup()&&!fake.active.contains(100)&&state.Action(102)=="target","committed cleanup");}
    {Fake fake;State state(fake);state.Apply({{"target",Key('A')},{"unrelated",Key('U')}},yes);
        auto result=state.Apply({{"target",Key('B')},{"unrelated",Key('U')}},[]{return Commit::Unknown;});
        Require(result.commit==Commit::Unknown&&state.Uncertain()&&state.Action(100).empty()&&state.Action(102).empty()&&state.Action(101)=="unrelated","unknown commit event isolation");
        Require(!state.RetryCleanup()&&state.Apply({},yes).commit==Commit::Unknown&&fake.active.size()==3,"unknown commit changed state");
        auto registrations=fake.registerCalls,unregistrations=fake.unregisterCalls;
        auto failedRead=state.RecoverFrom([]()->std::optional<std::map<std::string,std::uint16_t>>{throw std::runtime_error("snapshot unavailable");});
        Require(failedRead.commit==Commit::Unknown&&state.Uncertain()&&fake.registerCalls==registrations&&fake.unregisterCalls==unregistrations&&state.Action(100).empty()&&state.Action(102).empty()&&state.Action(101)=="unrelated","snapshot failure altered state");
        failedRead=state.RecoverFrom([]()->std::optional<std::map<std::string,std::uint16_t>>{return std::nullopt;});
        Require(failedRead.commit==Commit::Unknown&&state.Uncertain()&&fake.registerCalls==registrations&&fake.unregisterCalls==unregistrations,"missing snapshot changed state");
        fake.failRemove.insert(100);auto recovered=state.Recover({{"target",Key('B')},{"unrelated",Key('U')}});
        Require(recovered.commit==Commit::Unknown&&recovered.cleanupPending&&state.Uncertain()&&state.Action(100).empty()&&state.Action(102).empty()&&state.Action(101)=="unrelated","uncertain recovery cleanup failure");
        fake.failRemove.clear();recovered=state.RecoverFrom([]()->std::optional<std::map<std::string,std::uint16_t>>{return std::map<std::string,std::uint16_t>{{"target",Key('B')},{"unrelated",Key('U')}};});
        Require(recovered.commit==Commit::RuntimeOnly&&!recovered.registrationFailed&&!state.Uncertain()&&state.Action(100).empty()&&state.Action(102).empty()&&state.Action(103)=="target"&&state.Action(101)=="unrelated","verified recovery failed");}
    {Fake fake;State state(fake);state.Apply({{"target",Key('A')}},yes);auto result=state.Apply({},[]()->Commit{throw std::runtime_error("unclassified commit exception");});
        Require(result.commit==Commit::Unknown&&state.Action(100).empty()&&state.Uncertain(),"exception not uncertain");}
    {Fake fake;State state(fake);state.Apply({{"target",Key('A')}},yes);state.Apply({{"target",Key('B')}},[]{return Commit::Unknown;});
        auto recovered=state.Recover({{"target",Key('A')}});Require(recovered.commit==Commit::RuntimeOnly&&!state.Uncertain()&&state.Action(100).empty()&&state.Action(101).empty()&&state.Action(102)=="target","recovery with old committed snapshot");}
    {Fake fake;State state(fake);state.Reconcile({{"disabled",Key('D')}});fake.failRegister=Key('F');fake.failRemove.insert(101);
        auto result=state.Reconcile({{"a.first",Key('A')},{"b.fail",Key('F')}});
        Require(result.registrationFailed&&result.cleanupPending&&state.Action(100).empty()&&state.Action(101).empty()&&fake.active.contains(101),"partial runtime registration rollback");}
    {Fake fake;State state(fake);state.Apply({{"target",Key('A')}},yes);fake.failRemove.insert(100);auto result=state.Apply({},yes);
        Require(result.commit==Commit::Committed&&result.cleanupPending&&state.Action(100).empty()&&fake.active.contains(100),"disabled action leaked");}
    {Fake fake;State state(fake);state.Reconcile({{"target",Key('A')}});Require(state.Action(100)=="target","token initial");
        bool read=false;auto noRecovery=state.RecoverFrom([&]()->std::optional<std::map<std::string,std::uint16_t>>{read=true;return std::map<std::string,std::uint16_t>{};});Require(noRecovery.commit==Commit::NotCommitted&&!read&&state.Action(100)=="target","unneeded recovery altered state");
        state.Reconcile({});Require(state.Action(100).empty(),"retired token still dispatches");state.Reconcile({{"target",Key('A')}});
        Require(state.Action(101)=="target"&&state.Action(100).empty(),"token reused after reenable");for(int i=0;i<3;++i)Require(state.Action(100).empty(),"queued old token revived");}
    std::cout<<"PASS isolated hotkey state, committed-disable reconciliation, queued event isolation and verified recovery\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
