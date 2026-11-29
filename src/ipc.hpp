#pragma once
#include "common.hpp"

namespace zbox {
enum class Op : uint32_t { Ready = 1, Capture, Image, Copy, Saved, Cancel, Ack, Pin, Clipboard, File, Toggle, CloseAll, Exit, Error, TestCapture, Count };
enum class CaptureMode : uint32_t { Region, Window, Monitor };
// Internal same-build protocol. Only fixed-width fields cross the pipe; never pointers or paths.
struct Message {
    uint32_t magic = 0x5a484450, version = 1, bytes = sizeof(Message);
    Op op = Op::Ready;
    uint64_t request = 0, handle = 0;
    uint32_t width = 0, height = 0, mode = 0, code = 0;
    int32_t x = 0, y = 0;
    wchar_t error[256]{};
};
bool ValidMessage(const Message& message);
Message Failure(uint64_t request, const std::exception& error);
class Channel {
    Handle pipe_;
public:
    Channel() = default;
    explicit Channel(Handle pipe) : pipe_(std::move(pipe)) {}
    HANDLE get() const { return pipe_.get(); }
    explicit operator bool() const { return static_cast<bool>(pipe_); }
    void Send(const Message& message, DWORD timeout = 10000);
    Message Receive(DWORD timeout = 300000);
    void Reset() { pipe_.reset(); }
};
Handle CreateServerPipe(const std::wstring& name);
void AcceptPipe(HANDLE pipe, DWORD expectedPid);
Channel ConnectPipe(const std::wstring& name);
}
