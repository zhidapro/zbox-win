#pragma once
#include "usage_statistics.hpp"
#include <filesystem>
#include <map>

struct sqlite3;
namespace zbox::usage {
struct StoredRecord {
    LegacyTotals legacy;
    std::vector<Millis> opens;
    std::vector<Interval> intervals;
    bool operator==(const StoredRecord&) const = default;
};
using Records = std::map<std::string, StoredRecord>;

// Caller owns exclusive access to a trusted local directory and serializes writers.
// Malformed existing files cause an exception and are never replaced.
Records ReadStore(const std::filesystem::path& file);
void WriteStore(const std::filesystem::path& file, const Records& records);
// Versioned per-ID legacy snapshots are committed with the records. New IDs may
// be imported later; a previously imported ID with changed totals is rejected.
// Nonempty V1 files lack provenance and require explicit review before migration.
// The caller must retain the store: external deletion cannot be detected here.
bool ImportLegacyOnce(const std::filesystem::path& file, const std::map<std::string, LegacyTotals>& totals);

class HistoryIndex {
    sqlite3* db_{};
public:
    explicit HistoryIndex(const std::filesystem::path& legacy);
    ~HistoryIndex();
    HistoryIndex(const HistoryIndex&)=delete;
    HistoryIndex& operator=(const HistoryIndex&)=delete;
    Records LoadTail()const;
    Records Load(Millis since)const;
    void Commit(const Records& before,const Records& after);
};
}
