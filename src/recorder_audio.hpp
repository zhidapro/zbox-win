#pragma once
#include "common.hpp"
#include <array>
#include <future>
#include <map>
#include <optional>

namespace zbox::recorder {
inline constexpr char ID[] = "official.recorder";
inline constexpr char StartAction[] = "recorder.start";
inline constexpr char PauseAction[] = "recorder.pause-toggle";
inline constexpr char StopAction[] = "recorder.stop";
inline constexpr std::array<const char*, 3> ShortcutIDs = {
    "official.recorder:recorder.start", "official.recorder:recorder.pause-toggle", "official.recorder:recorder.stop"
};

struct Preferences {
    std::string source, microphone, format, afterSave;
    std::filesystem::path directory;
    bool confirm;
    explicit Preferences(const std::map<std::string, std::string>&);
};
std::optional<std::filesystem::path> ChooseFolder(HWND, const std::filesystem::path&);
std::filesystem::path FindPending(const std::filesystem::path&);

struct Result {
    std::filesystem::path output, pending;
    std::wstring error;
    bool permissionDenied = false;
};
std::future<Result> Recover(const std::filesystem::path& pending, const std::filesystem::path& directory);

struct Metrics {
    double seconds = 0;
    float level = 0;
    bool ready = false;
};
class Session {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    Session(Preferences, const std::filesystem::path& pendingDirectory);
    ~Session();
    void Pause();
    void Resume();
    void Stop();
    Metrics Snapshot();
    std::optional<Result> Poll();
};
}
