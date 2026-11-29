#include "usage_store.hpp"
#include "common.hpp"
#include "io_path.hpp"
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace zbox::usage {
namespace {
constexpr std::uintmax_t limit = 4 * 1024 * 1024;
struct Store { Records records; std::map<std::string,LegacyTotals> migrated; bool legacyFormat=false; };
bool ValidId(const std::string& id) {
    if (id.empty() || id.size() > 128) return false;
    for (unsigned char c : id) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return false;
    return true;
}
[[noreturn]] void Fail() { throw std::runtime_error("invalid or inaccessible usage store"); }
void ValidateRecord(const StoredRecord& r) {
    if (r.opens.size()>MaxUsageEvents || r.intervals.size()>MaxUsageEvents || !std::is_sorted(r.opens.begin(),r.opens.end())) Fail();
    for (std::size_t i=0;i<r.intervals.size();++i) {
        const auto& interval=r.intervals[i];
        if (interval.start>interval.end || (i && interval.start<r.intervals[i-1].end)) Fail();
    }
}
template<typename T> void ReadUnsigned(std::istream& in, T& value) {
    std::string token; if (!(in >> token) || token.empty()) Fail();
    auto parsed = std::from_chars(token.data(), token.data() + token.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size()) Fail();
}
std::string Encode(const Store& store) {
    const auto& records=store.records;
    if (records.size() > 4096) Fail();
    std::ostringstream out; out << (store.legacyFormat?"ZBOX_USAGE_1\n":"ZBOX_USAGE_2\n") << records.size() << '\n';
    for (const auto& [id, r] : records) {
        if (!ValidId(id)) Fail(); ValidateRecord(r);
        out << id << ' ' << r.legacy.opens << ' ' << r.legacy.windowMilliseconds << ' ' << r.opens.size() << ' ' << r.intervals.size() << '\n';
        for (auto t : r.opens) out << t << '\n';
        for (auto span : r.intervals) { if (span.start > span.end) Fail(); out << span.start << ' ' << span.end << '\n'; }
        if (!out || static_cast<std::uintmax_t>(out.tellp()) > limit) Fail();
    }
    if(!store.legacyFormat){
        if(store.migrated.size()>4096)Fail();out<<"LEGACY_MIGRATION_1 "<<store.migrated.size()<<'\n';
        for(const auto& [id,total]:store.migrated){auto found=records.find(id);if(!ValidId(id)||found==records.end()||found->second.legacy.opens!=total.opens||found->second.legacy.windowMilliseconds!=total.windowMilliseconds)Fail();out<<id<<' '<<total.opens<<' '<<total.windowMilliseconds<<'\n';}
    }
    if(!out||static_cast<std::uintmax_t>(out.tellp())>limit)Fail();
    return out.str();
}
Store Decode(const std::string& data) {
    if (data.size() > limit) Fail();
    std::istringstream in(data); std::string header; std::getline(in, header);
    std::size_t count{}; if (header != "ZBOX_USAGE_1"&&header!="ZBOX_USAGE_2") Fail(); ReadUnsigned(in, count); if (count > 4096) Fail();
    Store store;store.legacyFormat=header=="ZBOX_USAGE_1";auto& result=store.records;
    for (std::size_t i = 0; i < count; ++i) {
        std::string id; StoredRecord r; std::size_t opens{}, spans{};
        if (!(in >> id) || !ValidId(id) || result.contains(id)) Fail();
        ReadUnsigned(in, r.legacy.opens); ReadUnsigned(in, r.legacy.windowMilliseconds); ReadUnsigned(in, opens); ReadUnsigned(in, spans);
        if (opens > MaxUsageEvents || spans > MaxUsageEvents) Fail();
        for (std::size_t n = 0; n < opens; ++n) { Millis t{}; if (!(in >> t)) Fail(); r.opens.push_back(t); }
        for (std::size_t n = 0; n < spans; ++n) { Interval s{}; if (!(in >> s.start >> s.end) || s.start > s.end) Fail(); r.intervals.push_back(s); }
        ValidateRecord(r); result.emplace(std::move(id), std::move(r));
    }
    if(!store.legacyFormat){std::string marker;std::size_t entries{};if(!(in>>marker)||marker!="LEGACY_MIGRATION_1")Fail();ReadUnsigned(in,entries);if(entries>4096)Fail();for(std::size_t i=0;i<entries;++i){std::string id;LegacyTotals total;if(!(in>>id)||!ValidId(id)||store.migrated.contains(id))Fail();ReadUnsigned(in,total.opens);ReadUnsigned(in,total.windowMilliseconds);auto found=result.find(id);if(found==result.end()||found->second.legacy.opens!=total.opens||found->second.legacy.windowMilliseconds!=total.windowMilliseconds)Fail();store.migrated.emplace(id,total);}}
    in >> std::ws; if (!in.eof()) Fail(); return store;
}
bool Exists(const std::filesystem::path& file) {
    auto attributes = GetFileAttributesW(file.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) { if (GetLastError() == ERROR_FILE_NOT_FOUND) return false; Fail(); }
    if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) Fail();
    return true;
}
void Commit(const std::filesystem::path& file, const Store& store, bool replace) {
    const auto data = Encode(store);
    static std::atomic<unsigned long> sequence{};
    auto temp = file; temp += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++sequence);
    HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) Fail();
    DWORD written{}; const bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileW(temp.c_str()); Fail(); }
    if (!MoveFileExW(temp.c_str(), file.c_str(), (replace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(temp.c_str()); Fail(); }
}
}
Store LoadStore(const std::filesystem::path& file) {
    if (!Exists(file)) return {};
    std::error_code ec; auto size = std::filesystem::file_size(file, ec); if (ec || size > limit) Fail();
    std::ifstream input(file, std::ios::binary); if (!input) Fail();
    std::string data(static_cast<std::size_t>(size), '\0');
    if (size && !input.read(data.data(), static_cast<std::streamsize>(size))) Fail();
    return Decode(data);
}
Records ReadStore(const std::filesystem::path& file) {return LoadStore(file).records;}
void WriteStore(const std::filesystem::path& file, const Records& records) {
    auto store=LoadStore(file);store.records=records;Commit(file,store,true);
}
bool ImportLegacyOnce(const std::filesystem::path& file, const std::map<std::string, LegacyTotals>& totals) {
    bool exists=Exists(file);auto store=LoadStore(file);
    if(store.legacyFormat&&!store.records.empty())throw std::runtime_error("legacy usage store migration requires review");
    store.legacyFormat=false;bool changed=false;
    for(const auto& [id,total]:totals){if(!ValidId(id))Fail();auto marker=store.migrated.find(id);if(marker!=store.migrated.end()){if(marker->second.opens!=total.opens||marker->second.windowMilliseconds!=total.windowMilliseconds)throw std::runtime_error("legacy usage source changed");continue;}
        auto [record,inserted]=store.records.try_emplace(id);if(!inserted&&(record->second.legacy.opens||record->second.legacy.windowMilliseconds))throw std::runtime_error("legacy usage record requires review");record->second.legacy=total;store.migrated.emplace(id,total);changed=true;}
    if(changed||!exists)Commit(file,store,exists);return changed;
}

