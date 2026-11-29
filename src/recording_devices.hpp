#pragma once
#include "recording_core.hpp"
#include <audioclient.h>
#include <winrt/base.h>
namespace zbox::recording {
// Shared 48 kHz stereo float WASAPI capture endpoint.
struct AudioInput {
    winrt::com_ptr<IAudioClient> client;
    winrt::com_ptr<IAudioCaptureClient> capture;
};
AudioInput OpenAudioInput(bool loopback, const std::string& microphoneID = {});
uint64_t Clock100ns();
class Camera {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    explicit Camera(const std::string& id);~Camera();
    void Start();std::shared_ptr<const Image> Frame();
};
class Audio {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    Audio(const Preferences&,const std::filesystem::path& rawFile);
    ~Audio();void Start();void CheckHealth();void Finish();
};
}
