#include "habit_core.hpp"
#include <winsqlite/winsqlite3.h>
#include <yyjson.h>
#include <chrono>
#include <objbase.h>
#include <mmsystem.h>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <tuple>
namespace zbox::habit {
namespace {
constexpr double Epoch=978307200.;
void Require(bool ok,const char* text="请检查输入内容。 / Check the input."){if(!ok)throw Error(text);}
struct Json {yyjson_doc* doc;explicit Json(const std::string& s):doc(yyjson_read(s.data(),s.size(),0)){Require(doc!=nullptr,"数据格式无效。 / Invalid data.");}~Json(){yyjson_doc_free(doc);}yyjson_val* Root(){return yyjson_doc_get_root(doc);}};
std::string S(yyjson_val* v){Require(yyjson_is_str(v));return {yyjson_get_str(v),yyjson_get_len(v)};}
std::string S(yyjson_val* v,const char* key){return S(yyjson_obj_get(v,key));}
double N(yyjson_val* v,const char* key){auto n=yyjson_obj_get(v,key);Require(yyjson_is_num(n)&&std::isfinite(yyjson_get_num(n)));return yyjson_get_num(n);}
bool B(yyjson_val* v,const char* key){auto b=yyjson_obj_get(v,key);Require(yyjson_is_bool(b));return yyjson_get_bool(b);}
double Date(yyjson_val* v,const char* key){auto n=yyjson_obj_get(v,key);return !n||yyjson_is_null(n)?0:N(v,key)+Epoch;}
std::tm Local(double now){auto t=static_cast<time_t>(now);std::tm value{};Require(localtime_s(&value,&t)==0);return value;}
std::chrono::sys_days Civil(const std::string& s){int y=0,m=0,d=0;Require(s.size()==10&&sscanf_s(s.c_str(),"%4d-%2d-%2d",&y,&m,&d)==3);auto date=std::chrono::year(y)/m/d;Require(date.ok()&&y>=1&&y<=9999);return std::chrono::sys_days(date);}
std::string CivilText(std::chrono::sys_days d){std::chrono::year_month_day c(d);char s[16]{};sprintf_s(s,"%04d-%02u-%02u",int(c.year()),unsigned(c.month()),unsigned(c.day()));return s;}
int Minute(const std::string& t){Require(ValidTime(t));return std::stoi(t.substr(0,2))*60+std::stoi(t.substr(3));}
std::string Time(int m){char t[8]{};sprintf_s(t,"%02d:%02d",m/60,m%60);return t;}
std::string Fold(const std::string& s){auto w=Wide(s);for(auto& c:w)c=static_cast<wchar_t>(towlower(c));return Utf8(w);}
bool Nonblank(const std::string& s,size_t max){auto w=Wide(s);return !w.empty()&&w.size()<=max&&w.find_first_not_of(L" \t\r\n")!=std::wstring::npos;}
struct Statement {sqlite3_stmt* s{};Statement(sqlite3* db,const std::string& q,const std::vector<std::string>& args={}){Require(sqlite3_prepare_v2(db,q.c_str(),-1,&s,nullptr)==SQLITE_OK,"本地数据库无法读取。 / Cannot read local database.");for(size_t i=0;i<args.size();++i)sqlite3_bind_text(s,int(i+1),args[i].c_str(),int(args[i].size()),SQLITE_TRANSIENT);}~Statement(){sqlite3_finalize(s);}};
std::vector<std::string> Read(sqlite3* db,const std::string& q,const std::vector<std::string>& args={}){Statement st(db,q,args);std::vector<std::string> out;int rc;while((rc=sqlite3_step(st.s))==SQLITE_ROW){auto p=sqlite3_column_text(st.s,0);Require(p!=nullptr);out.emplace_back(reinterpret_cast<const char*>(p));}Require(rc==SQLITE_DONE,"本地数据库读取失败。 / Local database read failed.");return out;}
void RunDB(sqlite3* db,const std::string& q,const std::vector<std::string>& args={}){Statement st(db,q,args);Require(sqlite3_step(st.s)==SQLITE_DONE,"本地数据保存失败。 / Local data could not be saved.");}
void CopyDB(sqlite3* to,sqlite3* from){auto b=sqlite3_backup_init(to,"main",from,"main");Require(b!=nullptr,"无法创建数据快照。 / Cannot create database snapshot.");int result=sqlite3_backup_step(b,-1);int finish=sqlite3_backup_finish(b);Require(result==SQLITE_DONE&&finish==SQLITE_OK,"数据备份或恢复失败。 / Database backup or restore failed.");}
struct Database {sqlite3* db{};Database(const std::filesystem::path& p,int flags){int rc=sqlite3_open_v2(Utf8(p.wstring()).c_str(),&db,flags,nullptr);if(rc!=SQLITE_OK){sqlite3_close(db);db=nullptr;throw Error("无法打开数据文件。 / Cannot open data file.");}sqlite3_busy_timeout(db,3000);}~Database(){sqlite3_close(db);}};
Habit ParseHabit(yyjson_val* v){Require(yyjson_is_obj(v));Habit h;h.id=S(v,"id");h.name=S(v,"name");h.kind=S(v,"kind");h.group=S(v,"group");h.frequency=S(v,"frequency");h.startDay=S(v,"startDay");h.goal=S(v,"goal");h.unit=S(v,"unit");h.reminderMode=S(v,"reminderMode");h.note=S(v,"note");h.interval=int(N(v,"interval"));h.weeklyDays=int(N(v,"weeklyDays"));h.duration=int(N(v,"duration"));h.revision=int(N(v,"revision"));h.target=N(v,"target");h.increment=N(v,"increment");h.effectiveAt=Date(v,"effectiveAt");h.paused=B(v,"paused");h.archived=B(v,"archived");h.times.clear();h.weekdays.clear();h.windows.clear();auto t=yyjson_obj_get(v,"times"),d=yyjson_obj_get(v,"weekdays");Require(yyjson_is_arr(t)&&yyjson_is_arr(d));size_t i,n;yyjson_val* item;yyjson_arr_foreach(t,i,n,item)h.times.push_back(S(item));yyjson_arr_foreach(d,i,n,item){Require(yyjson_is_int(item));h.weekdays.push_back(int(yyjson_get_int(item)));}auto windows=yyjson_obj_get(v,"windows");if(windows&&yyjson_is_arr(windows)){yyjson_arr_foreach(windows,i,n,item)h.windows.push_back({S(item,"start"),S(item,"end"),int(N(item,"minutes"))});}else h.windows.push_back({S(v,"windowStart"),S(v,"windowEnd"),int(N(v,"windowMinutes"))});h.Validate();return h;}
std::string GroupJSON(const Group& g){return "{\"id\":"+Quote(g.id)+",\"name\":"+Quote(g.name)+"}";}
std::map<std::string,std::string> Settings(const std::string& s){std::map<std::string,std::string> out;if(s.empty())return out;Json j(s);Require(yyjson_is_obj(j.Root()));size_t i,n;yyjson_val *k,*v;yyjson_obj_foreach(j.Root(),i,n,k,v)out.emplace(S(k),S(v));return out;}
std::string SettingsJSON(const std::map<std::string,std::string>& values){std::string s="{";for(const auto&[k,v]:values){if(s.size()>1)s+=',';s+=Quote(k)+":"+Quote(v);}return s+"}";}
}
std::string NewID(){GUID g{};Check(SUCCEEDED(CoCreateGuid(&g)),"habit_id");wchar_t b[40]{};StringFromGUID2(g,b,40);return Utf8(std::wstring(b+1,36));}
std::string Quote(const std::string& s){std::string out="\"";for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32){char b[7];sprintf_s(b,"\\u%04x",c);out+=b;}else out+=c;}return out+'"';}
std::string Number(double n){std::ostringstream o;o<<std::setprecision(15)<<n;return o.str();}
std::string Day(double now){auto t=Local(now);char s[16]{};sprintf_s(s,"%04d-%02d-%02d",t.tm_year+1900,t.tm_mon+1,t.tm_mday);return s;}
bool ValidDay(const std::string& s){try{return CivilText(Civil(s))==s;}catch(...){return false;}}
bool ValidTime(const std::string& t){return t.size()==5&&t[2]==':'&&t[0]>='0'&&t[0]<='2'&&t[1]>='0'&&t[1]<='9'&&(t[0]!='2'||t[1]<='3')&&t[3]>='0'&&t[3]<='5'&&t[4]>='0'&&t[4]<='9';}
std::string AddDays(const std::string& d,int n){return CivilText(Civil(d)+std::chrono::days(n));}
int DayDistance(const std::string& a,const std::string& b){return int((Civil(b)-Civil(a)).count());}
int Weekday(const std::string& d){return int(std::chrono::weekday(Civil(d)).c_encoding())+1;}
std::string Week(const std::string& d){return AddDays(d,-((Weekday(d)+5)%7));}
std::string Zone(){DYNAMIC_TIME_ZONE_INFORMATION z{};GetDynamicTimeZoneInformation(&z);return Utf8(z.TimeZoneKeyName)+":"+std::to_string(z.Bias)+":"+std::to_string(z.DynamicDaylightTimeDisabled);}
double Instant(const std::string& day,const std::string& time){Require(ValidDay(day)&&ValidTime(time));auto date=std::chrono::year_month_day(Civil(day));std::tm t{};t.tm_year=int(date.year())-1900;t.tm_mon=int(unsigned(date.month()))-1;t.tm_mday=int(unsigned(date.day()));t.tm_hour=Minute(time)/60;t.tm_min=Minute(time)%60;t.tm_isdst=-1;auto base=mktime(&t);Require(base!=-1); // Choose the first repeated local minute; gaps advance to the first valid minute.
    auto first=base;for(int i=1;i<=120;++i){auto before=Local(double(base-i*60));if(before.tm_year==t.tm_year&&before.tm_mon==t.tm_mon&&before.tm_mday==t.tm_mday&&before.tm_hour==Minute(time)/60&&before.tm_min==Minute(time)%60)first=base-i*60;}
    if(t.tm_hour*60+t.tm_min!=Minute(time)){auto requested=Minute(time);for(int i=120;i>=0;--i){auto at=base-i*60;auto c=Local(double(at));if(c.tm_year==t.tm_year&&c.tm_mon==t.tm_mon&&c.tm_mday==t.tm_mday&&c.tm_hour*60+c.tm_min>=requested){first=at;break;}}}return double(first);
}
void Habit::Validate()const{Require(Nonblank(id,64)&&Nonblank(name,40)&&Nonblank(group,64)&&Nonblank(unit,8)&&Wide(note).size()<=160&&std::set<std::string>{"water","stand","run","meditate","book","words"}.contains(kind)&&std::set<std::string>{"daily","weekdays","days","weekly","interval"}.contains(frequency)&&std::set<std::string>{"amount","each"}.contains(goal)&&std::set<std::string>{"times","interval"}.contains(reminderMode)&&ValidDay(startDay)&&interval>=1&&interval<=365&&weeklyDays>=1&&weeklyDays<=7&&duration>=0&&duration<=36600&&revision>0&&std::isfinite(target)&&target>0&&target<=100000&&std::isfinite(increment)&&increment>0&&increment<=100000&&std::isfinite(effectiveAt),"请检查习惯名称、目标与重复规则。 / Check the habit name, goal and repeat rule.");Require(frequency!="days"||!weekdays.empty());for(int day:weekdays)Require(day>=1&&day<=7);Require(!times.empty()&&times.size()<=48&&std::set<std::string>(times.begin(),times.end()).size()==times.size());for(const auto& t:times)Require(ValidTime(t),"提醒时间应为 HH:mm，且不能重复。 / Use unique HH:mm reminder times.");if(reminderMode=="interval")Times();}
std::vector<std::string> Habit::Times()const{if(reminderMode=="times")return times;Require(!windows.empty()&&windows.size()<=48);auto sorted=windows;std::sort(sorted.begin(),sorted.end(),[](auto&a,auto&b){return a.start<b.start;});std::set<std::string> out;std::string last;for(auto& w:sorted){Require(ValidTime(w.start)&&ValidTime(w.end)&&w.start<w.end&&w.minutes>=15&&w.minutes<=720,"时间段不跨日，间隔须为 15–720 分钟。 / Use same-day windows and 15–720 minute intervals.");Require(last.empty()||last<=w.start,"时间段重叠。 / Time windows overlap.");last=w.end;for(int m=Minute(w.start);m<=Minute(w.end);m+=w.minutes)out.insert(Time(m));}Require(out.size()<=48,"每天最多 48 个提醒时间。 / At most 48 reminders per day.");return {out.begin(),out.end()};}
bool Habit::Scheduled(const std::string& d)const{if(paused||archived||d<startDay)return false;int offset=DayDistance(startDay,d),weekday=Weekday(d);if(duration&&offset>=duration)return false;if(frequency=="weekdays")return weekday!=1&&weekday!=7;if(frequency=="days")return std::find(weekdays.begin(),weekdays.end(),weekday)!=weekdays.end();if(frequency=="interval")return offset%interval==0;return true;}
bool Habit::Shares(const Habit& h)const{return id==h.id&&kind==h.kind&&goal==h.goal&&(goal=="each"||unit==h.unit);}
Habit Template(int i){Habit h;const char* kinds[]={"water","stand","run","meditate","book","words"};const char* names[]={"喝杯水","起身活动","轻快地动一动","静心十分钟","读几页好书","认识新单词"};Require(i>=0&&i<6);h.kind=kinds[i];h.name=names[i];h.note="慢慢喝一杯水，让身体补充一点能量。";if(i==1){h.goal="each";h.target=h.increment=1;h.unit="次";h.frequency="weekdays";h.times={"10:00","11:00","15:00","16:00"};h.note="站起来走一走，舒展肩颈。";}if(i>=2){h.target=h.increment=i==2?30:i==3?10:20;h.unit=i==5?"个":"分钟";h.times={i==2?"12:30":i==3?"18:00":i==4?"20:30":"21:00"};h.note="给自己一点专注的时间。";}if(i>=4)h.group="growth";return h;}
Preferences::Preferences(const std::map<std::string,std::string>& v){auto get=[&](const char*k,const char*d){auto i=v.find(k);return i==v.end()?std::string(d):i->second;};background=get("backgroundReminders","false")=="true";quiet=get("quietEnabled","true")!="false";sound=get("sound","true")!="false";closeReminder=get("closeReminder","false")=="true";start=get("quietStart","22:00");end=get("quietEnd","08:00");if(!ValidTime(start))start="22:00";if(!ValidTime(end))end="08:00";soundName=get("soundName","Glass");if(!std::set<std::string>{"Glass","Ping","Pop","Bottle"}.contains(soundName))soundName="Glass";}
bool Preferences::IsQuiet(double now)const{auto t=Local(now);auto time=Time(t.tm_hour*60+t.tm_min);return quiet&&(start<=end?(time>=start&&time<end):(time>=start||time<end));}
Statistics::Statistics(const std::vector<Occurrence>& rows){for(auto&o:rows){reminded+=o.firstShownAt!=0;completed+=o.status=="completed";ignored+=o.status=="ignored";snoozed+=o.snoozes;}}
std::string Encode(const Habit& h){std::string s="{";auto str=[&](const char*k,const std::string&v){if(s.size()>1)s+=',';s+=Quote(k)+":"+Quote(v);};auto num=[&](const char*k,double v){s+=","+Quote(k)+":"+Number(v);};str("id",h.id);str("name",h.name);str("kind",h.kind);str("group",h.group);str("frequency",h.frequency);str("startDay",h.startDay);str("goal",h.goal);str("unit",h.unit);str("reminderMode",h.reminderMode);str("note",h.note);num("interval",h.interval);num("weeklyDays",h.weeklyDays);num("duration",h.duration);num("revision",h.revision);num("target",h.target);num("increment",h.increment);num("effectiveAt",h.effectiveAt-Epoch);s+=",\"paused\":"+std::string(h.paused?"true":"false")+",\"archived\":"+(h.archived?"true":"false")+",\"times\":[";bool first=true;for(auto&t:h.times){if(!first)s+=',';first=false;s+=Quote(t);}s+="],\"weekdays\":[";first=true;for(auto d:h.weekdays){if(!first)s+=',';first=false;s+=std::to_string(d);}s+="],\"windows\":[";first=true;for(auto&w:h.windows){if(!first)s+=',';first=false;s+="{\"start\":"+Quote(w.start)+",\"end\":"+Quote(w.end)+",\"minutes\":"+std::to_string(w.minutes)+"}";}s+="]";auto w=h.windows.empty()?Window{}:h.windows.front();str("windowStart",w.start);str("windowEnd",w.end);num("windowMinutes",w.minutes);return s+"}";}
std::string Encode(const Occurrence& o){std::string s="{\"id\":"+Quote(o.id)+",\"habit\":"+Encode(o.habit)+",\"day\":"+Quote(o.day)+",\"time\":"+Quote(o.time)+",\"zone\":"+Quote(o.zone)+",\"status\":"+Quote(o.status)+",\"note\":"+Quote(o.note)+",\"amount\":"+Number(o.amount)+",\"snoozes\":"+std::to_string(o.snoozes)+",\"scheduledAt\":"+Number(o.scheduledAt-Epoch)+",\"nextAt\":"+Number(o.nextAt-Epoch);if(o.firstShownAt)s+=",\"firstShownAt\":"+Number(o.firstShownAt-Epoch);if(o.lastShownAt)s+=",\"lastShownAt\":"+Number(o.lastShownAt-Epoch);if(o.completedAt)s+=",\"completedAt\":"+Number(o.completedAt-Epoch);return s+"}";}
Habit DecodeHabit(const std::string& s){Json j(s);return ParseHabit(j.Root());}
Occurrence DecodeOccurrence(const std::string& s){Json j(s);auto v=j.Root();Occurrence o;o.id=S(v,"id");o.habit=ParseHabit(yyjson_obj_get(v,"habit"));o.day=S(v,"day");o.time=S(v,"time");o.zone=S(v,"zone");o.status=S(v,"status");o.note=S(v,"note");o.amount=N(v,"amount");o.snoozes=int(N(v,"snoozes"));o.scheduledAt=Date(v,"scheduledAt");o.nextAt=Date(v,"nextAt");o.firstShownAt=Date(v,"firstShownAt");o.lastShownAt=Date(v,"lastShownAt");o.completedAt=Date(v,"completedAt");Require(!o.id.empty()&&ValidDay(o.day)&&ValidTime(o.time)&&o.amount>=0&&o.snoozes>=0&&Wide(o.note).size()<=4000&&std::set<std::string>{"pending","completed","ignored"}.contains(o.status));return o;}
Store::Store(const std::filesystem::path& folder):folder_(folder){Require(folder.is_absolute()&&folder==folder.lexically_normal(),"数据路径无效。 / Invalid data path.");auto current=folder.root_path();for(const auto& part:folder.relative_path()){current/=part;std::filesystem::create_directory(current);Handle pin(CreateFileW(current.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));Require(bool(pin),"数据目录无法打开。 / Cannot open data directory.");FILE_ATTRIBUTE_TAG_INFO info{};Require(GetFileInformationByHandleEx(pin.get(),FileAttributeTagInfo,&info,sizeof(info))&&!(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),"数据目录不能重定向。 / Data directories cannot be redirected.");directoryPins_.push_back(std::move(pin));}for(const auto* name:{L"rituals.sqlite",L"rituals.sqlite-wal",L"rituals.sqlite-shm"}){auto attr=GetFileAttributesW((folder/name).c_str());Require(attr==INVALID_FILE_ATTRIBUTES||!(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)),"数据库路径无效。 / Invalid database path.");}Database opened(folder/L"rituals.sqlite",SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX);db_=std::exchange(opened.db,nullptr);try{auto version=Rows("PRAGMA user_version");Require(version.at(0)=="0"||version.at(0)=="1","数据需要更新版本。 / A newer app is required.");Exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL;");Transaction([&]{Exec("CREATE TABLE IF NOT EXISTS habits(id TEXT PRIMARY KEY,data TEXT NOT NULL); CREATE TABLE IF NOT EXISTS groups_table(id TEXT PRIMARY KEY,data TEXT NOT NULL); CREATE TABLE IF NOT EXISTS occurrences(id TEXT PRIMARY KEY,habit_id TEXT NOT NULL,day TEXT NOT NULL,data TEXT NOT NULL); CREATE INDEX IF NOT EXISTS occurrence_day ON occurrences(day,habit_id); CREATE INDEX IF NOT EXISTS occurrence_habit ON occurrences(habit_id,day); CREATE TABLE IF NOT EXISTS events(id TEXT PRIMARY KEY,occurrence_id TEXT NOT NULL,kind TEXT NOT NULL,at REAL NOT NULL); CREATE TABLE IF NOT EXISTS metadata(key TEXT PRIMARY KEY,value TEXT NOT NULL); PRAGMA user_version=1;");if(version[0]=="0")for(auto g:std::vector<Group>{{"health","身心健康"},{"growth","学习成长"},{"life","生活日常"}})Run("INSERT INTO groups_table VALUES(?,?)",{g.id,GroupJSON(g)});});}catch(...){sqlite3_close(db_);throw;}}
Store::~Store(){sqlite3_close(db_);}void Store::Exec(const std::string& q){Require(sqlite3_exec(db_,q.c_str(),nullptr,nullptr,nullptr)==SQLITE_OK,"本地数据保存失败。 / Local database write failed.");}void Store::Run(const std::string& q,const std::vector<std::string>& v){RunDB(db_,q,v);}std::vector<std::string> Store::Rows(const std::string&q,const std::vector<std::string>&v)const{return Read(db_,q,v);}void Store::Transaction(const std::function<void()>& f){Exec("BEGIN IMMEDIATE");try{f();Exec("COMMIT");}catch(...){sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);throw;}}
std::vector<Habit> Store::Habits()const{std::vector<Habit> out;for(auto&s:Rows("SELECT data FROM habits ORDER BY rowid"))out.push_back(DecodeHabit(s));return out;}
std::vector<Group> Store::Groups()const{std::vector<Group> out;for(auto&s:Rows("SELECT data FROM groups_table ORDER BY rowid")){Json j(s);out.push_back({S(j.Root(),"id"),S(j.Root(),"name")});}return out;}
std::vector<Occurrence> Store::Occurrences(const std::string& a,const std::string& b,const std::string& habit)const{
    auto rows=habit.empty()?Rows("SELECT data FROM occurrences WHERE day>=? AND day<=?",{a,b}):
        Rows("SELECT data FROM occurrences WHERE habit_id=? AND day>=? AND day<=?",{habit,a,b});
    std::vector<Occurrence> out;
    out.reserve(rows.size());
    for(auto& row:rows)out.push_back(DecodeOccurrence(row));
    std::sort(out.begin(),out.end(),[](const auto& x,const auto& y){return x.nextAt<y.nextAt;});
    return out;
}
std::optional<std::string> Store::FirstDay(const std::string& habit)const{
    auto rows=habit.empty()?Rows("SELECT day FROM occurrences ORDER BY day LIMIT 1"):
        Rows("SELECT day FROM occurrences WHERE habit_id=? ORDER BY day LIMIT 1",{habit});
    if(rows.empty())return {};
    return std::move(rows.front());
}
void Store::Write(const Occurrence& o){Run("INSERT OR REPLACE INTO occurrences VALUES(?,?,?,?)",{o.id,o.habit.id,o.day,Encode(o)});}
void Store::Save(Habit h,double now){h.times=h.Times();std::sort(h.times.begin(),h.times.end());h.Validate();Transaction([&]{for(auto&old:Habits())if(old.id==h.id){h.revision=old.revision+1;h.effectiveAt=now;for(auto&o:Occurrences("0001-01-01","9999-12-31",h.id))if(o.status=="pending"&&!o.firstShownAt&&o.scheduledAt>=now)Run("DELETE FROM occurrences WHERE id=?",{o.id});break;}Run("INSERT OR REPLACE INTO habits VALUES(?,?)",{h.id,Encode(h)});});}
void Store::SaveGroups(const std::vector<Group>& groups){std::set<std::string> ids,names;for(auto&g:groups)Require(Nonblank(g.id,64)&&Nonblank(g.name,20)&&ids.insert(g.id).second&&names.insert(Fold(g.name)).second,"分组名称须为不重复的 1–20 字。 / Use unique group names of 1–20 characters.");Require(ids.contains("life"),"请保留生活日常分组。 / Keep the Everyday group.");Transaction([&]{for(auto h:Habits())if(!ids.contains(h.group)){h.group="life";Run("UPDATE habits SET data=? WHERE id=?",{Encode(h),h.id});}Exec("DELETE FROM groups_table");for(auto&g:groups)Run("INSERT INTO groups_table VALUES(?,?)",{g.id,GroupJSON(g)});});}
void Store::Remove(const std::string& id){Transaction([&]{Run("DELETE FROM events WHERE occurrence_id IN (SELECT id FROM occurrences WHERE habit_id=?)",{id});Run("DELETE FROM occurrences WHERE habit_id=?",{id});Run("DELETE FROM habits WHERE id=?",{id});});}
void Store::Clear(){Transaction([&]{Exec("DELETE FROM occurrences;DELETE FROM events;DELETE FROM habits;DELETE FROM groups_table;DELETE FROM metadata;");for(auto g:std::vector<Group>{{"health","身心健康"},{"growth","学习成长"},{"life","生活日常"}})Run("INSERT INTO groups_table VALUES(?,?)",{g.id,GroupJSON(g)});});}
void Store::Ensure(const std::string& from,const std::string& through,double now){Require(ValidDay(from)&&ValidDay(through)&&DayDistance(from,through)<=3660);auto existing=Occurrences(from,through);std::set<std::string> occupied;for(auto&o:existing)occupied.insert(o.habit.id+":"+o.day+":"+o.time);auto zone=Zone();Transaction([&]{for(auto&h:Habits())for(auto d=from;d<=through;d=AddDays(d,1))if(h.Scheduled(d))for(auto&t:h.times){auto key=h.id+":"+d+":"+t;if(occupied.contains(key))continue;auto at=Instant(d,t);if(at<h.effectiveAt)continue;Occurrence o;o.habit=h;o.id=h.id+":"+std::to_string(h.revision)+":"+d+":"+t;o.day=d;o.time=t;o.zone=zone;o.scheduledAt=o.nextAt=at;Write(o);occupied.insert(key);}for(auto o:existing)if(o.zone!=zone&&o.status=="pending"&&!o.firstShownAt&&!o.snoozes&&o.scheduledAt>=now){o.zone=zone;o.scheduledAt=o.nextAt=Instant(o.day,o.time);Write(o);}});}
void Store::Update(const std::string& id,const std::string& action,double amount,const std::string& note,int minutes,const std::string& operation,double now){Require(!operation.empty());Transaction([&]{if(!Rows("SELECT id FROM events WHERE id=?",{operation}).empty())return;auto rows=Rows("SELECT data FROM occurrences WHERE id=?",{id});Require(rows.size()==1,"记录已不存在。 / Record not found.");auto o=DecodeOccurrence(rows[0]);if(action=="complete"){Require(o.day<=Day(now)&&std::isfinite(amount)&&amount>0&&amount<=100000&&Wide(note).size()<=4000,"只能完成今天或过去的记录，请检查数量和日志。 / Complete today or past records; check amount and journal.");o.status="completed";o.amount=amount;o.note=note;o.completedAt=now;}else if(action=="ignore"){Require(o.status=="pending");o.status="ignored";}else if(action=="undo"){o.status="pending";o.amount=0;o.completedAt=0;}else if(action=="snooze"){Require(o.status=="pending"&&o.day<=Day(now)&&std::set<int>{5,10,30,60}.contains(minutes));o.nextAt=now+minutes*60.;++o.snoozes;}else if(action=="shown"){if(!o.NeedsDelivery())return;if(!o.firstShownAt)o.firstShownAt=now;o.lastShownAt=now;}else throw Error("未知操作 / Unknown operation");Write(o);Run("INSERT INTO events VALUES(?,?,?,?)",{operation,id,action,Number(now)});});}
std::string Store::Metadata(const std::string& k)const{auto rows=Rows("SELECT value FROM metadata WHERE key=?",{k});return rows.empty()?"":rows[0];}void Store::SetMetadata(const std::string& k,const std::string& v){Run("INSERT OR REPLACE INTO metadata VALUES(?,?)",{k,v});}
namespace {
class CompletedProgress {
    struct DayProgress {double amount=0;int count=0;};
    using GoalKey=std::tuple<std::string_view,std::string_view,std::string_view,std::string_view>;
    std::map<GoalKey,std::map<std::string_view,DayProgress>> goals_;
    static GoalKey Key(const Habit& h){
        return {h.id,h.kind,h.goal,h.goal=="each"?std::string_view{}:h.unit};
    }
public:
    explicit CompletedProgress(const std::vector<Occurrence>& rows){
        for(const auto& row:rows)if(row.status=="completed"){
            auto& progress=goals_[Key(row.habit)][row.day];
            progress.amount+=row.amount;
            ++progress.count;
        }
    }
    bool Suppresses(const Occurrence& o)const{
        const auto& h=o.habit;
        if(h.goal=="each"&&h.frequency!="weekly")return false;
        auto goal=goals_.find(Key(h));
        if(goal==goals_.end())return false;
        const auto& days=goal->second;
        auto today=days.find(o.day);
        if(h.goal=="amount"&&today!=days.end()&&today->second.amount>=h.target)return true;
        if(h.frequency!="weekly")return false;
        auto start=Week(o.day),end=AddDays(start,7);
        int met=0;
        for(auto day=days.lower_bound(start);day!=days.end()&&day->first<end;++day){
            const auto& progress=day->second;
            if(h.goal=="each"?progress.count>=int(h.times.size()):progress.amount>=h.target)
                if(++met>=h.weeklyDays)return true;
        }
        return false;
    }
};
}
int CurrentStreak(Habit schedule,const std::set<std::string>& metDays,const std::string& today){
    if(metDays.empty())return 0;
    schedule.paused=schedule.archived=false;
    auto day=metDays.contains(today)?today:AddDays(today,-1);
    // Bounded schedules can end long before today. Count their last scheduled
    // days without walking years of inactive dates or truncating long streaks.
    if(schedule.duration)day=std::min(day,AddDays(schedule.startDay,schedule.duration-1));
    const auto& first=std::max(schedule.startDay,*metDays.begin());
    int count=0;
    while(day>=first){
        if(schedule.Scheduled(day)){
            if(!metDays.contains(day))break;
            ++count;
        }
        if(day==first)break;
        day=AddDays(day,-1);
    }
    return count;
}
bool Suppressed(const Occurrence& o,const std::vector<Occurrence>& all){return CompletedProgress(all).Suppresses(o);}
void Store::Backup(const std::filesystem::path& to,const std::map<std::string,std::string>& settings){auto target=std::filesystem::absolute(to).lexically_normal();auto relative=target.lexically_relative(std::filesystem::absolute(folder_).lexically_normal());Require(relative.empty()||*relative.begin()==L".."||*relative.begin()==L"backups","请选择业务目录外的位置。 / Choose a location outside app data.");if(std::filesystem::exists(target))Require(!std::filesystem::equivalent(target,folder_/L"rituals.sqlite"));Database out(target,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE);CopyDB(out.db,db_);RunDB(out.db,"INSERT OR REPLACE INTO metadata VALUES('backup-settings',?)",{SettingsJSON(settings)});}
std::map<std::string,std::string> Store::Restore(const std::filesystem::path& from,const std::map<std::string,std::string>& settings){Require(!std::filesystem::equivalent(from,folder_/L"rituals.sqlite"),"不能恢复当前数据库。 / Choose a backup file.");Database input(from,SQLITE_OPEN_READONLY);Require(Read(input.db,"PRAGMA user_version")==std::vector<std::string>{"1"}&&Read(input.db,"PRAGMA integrity_check")==std::vector<std::string>{"ok"},"备份格式或版本无效。 / Invalid or incompatible backup.");for(auto&s:Read(input.db,"SELECT data FROM habits"))DecodeHabit(s);std::set<std::string> ids,names;for(auto&s:Read(input.db,"SELECT data FROM groups_table")){Json j(s);auto id=S(j.Root(),"id"),name=S(j.Root(),"name");Require(Nonblank(id,64)&&Nonblank(name,20)&&ids.insert(id).second&&names.insert(Fold(name)).second);}Require(ids.contains("life"));for(auto&s:Read(input.db,"SELECT data FROM occurrences"))DecodeOccurrence(s);Read(input.db,"SELECT id FROM events");auto saved=Read(input.db,"SELECT value FROM metadata WHERE key='backup-settings'");auto result=saved.empty()?settings:Settings(saved[0]);ValidateSettings(result);auto dir=folder_/L"backups";std::filesystem::create_directories(dir);Backup(dir/(L"before-restore-"+Wide(NewID())+L".zboxhabits"),settings);CopyDB(db_,input.db);return result;}
Schedule::Schedule(Store& s,const Preferences& p,double now){
    auto today=Day(now),from=AddDays(today,-7),through=AddDays(today,1);
    s.Ensure(from,through,now);
    const auto all=s.Occurrences(from,through);
    const CompletedProgress progress(all);
    std::map<std::string,Habit> active;
    for(auto& h:s.Habits())active.emplace(h.id,h);
    double last=0;
    try{last=std::stod(s.Metadata("lastSummary"));}catch(...){}
    bool enabled=p.background&&s.Metadata("pausedDay")!=today&&!p.IsQuiet(now);
    for(const auto& o:all){
        if(!o.NeedsDelivery())continue;
        auto it=active.find(o.habit.id);
        if(it==active.end()||it->second.paused||it->second.archived||
            o.nextAt<it->second.effectiveAt||progress.Suppresses(o))continue;
        if(o.nextAt>now){if(!next||o.nextAt<next)next=o.nextAt;}
        else if(enabled){
            if(o.nextAt>=now-120)due.push_back(o);
            else if(o.nextAt>last)missed.push_back(o);
        }
    }
}
void ValidateSettings(const std::map<std::string,std::string>& values){for(const auto&[key,value]:values){bool valid=false;if(key=="backgroundReminders"||key=="quietEnabled"||key=="sound"||key=="closeReminder")valid=value=="true"||value=="false";else if(key=="quietStart"||key=="quietEnd")valid=ValidTime(value);else if(key=="soundName")valid=std::set<std::string>{"Glass","Ping","Pop","Bottle"}.contains(value);Require(valid,"无效的习惯提醒设置。 / Invalid habit reminder setting.");}}
void PlayReminderSound(const std::string& name){wchar_t windows[MAX_PATH]{};GetWindowsDirectoryW(windows,MAX_PATH);auto file=std::filesystem::path(windows)/L"Media"/(name=="Ping"?L"Windows Notify Calendar.wav":name=="Pop"?L"Windows Notify Messaging.wav":name=="Bottle"?L"Windows Notify Email.wav":L"Windows Notify System Generic.wav");if(std::filesystem::exists(file))PlaySoundW(file.c_str(),nullptr,SND_FILENAME|SND_ASYNC|SND_NODEFAULT);else MessageBeep(MB_OK);}
std::string CSV(const std::vector<Occurrence>& rows){auto cell=[](const std::string&s){std::string out="\"";for(char c:s){out+=c;if(c=='"')out+='"';}return out+'"';};std::string csv="\xef\xbb\xbf" "Date,Habit,Reminded,Completed,Skipped,Snoozed\r\n";std::map<std::pair<std::string,std::string>,std::vector<Occurrence>> groups;for(auto&o:rows)groups[{o.day,o.habit.name}].push_back(o);for(auto&[key,values]:groups){Statistics s(values);csv+=cell(key.first)+","+cell(key.second)+","+std::to_string(s.reminded)+","+std::to_string(s.completed)+","+std::to_string(s.ignored)+","+std::to_string(s.snoozed)+"\r\n";}return csv;}
}
