#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

// Isolated state-machine experiment; not connected to Win32 or product code.
namespace zbox::hotkeys::prototype {
enum class Commit { NotCommitted, Committed, Unknown, RuntimeOnly };
struct Result {Commit commit=Commit::NotCommitted;bool registrationFailed=false,cleanupPending=false;};
class Backend {
public:
    virtual ~Backend()=default;
    virtual bool Register(int token,std::uint16_t key)=0;
    virtual bool Unregister(int token)=0;
};
class State {
    struct Binding {int token;std::uint16_t key;};
    Backend& backend_;int next_=100;bool uncertain_=false;
    std::map<std::string,Binding> active_;
    std::map<int,Binding> pending_;
    std::set<int> blocked_;
    void Retire(const Binding& binding);
public:
    explicit State(Backend& backend):backend_(backend){}
    Result Apply(const std::map<std::string,std::uint16_t>& desired,const std::function<Commit()>& commit);
    Result Reconcile(const std::map<std::string,std::uint16_t>& committed);
    // Only call after independently reading an authoritative committed snapshot.
    Result Recover(const std::map<std::string,std::uint16_t>& committed);
    Result RecoverFrom(const std::function<std::optional<std::map<std::string,std::uint16_t>>()>& readSnapshot);
    bool RetryCleanup();
    std::string Action(int token)const;
    bool Uncertain()const{return uncertain_;}
    std::size_t Pending()const{return pending_.size();}
};
}
