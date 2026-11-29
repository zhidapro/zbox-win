#pragma once
#include "ipc.hpp"
#include <mutex>

namespace zbox {
struct SharedImage {
    Handle mapping;
    uint32_t width = 0, height = 0;
};
class Plugin {
    std::wstring executable_;
    Handle job_, process_;
    Channel channel_;
    uint64_t sequence_ = 0;
    DWORD pid_ = 0;
public:
    explicit Plugin(std::wstring executable) : executable_(std::move(executable)) {}
    ~Plugin();
    void Start();
    Message Call(Message message, DWORD timeout = 300000);
    void SendAck(uint64_t request);
    void Stop();
    void Kill();
    DWORD Pid() const;
    HANDLE Process() const { return process_.get(); }
    SharedImage TakeImage(const Message& message);
    Message PinImage(const SharedImage& image);
};
}
