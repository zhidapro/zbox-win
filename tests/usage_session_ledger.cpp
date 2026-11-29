#include "../src/usage_session_ledger.hpp"
#include <iostream>
#include <thread>

using zbox::UsageSessionLedger;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Fixture {
    UsageSessionLedger ledger;
    uint64_t opens=0,duration=0;
    int writesBeforeFailure=-1;
    void Drain(){ledger.Drain([&](const std::string&,uint64_t count,uint64_t milliseconds){if(writesBeforeFailure==0){writesBeforeFailure=-1;throw std::runtime_error("injected write failure");}if(writesBeforeFailure>0)--writesBeforeFailure;opens+=count;duration+=milliseconds;});}
};
int main(){try{
    {
        Fixture f;
        f.ledger.Post({"pin","old",1,10,true});f.ledger.Post({"pin","new",2,30,true});
        f.ledger.Post({"pin",{},1,50,false,true});f.Drain();
        Require(f.opens==2&&f.duration==40&&f.ledger.HasWindow("pin",2,"new"),"old retirement must preserve replacement window");
        f.ledger.Post({"pin","old",1,60,true});f.ledger.Post({"pin","old",1,70,false});f.Drain();
        Require(f.opens==2&&f.duration==40,"late retired events ignored");
        f.ledger.Post({"pin",{},2,80,false,true});f.Drain();Require(f.duration==90,"replacement session finalized once");
    }
    {
        Fixture f;f.ledger.Post({"pin","one",1,10,true});f.writesBeforeFailure=0;
        bool failed=false;try{f.Drain();}catch(...){failed=true;}
        Require(failed&&f.opens==0&&!f.ledger.HasWindow("pin",1,"one"),"failed open retained without memory commit");
        f.Drain();f.ledger.Post({"pin","one",1,30,false});f.ledger.Post({"pin","one",1,40,false});f.Drain();
        Require(f.opens==1&&f.duration==20,"duplicate close ignored");
        f.ledger.Post({"pin","one",1,50,true});f.Drain();Require(f.opens==2,"reused window identity can legitimately reopen");
    }
    for(const auto* app:{"official.pin","official.recorder"}){
        Fixture f;
        f.ledger.Post({app,"main",1,10,true});
        f.ledger.Post({app,"main",1,30,false});
        f.ledger.Post({app,"main",1,50,true});
        f.ledger.Post({app,"main",1,80,false});
        f.Drain();
        Require(f.opens==1&&f.duration==50,"redisplaying a retained window resumes time without another open");
    }
    {
        Fixture f;f.ledger.Post({"pin","one",1,10,true});f.ledger.Post({"pin","two",1,20,true});f.Drain();
        f.ledger.Post({"pin",{},1,50,false,true});f.writesBeforeFailure=1;
        bool failed=false;try{f.Drain();}catch(...){failed=true;}
        Require(failed&&f.duration==40,"partial finalization kept first successful write");f.Drain();
        Require(f.duration==70&&!f.ledger.HasWindow("pin",1,"two"),"retry uses original exit time without duplicate duration");
    }
    {
        Fixture f;std::thread producer([&]{for(int i=0;i<256;++i)f.ledger.Post({"pin",std::to_string(i),1,10,true});});producer.join();
        bool full=false;try{f.ledger.Post({"pin","overflow",1,10,true});}catch(...){full=true;}
        Require(full,"event queue bounded with explicit failure");
        f.ledger.Post({"pin",{},1,20,false,true});f.Drain();Require(f.opens==256&&f.duration==2560,"full event queue reserves terminal marker capacity");
    }
    {
        UsageSessionLedger ledger;ledger.Post({"pin","one",1,10,true});uint64_t duration=0;
        ledger.Drain([&](const std::string&,uint64_t count,uint64_t milliseconds){
            // A producer remains able to enqueue while the consumer persists.
            if(count)ledger.Post({"pin","one",1,30,false});duration+=milliseconds;
        });
        Require(duration==20,"persistence must not hold the producer mutex");
        for(int i=0;i<512;++i)ledger.Post({"pin",{},static_cast<uint64_t>(i+2),30,false,true});
        bool full=false;try{ledger.Post({"pin",{},514,30,false,true});}catch(...){full=true;}
        Require(full,"terminal queue is also bounded");ledger.Drain([](const std::string&,uint64_t,uint64_t){});
    }
    std::cout<<"PASS exact session retirement, queued writes, duplicates, partial retry, bounded producer queue\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
