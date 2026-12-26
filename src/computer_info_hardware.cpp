#include "computer_info.hpp"
#include "user_models.hpp"
#include <cfgmgr32.h>
#include <dxgi.h>
#include <winioctl.h>
#include <wrl/client.h>
#include <initguid.h>
#include <poclass.h>

namespace zbox::computer_info {
namespace {
using models::Quote;
using Microsoft::WRL::ComPtr;
using std::to_string;

struct Fields {
    std::string json = "{";
    void Add(const char* key, const std::string& value) {
        if (json.size() > 1) json += ',';
        json += Quote(key) + ':' + value;
    }
    void Text(const char* key, const std::string& value) {
        if (!value.empty()) Add(key, Quote(value));
    }
    void Flag(const char* key, bool value) { Add(key, value ? "true" : "false"); }
};

std::string Trim(std::string value) {
    value.erase(0, value.find_first_not_of(" \t"));
    value.erase(value.find_last_not_of(" \t") + 1);
    for (const auto* placeholder : {"To be filled by O.E.M.", "Default string", "System Product Name",
                                    "System Serial Number", "System manufacturer", "System SKU", "None"})
        if (!_stricmp(value.c_str(), placeholder)) return {};
    return value;
}

std::string Registry(const wchar_t* key, const wchar_t* name) {
    wchar_t value[512]{};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS
        ? Trim(Utf8(value)) : "";
}

// SMBIOS type 1 stores a 1-based serial number index into the record's string table.
std::string SerialNumber() {
    const UINT size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size < 8) return {};
    std::string data(size, '\0');
    if (GetSystemFirmwareTable('RSMB', 0, data.data(), size) != size) return {};
    for (size_t i = 8; i + 4 <= size && data[i] != 127;) {
        const auto length = static_cast<unsigned char>(data[i + 1]);
        if (length < 4 || i + length > size) break;
        size_t start = i + length;
        const auto end = data.find("\0\0", start, 2);
        if (end == std::string::npos) break;
        if (data[i] == 1 && length >= 8) {
            const auto index = static_cast<unsigned char>(data[i + 7]);
            for (int n = 1; n <= index && start < end; ++n) {
                const auto next = data.find('\0', start);
                if (n == index) return Trim(Utf8(Wide(data.substr(start, next - start))));
                start = next + 1;
            }
            break;
        }
        i = end + 2;
    }
    return {};
}

void ReadSystem(Fields& h) {
    wchar_t buffer[256]{};
    for (auto format : {ComputerNameNetBIOS, ComputerNameDnsHostname}) {
        DWORD size = ARRAYSIZE(buffer);
        if (GetComputerNameExW(format, buffer, &size))
            h.Text(format == ComputerNameNetBIOS ? "computerName" : "hostName", Utf8(buffer));
    }
    constexpr auto bios = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    const auto serial = SerialNumber();
    const auto model = Registry(bios, L"SystemProductName");
    const auto maker = Registry(bios, L"SystemManufacturer");
    const auto sku = Registry(bios, L"SystemSKU");
    if (!model.empty() && model != serial) {
        const bool prefix = !maker.empty() && _strnicmp(model.c_str(), maker.c_str(), maker.size());
        h.Text("model", prefix ? maker + ' ' + model : model);
    }
    if (sku != model && sku != serial) h.Text("modelIdentifier", sku);
    h.Text("serialNumber", serial);

    constexpr auto nt = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    auto product = Registry(nt, L"ProductName");
    auto build = Registry(nt, L"CurrentBuildNumber");
    // Windows 11 still reports "Windows 10" in ProductName on some installations.
    if (product.starts_with("Windows 10") && std::atoi(build.c_str()) >= 22000) product.replace(8, 2, "11");
    h.Text("osVersion", Trim(product + ' ' + Registry(nt, L"DisplayVersion")));
    if (!build.empty()) {
        auto number = [](const wchar_t* name, DWORD& value) {
            DWORD size = sizeof(value);
            return RegGetValueW(HKEY_LOCAL_MACHINE, nt, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS;
        };
        DWORD major{}, minor{}, revision{};
        if (number(L"CurrentMajorVersionNumber", major) && number(L"CurrentMinorVersionNumber", minor))
            h.Text("kernelVersion", to_string(major) + '.' + to_string(minor) + '.' + build);
        if (number(L"UBR", revision)) build += '.' + to_string(revision);
        h.Text("osBuild", build);
    }
    if (LCIDToLocaleName(GetUserDefaultUILanguage(), buffer, ARRAYSIZE(buffer), 0)) h.Text("language", Utf8(buffer));
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SISO3166CTRYNAME, buffer, ARRAYSIZE(buffer)))
        h.Text("region", Utf8(buffer));
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    const DWORD mode = GetDynamicTimeZoneInformation(&zone);
    if (mode != TIME_ZONE_ID_INVALID) {
        h.Text("timeZone", Utf8(zone.TimeZoneKeyName));
        LONG bias = zone.Bias;
        if (mode == TIME_ZONE_ID_STANDARD) bias += zone.StandardBias;
        if (mode == TIME_ZONE_ID_DAYLIGHT) bias += zone.DaylightBias;
        h.Add("timeZoneOffset", to_string(-60 * bias));
    }
    h.Add("uptimeSeconds", to_string(GetTickCount64() / 1000));
}

