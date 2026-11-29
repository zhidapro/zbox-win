#include <windows.h>
#include <tlhelp32.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

struct Record { unsigned long long tick{}, operation{}; std::string event; unsigned command{}, busy{}; int enabled{}, notification{}, hasControl{}; };
std::vector<Record> ReadTrace(const std::filesystem::path& path) {
    std::ifstream input(path); std::vector<Record> out; std::string line;
    while (std::getline(input, line)) {
        if (line == "truncated") throw std::runtime_error("trace truncated");
        for (auto& ch : line) if (ch == ',') ch = ' ';
        std::istringstream stream(line); Record record;
        if (!(stream >> record.tick >> record.operation >> record.event >> record.command >> record.busy >> record.enabled >> record.notification >> record.hasControl))
            throw std::runtime_error("invalid trace");
        out.push_back(record);
    }
    if (!input.eof()) throw std::runtime_error("cannot read trace");
    return out;
}
struct Windows { DWORD host{}; std::vector<DWORD> children; HWND hostWindow{}, screenshot{}, homeButton{}; };
BOOL CALLBACK FindHomeButton(HWND window, LPARAM value) {
    auto& found = *reinterpret_cast<Windows*>(value);
    if (GetDlgCtrlID(window) == 10) { found.homeButton = window; return FALSE; }
    return TRUE;
}
BOOL CALLBACK FindWindows(HWND window, LPARAM value) {
    auto& found = *reinterpret_cast<Windows*>(value); DWORD owner{}; GetWindowThreadProcessId(window, &owner);
    wchar_t name[128]{}; GetClassNameW(window, name, 128);
    const std::wstring_view kind(name);
    if (owner == found.host && (kind.starts_with(L"ZboxHostValidation") || kind == L"ZboxHostPreview")) found.hostWindow = window;
    for (auto child : found.children) if (owner == child && std::wstring(name) == L"ZboxScreenshot" && IsWindowVisible(window)) found.screenshot = window;
    return TRUE;
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) { std::cerr << "usage: r01_busy_message <validation-pid> <busy-trace.csv>\n"; return 2; }
    try {
        wchar_t* end{}; unsigned long id = wcstoul(argv[1], &end, 10);
        if (!id || *end) throw std::runtime_error("invalid pid");
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id);
        if (!process) throw std::runtime_error("cannot open host process");
        wchar_t executable[32768]{}; DWORD length = 32768;
        bool correct = QueryFullProcessImageNameW(process, 0, executable, &length) &&
            _wcsicmp(std::filesystem::path(executable).filename().c_str(), L"zbox-host-validation.exe") == 0 &&
            WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
        CloseHandle(process);
        if (!correct) throw std::runtime_error("target is not a running validation host");
        auto before = ReadTrace(argv[2]);
        if (before.empty() || !before.back().busy) throw std::runtime_error("host is not recorded busy");
        auto operation = before.back().operation;
        Windows found; found.host = id;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) throw std::runtime_error("process snapshot failed");
        PROCESSENTRY32W entry{sizeof(entry)};
        if (Process32FirstW(snapshot, &entry)) do { if (entry.th32ParentProcessID == id) found.children.push_back(entry.th32ProcessID); } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot); EnumWindows(FindWindows, reinterpret_cast<LPARAM>(&found));
        if (!found.hostWindow || !found.screenshot) throw std::runtime_error("validation host or active screenshot overlay missing");
        EnumChildWindows(found.hostWindow, FindHomeButton, reinterpret_cast<LPARAM>(&found));
        if (!found.homeButton) throw std::runtime_error("home button missing");
        for (auto notification : {BN_SETFOCUS, BN_KILLFOCUS, BN_CLICKED})
            if (!PostMessageW(found.hostWindow, WM_COMMAND, MAKEWPARAM(10, notification), reinterpret_cast<LPARAM>(found.homeButton)))
                throw std::runtime_error("post failed");
        auto deadline = GetTickCount64() + 5000;
        while (GetTickCount64() < deadline) {
            auto after = ReadTrace(argv[2]);
            bool setFocus = false, killFocus = false, rejectedClick = false;
            for (size_t i = before.size(); i < after.size(); ++i) {
                const auto& item = after[i];
                if (item.operation != operation || item.command != 10 || !item.busy) continue;
                if (item.event == "rejected" && item.notification != BN_CLICKED) throw std::runtime_error("non-click notification rejected");
                if (item.event == "ignored" && item.notification == BN_SETFOCUS && item.hasControl == 1) setFocus = true;
                if (item.event == "ignored" && item.notification == BN_KILLFOCUS && item.hasControl == 1) killFocus = true;
                if (item.event == "rejected" && item.notification == BN_CLICKED && item.hasControl == 1) rejectedClick = true;
            }
            if (setFocus && killFocus && rejectedClick) { std::cout << "PASS focus notifications ignored and click rejected while busy; dismiss notice in validation UI\n"; return 0; }
            Sleep(20); // Bounded polling of the recorded event, not an assumed completion delay.
        }
        throw std::runtime_error("expected rejection not recorded within deadline");
    } catch (const std::exception& error) { std::cerr << "FAIL " << error.what() << '\n'; return 1; }
}
