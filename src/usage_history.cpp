#include "usage_history.hpp"
#include <windows.h>
#include <algorithm>
#include <ctime>
#include <iterator>
namespace zbox::usage {
Millis Now(){FILETIME f{};GetSystemTimeAsFileTime(&f);ULARGE_INTEGER t{};t.LowPart=f.dwLowDateTime;t.HighPart=f.dwHighDateTime;return static_cast<Millis>(t.QuadPart/10000-11644473600000ULL);}
namespace {
void Advance(StoredRecord& record,Millis start,Millis end){if(end<=start)return;if(!record.intervals.empty()&&record.intervals.back().end==start)record.intervals.back().end=end;else record.intervals.push_back({start,end});}
std::tm Local(Millis value){auto seconds=static_cast<time_t>(value/1000);std::tm result{};localtime_s(&result,&seconds);return result;}
Millis Stamp(std::tm value){value.tm_isdst=-1;return static_cast<Millis>(mktime(&value))*1000;}
Millis RangeStart(int range,Millis at){
    auto date=Local(at);date.tm_hour=date.tm_min=date.tm_sec=0;
    if(range>=1&&range<=3)date.tm_mday-=range==1?6:range==2?29:89;
    if(range==4){--date.tm_year;if(date.tm_mon==1&&date.tm_mday==29)date.tm_mday=28;}
    return Stamp(date);
}
}
Millis HistoryRangeStart(int range,Millis now){return range==5?std::numeric_limits<Millis>::min():RangeStart(range,now);}
void History::Initialize(const std::filesystem::path& file,const std::map<std::string,LegacyTotals>& legacy){
    auto index=std::make_unique<HistoryIndex>(file);
    auto existing=index->LoadTail(),next=existing;
    for(const auto& [id,total]:legacy)if(!next.contains(id))next[id].legacy=total;
    if(next.size()!=existing.size())index->Commit(existing,next);
    active_.clear();
    for(const auto& [id,r]:next){
        auto& state=active_[id];
        if(!r.opens.empty())state.checkpoint=r.opens.back();
        if(!r.intervals.empty())state.checkpoint=std::max(state.checkpoint,r.intervals.back().end);
    }
    records_=std::move(next);
    index_=std::move(index);
    ++revision_;
}
void History::Post(const UsageSessionLedger::Event& event){std::lock_guard lock(mutex_);if(pending_.size()>=512)throw std::runtime_error("usage_history_queue_full");pending_.push_back(event);}
void History::Drain(Millis now,uint64_t tick){
    std::deque<UsageSessionLedger::Event> events;
    {
        std::lock_guard lock(mutex_);
        events=pending_;
    }
    if(events.empty()&&std::none_of(active_.begin(),active_.end(),[now](const auto& item){
        return !item.second.windows.empty()&&item.second.checkpoint<now;
    }))return;

    auto records=records_;
    auto active=active_;
    for(const auto& event:events){
        auto& state=active[event.app];
        if(event.session<=state.finalized)continue;
        auto& record=records[event.app];
        auto at=std::max(state.checkpoint,now-static_cast<Millis>(tick>=event.tick?tick-event.tick:0));
        if(!state.windows.empty())Advance(record,state.checkpoint,at);state.checkpoint=at;
        auto key=std::pair{event.session,event.window};
        if(event.performed){auto number=std::stoull(event.window);auto& last=state.executions[event.session];if(number>last){record.opens.push_back(at);last=number;}}
        else if(event.finish){state.finalized=event.session;std::erase_if(state.windows,[&](const auto& item){return item.first==event.session;});std::erase_if(state.seen,[&](const auto& item){return item.first==event.session;});std::erase_if(state.executions,[&](const auto& item){return item.first<=event.session;});}
        else if(event.opened){
            if(state.windows.insert(key).second&&(!event.RetainsWindowIdentity()||state.seen.insert(key).second))
                record.opens.push_back(at);
        }
        else state.windows.erase(key);
    }
    for(auto& [id,state]:active)if(!state.windows.empty()&&state.checkpoint<now){
        Advance(records.at(id),state.checkpoint,now);
        state.checkpoint=now;
    }
    // Publish the batch only after the atomic write so a failed drain can retry it.
    if(records!=records_){
        index_->Commit(records_,records);
        ++revision_;
        // Only the tail can be extended by the next batch.
        for(auto& [id,record]:records){
            (void)id;
            if(record.opens.size()>1){record.opens.front()=record.opens.back();record.opens.resize(1);}
            if(record.intervals.size()>1){record.intervals.front()=record.intervals.back();record.intervals.resize(1);}
        }
    }
    records_=std::move(records);
    active_=std::move(active);
    std::lock_guard lock(mutex_);
    pending_.erase(pending_.begin(),pending_.begin()+events.size());
}
Records History::Snapshot(Millis now,Millis since)const{
    if(!index_)return {};
    auto result=index_->Load(since);
    for(const auto& [id,state]:active_)if(!state.windows.empty()&&now>since)Advance(result[id],state.checkpoint,std::max(now,state.checkpoint));
    return result;
}
Millis History::LastUsed(const std::string& id)const{
    auto found=records_.find(id);
    return found==records_.end()||found->second.opens.empty()?0:found->second.opens.back();
}
bool History::HasActiveWindows()const{
    return std::any_of(active_.begin(),active_.end(),[](const auto& item){return !item.second.windows.empty();});
}
std::vector<Bucket> HistorySeries(const Records& records,const std::string& selected,int range,Millis now){
    auto recordBegin=selected.empty()?records.begin():records.find(selected);
    auto recordEnd=selected.empty()||recordBegin==records.end()?records.end():std::next(recordBegin);
    auto first=now;
    if(range==5)for(auto record=recordBegin;record!=recordEnd;++record)
        if(!record->second.opens.empty())first=std::min(first,record->second.opens.front());
    auto start=RangeStart(range,range==5?first:now);
    const bool month=range==4||(range==5&&now-start>90LL*86400000);
    auto date=Local(start);if(month)date.tm_mday=1;
    std::vector<Bucket> result;auto cursor=Stamp(date);
    while(cursor<=now&&result.size()<MaxUsageBoundaries){Millis end;if(range==0)end=cursor+3600000;else{auto next=Local(cursor);if(month)++next.tm_mon;else ++next.tm_mday;end=Stamp(next);}if(end<=cursor)break;
        result.push_back({cursor,end});cursor=end;
    }
    for(auto record=recordBegin;record!=recordEnd;++record){
        const auto& opens=record->second.opens;
        const auto& intervals=record->second.intervals;
        auto open=std::lower_bound(opens.begin(),opens.end(),start);
        auto span=std::upper_bound(intervals.begin(),intervals.end(),start,
            [](Millis time,const Interval& interval){return time<interval.end;});
        // Stored opens and nonoverlapping intervals are ordered. Advance each cursor
        // once, retaining only an interval that continues into the next bucket.
        for(auto& bucket:result){
            while(open!=opens.end()&&*open<bucket.end&&*open<=now){++bucket.opens;++open;}
            const auto lower=std::max(start,bucket.start),upper=std::min(now,bucket.end);
            while(span!=intervals.end()&&span->start<upper){
                bucket.duration+=std::min(span->end,upper)-std::max(span->start,lower);
                if(span->end>upper)break;
                ++span;
            }
        }
    }
    return result;
}
}
