#pragma once
#include "host_preferences.hpp"
#include "image.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
namespace zbox::recording {
inline constexpr const char* ID="official.recording";
struct Preferences {
    std::string quality="high",format="mp4",microphone,camera;
    int fps=25,countdown=3;
    double durationMinutes=0;
    bool systemAudio=false,clicks=true,cursor=true,keys=false,closeReminder=false,optimize=true;
    std::filesystem::path videoDirectory,imageDirectory;
    explicit Preferences(const std::map<std::string,std::string>& values={});
};
struct Device {std::string id;std::wstring name;};
std::vector<Device> Microphones();
std::vector<Device> Cameras();
Image KeyOverlay(const std::wstring&,int width,UINT dpi);
RECT KeyBounds(RECT region,UINT dpi);
SIZE OutputSize(int width,int height,const std::string& quality);
std::filesystem::path OutputPath(const Preferences&);
std::wstring Quote(const std::wstring&);
// Called from catch blocks, including WinRT errors (not std::exception).
std::string CurrentFailure();
// Inputs are physical desktop pixels, confined to one display. UI owns stop and
// keeps pumping messages while capture/finalization run on this worker.
class Session {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    using Done=std::function<void(std::filesystem::path,std::string)>;
    enum class Finalization { Saving, ExportingGif, Optimizing };
    using Progress=std::function<void(Finalization)>;
    Session(const Preferences&,HMONITOR,RECT,std::function<void()> ready,Done,std::function<void()> started={},Progress={});
    ~Session();
    void Start();
    void Stop();
    void Key(std::wstring);
    void Click(POINT);
    std::shared_ptr<const Image> CameraFrame();
};
}
