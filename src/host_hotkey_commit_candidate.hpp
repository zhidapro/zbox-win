#pragma once
#include "host_preferences.hpp"
#include <exception>
#include <memory>

// Isolated adapter for the existing preferences file; no separate data store.
namespace zbox::hotkeys::commit_candidate {
class Gate;
enum class SaveState {Committed,Unknown};
struct SaveResult {SaveState state=SaveState::Unknown;std::exception_ptr error;};
SaveResult Save(const std::filesystem::path& root,const HostPreferences& before,const HostPreferences& desired)noexcept;
class Snapshot {
    std::unique_ptr<Gate> gate_;Handle file_;HostPreferences preferences_;
    Snapshot(std::unique_ptr<Gate> gate,Handle file,HostPreferences preferences);
public:
    ~Snapshot();
    // Keeps root ancestors and preferences.json pinned until destruction.
    static std::unique_ptr<Snapshot> Acquire(const std::filesystem::path& root,const HostPreferences& before,const HostPreferences& desired);
    // Explicit reload after a conflict; caller must apply every validated setting.
    static std::unique_ptr<Snapshot> AcquireForReload(const std::filesystem::path& root);
    const HostPreferences& Preferences()const{return preferences_;}
};
}
