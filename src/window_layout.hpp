#pragma once
#include "common.hpp"
#include <array>
#include <map>
#include <optional>
namespace zbox::layout {
struct Action {const char* id;const wchar_t* zh;const wchar_t* en;};
inline constexpr std::array<Action,13> Actions={{{"center",L"居中",L"Center"},{"maximize",L"最大化",L"Maximize"},{"top",L"上半屏",L"Top half"},{"bottom",L"下半屏",L"Bottom half"},{"left",L"左半屏",L"Left half"},{"right",L"右半屏",L"Right half"},{"topLeft",L"左上四分屏",L"Top left"},{"topRight",L"右上四分屏",L"Top right"},{"bottomLeft",L"左下四分屏",L"Bottom left"},{"bottomRight",L"右下四分屏",L"Bottom right"},{"restore",L"恢复",L"Restore"},{"previous",L"上一显示器",L"Previous display"},{"next",L"下一显示器",L"Next display"}}};
struct Monitor {RECT bounds,work;std::wstring device;};
struct Target {HWND window{};DWORD pid{};ULONGLONG created{};bool operator==(const Target&)const=default;};
struct Error : std::runtime_error {using std::runtime_error::runtime_error;};
RECT Geometry(std::string_view action,RECT current,RECT work);
RECT Transfer(RECT current,RECT from,RECT to);
bool Near(RECT a,RECT b);
std::vector<Monitor> Monitors();
Target Identify(HWND window,DWORD excludedPID=0);
bool Valid(Target target,DWORD excludedPID=0);
RECT Frame(HWND window);
std::wstring Explain(std::string_view code,bool english);
class Arranger {
    struct Record {Target target;WINDOWPLACEMENT placement;RECT original,last;bool zoomed;std::wstring device,layout;};
    std::map<HWND,Record> records_;
    DWORD excluded_;
public:
    explicit Arranger(DWORD excluded):excluded_(excluded){}
    bool CanRestore(Target target);
    void Forget(HWND window){records_.erase(window);}
    bool Apply(Target target,std::string_view action);
};
}
