#include "host_hotkeys_candidate.hpp"
#include <commctrl.h>
#include <algorithm>
#include <string_view>

namespace zbox::hotkeys::candidate {
namespace {
class Win32Api final:public Api {
public:
    bool Register(HWND owner,int token,UINT mods,UINT key,DWORD& error)noexcept override{if(RegisterHotKey(owner,token,mods,key)){error=ERROR_SUCCESS;return true;}error=GetLastError();return false;}
    bool Unregister(HWND owner,int token,DWORD& error)noexcept override{if(UnregisterHotKey(owner,token)){error=ERROR_SUCCESS;return true;}error=GetLastError();return false;}
};
Api& DefaultApi(){static Win32Api api;return api;}
Result WrongThread(){Result result;result.wrongThread=true;return result;}
Result Busy(){Result result;result.busy=true;return result;}
struct BusyGuard {bool& busy;explicit BusyGuard(bool& value):busy(value){busy=true;}~BusyGuard(){busy=false;}};
bool ValidActions(const std::map<std::string,WORD>& desired){
    return desired.size()<=MaxBindings&&std::all_of(desired.begin(),desired.end(),[](const auto& binding){
        const auto& id=binding.first;
        return !id.empty()&&id.size()<=MaxActionBytes&&id.find('\0')==id.npos;
    });
}
bool ValidKey(WORD key){return LOBYTE(key)&&(HIBYTE(key)&(HOTKEYF_CONTROL|HOTKEYF_ALT))&&!(HIBYTE(key)&~15u);}
constexpr WORD ChordMask=0x07ff; // RegisterHotKey ignores HOTKEYF_EXT.
using Counts=std::array<uint16_t,ChordMask+1>;
Counts CountChords(const std::map<std::string,WORD>& desired){
    Counts counts{};
    for(const auto& [id,key]:desired){(void)id;if(ValidKey(key))++counts[key&ChordMask];}
    return counts;
}
bool Usable(WORD key,const Counts& counts){return ValidKey(key)&&counts[key&ChordMask]==1;}
bool Valid(const std::map<std::string,WORD>& desired){
    if(!ValidActions(desired))return false;
    const auto counts=CountChords(desired);
    return std::all_of(desired.begin(),desired.end(),[&](const auto& binding){return !binding.second||Usable(binding.second,counts);});
}
UINT Modifiers(WORD key){UINT mods=MOD_NOREPEAT;if(HIBYTE(key)&HOTKEYF_CONTROL)mods|=MOD_CONTROL;if(HIBYTE(key)&HOTKEYF_ALT)mods|=MOD_ALT;if(HIBYTE(key)&HOTKEYF_SHIFT)mods|=MOD_SHIFT;return mods;}
bool Lookup(const std::map<std::string,WORD>& values,const char* action,WORD& key)noexcept{for(const auto& [id,value]:values)if(std::string_view(id)==action){key=value;return true;}return false;}
}
HostHotkeys::HostHotkeys(HWND owner):HostHotkeys(owner,DefaultApi()){}
HostHotkeys::HostHotkeys(HWND owner,Api& api):owner_(owner),thread_(GetCurrentThreadId()),api_(api){}
HostHotkeys::~HostHotkeys(){if(!OnThread())return;DWORD error=0;for(std::size_t i=0;i<activeCount_;++i)api_.Unregister(owner_,active_[i].token,error);for(std::size_t i=0;i<pendingCount_;++i)api_.Unregister(owner_,pending_[i].token,error);}
bool HostHotkeys::OnThread()const noexcept{return GetCurrentThreadId()==thread_;}
Result HostHotkeys::Report(Commit commit,bool failed,DWORD error,std::exception_ptr exception)const{
    Result result;result.commit=commit;result.registrationFailed=failed;result.registrationError=error;result.commitError=exception;result.pendingCount=pendingCount_;return result;
}
void HostHotkeys::Retire(const Binding& binding)noexcept{
    DWORD error=0;if(!api_.Unregister(owner_,binding.token,error)){auto& issue=pending_[pendingCount_++];issue={binding.token,binding.action,binding.key,error,true};}
}
void HostHotkeys::Cleanup()noexcept{
    for(std::size_t i=0;i<pendingCount_;){DWORD error=0;if(api_.Unregister(owner_,pending_[i].token,error)){pending_[i]=pending_[--pendingCount_];}else{pending_[i].error=error;pending_[i].attempted=true;++i;}}
}
Result HostHotkeys::Apply(const std::map<std::string,WORD>& desired,const std::function<Commit()>& commit){
    if(!OnThread())return WrongThread();if(!commit)return Reconcile(desired);if(busy_)return Busy();BusyGuard guard(busy_);if(uncertain_)return Report(Commit::Unknown);
    if(!Valid(desired))return Report(Commit::NotCommitted,true,ERROR_INVALID_PARAMETER);
    auto& next=nextWorkspace_;auto& created=createdWorkspace_;std::size_t nextCount=0,createdCount=0,removed=0;
    for(std::size_t i=0;i<activeCount_;++i){WORD want=0;if(!Lookup(desired,active_[i].action.data(),want)||want!=active_[i].key)++removed;}
    for(const auto& [id,key]:desired){if(!key)continue;auto& item=next[nextCount++];item={};std::copy(id.begin(),id.end(),item.action.begin());item.key=key;
        for(std::size_t i=0;i<activeCount_;++i)if(std::string_view(active_[i].action.data())==id&&active_[i].key==key){item=active_[i];break;}}
    std::size_t newCount=0;for(std::size_t i=0;i<nextCount;++i)if(!next[i].token)++newCount;
    if(pendingCount_+newCount+removed>MaxPending)return Report(Commit::NotCommitted,true,ERROR_NOT_ENOUGH_MEMORY);
    for(std::size_t i=0;i<nextCount;++i){auto& binding=next[i];if(binding.token)continue;DWORD error=0;
        if(next_>=0xBFFF)error=ERROR_NO_SYSTEM_RESOURCES;else{binding.token=next_++;if(api_.Register(owner_,binding.token,Modifiers(binding.key),LOBYTE(binding.key),error)){created[createdCount++]=binding;continue;}}
        for(std::size_t j=0;j<createdCount;++j)Retire(created[j]);auto result=Report(Commit::NotCommitted,true,error);result.failedAction=binding.action;result.failedKey=binding.key;return result;
    }
    Commit outcome=Commit::Unknown;std::exception_ptr exception;try{outcome=commit();}catch(...){exception=std::current_exception();}if(outcome==Commit::RuntimeOnly)outcome=Commit::Unknown;
    if(outcome==Commit::NotCommitted){for(std::size_t i=0;i<createdCount;++i)Retire(created[i]);return Report(outcome,false,ERROR_SUCCESS,exception);}
    if(outcome==Commit::Unknown){uncertain_=true;for(std::size_t i=0;i<activeCount_;++i){bool kept=false;for(std::size_t j=0;j<nextCount;++j)if(active_[i].token==next[j].token)kept=true;if(!kept)active_[i].blocked=true;}
        for(std::size_t i=0;i<createdCount;++i)pending_[pendingCount_++]={created[i].token,created[i].action,created[i].key,ERROR_SUCCESS,false};return Report(outcome,false,ERROR_SUCCESS,exception);}
    for(std::size_t i=0;i<activeCount_;++i){bool kept=false;for(std::size_t j=0;j<nextCount;++j)if(active_[i].token==next[j].token)kept=true;if(!kept)Retire(active_[i]);}
    std::copy_n(next.begin(),nextCount,active_.begin());activeCount_=nextCount;return Report(Commit::Committed);
}
bool HostHotkeys::ValidChanges(const std::map<std::string,WORD>& before,const std::map<std::string,WORD>& desired){
    if(!ValidActions(desired))return false;
    const auto counts=CountChords(desired);
    for(const auto& [id,key]:desired){
        const auto old=before.find(id);
        if(key&&(old==before.end()||old->second!=key)&&!Usable(key,counts))return false;
    }
    return true;
}
bool HostHotkeys::IsActive(const std::string& action,WORD key)const noexcept{
    if(!OnThread()||busy_||!key)return false;
    for(std::size_t i=0;i<activeCount_;++i){
        const auto& binding=active_[i];
        if(binding.key==key&&!binding.blocked&&action==binding.action.data())return true;
    }
    return false;
}
Result HostHotkeys::ApplyChanges(const std::map<std::string,WORD>& before,const std::map<std::string,WORD>& desired,const std::function<Commit()>& commit){
    if(!OnThread())return WrongThread();if(busy_)return Busy();if(uncertain_)return Report(Commit::Unknown);
    if(!commit||!ValidChanges(before,desired))return Report(Commit::NotCommitted,true,ERROR_INVALID_PARAMETER);
    auto runtime=desired;
    // An unchanged binding that failed earlier is not part of this edit. Keep
    // successful bindings, but do not let an unrelated occupied key veto a save.
    for(auto& [id,key]:runtime){auto old=before.find(id);if(old==before.end()||old->second!=key)continue;
        if(!IsActive(id,key))key=0;
    }
    return Apply(runtime,commit);
}
Result HostHotkeys::Reconcile(const std::map<std::string,WORD>& committed){if(!OnThread())return WrongThread();if(busy_)return Busy();BusyGuard guard(busy_);return ReconcilePrepared(committed);}
Result HostHotkeys::ReconcilePrepared(const std::map<std::string,WORD>& committed){
    if(uncertain_)return Report(Commit::Unknown);
    const bool valid=ValidActions(committed);
    const auto counts=valid?CountChords(committed):Counts{};
    // Persisted conflicts have no unambiguous action. Keep only independent chords.
    auto keep=[&](const Binding& binding){
        WORD want=0;
        return Lookup(committed,binding.action.data(),want)&&want==binding.key&&(!valid||Usable(want,counts));
    };
    std::size_t removed=0,newCount=0;
    for(std::size_t i=0;i<activeCount_;++i)if(!keep(active_[i]))++removed;
    if(valid)for(const auto& [id,key]:committed){if(!Usable(key,counts))continue;bool found=false;for(std::size_t i=0;i<activeCount_;++i)if(std::string_view(active_[i].action.data())==id&&active_[i].key==key)found=true;if(!found)++newCount;}
    if(pendingCount_+removed+newCount>MaxPending){for(std::size_t i=0;i<activeCount_;++i)if(!keep(active_[i]))active_[i].blocked=true;return Report(Commit::RuntimeOnly,true,ERROR_NOT_ENOUGH_MEMORY);}
    for(std::size_t i=0;i<activeCount_;){if(!keep(active_[i])){auto old=active_[i];active_[i]=active_[--activeCount_];Retire(old);}else{if(valid)active_[i].blocked=false;++i;}}
    if(!valid)return Report(Commit::RuntimeOnly,true,ERROR_INVALID_PARAMETER);
    auto& added=createdWorkspace_;std::size_t count=0;auto result=Report(Commit::RuntimeOnly);
    for(const auto& [id,key]:committed){if(!key)continue;bool found=false;for(std::size_t i=0;i<activeCount_;++i)if(std::string_view(active_[i].action.data())==id)found=true;if(found)continue;
        Binding binding{};std::copy(id.begin(),id.end(),binding.action.begin());binding.key=key;DWORD error=0;
        if(!Usable(key,counts))error=ValidKey(key)?ERROR_HOTKEY_ALREADY_REGISTERED:ERROR_INVALID_PARAMETER;
        else if(next_>=0xBFFF)error=ERROR_NO_SYSTEM_RESOURCES;
        else{binding.token=next_++;if(api_.Register(owner_,binding.token,Modifiers(key),LOBYTE(key),error)){added[count++]=binding;continue;}}
        if(!result.registrationFailed){result=Report(Commit::RuntimeOnly,true,error);result.failedAction=binding.action;result.failedKey=binding.key;}
    }
    for(std::size_t i=0;i<count;++i)active_[activeCount_++]=added[i];return result;
}
Result HostHotkeys::RetryCleanup(){if(!OnThread())return WrongThread();if(busy_)return Busy();BusyGuard guard(busy_);if(uncertain_)return Report(Commit::Unknown);Cleanup();return Report(Commit::RuntimeOnly);}
Result HostHotkeys::RecoverFrom(const std::function<std::optional<std::map<std::string,WORD>>()>& readSnapshot){
    if(!OnThread())return WrongThread();if(busy_)return Busy();BusyGuard guard(busy_);if(!uncertain_)return Report(Commit::NotCommitted);
    std::optional<std::map<std::string,WORD>> snapshot;try{if(readSnapshot)snapshot=readSnapshot();}catch(...){return Report(Commit::Unknown,false,ERROR_SUCCESS,std::current_exception());}if(!snapshot)return Report(Commit::Unknown);
    std::size_t blocked=0;for(std::size_t i=0;i<activeCount_;++i)if(active_[i].blocked)++blocked;if(pendingCount_+blocked>MaxPending)return Report(Commit::Unknown,true,ERROR_NOT_ENOUGH_MEMORY);
    for(std::size_t i=0;i<activeCount_;){if(active_[i].blocked){auto old=active_[i];active_[i]=active_[--activeCount_];Retire(old);}else ++i;}
    Cleanup();if(pendingCount_)return Report(Commit::Unknown);uncertain_=false;auto result=ReconcilePrepared(*snapshot);if(result.registrationFailed||result.pendingCount){uncertain_=true;result.commit=Commit::Unknown;}return result;
}
std::string HostHotkeys::Action(WPARAM token)const{if(!OnThread()||busy_)return {};for(std::size_t i=0;i<activeCount_;++i)if(static_cast<WPARAM>(active_[i].token)==token&&!active_[i].blocked)return active_[i].action.data();return {};}
const CleanupIssue* HostHotkeys::PendingAt(std::size_t index)const noexcept{if(!OnThread()||busy_||index>=pendingCount_)return nullptr;return &pending_[index];}
}
