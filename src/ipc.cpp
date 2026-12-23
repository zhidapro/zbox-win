#include "ipc.hpp"
#include <sddl.h>

namespace zbox {
static void Transfer(HANDLE pipe, void* data, DWORD size, bool write, DWORD timeout) {
    auto cursor = static_cast<BYTE*>(data);
    auto deadline = GetTickCount64() + timeout;
    while (size) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        OVERLAPPED operation{}; operation.hEvent = event.get();
        DWORD count{};
        auto ok = write ? WriteFile(pipe, cursor, size, &count, &operation) : ReadFile(pipe, cursor, size, &count, &operation);
        if (!ok) {
            Check(GetLastError() == ERROR_IO_PENDING, "Pipe transfer");
            DWORD remaining = static_cast<DWORD>(deadline > GetTickCount64() ? deadline - GetTickCount64() : 0);
            if (WaitForSingleObject(event.get(), remaining) != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &operation); GetOverlappedResult(pipe, &operation, &count, TRUE);
                throw std::runtime_error("Plugin response timed out");
            }
            Check(GetOverlappedResult(pipe, &operation, &count, FALSE), "Pipe completion");
        }
        if (!count) throw std::runtime_error("Plugin disconnected");
        size -= count; cursor += count;
    }
}
bool ValidMessage(const Message& m) {
    return m.magic == 0x5a484450 && m.version == 1 && m.bytes == sizeof(Message)
        && m.op >= Op::Ready && m.op < Op::Count && m.error[255] == 0;
}
Message Failure(uint64_t request, const std::exception& error) {
    Message m; m.op = Op::Error; m.request = request;
    wcsncpy_s(m.error, Wide(error.what()).c_str(), _TRUNCATE); return m;
}
void Channel::Send(const Message& m, DWORD timeout) {
    if (!ValidMessage(m)) throw std::runtime_error("Invalid outgoing IPC header");
    Transfer(pipe_.get(), const_cast<Message*>(&m), sizeof(m), true, timeout);
}
Message Channel::Receive(DWORD timeout) {
    Message m; Transfer(pipe_.get(), &m, sizeof(m), false, timeout);
    if (!ValidMessage(m)) throw std::runtime_error("Invalid IPC version, length or operation");
    return m;
}
Handle CreateServerPipe(const std::wstring& name) {
    Handle token; HANDLE raw{};
    Check(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw), "OpenProcessToken"); token.reset(raw);
    DWORD size{}; GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> info(size);
    Check(GetTokenInformation(token.get(), TokenUser, info.data(), size, &size), "TokenUser");
    LPWSTR sid{};
    Check(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid, &sid), "User SID");
    auto sddl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")"; LocalFree(sid);
    // Restricted tokens must also pass the access check for this exact app
    // container. Desktop processes retain the user-only ACL.
    DWORD restricted{}, returned{};
    Check(GetTokenInformation(token.get(), TokenIsAppContainer, &restricted, sizeof(restricted), &returned), "TokenIsAppContainer");
    if (restricted) {
        DWORD bytes{};
        GetTokenInformation(token.get(), TokenAppContainerSid, nullptr, 0, &bytes);
        std::vector<BYTE> details(bytes);
        Check(GetTokenInformation(token.get(), TokenAppContainerSid, details.data(), bytes, &bytes), "TokenAppContainerSid");
        auto container = reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(details.data())->TokenAppContainer;
        LPWSTR text{};
        Check(container && ConvertSidToStringSidW(container, &text), "AppContainer SID");
        sddl += L"(A;;GRGW;;;" + std::wstring(text) + L")";
        LocalFree(text);
    }
    PSECURITY_DESCRIPTOR descriptor{};
    Check(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr), "Pipe ACL");
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    Handle pipe(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, &security));
    LocalFree(descriptor); Check(static_cast<bool>(pipe), "CreateNamedPipe"); return pipe;
}
void AcceptPipe(HANDLE pipe, DWORD expectedPid) {
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    OVERLAPPED operation{}; operation.hEvent = event.get();
    if (!ConnectNamedPipe(pipe, &operation)) {
        auto error = GetLastError();
        if (error == ERROR_IO_PENDING) {
            DWORD count{};
            if (WaitForSingleObject(event.get(), 10000) != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &operation); GetOverlappedResult(pipe, &operation, &count, TRUE);
                throw std::runtime_error("Plugin connection timed out");
            }
            Check(GetOverlappedResult(pipe, &operation, &count, FALSE), "Pipe connect");
        } else if (error != ERROR_PIPE_CONNECTED) throw std::runtime_error("Plugin connection failed");
    }
    ULONG pid{}; Check(GetNamedPipeClientProcessId(pipe, &pid), "Pipe identity");
    if (pid != expectedPid) throw std::runtime_error("Plugin PID does not match launched process");
}
Channel ConnectPipe(const std::wstring& name) {
    if (name.rfind(L"\\\\.\\pipe\\ZhidaPrototype-", 0) != 0) throw std::runtime_error("Use the host to start this plugin");
    Handle pipe(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
    Check(static_cast<bool>(pipe), "Connect host pipe"); return Channel(std::move(pipe));
}
}
