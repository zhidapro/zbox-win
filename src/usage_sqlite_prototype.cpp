#include "usage_sqlite_prototype.hpp"
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <stdexcept>
#include <string_view>
#include <limits>

namespace zbox::usage::prototype {
namespace {
[[noreturn]] void Fail(const char* code){throw std::runtime_error(code);}
void Exec(sqlite3* db,const char* sql){char* text=nullptr;int rc=sqlite3_exec(db,sql,nullptr,nullptr,&text);if(text)sqlite3_free(text);if(rc!=SQLITE_OK)Fail("sqlite_statement_failed");}
struct Statement {sqlite3_stmt* value{};Statement(sqlite3* db,const char* sql){if(sqlite3_prepare_v2(db,sql,-1,&value,nullptr)!=SQLITE_OK)Fail("sqlite_prepare_failed");}~Statement(){sqlite3_finalize(value);}Statement(const Statement&)=delete;};
struct Transaction {sqlite3* db;bool committed=false;explicit Transaction(sqlite3* d):db(d){Exec(db,"BEGIN IMMEDIATE");}~Transaction(){if(!committed)sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);}void Commit(){Exec(db,"COMMIT");committed=true;}};
void Text(sqlite3_stmt* s,int index,const std::string& value){if(value.empty()||value.size()>128||value.find('\0')!=value.npos)Fail("invalid_identifier");if(sqlite3_bind_text(s,index,value.data(),static_cast<int>(value.size()),SQLITE_TRANSIENT)!=SQLITE_OK)Fail("sqlite_bind_failed");}
void Number(sqlite3_stmt* s,int index,std::int64_t value){if(sqlite3_bind_int64(s,index,value)!=SQLITE_OK)Fail("sqlite_bind_failed");}
std::string Column(sqlite3_stmt* s,int index){auto text=sqlite3_column_text(s,index);if(!text)Fail("sqlite_column_invalid");auto size=sqlite3_column_bytes(s,index);return {reinterpret_cast<const char*>(text),static_cast<size_t>(size)};}
sqlite3* Connect(const std::filesystem::path& file){const auto path=file.native();if(path.empty()||path.size()>static_cast<std::size_t>((std::numeric_limits<int>::max)())||path.find(L'\0')!=path.npos)Fail("invalid_test_path");int length=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.data(),static_cast<int>(path.size()),nullptr,0,nullptr,nullptr);if(length<=0)Fail("invalid_test_path");std::string encoded(static_cast<std::size_t>(length),'\0');if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.data(),static_cast<int>(path.size()),encoded.data(),length,nullptr,nullptr)!=length)Fail("invalid_test_path");sqlite3* db=nullptr;if(sqlite3_open_v2(encoded.c_str(),&db,SQLITE_OPEN_READWRITE,nullptr)!=SQLITE_OK){if(db)sqlite3_close(db);Fail("sqlite_open_failed");}return db;}
void Configure(sqlite3* db){Exec(db,"PRAGMA foreign_keys=ON;PRAGMA synchronous=FULL;");Statement journal(db,"PRAGMA journal_mode=DELETE");if(sqlite3_step(journal.value)!=SQLITE_ROW||Column(journal.value,0)!="delete"||sqlite3_step(journal.value)!=SQLITE_DONE)Fail("unsupported_journal_mode");}
void Schema(sqlite3* db){Transaction tx(db);Exec(db,"CREATE TABLE events(seq INTEGER PRIMARY KEY,session TEXT NOT NULL,id TEXT NOT NULL,plugin TEXT NOT NULL,kind TEXT NOT NULL,utc INTEGER NOT NULL,UNIQUE(session,id));CREATE TABLE source(k INTEGER PRIMARY KEY CHECK(k=1),identity TEXT NOT NULL);CREATE TABLE legacy(plugin TEXT PRIMARY KEY,opens TEXT NOT NULL,milliseconds TEXT NOT NULL);CREATE TABLE migrated(plugin TEXT PRIMARY KEY,opens TEXT NOT NULL,milliseconds TEXT NOT NULL,FOREIGN KEY(plugin) REFERENCES legacy(plugin));PRAGMA user_version=1;");tx.Commit();}
void ValidateSchema(sqlite3* db){Statement statement(db,"PRAGMA user_version");if(sqlite3_step(statement.value)!=SQLITE_ROW||sqlite3_column_int(statement.value,0)!=1||sqlite3_step(statement.value)!=SQLITE_DONE)Fail("unsupported_schema");}
}
Store::~Store(){if(db_)sqlite3_close(db_);}
Store Store::Create(const std::filesystem::path& file){if(!file.is_absolute())Fail("absolute_test_path_required");HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE)Fail("new_fixture_required");CloseHandle(h);auto db=Connect(file);try{Configure(db);Schema(db);}catch(...){sqlite3_close(db);throw;}return Store(db);}
Store Store::Open(const std::filesystem::path& file){if(!file.is_absolute())Fail("existing_fixture_required");auto db=Connect(file);try{ValidateSchema(db);Configure(db);}catch(...){sqlite3_close(db);throw;}return Store(db);}
InsertResult Store::PutEvent(const Event& event){
    Transaction tx(db_);Statement query(db_,"SELECT plugin,kind,utc FROM events WHERE session=?1 AND id=?2");Text(query.value,1,event.session);Text(query.value,2,event.id);int row=sqlite3_step(query.value);
    if(row==SQLITE_ROW){if(Column(query.value,0)!=event.plugin||Column(query.value,1)!=event.kind||sqlite3_column_int64(query.value,2)!=event.utcMilliseconds)Fail("event_id_conflict");tx.Commit();return InsertResult::Replay;}if(row!=SQLITE_DONE)Fail("sqlite_read_failed");
    Statement insert(db_,"INSERT INTO events(session,id,plugin,kind,utc) VALUES(?1,?2,?3,?4,?5)");Text(insert.value,1,event.session);Text(insert.value,2,event.id);Text(insert.value,3,event.plugin);Text(insert.value,4,event.kind);Number(insert.value,5,event.utcMilliseconds);if(sqlite3_step(insert.value)!=SQLITE_DONE)Fail("sqlite_write_failed");tx.Commit();return InsertResult::Inserted;
}
bool Store::ImportLegacy(const std::string& source,const std::vector<Legacy>& batch){
    if(batch.empty())return false;
    Transaction tx(db_);Statement getSource(db_,"SELECT identity FROM source WHERE k=1");int row=sqlite3_step(getSource.value);if(row==SQLITE_ROW){if(Column(getSource.value,0)!=source)Fail("migration_source_conflict");}else if(row==SQLITE_DONE){Statement insertSource(db_,"INSERT INTO source(k,identity) VALUES(1,?1)");Text(insertSource.value,1,source);if(sqlite3_step(insertSource.value)!=SQLITE_DONE)Fail("sqlite_write_failed");}else Fail("sqlite_read_failed");
    bool changed=false;for(const auto& item:batch){auto opens=std::to_string(item.opens),ms=std::to_string(item.milliseconds);Statement query(db_,"SELECT m.opens,m.milliseconds,l.opens,l.milliseconds FROM migrated m JOIN legacy l ON l.plugin=m.plugin WHERE m.plugin=?1");Text(query.value,1,item.plugin);row=sqlite3_step(query.value);if(row==SQLITE_ROW){if(Column(query.value,0)!=opens||Column(query.value,1)!=ms||Column(query.value,2)!=opens||Column(query.value,3)!=ms)Fail("legacy_value_conflict");continue;}if(row!=SQLITE_DONE)Fail("sqlite_read_failed");
        Statement value(db_,"INSERT INTO legacy(plugin,opens,milliseconds) VALUES(?1,?2,?3)");Text(value.value,1,item.plugin);Text(value.value,2,opens);Text(value.value,3,ms);if(sqlite3_step(value.value)!=SQLITE_DONE)Fail("sqlite_write_failed");
        Statement marker(db_,"INSERT INTO migrated(plugin,opens,milliseconds) VALUES(?1,?2,?3)");Text(marker.value,1,item.plugin);Text(marker.value,2,opens);Text(marker.value,3,ms);if(sqlite3_step(marker.value)!=SQLITE_DONE)Fail("sqlite_write_failed");changed=true;}
    tx.Commit();return changed;
}
std::vector<Event> Store::Page(std::int64_t after,std::size_t limit)const{if(after<0||limit==0||limit>256)Fail("invalid_page");Statement query(db_,"SELECT seq,session,id,plugin,kind,utc FROM events WHERE seq>?1 ORDER BY seq LIMIT ?2");Number(query.value,1,after);Number(query.value,2,static_cast<std::int64_t>(limit));std::vector<Event> result;for(;;){int row=sqlite3_step(query.value);if(row==SQLITE_DONE)break;if(row!=SQLITE_ROW)Fail("sqlite_read_failed");result.push_back({sqlite3_column_int64(query.value,0),Column(query.value,1),Column(query.value,2),Column(query.value,3),Column(query.value,4),sqlite3_column_int64(query.value,5)});}return result;}
}
