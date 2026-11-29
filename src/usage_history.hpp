#pragma once
#include "usage_store.hpp"
#include "usage_session_ledger.hpp"
#include <limits>
#include <memory>
#include <set>
namespace zbox::usage {
Millis Now();
Millis HistoryRangeStart(int range,Millis now);
std::vector<Bucket> HistorySeries(const Records&,const std::string&,int range,Millis now);
class History {
    struct Active {std::set<std::pair<uint64_t,std::string>> windows,seen; Millis checkpoint=0; uint64_t finalized=0;std::map<uint64_t,uint64_t> executions;};
    std::unique_ptr<HistoryIndex> index_;
    Records records_;
    std::map<std::string,Active> active_;
    std::deque<UsageSessionLedger::Event> pending_;
    std::mutex mutex_;
    uint64_t revision_=0;
public:
    void Initialize(const std::filesystem::path&,const std::map<std::string,LegacyTotals>&);
    void Post(const UsageSessionLedger::Event&);
    void Drain(Millis now,uint64_t tick);
    Records Snapshot(Millis now,Millis since=std::numeric_limits<Millis>::min()) const;
    Millis LastUsed(const std::string& id)const;
    uint64_t Revision()const{return revision_;}
    bool HasActiveWindows()const;
};
}
