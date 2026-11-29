// Standalone model fixture; this is not linked to or used by the product.
#include <cstdint>
#include <deque>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>

using Token=std::uint64_t;
struct Notice {std::string app,window;Token token,tick;bool opened;};
using Key=std::tuple<std::string,Token,std::string>;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct LedgerFixture {
    std::map<std::string,Token> active,finalized;
    std::map<Key,Token> windows;
    std::map<std::string,Token> opens,duration;
    std::deque<Notice> queue;
    int writesBeforeFailure=-1;
    void Start(const std::string& app,Token token){Require(!active.contains(app),"previous session not finalized");Require(token>finalized[app],"old token");active[app]=token;}
    void Post(Notice notice){queue.push_back(std::move(notice));}
    void Apply(const Notice& notice){
        if(notice.token<=finalized[notice.app])return;
        Key key{notice.app,notice.token,notice.window};auto found=windows.find(key);
        if(notice.opened){if(found==windows.end()){windows.emplace(key,notice.tick);++opens[notice.app];}return;}
        if(found==windows.end())return;
        Require(notice.tick>=found->second,"nonmonotonic close");
        if(writesBeforeFailure==0){writesBeforeFailure=-1;throw std::runtime_error("injected persistence failure");}
        if(writesBeforeFailure>0)--writesBeforeFailure;
        duration[notice.app]+=notice.tick-found->second;windows.erase(found);
    }
    void Drain(){while(!queue.empty()){Apply(queue.front());queue.pop_front();}}
    void Finalize(const std::string& app,Token token,Token tick){
        Require(active.contains(app)&&active.at(app)==token,"not active session");Drain();
        for(auto it=windows.begin();it!=windows.end();){auto key=it->first;++it;if(std::get<0>(key)==app&&std::get<1>(key)==token)Apply({app,std::get<2>(key),token,tick,false});}
        finalized[app]=token;active.erase(app);
    }
};
int main(){try{
    {
        LedgerFixture f;f.Start("pin",1);f.Post({"pin","one",1,100,true});f.Post({"pin","one",1,140,false});f.Finalize("pin",1,150);
        Require(f.opens["pin"]==1&&f.duration["pin"]==40&&f.windows.empty(),"queued open/close order");
        f.Post({"pin","one",1,160,false});f.Post({"pin","one",1,170,true});f.Drain();Require(f.opens["pin"]==1&&f.duration["pin"]==40,"late old events ignored");
    }
    {
        LedgerFixture f;f.Start("pin",1);f.Post({"pin","old",1,100,true});bool rejected=false;try{f.Start("pin",2);}catch(const std::runtime_error&){rejected=true;}Require(rejected,"restart must wait for old finalization");
        f.Finalize("pin",1,150);f.Start("pin",2);f.Post({"pin","new",2,200,true});f.Post({"pin","old",1,220,false});f.Drain();
        Require(f.windows.contains({"pin",2,"new"})&&f.duration["pin"]==50,"old close must not close replacement");f.Finalize("pin",2,250);Require(f.duration["pin"]==100&&f.opens["pin"]==2,"new session retained");
    }
    {
        LedgerFixture f;f.Start("pin",1);f.Post({"pin","one",1,10,true});f.Post({"pin","two",1,20,true});f.Drain();f.writesBeforeFailure=1;bool failed=false;try{f.Finalize("pin",1,50);}catch(const std::runtime_error&){failed=true;}
        Require(failed&&f.active.contains("pin")&&f.finalized["pin"]==0&&f.duration["pin"]==40&&f.windows.size()==1,"partial persistence must remain retryable");
        f.Finalize("pin",1,50);Require(f.duration["pin"]==70&&f.windows.empty(),"retry must not double count");
    }
    {
        LedgerFixture f;f.Start("pin",1);f.Post({"pin","one",1,10,true});f.Drain(); // Cancelled close performs no finalization.
        Require(f.active.contains("pin")&&f.windows.size()==1&&f.duration["pin"]==0,"cancel must preserve session");
        f.Post({"pin","one",1,10,true});f.Post({"pin","one",1,30,false});f.Post({"pin","one",1,30,false});f.Finalize("pin",1,40);
        Require(f.opens["pin"]==1&&f.duration["pin"]==20,"duplicate open/close must be idempotent");
    }
    std::cout<<"PASS queued events, stale generation, partial write retry, cancellation and duplicate events\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
