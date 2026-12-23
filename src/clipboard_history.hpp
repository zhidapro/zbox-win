#pragma once
#include "host_preferences.hpp"
#include "image.hpp"
#include <optional>
#include <set>

struct sqlite3;
namespace zbox::clipboard {
inline constexpr char ID[]="official.clipboard";
struct Record {
    std::string id,kind,text,image,digest,source;
    std::vector<std::string> files;
    uint64_t date=0;
    bool operator==(const Record&)const=default;
};
std::wstring Content(const Record&,bool full=false);
class SearchIndex {
    struct Entry {std::string digest;std::wstring text;};
    std::map<std::string,Entry> entries_;
    size_t cachedUnits_=0;
public:
    void Clear(){entries_.clear();cachedUnits_=0;}
    std::vector<size_t> Filter(const std::vector<Record>&,const std::string& category,std::wstring query);
};
struct Captured {Record record;Image image;};
std::optional<Captured> ReadClipboard(HWND,const std::string&,const std::vector<std::string>&,DWORD&);
uint64_t Now();
std::string NewID();
std::string Quote(const std::string&);
std::string Encode(const std::vector<Record>&);
std::vector<Record> Decode(const std::string&);
std::string Source(HWND);
std::wstring SourceName(const std::string&);
std::wstring WrappedPath(const std::string&,HWND,int fontSize,int width);
std::vector<std::string> Excluded(const std::map<std::string,std::string>&);
bool Blocked(const std::string&,const std::vector<std::string>&);
int Option(const std::map<std::string,std::string>&,const char*,int,const std::vector<int>&);
struct Limits {int days=30,count=1000,imageMB=512;};
std::vector<Record> Retain(const std::vector<Record>&,Limits,uint64_t,const std::map<std::string,uint64_t>&);
Image Thumbnail(const std::filesystem::path&,UINT maximum=504);
class History {
    std::filesystem::path root_,folder_,images_;
    std::vector<Handle> directories_;
    sqlite3* db_{};
    std::shared_ptr<const std::vector<Record>> records_=std::make_shared<const std::vector<Record>>();
    struct IndexEntry {int64_t rank;size_t bytes;};
    std::map<std::string,IndexEntry> ranks_;
    std::map<std::string,uint64_t> imageSizes_;
    void Commit(std::vector<Record>);
    void CleanImages();
    void CommitRetained(std::vector<Record>);
    void CommitFront(Record record,bool repeated);
public:
    std::map<std::string,std::string> settings;
    explicit History(const std::filesystem::path&);
    ~History();
    History(const History&)=delete;
    History& operator=(const History&)=delete;
    auto Snapshot()const{return records_;}
    void Reload();
    void Prune();
    void Insert(const Captured&);
    void Copy(HWND,const Record&);
    void Used(const std::string&);
    void Remove(const std::string&);
    void Clear();
    void Relink(const std::string&,const std::vector<std::string>&);
    std::filesystem::path ImagePath(const std::string&)const;
};
}
