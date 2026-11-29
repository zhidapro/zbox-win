#include "usage_statistics.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace zbox::usage {
Timeline::Timeline(LegacyTotals legacy) : legacy_(legacy) {}

bool Timeline::Advance(Millis now) {
    if (hasTime_ && now < last_) return false;
    last_ = now; hasTime_ = true; return true;
}

void Timeline::SetVisible(bool wasVisible, Millis now) {
    const bool visible = std::any_of(windows_.begin(), windows_.end(), [](const auto& item) { return item.second; });
    if (!wasVisible && visible) { active_ = true; activeStart_ = now; }
    if (wasVisible && !visible) { intervals_.push_back({activeStart_, now}); active_ = false; }
}

bool Timeline::Open(const std::string& window, Millis now) {
    if (window.empty() || window.size()>128 || windows_.contains(window) || windows_.size()>=MaxUsageWindows || opens_.size()>=MaxUsageEvents || (!active_ && intervals_.size()>=MaxUsageEvents) || !Advance(now)) return false;
    const bool visible = active_; windows_.emplace(window, true); opens_.push_back(now); SetVisible(visible, now); return true;
}
bool Timeline::Show(const std::string& window, Millis now) {
    auto item = windows_.find(window);
    if (item == windows_.end() || item->second || (!active_ && intervals_.size()>=MaxUsageEvents) || !Advance(now)) return false;
    const bool visible = active_; item->second = true; SetVisible(visible, now); return true;
}
bool Timeline::Hide(const std::string& window, Millis now) {
    auto item = windows_.find(window);
    if (item == windows_.end() || !item->second) return false;
    if (intervals_.size()>=MaxUsageEvents && std::count_if(windows_.begin(),windows_.end(),[](const auto& entry){return entry.second;})==1) return false;
    if (!Advance(now)) return false;
    const bool visible = active_; item->second = false; SetVisible(visible, now); return true;
}
bool Timeline::Close(const std::string& window, Millis now) {
    auto item = windows_.find(window);
    if (item == windows_.end()) return false;
    if (item->second && intervals_.size()>=MaxUsageEvents && std::count_if(windows_.begin(),windows_.end(),[](const auto& entry){return entry.second;})==1) return false;
    if (!Advance(now)) return false;
    const bool visible = active_; windows_.erase(item); SetVisible(visible, now); return true;
}
bool Timeline::Perform(Millis now) {
    if (opens_.size()>=MaxUsageEvents || !Advance(now)) return false;
    opens_.push_back(now); return true;
}
std::vector<Bucket> Timeline::Series(const std::vector<Millis>& boundaries, Millis now) const {
    if (boundaries.size() < 2 || boundaries.size()>MaxUsageBoundaries || (hasTime_ && now < last_)) throw std::invalid_argument("invalid usage range");
    std::vector<Bucket> result;
    for (std::size_t i = 1; i < boundaries.size(); ++i) {
        const auto start = boundaries[i-1], end = boundaries[i];
        if (start >= end) throw std::invalid_argument("invalid usage boundaries");
        Bucket bucket{start, end};
        for (auto open : opens_) if (open >= start && open < end && open <= now) ++bucket.opens;
        auto add = [&](Interval span) {
            const auto lower = std::max(span.start, start), upper = std::min({span.end, end, now});
            if (upper > lower) {
                constexpr auto maximum=std::numeric_limits<Millis>::max();
                if (lower<0 && upper>maximum+lower) throw std::overflow_error("usage duration overflow");
                auto duration=upper-lower;
                if (bucket.duration>maximum-duration) throw std::overflow_error("usage duration overflow");
                bucket.duration+=duration;
            }
        };
        for (const auto& span : intervals_) add(span);
        if (active_) add({activeStart_, now});
        result.push_back(bucket);
    }
    return result;
}
}
