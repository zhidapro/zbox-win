#pragma once
#include <cstdint>
#include <string>
// Pure synthetic state model; no package paths, OS handles, IPC, or installation.
namespace web_lease_fixture {
struct Identity {std::string id,entry,generation;bool operator==(const Identity&)const=default;};
enum class Phase {Holding,AwaitingIdentity,AwaitingReady,Ready,Stopping,Exited,Released};
class Session {
    const Identity expected_;
    Phase phase_=Phase::Holding;
    uint32_t pid_=0;
public:
    explicit Session(Identity expected):expected_(std::move(expected)){}
    Phase State()const{return phase_;}
    bool Spawned(uint32_t pid,bool verified){
        if(phase_!=Phase::Holding||!pid)return false;
        pid_=pid;phase_=verified?Phase::AwaitingIdentity:Phase::Stopping;return verified;
    }
    bool AbortBeforeSpawn(){if(phase_!=Phase::Holding)return false;phase_=Phase::Exited;return true;}
    bool Bootstrap(const Identity& identity){
        if(phase_!=Phase::AwaitingIdentity)return false;
        if(identity.id.size()>128||identity.entry.size()>256||identity.generation.size()>128||identity!=expected_){phase_=Phase::Stopping;return false;}
        phase_=Phase::AwaitingReady;return true;
    }
    bool Ready(const Identity& confirmed,uint32_t pid){
        if(phase_!=Phase::AwaitingReady)return false;
        if(pid!=pid_||confirmed!=expected_){phase_=Phase::Stopping;return false;}
        phase_=Phase::Ready;return true;
    }
    void Stop(){if(phase_==Phase::Holding)phase_=Phase::Exited;else if(phase_!=Phase::Exited&&phase_!=Phase::Released)phase_=Phase::Stopping;}
    bool Exited(uint32_t pid){if(!pid_||pid!=pid_||phase_==Phase::Released||phase_==Phase::Exited)return false;phase_=Phase::Exited;return true;}
    bool Release(){if(phase_!=Phase::Exited)return false;phase_=Phase::Released;return true;}
};
}
