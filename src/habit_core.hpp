#pragma once
#include "common.hpp"
#include <ctime>
#include <functional>
#include <set>
#include <map>
#include <utility>
struct sqlite3;
namespace zbox::habit {
inline constexpr char ID[]="official.daily-reminder";
struct Error:std::runtime_error {using std::runtime_error::runtime_error;};
std::string NewID(),Day(double now=double(time(nullptr))),AddDays(const std::string&,int),Week(const std::string&),Zone();
bool ValidDay(const std::string&),ValidTime(const std::string&);
double Instant(const std::string&,const std::string&);
int Weekday(const std::string&),DayDistance(const std::string&,const std::string&);
std::string Quote(const std::string&),Number(double);
struct Group {std::string id,name;};
struct Window {std::string start="09:00",end="18:00";int minutes=60;};
struct Habit {
    std::string id=NewID(),name,kind="water",group="health",frequency="daily",startDay=Day(),goal="amount",unit="ml",reminderMode="times",note;
    std::vector<int> weekdays{1,2,3,4,5};int interval=2,weeklyDays=3,duration=0,revision=1;
    double target=2000,increment=250,effectiveAt=-62135769600.;bool paused=false,archived=false;
    std::vector<std::string> times{"08:30","10:30","14:30","16:30"};std::vector<Window> windows{{}};
    void Validate()const;std::vector<std::string> Times()const;bool Scheduled(const std::string&)const;bool Shares(const Habit&)const;
};
Habit Template(int);
struct Occurrence {
    std::string id,day,time,zone,status="pending",note;Habit habit;
    double scheduledAt=0,nextAt=0,amount=0,firstShownAt=0,lastShownAt=0,completedAt=0;int snoozes=0;
    bool NeedsDelivery()const{return status=="pending"&&(!lastShownAt||nextAt>lastShownAt);}
};
struct Preferences {
    bool background=false,quiet=true,sound=true,closeReminder=false;std::string start="22:00",end="08:00",soundName="Glass";
    explicit Preferences(const std::map<std::string,std::string>& values={});bool IsQuiet(double now)const;
};
struct Statistics {int reminded=0,completed=0,ignored=0,snoozed=0;explicit Statistics(const std::vector<Occurrence>&);};
int CurrentStreak(Habit schedule,const std::set<std::string>& metDays,const std::string& today);
bool Suppressed(const Occurrence&,const std::vector<Occurrence>&);
std::string Encode(const Habit&),Encode(const Occurrence&);Habit DecodeHabit(const std::string&);Occurrence DecodeOccurrence(const std::string&);
class Store {
    sqlite3* db_{};std::filesystem::path folder_;std::vector<Handle> directoryPins_;void Exec(const std::string&);void Run(const std::string&,const std::vector<std::string>& = {});std::vector<std::string> Rows(const std::string&,const std::vector<std::string>& = {})const;void Write(const Occurrence&);void Transaction(const std::function<void()>&);
public:
    explicit Store(const std::filesystem::path& folder);~Store();Store(const Store&)=delete;
    std::vector<Habit> Habits()const;std::vector<Group> Groups()const;
    std::vector<Occurrence> Occurrences(const std::string& from="0001-01-01",const std::string& through="9999-12-31",const std::string& habit={})const;
    std::optional<std::string> FirstDay(const std::string& habit)const;
    void Save(Habit,double now=double(time(nullptr)));void SaveGroups(const std::vector<Group>&);void Remove(const std::string&);void Clear();
    void Ensure(const std::string&,const std::string&,double now=double(time(nullptr)));
    void Update(const std::string& id,const std::string& action,double amount=0,const std::string& note="",int minutes=0,const std::string& operation=NewID(),double now=double(time(nullptr)));
    std::string Metadata(const std::string&)const;void SetMetadata(const std::string&,const std::string&);
    void Backup(const std::filesystem::path&,const std::map<std::string,std::string>&);std::map<std::string,std::string> Restore(const std::filesystem::path&,const std::map<std::string,std::string>&);
};
struct Schedule {std::vector<Occurrence> due,missed;double next=0;Schedule(Store&,const Preferences&,double now=double(time(nullptr)));};
void ValidateSettings(const std::map<std::string,std::string>&);
void PlayReminderSound(const std::string& name);
std::string CSV(const std::vector<Occurrence>&);
}
