#include "usage_history.hpp"
#include "common.hpp"
#include <iostream>
#include <windows.h>
#include <ctime>
#include <fstream>
#include <winsqlite/winsqlite3.h>
using namespace zbox;using namespace zbox::usage;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){if(argc!=2)return 2;auto dir=std::filesystem::path(argv[1])/std::to_wstring(GetTickCount64());std::filesystem::create_directories(dir);auto file=dir/L"history.dat";try{
    Require(ImportLegacyOnce(file,{{"official.pin",{12,9000}}}),"seed v2 usage migration");
    const auto legacy=ReadStore(file);
    History history;history.Initialize(file,{{"official.pin",{99,0}}});Millis t=Now();uint64_t tick=1000;
    auto event=[&](const char* window,uint64_t session,uint64_t elapsed,bool opened,bool finish=false){history.Post({"official.pin",window,session,tick+elapsed,opened,finish});history.Drain(t+elapsed,tick+elapsed);};
    event("a",1,0,true);event("b",1,1000,true);event("a",1,2000,false);event("b",1,3000,false);event("b",1,5000,true);event("b",1,6000,false);
    auto rows=history.Snapshot(t+7000);auto r=rows.at("official.pin");Require(r.opens.size()==2,"overlapping windows and redisplay must not duplicate opens");Millis total=0;for(auto span:r.intervals)total+=span.end-span.start;Require(total==4000,"union duration excludes hidden time");Require(r.legacy.opens==12&&r.legacy.windowMilliseconds==9000,"legacy totals retained");
    auto buckets=HistorySeries(rows,"official.pin",0,t+7000);uint64_t count=0;for(auto b:buckets)count+=b.opens;Require(count==2,"date charts exclude undated legacy");Require(HistorySeries(rows,"missing",1,t+7000).size()==7,"seven calendar days including empty buckets");
    event("new",2,7000,true);event("",1,8000,false,true);event("stale",1,9000,true);event("new",2,10000,false);r=history.Snapshot(t+10000).at("official.pin");Require(r.opens.size()==3,"old session retirement does not reopen stale events");
    History actions;actions.Initialize(dir/L"actions.dat",{{"official.switch",{}}});
    actions.Post({"official.reply","main",1,1000,true});
    actions.Post({"official.reply","main",1,1000,true});
    actions.Post({"official.reply","main",1,2000,false});
    actions.Post({"official.reply","main",1,3000,true});
    actions.Drain(t+3000,3000);
    actions.Drain(t+3200,3200);
    actions.Post({"official.switch","1",2,2500,false,false,true});
    actions.Post({"official.switch","1",2,2500,false,false,true});
    actions.Post({"official.switch","2",2,3400,false,false,true});
    actions.Post({"official.layout","1",3,3500,false,false,true});
    actions.Post({"official.reply","main",1,4000,false});
    actions.Drain(t+4000,4000);
    const auto uses=actions.Snapshot(t+4000);
    const auto& reply=uses.at("official.reply");
    Require(reply.opens.size()==2&&reply.intervals==std::vector<Interval>{{t+1000,t+2000},{t+3000,t+4000}},
        "opening a persistent panel again counts, duplicate open and hidden time do not");
    const auto& switching=uses.at("official.switch");
    Require(switching.opens==std::vector<Millis>{t+2500,t+3400}&&switching.intervals.empty()&&
        actions.LastUsed("official.switch")==t+3400,"headless actions keep occurrence time, count once and add no window time");
    Require(uses.at("official.layout").opens.size()==1&&uses.at("official.layout").intervals.empty(),"layout counts a successful direct action");
    actions.Post({"official.reply","1",UsageSessionLedger::HostActions,4100,false,false,true});
    actions.Post({"official.reply",{},1,4200,false,true});
    actions.Post({"official.reply","2",UsageSessionLedger::HostActions,4300,false,false,true});
    actions.Drain(t+4300,4300);
    const auto copies=actions.Snapshot(t+4300).at("official.reply");
    Require(copies.opens.size()==4&&copies.intervals==reply.intervals,
        "host-side copies count without a panel and survive native session retirement");
    auto seconds=static_cast<time_t>(t/1000);std::tm local{};localtime_s(&local,&seconds);local.tm_hour=local.tm_min=local.tm_sec=0;local.tm_isdst=-1;Millis midnight=static_cast<Millis>(mktime(&local))*1000;Records crossing;crossing["official.pin"].opens={midnight-60000};crossing["official.pin"].intervals={{midnight-60000,midnight+60000}};auto days=HistorySeries(crossing,"",1,midnight+120000);Require(days[days.size()-2].opens==1&&days.back().opens==0&&days[days.size()-2].duration==60000&&days.back().duration==60000,"count belongs to opening day and duration splits at midnight");
    crossing["official.pin"].opens.insert(crossing["official.pin"].opens.end(),{midnight,midnight,midnight+1});
    crossing["official.pin"].intervals={{midnight-60000,midnight},{midnight,midnight+60000}};
    crossing["official.diff"].opens={midnight};
    crossing["official.diff"].intervals={{midnight-60000,midnight+60000}};
    auto today=HistorySeries(crossing,"official.pin",0,midnight);
    Require(today.size()==1&&today[0].opens==2&&today[0].duration==0,"exact midnight includes duplicate opens but no future usage");
    today=HistorySeries(crossing,"",0,midnight+30000);
    Require(today[0].opens==4&&today[0].duration==60000,"combined chart clips overlapping apps at the range start and current time");
    auto recentFile=dir/L"bounded.dat";
    const auto oldOpen=midnight-2*86400000;
    crossing["old.app"]={{3,6000},{oldOpen},{{oldOpen,oldOpen+1000}}};
    WriteStore(recentFile,crossing);
    History bounded;bounded.Initialize(recentFile,{});
    const auto now=midnight+30000;
    auto recent=bounded.Snapshot(now,HistoryRangeStart(0,now));
    Require(recent.at("old.app").opens.empty()&&recent.at("old.app").intervals.empty()&&
        bounded.LastUsed("old.app")==oldOpen&&recent.at("old.app").legacy.opens==3,"bounded read preserves last use and legacy totals");
    auto boundedToday=HistorySeries(recent,"",0,now);
    Require(boundedToday[0].opens==today[0].opens&&boundedToday[0].duration==today[0].duration,
        "bounded read includes opens at midnight and overlapping intervals");
    Require(bounded.Snapshot(now)==crossing,"all-time read keeps older rows");
    History restart;restart.Initialize(file,{{"official.pin",{999,999}}});Require(restart.Snapshot(t+999000)==history.Snapshot(t+10000),"restart must not count host downtime or reimport changed legacy totals");
    Require(ReadStore(file)==legacy,"incremental index writes preserve the original file");
    for(int range=0;range<6;++range){auto series=HistorySeries(rows,"",range,t+7000);Require(!series.empty(),"all ranges render");for(size_t i=1;i<series.size();++i)Require(series[i-1].end==series[i].start,"contiguous calendar buckets");}
    auto index=file;index.replace_extension(L".sqlite");
    sqlite3* concurrent{};
    Require(sqlite3_open_v2(Utf8(index.wstring()).c_str(),&concurrent,SQLITE_OPEN_READWRITE,nullptr)==SQLITE_OK,"test index connection");
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> lock(concurrent,sqlite3_close);
    Require(sqlite3_exec(lock.get(),"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)==SQLITE_OK,"test index lock");
    auto before=restart.Snapshot(t+12000);
    restart.Post({"official.pin","retry",3,tick+11000,true,false});
    restart.Post({"official.pin","retry",3,tick+12000,false,false});
    bool rejected=false;try{restart.Drain(t+12000,tick+12000);}catch(...){rejected=true;}
    Require(rejected&&restart.Snapshot(t+12000)==before,"failed batch preserves the live history");
    sqlite3_exec(lock.get(),"ROLLBACK",nullptr,nullptr,nullptr);
    restart.Drain(t+12000,tick+12000);
    restart.Drain(t+12000,tick+12000);
    History again;again.Initialize(file,{});
    auto retried=again.Snapshot(t+12000).at("official.pin");
    Require(retried.opens.size()==before.at("official.pin").opens.size()+1&&retried.intervals.back()==Interval{t+11000,t+12000},"retried events are committed exactly once");
    auto corrupt=dir/L"corrupt.dat";std::ofstream(corrupt,std::ios::trunc)<<"corrupt";rejected=false;
    History invalid;try{invalid.Initialize(corrupt,{});}catch(...){rejected=true;}Require(rejected,"corrupt history rejected");std::ifstream input(corrupt);std::string text;input>>text;Require(text=="corrupt","corrupt history not overwritten");
    std::cout<<"PASS overlap, hide/show, timestamp filters, legacy import, session retirement, restart, corrupt store\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
