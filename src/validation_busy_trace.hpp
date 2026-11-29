#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <filesystem>

// Included only by the validation executable and its dedicated test.
class ValidationBusyTrace {
    HANDLE file_ = INVALID_HANDLE_VALUE;
    unsigned count_ = 0;
public:
    ~ValidationBusyTrace() { if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_); }
    bool Open(const std::filesystem::path& root) noexcept {
        try {
        auto path = root / L"busy-trace.csv";
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        return file_ != INVALID_HANDLE_VALUE;
        } catch (...) { return false; }
    }
    void Record(const char* event, std::uint64_t operation, unsigned command, bool busy, int enabled = -1, int notification = -1, int hasControl = -1) noexcept {
        if (file_ == INVALID_HANDLE_VALUE || count_ > 4096) return;
        char line[160]{};
        int length = count_ == 4096 ? sprintf_s(line, "truncated\r\n") :
            sprintf_s(line, "%llu,%llu,%s,%u,%u,%d,%d,%d\r\n", static_cast<unsigned long long>(GetTickCount64()),
                static_cast<unsigned long long>(operation), event, command, busy ? 1u : 0u, enabled, notification, hasControl);
        ++count_;
        DWORD written{};
        if (length <= 0 || !WriteFile(file_, line, static_cast<DWORD>(length), &written, nullptr) || written != static_cast<DWORD>(length)) {
            CloseHandle(file_); file_ = INVALID_HANDLE_VALUE;
        }
    }
};
