#include "../src/host_hotkeys_candidate.hpp"
#include <array>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <new>
#include <stdexcept>

std::atomic<bool> denyAllocation=false;
void* operator new(std::size_t size){if(denyAllocation.load())throw std::bad_alloc();if(void* p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t size){return ::operator new(size);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void operator delete[](void* p,std::size_t)noexcept{std::free(p);}

using namespace zbox::hotkeys::candidate;
void Require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
WORD Key(char key){return static_cast<WORD>((2u<<8)|key);}
struct NoAllocFake final:Api {
    std::array<bool,0xC000> active{};int failRelease=0,denyAfterRegister=0,denyAfterRelease=0;bool failAllRelease=false;unsigned registerCalls=0;
    bool Register(HWND,int token,UINT,UINT,DWORD& error)noexcept override{++registerCalls;active[static_cast<std::size_t>(token)]=true;error=0;if(token==denyAfterRegister)denyAllocation=true;return true;}
    bool Unregister(HWND,int token,DWORD& error)noexcept override{if(token==denyAfterRelease)denyAllocation=true;if(token==failRelease||failAllRelease){error=4321;return false;}active[static_cast<std::size_t>(token)]=false;error=0;return true;}
};
int main(){try{
    auto yes=[] {return Commit::Committed;};auto no=[] {return Commit::NotCommitted;};
    {NoAllocFake fake;bool rejected=false;denyAllocation=true;try{auto keys=std::make_unique<HostHotkeys>(nullptr,fake);(void)keys;}catch(const std::bad_alloc&){rejected=true;}denyAllocation=false;Require(rejected&&fake.registerCalls==0,"workspace allocation failure touched backend");}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Apply({{"old",Key('A')}},yes);std::map<std::string,WORD> next{{"new",Key('B')},{"old",Key('A')}};std::function<Commit()> callback=no;
        fake.denyAfterRegister=101;fake.failRelease=101;Result result;bool threw=false;try{result=hotkeys->Apply(next,callback);}catch(...){threw=true;}denyAllocation=false;
        Require(!threw&&result.commit==Commit::NotCommitted&&result.pendingCount==1&&hotkeys->PendingAt(0)->token==101&&fake.active[101]&&hotkeys->Action(101).empty()&&hotkeys->Action(100)=="old","allocation failure after register lost rollback token");}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Apply({{"target",Key('A')}},yes);std::map<std::string,WORD> next{{"target",Key('B')}};std::function<Commit()> callback=yes;
        fake.denyAfterRelease=100;fake.failRelease=100;Result result;bool threw=false;try{result=hotkeys->Apply(next,callback);}catch(...){threw=true;}denyAllocation=false;
        Require(!threw&&result.commit==Commit::Committed&&result.pendingCount==1&&hotkeys->PendingAt(0)->token==100&&fake.active[100]&&hotkeys->Action(100).empty()&&hotkeys->Action(101)=="target","allocation failure after retire lost token");fake.denyAfterRelease=0;}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Reconcile({{"disabled",Key('A')}});std::map<std::string,WORD> desired{{"next",Key('B')}};
        fake.denyAfterRelease=100;fake.failRelease=100;Result result;bool threw=false;try{result=hotkeys->Reconcile(desired);}catch(...){threw=true;}denyAllocation=false;
        Require(!threw&&result.commit==Commit::RuntimeOnly&&result.pendingCount==1&&hotkeys->PendingAt(0)->token==100&&hotkeys->Action(100).empty()&&hotkeys->Action(101)=="next","allocation failure after reconcile lost token");fake.denyAfterRelease=0;}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Apply({{"old",Key('A')}},yes);std::map<std::string,WORD> next{{"old",Key('B')}};std::function<Commit()> callback=[]()->Commit{throw std::bad_alloc();};
        fake.denyAfterRegister=101;Result result;bool threw=false;try{result=hotkeys->Apply(next,callback);}catch(...){threw=true;}denyAllocation=false;
        Require(!threw&&result.commit==Commit::Unknown&&result.pendingCount==1&&hotkeys->PendingAt(0)->token==101&&hotkeys->Action(100).empty()&&hotkeys->Action(101).empty(),"allocation exception after register lost unknown tokens");}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Apply({{"old",Key('A')}},yes);hotkeys->Apply({{"old",Key('B')}},[]{return Commit::Unknown;});
        std::map<std::string,WORD> committed{{"old",Key('B')}};std::function<std::optional<std::map<std::string,WORD>>()> reader=[&]{return committed;};fake.denyAfterRelease=100;
        Result result;bool threw=false;try{result=hotkeys->RecoverFrom(reader);}catch(...){threw=true;}denyAllocation=false;
        Require(!threw&&result.commit==Commit::RuntimeOnly&&result.pendingCount==0&&hotkeys->Action(100).empty()&&hotkeys->Action(101).empty()&&hotkeys->Action(102)=="old","allocation failure during recovery lost token");fake.denyAfterRelease=0;}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Apply({{"old",Key('A')}},yes);hotkeys->Apply({{"old",Key('B')}},[]{return Commit::Unknown;});
        std::function<std::optional<std::map<std::string,WORD>>()> reader=[]()->std::optional<std::map<std::string,WORD>>{denyAllocation=true;throw std::bad_alloc();};Result result;bool threw=false;
        try{result=hotkeys->RecoverFrom(reader);}catch(...){threw=true;}denyAllocation=false;
        Require(!threw&&result.commit==Commit::Unknown&&result.pendingCount==1&&fake.active[100]&&fake.active[101]&&hotkeys->Action(100).empty()&&hotkeys->Action(101).empty(),"allocation failure reading snapshot altered quarantine");}
    {NoAllocFake fake;auto hotkeys=std::make_unique<HostHotkeys>(nullptr,fake);hotkeys->Reconcile({{"switch",Key('A')}});fake.failAllRelease=true;
        for(int i=0;i<1023;++i){auto r=hotkeys->Reconcile({{"switch",Key(i%2?'A':'B')}});Require(!r.registrationFailed,"preflight filled too early");}
        auto full=hotkeys->Reconcile({{"switch",Key('A')}});Require(full.registrationFailed&&full.registrationError==ERROR_NOT_ENOUGH_MEMORY&&full.pendingCount==1023&&hotkeys->Action(1123).empty(),"capacity failure did not quarantine stale action");
        auto same=hotkeys->Reconcile({{"switch",Key('B')}});Require(!same.registrationFailed&&hotkeys->Action(1123)=="switch","verified unchanged mapping remained blocked");
        fake.failAllRelease=false;Require(hotkeys->RetryCleanup().pendingCount==0,"bounded cleanup retry failed");auto next=hotkeys->Reconcile({{"switch",Key('A')}});Require(!next.registrationFailed&&hotkeys->Action(1123).empty()&&hotkeys->Action(1124)=="switch","bounded recovery failed");}
    std::cout<<"PASS allocation denied after system call: rollback, committed retirement, reconciliation and unknown commit retain tokens\n";return 0;
}catch(const std::exception& error){denyAllocation=false;std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
