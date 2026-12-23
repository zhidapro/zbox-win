#pragma once
#include "../src/common.hpp"
#include <winioctl.h>

namespace zbox::test {
// Keep setup failures distinct from assertions about how the product handles
// a real link. An unsupported or denied operation must still fail the test.
[[noreturn]] inline void LinkFixtureError(const char* operation, DWORD error) {
    throw std::runtime_error(std::string("fixture setup: ") + operation +
                             " (Win32 " + std::to_string(error) + ")");
}

inline void CreateFileHardLink(const std::filesystem::path& path, const std::filesystem::path& target) {
    if (!CreateHardLinkW(path.c_str(), target.c_str(), nullptr))
        LinkFixtureError("CreateHardLinkW", GetLastError());
}

inline void CreateDirectoryJunction(const std::filesystem::path& path, const std::filesystem::path& target) {
    struct MountPoint {
        DWORD tag;
        WORD length, reserved, subOffset, subLength, printOffset, printLength;
        wchar_t text[2048];
    } data{};
    const auto print = target.wstring();
    const auto substitute = L"\\??\\" + print;
    if (substitute.size() + print.size() + 2 >= std::size(data.text))
        throw std::runtime_error("fixture setup: junction target too long");
    data.tag = IO_REPARSE_TAG_MOUNT_POINT;
    data.subLength = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
    data.printOffset = data.subLength + sizeof(wchar_t);
    data.printLength = static_cast<WORD>(print.size() * sizeof(wchar_t));
    data.length = static_cast<WORD>(8 + data.printOffset + data.printLength + sizeof(wchar_t));
    std::copy(substitute.begin(), substitute.end(), data.text);
    std::copy(print.begin(), print.end(), data.text + substitute.size() + 1);

    if (!CreateDirectoryW(path.c_str(), nullptr))
        LinkFixtureError("CreateDirectoryW for junction", GetLastError());
    Handle directory(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!directory) LinkFixtureError("CreateFileW for junction", GetLastError());
    DWORD returned{};
    if (!DeviceIoControl(directory.get(), FSCTL_SET_REPARSE_POINT, &data, data.length + 8,
                         nullptr, 0, &returned, nullptr))
        LinkFixtureError("FSCTL_SET_REPARSE_POINT", GetLastError());
}
}
