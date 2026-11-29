#pragma once

#include <cstdint>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace zbox::usage {
using Millis = std::int64_t;
inline constexpr std::size_t MaxUsageEvents = 100000;
inline constexpr std::size_t MaxUsageWindows = 4096;
inline constexpr std::size_t MaxUsageBoundaries = 4097;

// Legacy totals have no reliable timestamps and retain their original semantics.
struct LegacyTotals {
    std::uint64_t opens = 0;
    std::uint64_t windowMilliseconds = 0;
    bool operator==(const LegacyTotals&) const = default;
};

struct Interval { Millis start, end; bool operator==(const Interval&) const = default; };
struct Bucket { Millis start, end; std::uint64_t opens = 0; Millis duration = 0; };

// Events for one light app, supplied in nondecreasing time order by the caller.
// Re-showing a hidden window resumes duration but is not a new open.
class Timeline {
public:
    explicit Timeline(LegacyTotals legacy = {});
    bool Open(const std::string& window, Millis now);
    bool Show(const std::string& window, Millis now);
    bool Hide(const std::string& window, Millis now);
    bool Close(const std::string& window, Millis now);
    bool Perform(Millis now);
    std::vector<Bucket> Series(const std::vector<Millis>& boundaries, Millis now) const;
    LegacyTotals Legacy() const { return legacy_; }
private:
    bool Advance(Millis now);
    void SetVisible(bool wasVisible, Millis now);
    LegacyTotals legacy_;
    std::map<std::string, bool> windows_;
    std::vector<Millis> opens_;
    std::vector<Interval> intervals_;
    Millis last_ = 0, activeStart_ = 0;
    bool hasTime_ = false, active_ = false;
};
}
