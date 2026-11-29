#include <windows.h>
#include <msiquery.h>

#include <array>
#include <cwchar>
#include <string>

namespace {

using DataLocks = std::array<HANDLE, 2>;

void ReleaseLocks(const DataLocks& locks) {
    for (auto lock : locks) {
        if (lock) CloseHandle(lock);
    }
}

std::wstring DataRoot(const wchar_t* localAppData) {
    std::wstring path = localAppData;
    if (path.empty()) return {};
    if (path.back() != L'\\') path += L'\\';
    path += L"zBox";
    return path;
}

bool ProtectDataRoot(const std::wstring& path, HANDLE& lock) {
    if (path.empty()) return false;
    // The legacy Velopack cleanup must open the root for reading before it
    // enumerates any children. Deny that open and deletion until removal ends.
    HANDLE directory = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (directory == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    }

    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(directory, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        CloseHandle(directory);
        return false;
    }
    lock = directory;
    return true;
}

void Log(MSIHANDLE session, INSTALLMESSAGE type, const wchar_t* message) {
    MSIHANDLE record = MsiCreateRecord(1);
    if (!record) return;
    MsiRecordSetStringW(record, 0, L"[1]");
    MsiRecordSetStringW(record, 1, message);
    MsiProcessMessage(session, type, record);
    MsiCloseHandle(record);
}

bool ProtectData(MSIHANDLE session, DataLocks& locks) {
    wchar_t userLocal[32768]{};
    DWORD length = ARRAYSIZE(userLocal);
    if (MsiGetPropertyW(session, L"LocalAppDataFolder", userLocal, &length) != ERROR_SUCCESS) return false;
    const auto userRoot = DataRoot(userLocal);
    if (!ProtectDataRoot(userRoot, locks[0])) return false;

    // MSI may also run cleanup with its own process environment.
    wchar_t processLocal[32768]{};
    length = GetEnvironmentVariableW(L"LOCALAPPDATA", processLocal, ARRAYSIZE(processLocal));
    if (length >= ARRAYSIZE(processLocal)) return false;
    const auto processRoot = DataRoot(processLocal);
    if (length && _wcsicmp(userRoot.c_str(), processRoot.c_str()) != 0 &&
        !ProtectDataRoot(processRoot, locks[1])) return false;

    // MSI extracts a separate copy of this DLL for each action. Pass the raw
    // handles through a private property in the same custom action process.
    wchar_t lease[80]{};
    swprintf_s(lease, L"%lu %llu %llu", GetCurrentProcessId(),
        reinterpret_cast<UINT_PTR>(locks[0]), reinterpret_cast<UINT_PTR>(locks[1]));
    return MsiSetPropertyW(session, L"ZBoxDataGuardLease", lease) == ERROR_SUCCESS;
}

} // namespace

extern "C" __declspec(dllexport) UINT __stdcall ReadZBoxWindowsBuild(MSIHANDLE session) {
    // MSI compatibility shims can change both WindowsBuild and version API results.
    wchar_t build[16]{};
    DWORD bytes = sizeof(build);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
        L"CurrentBuildNumber", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, build, &bytes) != ERROR_SUCCESS) {
        return ERROR_INSTALL_FAILURE;
    }
    return MsiSetPropertyW(session, L"ZBoxWindowsBuild", build);
}

extern "C" __declspec(dllexport) UINT __stdcall ProtectZBoxMsiData(MSIHANDLE session) {
    DataLocks locks{};
    try {
        if (ProtectData(session, locks)) {
            Log(session, INSTALLMESSAGE_INFO, L"zbox data protection is active for removal of the previous MSI.");
            return ERROR_SUCCESS;
        }
    } catch (...) {
        // C++ exceptions must not cross the Windows Installer DLL boundary.
    }
    ReleaseLocks(locks);
    Log(session, INSTALLMESSAGE_ERROR, L"Could not protect the zbox data directory. Close zbox and retry the upgrade.");
    return ERROR_INSTALL_FAILURE;
}

extern "C" __declspec(dllexport) UINT __stdcall ReleaseZBoxMsiData(MSIHANDLE session) {
    wchar_t lease[80]{};
    DWORD length = ARRAYSIZE(lease);
    DWORD process{};
    unsigned long long userLock{}, environmentLock{};
    if (MsiGetPropertyW(session, L"ZBoxDataGuardLease", lease, &length) == ERROR_SUCCESS &&
        swscanf_s(lease, L"%lu %llu %llu", &process, &userLock, &environmentLock) == 3 &&
        process == GetCurrentProcessId()) {
        ReleaseLocks({reinterpret_cast<HANDLE>(userLock), reinterpret_cast<HANDLE>(environmentLock)});
        MsiSetPropertyW(session, L"ZBoxDataGuardLease", nullptr);
        Log(session, INSTALLMESSAGE_INFO, L"zbox data protection ended after removal of the previous MSI.");
    }
    return ERROR_SUCCESS;
}
