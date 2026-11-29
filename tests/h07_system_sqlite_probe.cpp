// Isolated feasibility probe only: no product integration or real-user data.
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void Sql(sqlite3* db,const char* sql){char* message=nullptr;int rc=sqlite3_exec(db,sql,nullptr,nullptr,&message);if(rc!=SQLITE_OK){std::string detail=message?message:"sqlite error";sqlite3_free(message);throw std::runtime_error(detail);}}
int Scalar(sqlite3* db,const char* sql){sqlite3_stmt* statement=nullptr;Require(sqlite3_prepare_v2(db,sql,-1,&statement,nullptr)==SQLITE_OK,"prepare failed");int rc=sqlite3_step(statement);if(rc!=SQLITE_ROW){sqlite3_finalize(statement);throw std::runtime_error("query failed");}int value=sqlite3_column_int(statement,0);Require(sqlite3_step(statement)==SQLITE_DONE,"unexpected query row");Require(sqlite3_finalize(statement)==SQLITE_OK,"finalize failed");return value;}
int wmain(int argc,wchar_t** argv){sqlite3* db=nullptr;try{
    Require(argc==2,"provide existing isolated test directory");auto root=std::filesystem::absolute(argv[1]);Require(std::filesystem::is_directory(root),"fixture directory missing");auto file=root/L"probe.sqlite";
    HANDLE reserved=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);Require(reserved!=INVALID_HANDLE_VALUE,"fixture already exists or cannot create");CloseHandle(reserved);
    Require(sqlite3_open16(file.c_str(),&db)==SQLITE_OK,"open failed");std::cout<<"runtime="<<sqlite3_libversion()<<" header="<<SQLITE_VERSION<<'\n';
    Sql(db,"PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL; CREATE TABLE events(id INTEGER PRIMARY KEY, payload TEXT NOT NULL); CREATE TABLE legacy(id TEXT PRIMARY KEY, opens INTEGER NOT NULL); CREATE TABLE migration(id TEXT PRIMARY KEY);");
    Sql(db,"BEGIN IMMEDIATE; INSERT INTO legacy VALUES('official.pin',7); INSERT INTO migration VALUES('official.pin'); ROLLBACK;");Require(Scalar(db,"SELECT COUNT(*) FROM legacy")==0&&Scalar(db,"SELECT COUNT(*) FROM migration")==0,"rollback left partial state");
    Sql(db,"BEGIN IMMEDIATE; INSERT INTO legacy VALUES('official.pin',7); INSERT INTO migration VALUES('official.pin'); COMMIT;");
    Sql(db,"BEGIN IMMEDIATE; WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<120001) INSERT INTO events SELECT x,printf('%064d',x) FROM n; COMMIT;");
    Require(Scalar(db,"SELECT COUNT(*) FROM events")==120001,"event count");Require(sqlite3_close(db)==SQLITE_OK,"close failed");db=nullptr;
    Require(std::filesystem::file_size(file)>4u*1024u*1024u,"fixture did not exceed old limit");Require(sqlite3_open16(file.c_str(),&db)==SQLITE_OK,"reopen failed");
    char* error=nullptr;auto duplicate=sqlite3_exec(db,"INSERT INTO events VALUES(1,'different')",nullptr,nullptr,&error);sqlite3_free(error);Require(duplicate==SQLITE_CONSTRAINT,"duplicate ID not rejected");Require(Scalar(db,"SELECT COUNT(*) FROM events")==120001&&Scalar(db,"SELECT COUNT(*) FROM migration")==1&&Scalar(db,"SELECT opens FROM legacy WHERE id='official.pin'")==7&&Scalar(db,"SELECT length(payload) FROM events WHERE id=1")==64,"duplicate ID or reopen mismatch");
    std::cout<<"bytes="<<std::filesystem::file_size(file)<<" events=120001\nPASS isolated system SQLite transaction, rollback, reopen and duplicate ID probe\n";Require(sqlite3_close(db)==SQLITE_OK,"final close failed");return 0;
}catch(const std::exception& error){if(db)sqlite3_close(db);std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
