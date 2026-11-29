#include "host_hotkeys_state_prototype.hpp"
#include <vector>

namespace zbox::hotkeys::prototype {
void State::Retire(const Binding& binding){if(!backend_.Unregister(binding.token))pending_.emplace(binding.token,binding);}
Result State::Reconcile(const std::map<std::string,std::uint16_t>& committed){
    if(uncertain_)return {Commit::Unknown,false,!pending_.empty()};
    // The supplied snapshot is already committed: retire obsolete actions even
    // if a different new registration subsequently fails.
    for(auto it=active_.begin();it!=active_.end();){auto wanted=committed.find(it->first);if(wanted==committed.end()||!wanted->second||wanted->second!=it->second.key){auto old=it->second;it=active_.erase(it);Retire(old);}else ++it;}
    std::set<unsigned> used;for(const auto& [id,key]:committed){(void)id;if(!key)continue;if(!(key&255)||!(key>>8&6u)||(key>>8&~15u)||!used.insert(key&0x07ff).second)return {Commit::RuntimeOnly,true,!pending_.empty()};}
    std::map<std::string,Binding> added;
    for(const auto& [id,key]:committed){if(!key||active_.contains(id))continue;
        if(next_>=0xBFFF){for(const auto& [name,binding]:added){(void)name;Retire(binding);}return {Commit::RuntimeOnly,true,!pending_.empty()};}
        Binding binding{next_++,key};if(!backend_.Register(binding.token,binding.key)){for(const auto& [name,item]:added){(void)name;Retire(item);}return {Commit::RuntimeOnly,true,!pending_.empty()};}added.emplace(id,binding);
    }
    active_.merge(added);return {Commit::RuntimeOnly,false,!pending_.empty()};
}
Result State::Recover(const std::map<std::string,std::uint16_t>& committed){
    if(!uncertain_)return Reconcile(committed);
    for(auto it=active_.begin();it!=active_.end();){if(blocked_.contains(it->second.token)){auto old=it->second;it=active_.erase(it);Retire(old);}else ++it;}
    for(auto it=pending_.begin();it!=pending_.end();){if(backend_.Unregister(it->first))it=pending_.erase(it);else ++it;}
    if(!pending_.empty())return {Commit::Unknown,false,true};
    blocked_.clear();uncertain_=false;return Reconcile(committed);
}
Result State::RecoverFrom(const std::function<std::optional<std::map<std::string,std::uint16_t>>()>& readSnapshot){
    if(!uncertain_)return {Commit::NotCommitted,false,!pending_.empty()};
    std::optional<std::map<std::string,std::uint16_t>> snapshot;
    try{if(readSnapshot)snapshot=readSnapshot();}catch(...){return {Commit::Unknown,false,!pending_.empty()};}
    if(!snapshot)return {Commit::Unknown,false,!pending_.empty()};return Recover(*snapshot);
}
Result State::Apply(const std::map<std::string,std::uint16_t>& desired,const std::function<Commit()>& commit){
    if(!commit)return Reconcile(desired);
    if(uncertain_)return {Commit::Unknown,false,!pending_.empty()};
    std::set<unsigned> used;for(const auto& [id,key]:desired){(void)id;if(!key)continue;if(!(key&255)||!(key>>8&6u)||(key>>8&~15u)||!used.insert(key&0x07ff).second)return {Commit::NotCommitted,true,!pending_.empty()};}
    std::map<std::string,Binding> next;std::vector<Binding> created;
    auto rollback=[&]{for(const auto& binding:created)Retire(binding);};
    for(const auto& [id,key]:desired){if(!key)continue;auto old=active_.find(id);if(old!=active_.end()&&old->second.key==key){next.emplace(id,old->second);continue;}
        if(next_>=0xBFFF){rollback();return {Commit::NotCommitted,true,!pending_.empty()};}
        Binding binding{next_++,key};if(!backend_.Register(binding.token,binding.key)){rollback();return {Commit::NotCommitted,true,!pending_.empty()};}created.push_back(binding);next.emplace(id,binding);
    }
    Commit outcome=Commit::Unknown;try{outcome=commit();}catch(...){outcome=Commit::Unknown;}
    if(outcome==Commit::NotCommitted){rollback();return {outcome,false,!pending_.empty()};}
    if(outcome==Commit::Unknown){
        uncertain_=true;for(const auto& [id,binding]:active_){auto item=next.find(id);if(item==next.end()||item->second.token!=binding.token)blocked_.insert(binding.token);}
        for(const auto& binding:created)pending_.emplace(binding.token,binding);
        return {outcome,false,!pending_.empty()};
    }
    auto old=std::move(active_);active_=std::move(next);
    for(const auto& [id,binding]:old){auto item=active_.find(id);if(item==active_.end()||item->second.token!=binding.token)Retire(binding);}
    return {outcome,false,!pending_.empty()};
}
bool State::RetryCleanup(){if(uncertain_)return false;for(auto it=pending_.begin();it!=pending_.end();){if(backend_.Unregister(it->first))it=pending_.erase(it);else ++it;}return pending_.empty();}
std::string State::Action(int token)const{if(blocked_.contains(token))return {};for(const auto& [id,binding]:active_)if(binding.token==token)return id;return {};}
}
