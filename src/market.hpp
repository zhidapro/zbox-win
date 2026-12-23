#pragma once
#include "plugin_package.hpp"
#include <atomic>
#include <functional>
#include <mutex>

namespace zbox::market {
struct Release {
    std::string id, version, sha256, runtime, notes, compatibilityIssue;
    std::string minimumHostVersion, maximumHostVersion, englishNotes;
    std::vector<std::string> permissions, englishPermissions;
    std::string screenshotSha256;
    unsigned screenshotWidth{}, screenshotHeight{}, screenshotBytes{};
    uint64_t bytes{}, publishedAt{};
    int order{};
    bool recommended{}, preselected{};
};
struct Snapshot {
    std::map<std::string,Release> releases;
    uint64_t serial{}, publishedAt{}, expiresAt{};
    bool IsCurrent() const;
};

// Never accept a Release from the UI as authority for a download. Only use the
// copy verified by this Store, including its validity window and serial floor.
class Store {
public:
    Store(const std::filesystem::path& dataRoot, HostCompatibility host,
          std::filesystem::path mirror={});
    bool Local() const noexcept { return !mirror_.empty(); }
    Snapshot Load();
    Snapshot Refresh(const std::atomic_bool& cancel);
    std::filesystem::path Screenshot(const std::string& id, const std::atomic_bool& cancel);
    PreparedPlugin Prepare(const std::string& id, const std::filesystem::path& staging,
                           const std::atomic_bool& cancel,
                           const std::function<void(unsigned)>& progress={});
private:
    struct Verified {
        Snapshot snapshot;
        std::string digest;
    };
    Verified Verify(std::string_view envelope) const;
    const Verified& LatestLocked();
    const std::filesystem::path cache_;
    const HostCompatibility host_;
    const std::filesystem::path mirror_;
    std::mutex lock_;
    std::optional<Verified> current_;
};
}