void ReadProcessor(Fields& h) {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    if (info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) h.Text("architecture", "x64");
    if (info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) h.Text("architecture", "ARM64");
    h.Text("cpu", Registry(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
    ULONGLONG kb{};
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (GetPhysicallyInstalledSystemMemory(&kb) && kb) h.Add("memoryBytes", to_string(kb * 1024));
    else if (GlobalMemoryStatusEx(&memory)) h.Add("memoryBytes", to_string(memory.ullTotalPhys));
    if (DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)) h.Add("logicalCores", to_string(count));
    DWORD size{};
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
    std::vector<BYTE> data(size);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore,
        reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(data.data()), &size)) return;
    std::map<BYTE, int> classes;
    int cores = 0;
    for (DWORD offset = 0; offset < size;) {
        auto core = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(data.data() + offset);
        ++classes[core->Processor.EfficiencyClass];
        ++cores;
        offset += core->Size;
    }
    if (cores) h.Add("physicalCores", to_string(cores));
    if (classes.size() == 2) {
        h.Add("performanceCores", to_string(classes.rbegin()->second));
        h.Add("efficiencyCores", to_string(classes.begin()->second));
    }
}

void BatteryDetails(Fields& battery) {
    GUID guid = GUID_DEVICE_BATTERY;
    ULONG length{};
    if (CM_Get_Device_Interface_List_SizeW(&length, &guid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS ||
        length <= 1) return;
    std::vector<wchar_t> names(length);
    if (CM_Get_Device_Interface_ListW(&guid, nullptr, names.data(), length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return;
    for (auto path = names.data(); *path; path += wcslen(path) + 1) {
        Handle device(CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        DWORD wait{}, bytes{};
        BATTERY_QUERY_INFORMATION query{};
        BATTERY_INFORMATION info{};
        if (!device || !DeviceIoControl(device.get(), IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait),
            &query.BatteryTag, sizeof(query.BatteryTag), &bytes, nullptr) || !query.BatteryTag) continue;
        query.InformationLevel = BatteryInformation;
        if (!DeviceIoControl(device.get(), IOCTL_BATTERY_QUERY_INFORMATION, &query, sizeof(query),
            &info, sizeof(info), &bytes, nullptr) || !(info.Capabilities & BATTERY_SYSTEM_BATTERY) ||
            (info.Capabilities & BATTERY_IS_SHORT_TERM)) continue;
        if (info.CycleCount) battery.Add("cycles", to_string(info.CycleCount));
        if (info.DesignedCapacity && info.DesignedCapacity != BATTERY_UNKNOWN_CAPACITY &&
            info.FullChargedCapacity && info.FullChargedCapacity != BATTERY_UNKNOWN_CAPACITY)
            battery.Add("healthPercent", to_string((100ull * info.FullChargedCapacity + info.DesignedCapacity / 2) / info.DesignedCapacity));
        break;
    }
}

std::string GPUs() {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return "[]";
    std::string result = "[";
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(index, &adapter))) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        Fields gpu;
        gpu.Text("name", Utf8(desc.Description));
        if (desc.DedicatedVideoMemory) gpu.Add("vramBytes", to_string(desc.DedicatedVideoMemory));
        else if (desc.SharedSystemMemory) gpu.Flag("unified", true);
        if (result.size() > 1) result += ',';
        result += gpu.json + '}';
    }
    return result + ']';
}

std::string Displays(bool& failed) {
    UINT32 count{}, size{};
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &count, &size) != ERROR_SUCCESS) return "[]";
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(count);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(size);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &count, paths.data(), &size, modes.data(), nullptr) != ERROR_SUCCESS)
        return "[]";
    paths.resize(count);
    std::string result;
    bool foundMain = false;
    for (const auto& path : paths) {
        const auto& target = path.targetInfo;
        const auto technology = target.outputTechnology;
        Fields display;
        DISPLAYCONFIG_TARGET_DEVICE_NAME name{};
        name.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(name), target.adapterId, target.id};
        if (DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS) display.Text("name", Utf8(name.monitorFriendlyDeviceName));
        display.Flag("builtIn", technology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
            technology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS || technology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
            technology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED);
        auto hz = target.refreshRate;
        if (hz.Denominator && hz.Numerator)
            display.Add("refreshHz", to_string((hz.Numerator + hz.Denominator / 2) / hz.Denominator));
        const auto source = path.sourceInfo.modeInfoIdx;
        bool main = false;
        if (source < size && modes[source].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
            const auto& mode = modes[source].sourceMode;
            main = !foundMain && mode.position.x == 0 && mode.position.y == 0;
            if (main) foundMain = true;
            display.Add("width", to_string(mode.width));
            display.Add("height", to_string(mode.height));
            display.Flag("native", false);
            display.Flag("mirrored", std::count_if(paths.begin(), paths.end(),
                [source](const auto& p) { return p.sourceInfo.modeInfoIdx == source; }) > 1);
        } else failed = true;
        display.Flag("main", main);
        if (result.empty()) result = display.json + '}';
        else if (main) result = display.json + "}," + result;
        else result += ',' + display.json + '}';
    }
    return '[' + result + ']';
}
}

std::string Hardware(std::stop_token stop) {
    if (stop.stop_requested()) return {};
    Fields h;
    ReadSystem(h);
    ReadProcessor(h);
    SYSTEM_POWER_STATUS power{};
    if (GetSystemPowerStatus(&power) && !(power.BatteryFlag & 128)) {
        Fields battery;
        if (power.BatteryLifePercent <= 100) battery.Add("percent", to_string(power.BatteryLifePercent));
        if (power.ACLineStatus <= 1) battery.Flag("onAC", power.ACLineStatus == 1);
        BatteryDetails(battery);
        h.Add("battery", battery.json + '}');
    }
    if (stop.stop_requested()) return {};
    auto gpus = GPUs();
    bool failed = false;
    auto displays = Displays(failed);
    h.Add("gpus", gpus);
    h.Add("displays", displays);
    h.Flag("graphicsFailed", failed || gpus == "[]" || displays == "[]");
    return h.json + '}';
}
}
