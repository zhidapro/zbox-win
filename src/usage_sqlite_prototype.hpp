#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
struct sqlite3;

namespace zbox::usage::prototype {
// Isolated experiment: caller supplies an exclusively owned, trusted local test
// directory. No production path, ACL, crash-recovery or cross-process guarantee.
struct Event { std::int64_t cursor=0;std::string session,id,plugin,kind;std::int64_t utcMilliseconds=0; };
struct Legacy {std::string plugin;std::uint64_t opens=0,milliseconds=0;};
enum class InsertResult { Inserted, Replay };
class Store {
    sqlite3* db_{};
    explicit Store(sqlite3* db):db_(db){}
public:
    ~Store();Store(const Store&)=delete;Store& operator=(const Store&)=delete;
    static Store Create(const std::filesystem::path& file);
    static Store Open(const std::filesystem::path& file);
    InsertResult PutEvent(const Event& event);
    bool ImportLegacy(const std::string& source,const std::vector<Legacy>& batch);
    std::vector<Event> Page(std::int64_t after,std::size_t limit)const;
};
}
