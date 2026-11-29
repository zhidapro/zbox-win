#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>

namespace zbox {
// Producers enqueue only. The UI thread drains and persists before consuming an
// event; failed writes leave the same event and its original timestamp retryable.
class UsageSessionLedger {
public:
    static constexpr uint64_t HostActions=UINT64_MAX;
    struct Event {
        std::string app,window;uint64_t session,tick;bool opened,finish=false,performed=false;
        // Retained pins and the recorder keep their window when shown again.
        bool RetainsWindowIdentity()const{
            return app=="official.pin"||app=="official.recorder"||
                ((app=="official.screenshot"||app=="official.capture-pin")&&window.starts_with("capture-pin-"));
        }
    };
private:
    using Key=std::tuple<std::string,uint64_t,std::string>;
    std::mutex mutex_;
    std::deque<Event> pending_;
    std::map<Key,uint64_t> windows_;
    std::set<Key> seenWindows_;
    std::map<std::string,uint64_t> finalized_;
    std::map<std::pair<std::string,uint64_t>,uint64_t> executions_;
    size_t queuedEvents_=0;
public:
    void Post(Event event){
        std::lock_guard lock(mutex_);
        if(pending_.size()>=512||(!event.finish&&queuedEvents_>=256))throw std::runtime_error("usage_queue_budget");
        pending_.push_back(std::move(event));
        if(!pending_.back().finish)++queuedEvents_;
    }
    template<class Save> void Drain(Save save){
        while(true){
            std::unique_lock lock(mutex_);
            if(pending_.empty())return;
            auto event=pending_.front();
            lock.unlock(); // Never hold the producer lock across filesystem I/O.
            auto ended=finalized_.find(event.app);
            if(ended==finalized_.end()||event.session>ended->second){
                if(event.performed){
                    auto& last=executions_[{event.app,event.session}];auto number=std::stoull(event.window);
                    if(number>last){save(event.app,1,0);last=number;}
                }else if(event.finish){
                    // Allocate the tombstone before any persistent side effect.
                    auto end=finalized_.try_emplace(event.app,0).first;
                    for(auto it=windows_.begin();it!=windows_.end();){
                        if(std::get<0>(it->first)!=event.app||std::get<1>(it->first)!=event.session){++it;continue;}
                        save(event.app,0,event.tick>=it->second?event.tick-it->second:0);
                        it=windows_.erase(it);
                    }
                    end->second=event.session;
                    std::erase_if(seenWindows_,[&](const auto& key){return std::get<0>(key)==event.app&&std::get<1>(key)==event.session;});
                    std::erase_if(executions_,[&](const auto& item){return item.first.first==event.app&&item.first.second<=event.session;});
                }else{
                    Key key{event.app,event.session,event.window};
                    auto found=windows_.find(key);
                    if(event.opened&&found==windows_.end()){
                        auto inserted=windows_.emplace(key,event.tick).first;
                        bool firstDisplay=false;
                        try{
                            const bool retained=event.RetainsWindowIdentity();
                            if(retained)firstDisplay=seenWindows_.insert(key).second;
                            if(!retained||firstDisplay)save(event.app,1,0);
                        }catch(...){windows_.erase(inserted);if(firstDisplay)seenWindows_.erase(key);throw;}
                    }else if(!event.opened&&found!=windows_.end()){
                        save(event.app,0,event.tick>=found->second?event.tick-found->second:0);
                        windows_.erase(found);
                    }
                }
            }
            lock.lock();
            if(!event.finish)--queuedEvents_;
            pending_.pop_front();
        }
    }
    // Validation only; all consumers, including this observer, use the UI thread.
    bool HasWindow(const std::string& app,uint64_t session,const std::string& window)const{return windows_.contains({app,session,window});}
};
}