namespace {
void Execute(sqlite3* db,const char* sql){if(sqlite3_exec(db,sql,nullptr,nullptr,nullptr)!=SQLITE_OK)Fail();}
struct Query {
    sqlite3_stmt* row{};
    Query(sqlite3* db,const char* sql){if(sqlite3_prepare_v2(db,sql,-1,&row,nullptr)!=SQLITE_OK)Fail();}
    ~Query(){sqlite3_finalize(row);}
    void Text(int column,const std::string& value){
        if(sqlite3_bind_text(row,column,value.c_str(),static_cast<int>(value.size()),SQLITE_TRANSIENT)!=SQLITE_OK)Fail();
    }
    void Number(int column,int64_t value){if(sqlite3_bind_int64(row,column,value)!=SQLITE_OK)Fail();}
    bool Next(){auto status=sqlite3_step(row);if(status==SQLITE_ROW)return true;if(status!=SQLITE_DONE)Fail();return false;}
    void Reset(){sqlite3_reset(row);sqlite3_clear_bindings(row);}
    void Write(){if(Next())Fail();Reset();}
    std::string GetText(int column){
        if(sqlite3_column_type(row,column)!=SQLITE_TEXT)Fail();
        return {reinterpret_cast<const char*>(sqlite3_column_text(row,column)),static_cast<size_t>(sqlite3_column_bytes(row,column))};
    }
    int64_t GetNumber(int column){if(sqlite3_column_type(row,column)!=SQLITE_INTEGER)Fail();return sqlite3_column_int64(row,column);}
    bool HasNumber(int column){return sqlite3_column_type(row,column)!=SQLITE_NULL;}
};
struct IndexTransaction {
    sqlite3* db;
    bool committed=false;
    explicit IndexTransaction(sqlite3* db):db(db){Execute(db,"BEGIN IMMEDIATE");}
    ~IndexTransaction(){if(!committed)sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);}
    void Commit(){Execute(db,"COMMIT");committed=true;}
};
void StoreChanges(sqlite3* db,const Records& before,const Records& after){
    if(after.size()>4096)Fail();
    Query app(db,"INSERT INTO apps(id,legacy_opens,legacy_ms) VALUES(?1,?2,?3)");
    Query opened(db,"INSERT INTO opens(app,ordinal,start) VALUES(?1,?2,?3)");
    Query interval(db,"INSERT INTO intervals(app,ordinal,start,end) VALUES(?1,?2,?3,?4) ON CONFLICT(app,ordinal) DO UPDATE SET end=excluded.end");
    Query counts(db,"SELECT COALESCE((SELECT ordinal+1 FROM opens WHERE app=?1 ORDER BY ordinal DESC LIMIT 1),0),"
                    "COALESCE((SELECT ordinal+1 FROM intervals WHERE app=?1 ORDER BY ordinal DESC LIMIT 1),0)");
    for(const auto& [id,record]:after){
        auto prior=before.find(id);
        size_t opens=0,intervals=0,openOffset=0,intervalOffset=0;
        if(prior==before.end()){
            if(!ValidId(id))Fail();
            app.Text(1,id);app.Text(2,std::to_string(record.legacy.opens));app.Text(3,std::to_string(record.legacy.windowMilliseconds));app.Write();
        }else{
            opens=prior->second.opens.size();
            intervals=prior->second.intervals.size();
            if(opens==record.opens.size()&&intervals==record.intervals.size()&&
                (!intervals||prior->second.intervals.back()==record.intervals.back()))continue;
            counts.Text(1,id);
            if(!counts.Next())Fail();
            const auto storedOpens=counts.GetNumber(0),storedIntervals=counts.GetNumber(1);
            counts.Reset();
            if(storedOpens<static_cast<int64_t>(opens)||storedIntervals<static_cast<int64_t>(intervals))Fail();
            openOffset=static_cast<size_t>(storedOpens)-opens;
            intervalOffset=static_cast<size_t>(storedIntervals)-intervals;
        }
        if(openOffset>MaxUsageEvents||intervalOffset>MaxUsageEvents||record.opens.size()>MaxUsageEvents-openOffset||
            record.intervals.size()>MaxUsageEvents-intervalOffset||opens>record.opens.size()||intervals>record.intervals.size())Fail();
        for(size_t i=opens;i<record.opens.size();++i){
            auto at=record.opens[i];
            if(i&&at<record.opens[i-1])Fail();
            opened.Text(1,id);opened.Number(2,openOffset+i);opened.Number(3,at);opened.Write();
        }
        if(intervals&&prior->second.intervals.back()!=record.intervals[intervals-1])--intervals;
        for(size_t i=intervals;i<record.intervals.size();++i){
            const auto span=record.intervals[i];
            if(span.end<span.start||(i&&span.start<record.intervals[i-1].end))Fail();
            interval.Text(1,id);interval.Number(2,intervalOffset+i);interval.Number(3,span.start);interval.Number(4,span.end);interval.Write();
        }
    }
}
Records ReadApps(sqlite3* db,bool tail){
    Query apps(db,tail?"SELECT id,legacy_opens,legacy_ms,"
        "(SELECT start FROM opens WHERE app=apps.id ORDER BY ordinal DESC LIMIT 1),"
        "(SELECT start FROM intervals WHERE app=apps.id ORDER BY ordinal DESC LIMIT 1),"
        "(SELECT end FROM intervals WHERE app=apps.id ORDER BY ordinal DESC LIMIT 1) FROM apps"
        :"SELECT id,legacy_opens,legacy_ms FROM apps");
    Records records;
    while(apps.Next()){
        auto id=apps.GetText(0);
        if(!ValidId(id)||records.size()>=4096||records.contains(id))Fail();
        auto& record=records[id];
        std::istringstream values(apps.GetText(1)+" "+apps.GetText(2));
        ReadUnsigned(values,record.legacy.opens);ReadUnsigned(values,record.legacy.windowMilliseconds);
        if(tail&&apps.HasNumber(3))record.opens.push_back(apps.GetNumber(3));
        if(tail&&apps.HasNumber(4))record.intervals.push_back({apps.GetNumber(4),apps.GetNumber(5)});
        ValidateRecord(record);
    }
    return records;
}
}
HistoryIndex::HistoryIndex(const std::filesystem::path& legacy){
    auto file=legacy;file.replace_extension(L".sqlite");
    auto journal=file;journal+=L"-journal";
    (void)Exists(file);(void)Exists(journal);
    sqlite3* opened{};
    auto result=sqlite3_open_v2(Utf8(IoPath(file).wstring()).c_str(),&opened,SQLITE_OPEN_CREATE|SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX,nullptr);
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(opened,sqlite3_close);
    if(result!=SQLITE_OK)Fail();
    sqlite3_busy_timeout(db.get(),250);
    Execute(db.get(),"PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;");
    int64_t version=0;
    {Query schema(db.get(),"PRAGMA user_version");if(!schema.Next())Fail();version=schema.GetNumber(0);}
    if(version==0||version==1){
        IndexTransaction transaction(db.get());
        if(version==0){
            auto previous=LoadStore(legacy);
            if(previous.legacyFormat&&!previous.records.empty())throw std::runtime_error("legacy usage store migration requires review");
            Execute(db.get(),"CREATE TABLE apps(id TEXT PRIMARY KEY,legacy_opens TEXT NOT NULL,legacy_ms TEXT NOT NULL);"
                "CREATE TABLE opens(app TEXT REFERENCES apps(id),ordinal INTEGER,start INTEGER NOT NULL,PRIMARY KEY(app,ordinal)) WITHOUT ROWID;"
                "CREATE TABLE intervals(app TEXT REFERENCES apps(id),ordinal INTEGER,start INTEGER NOT NULL,end INTEGER NOT NULL,PRIMARY KEY(app,ordinal)) WITHOUT ROWID;");
            StoreChanges(db.get(),{},previous.records);
        }
        Execute(db.get(),"CREATE INDEX opens_start ON opens(start);"
                         "CREATE INDEX intervals_end ON intervals(end); PRAGMA user_version=2;");
        transaction.Commit();
    }else if(version!=2)Fail();
    db_=db.release();
}
HistoryIndex::~HistoryIndex(){sqlite3_close(db_);}
Records HistoryIndex::LoadTail()const{return ReadApps(db_,true);}
Records HistoryIndex::Load(Millis since)const{
    auto records=ReadApps(db_,false);
    const bool all=since==std::numeric_limits<Millis>::min();
    {
        Query opens(db_,all?"SELECT app,start FROM opens ORDER BY app,ordinal":
            "SELECT app,start FROM opens WHERE start>=?1 ORDER BY start,app,ordinal");
        if(!all)opens.Number(1,since);
        while(opens.Next()){
            auto& entries=records.at(opens.GetText(0)).opens;
            if(entries.size()>=MaxUsageEvents)Fail();
            entries.push_back(opens.GetNumber(1));
        }
    }
    {
        Query intervals(db_,all?"SELECT app,start,end FROM intervals ORDER BY app,ordinal":
            "SELECT app,start,end FROM intervals WHERE end>?1 ORDER BY end,app,ordinal");
        if(!all)intervals.Number(1,since);
        while(intervals.Next()){
            auto& entries=records.at(intervals.GetText(0)).intervals;
            if(entries.size()>=MaxUsageEvents)Fail();
            entries.push_back({intervals.GetNumber(1),intervals.GetNumber(2)});
        }
    }
    for(const auto& [id,record]:records){(void)id;ValidateRecord(record);}
    return records;
}
void HistoryIndex::Commit(const Records& before,const Records& after){
    IndexTransaction transaction(db_);
    StoreChanges(db_,before,after);
    transaction.Commit();
}
}
