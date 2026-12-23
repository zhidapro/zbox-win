#include "habit_core.hpp"
#include <iostream>
#include <fstream>
#include <source_location>
using namespace zbox;using namespace zbox::habit;
void Test(bool ok,const std::source_location location=std::source_location::current()){if(!ok)throw std::runtime_error("habit assertion failed at line "+std::to_string(location.line()));}
template<class F>void Reject(F f){bool threw=false;try{f();}catch(const std::exception&){threw=true;}Test(threw);}
void TestSchedulingProgress(Store& store,const Preferences& prefs,double now){
    auto habit=Template(0);
    habit.startDay="2026-10-31";
    habit.frequency="weekly";
    habit.weeklyDays=1;
    habit.target=100;
    habit.times={"09:00","12:00"};
    store.Save(habit,now);
    store.Ensure("2026-10-31","2026-11-02",now);
    auto rows=store.Occurrences("2026-10-31","2026-11-02",habit.id);
    auto isDue=[&]{
        Schedule schedule(store,prefs,now);
        return std::any_of(schedule.due.begin(),schedule.due.end(),[&](const auto& row){
            return row.habit.id==habit.id&&row.time=="12:00";
        });
    };
    store.Update(rows.front().id,"complete",100,"",0,NewID(),now);
    Test(isDue()); // A completion from the previous week does not carry over.
    store.Update(rows[rows.size()-2].id,"complete",100,"",0,NewID(),now);
    Test(!isDue());
    habit.unit="杯";
    store.Save(habit,now);
    Test(isDue()); // A completed record in the old unit does not suppress the new revision.
}
void TestHistory(const std::filesystem::path& root){
    Store store(root);
    auto first=Template(0);
    first.startDay="2026-10-26";
    first.times={"10:30","14:30"};
    auto other=first;
    other.id=NewID();
    const auto now=Instant("2026-10-26","12:00");
    store.Save(first,now);
    store.Save(other,now);
    store.Ensure("2026-10-26","2026-10-27",now);
    Test(store.Occurrences().size()==8);
    Test(store.Occurrences("0001-01-01","2026-10-26",first.id).size()==2);
    Test(store.Occurrences("0001-01-01","2026-10-27","missing").empty());
    const auto before=store.Occurrences("0001-01-01","2026-10-27",other.id);
    first.paused=true;
    store.Save(first,now);
    const auto own=store.Occurrences("0001-01-01","2026-10-27",first.id);
    Test(own.size()==1&&own.front().time=="10:30"&&own.front().habit.id==first.id);
    const auto after=store.Occurrences("0001-01-01","2026-10-27",other.id);
    Test(before.size()==4&&after.size()==before.size());
    for(size_t i=0;i<before.size();++i)Test(Encode(before[i])==Encode(after[i]));

    first.startDay="2026-10-21";
    first.frequency="weekdays";
    first.archived=true;
    const std::set<std::string> days{"2026-10-21","2026-10-23","2026-10-26"};
    Test(CurrentStreak(first,days,"2026-10-26")==2);
    Test(CurrentStreak(first,days,"2026-10-27")==2);
    Test(CurrentStreak(first,days,"2026-10-28")==0);
    Test(CurrentStreak(first,{},"2026-10-26")==0);
    first.startDay="2026-10-26";
    Test(CurrentStreak(first,days,"2026-10-26")==1);
    first.duration=1;
    Test(CurrentStreak(first,days,"2028-10-26")==1);
}
int main(int argc,char**argv){try{ComApartment com;Test(argc==2);
Test(!Preferences{}.closeReminder&&Preferences(std::map<std::string,std::string>{{"closeReminder","true"}}).closeReminder);
auto root=std::filesystem::absolute(Wide(argv[1]))/Wide(NewID());TestHistory(root/L"scoped");Store store(root);auto now=Instant("2026-11-02","12:00");auto h=Template(0);h.startDay="2026-11-01";h.times={"09:00","12:00","15:00"};h.Validate();Test(DecodeHabit(Encode(h)).times==h.times);store.Save(h,now);store.Ensure("2026-11-01","2026-11-04",now);Test(store.Occurrences().size()==12);store.Ensure("2026-11-01","2026-11-04",now);Test(store.Occurrences().size()==12);
auto rows=store.Occurrences("2026-11-02","2026-11-02");auto id=rows[0].id;store.Update(id,"shown",0,"",0,"shown-1",now);store.Update(id,"shown",0,"",0,"shown-2",now);store.Update(id,"complete",250,"first journal",0,"operation",now);store.Update(id,"complete",999,"duplicate",0,"operation",now);auto saved=store.Occurrences("2026-11-02","2026-11-02");Test(saved[0].amount==250&&saved[0].note=="first journal");Test(Statistics(saved).reminded==1&&Statistics(saved).completed==1);store.Update(id,"undo",0,"",0,NewID(),now);Test(store.Occurrences("2026-11-02","2026-11-02")[0].note=="first journal");store.Update(id,"snooze",0,"",10,NewID(),now);saved=store.Occurrences("2026-11-02","2026-11-02");Test(Statistics(saved).snoozed==1);Reject([&]{store.Update(store.Occurrences("2026-11-03","2026-11-03")[0].id,"complete",1,"",0,NewID(),now);});
h.name="Changed";h.times={"12:30","16:00"};store.Save(h,now);store.Ensure("2026-11-02","2026-11-04",now);saved=store.Occurrences("2026-11-02","2026-11-02");Test(saved[0].habit.name!="Changed");Test(std::count_if(saved.begin(),saved.end(),[](auto&o){return o.habit.revision==2;})==2);
auto windows=h;windows.reminderMode="interval";windows.windows={{"09:00","10:00",30},{"10:00","11:00",30}};Test(windows.Times().size()==5);windows.windows[1].start="09:59";Reject([&]{windows.Validate();});windows.windows={{"23:00","01:00",60}};Reject([&]{windows.Validate();});h.frequency="interval";h.interval=2;Test(h.Scheduled("2026-11-03")&&!h.Scheduled("2026-11-02"));h.frequency="days";h.weekdays={2};Test(h.Scheduled("2026-11-02")&&!h.Scheduled("2026-11-03"));h.weekdays.clear();Reject([&]{h.Validate();});
auto groups=store.Groups();groups.erase(groups.begin());store.SaveGroups(groups);Test(store.Habits()[0].group=="life");groups.push_back({"other",groups[0].name});Reject([&]{store.SaveGroups(groups);});
std::map<std::string,std::string> settings{{"backgroundReminders","true"},{"quietEnabled","false"}};auto backup=root.parent_path()/(Wide(NewID())+L".zboxhabits");store.Backup(backup,settings);auto count=store.Occurrences().size();store.Clear();Test(store.Habits().empty());Test(store.Restore(backup,{})==settings&&store.Occurrences().size()==count);Reject([&]{store.Restore(root/L"rituals.sqlite",{});});auto bad=root.parent_path()/(Wide(NewID())+L".zboxhabits");{std::ofstream out(bad);out<<"not a database";}Reject([&]{store.Restore(bad,{});});Test(store.Occurrences().size()==count);
Preferences p(settings);Test(!p.IsQuiet(now));Preferences quiet;Test(quiet.IsQuiet(Instant("2026-11-02","23:00"))&&!quiet.IsQuiet(now));store.SetMetadata("pausedDay","2026-11-02");Schedule paused(store,p,now);Test(paused.due.empty()&&paused.missed.empty());store.SetMetadata("pausedDay","");Schedule active(store,p,now);Test(active.missed.empty()&&active.next>now);auto fresh=Template(2);fresh.startDay="2026-11-01";fresh.times={"09:00","12:00"};store.Save(fresh,now);Schedule withMissed(store,p,now);Test(!withMissed.missed.empty()&&!withMissed.due.empty());TestSchedulingProgress(store,p,now);auto csv=CSV(store.Occurrences());Test(csv.substr(0,3)=="\xef\xbb\xbf"&&csv.find("Date,Habit,Reminded,Completed,Skipped,Snoozed")!=std::string::npos);Test(AddDays("2024-02-28",1)=="2024-02-29"&&Week("2026-11-08")=="2026-11-02");Reject([&]{h.times={"24:00"};h.Validate();});std::cout<<"Habit model, snapshots, idempotency, schedule, groups, backup and CSV passed\n";return 0;}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
