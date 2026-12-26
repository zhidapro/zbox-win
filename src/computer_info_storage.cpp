#include "computer_info.hpp"
#include "user_models.hpp"
#include <winioctl.h>

namespace zbox::computer_info {
namespace {
using models::Quote;

// Optional device properties may be unavailable to an unprivileged caller.
bool DeviceDetails(const std::wstring& drive, std::string& fields) {
    Handle handle(CreateFileW((L"\\\\.\\" + drive).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, 0, nullptr));
    if (!handle) return true;
    STORAGE_PROPERTY_QUERY query{};
    DWORD received{};
    STORAGE_DEVICE_DESCRIPTOR device{};
    query.PropertyId = StorageDeviceProperty;
    if (DeviceIoControl(handle.get(), IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                        &device, sizeof(device), &received, nullptr) && received >= sizeof(device)) {
        switch (device.BusType) {
        case BusTypeFileBackedVirtual: return false;
        case BusTypeUsb: fields += R"(,"connection":"USB","isInternal":false)"; break;
        case BusTypeSd: fields += R"(,"connection":"SD","isInternal":false)"; break;
        case BusTypeNvme: fields += R"(,"connection":"NVMe","isInternal":true)"; break;
        case BusTypeSata: fields += R"(,"connection":"SATA","isInternal":true)"; break;
        case BusTypeAta: fields += R"(,"connection":"ATA","isInternal":true)"; break;
        case BusTypeMmc: fields += R"(,"connection":"MMC")"; break;
        case BusTypeSas: fields += R"(,"connection":"SAS")"; break;
        case BusTypeScsi: fields += R"(,"connection":"SCSI")"; break;
        case BusTypeRAID: fields += R"(,"connection":"RAID")"; break;
        }
    }
    DEVICE_SEEK_PENALTY_DESCRIPTOR seek{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    if (DeviceIoControl(handle.get(), IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                        &seek, sizeof(seek), &received, nullptr) && received >= sizeof(seek)) {
        fields += seek.IncursSeekPenalty ? ",\"isSSD\":false" : ",\"isSSD\":true";
    }
    return true;
}

std::string Volume(const std::wstring& drive, bool startup) {
    // Reject redirected drives and SUBST aliases before touching any mount path.
    wchar_t target[MAX_PATH]{};
    if (!QueryDosDeviceW(drive.c_str(), target, MAX_PATH)
        || !std::wstring_view(target).starts_with(L"\\Device\\HarddiskVolume")) return {};
    const std::wstring root = drive + L"\\";
    const auto type = GetDriveTypeW(root.c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) return {};
    wchar_t label[MAX_PATH + 1]{}, fs[MAX_PATH + 1]{};
    if (!GetVolumeInformationW(root.c_str(), label, ARRAYSIZE(label), nullptr, nullptr, nullptr, fs, ARRAYSIZE(fs))) return {};
    auto fields = "{\"name\":" + Quote(Utf8(*label ? label : drive.c_str()))
        + ",\"mountPath\":" + Quote(Utf8(root)) + ",\"identifier\":" + Quote(Utf8(wcsrchr(target, L'\\') + 1))
        + ",\"fileSystem\":" + Quote(Utf8(fs)) + ",\"isStartup\":" + (startup ? "true" : "false")
        + ",\"isRemovable\":" + (type == DRIVE_REMOVABLE ? "true" : "false");
    if (!DeviceDetails(drive, fields)) return {};
    ULARGE_INTEGER free{}, total{};
    if (GetDiskFreeSpaceExW(root.c_str(), &free, &total, nullptr) && total.QuadPart) {
        fields += ",\"totalBytes\":" + std::to_string(total.QuadPart);
        if (free.QuadPart <= total.QuadPart) fields += ",\"availableBytes\":" + std::to_string(free.QuadPart);
    }
    return fields + "}";
}
}

std::string Storage(std::stop_token stop) {
    if (stop.stop_requested()) return {};
    auto drives = GetLogicalDrives();
    if (!drives) return {};
    wchar_t windows[MAX_PATH]{};
    GetSystemWindowsDirectoryW(windows, MAX_PATH);
    // An empty card reader should not show a system prompt.
    struct QuietDrives {
        DWORD mode = GetThreadErrorMode();
        QuietDrives() { SetThreadErrorMode(mode | SEM_FAILCRITICALERRORS, nullptr); }
        ~QuietDrives() { SetThreadErrorMode(mode, nullptr); }
    } quiet;
    std::string volumes;
    for (wchar_t letter = L'A'; drives; ++letter, drives >>= 1) {
        if (stop.stop_requested()) return {};
        if (!(drives & 1)) continue;
        auto volume = Volume({letter, L':'}, letter == towupper(*windows));
        if (volume.empty()) continue;
        if (!volumes.empty()) volumes += ',';
        volumes += volume;
    }
    return "{\"volumes\":[" + volumes + "]}";
}
}
