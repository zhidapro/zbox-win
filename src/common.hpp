#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace zbox {
class Handle {
    HANDLE value_ = nullptr;
public:
    Handle() = default;
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(other.release()) {}
    Handle& operator=(Handle&& other) noexcept { if (this != &other) reset(other.release()); return *this; }
    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE release() { return std::exchange(value_, nullptr); }
    void reset(HANDLE value = nullptr) { if (*this) CloseHandle(value_); value_ = value; }
};
inline void Check(BOOL ok, const char* what) { if (!ok) throw std::runtime_error(std::string(what) + " (Win32 " + std::to_string(GetLastError()) + ")"); }
std::wstring Wide(const std::string& text);
std::string Utf8(const std::wstring& text);
std::filesystem::path ExeDirectory();
std::wstring RandomPipeName();
std::wstring Argument(const wchar_t* name);
struct TextStyle { int size, weight; };
namespace type {
inline constexpr TextStyle display{28, FW_SEMIBOLD}, pageTitle{24, FW_SEMIBOLD},
    windowTitle{20, FW_SEMIBOLD}, sectionTitle{17, FW_SEMIBOLD},
    headline{15, FW_MEDIUM}, rowTitle{14, FW_MEDIUM},
    reading{14, FW_NORMAL}, subtitle{14, FW_NORMAL},
    body{13, FW_NORMAL}, detail{13, FW_NORMAL},
    control{13, FW_MEDIUM}, tableHeader{13, FW_MEDIUM},
    caption{12, FW_NORMAL}, badge{12, FW_MEDIUM};
}
HFONT Font(TextStyle style, UINT dpi = 96);
HFONT Font(int size, bool bold = false, UINT dpi = 96);
int Scale(HWND window, int value);
HWND Button(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h, DWORD style = 0);
void Text(HDC dc, const std::wstring& text, RECT rect, TextStyle style, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE, UINT dpi = 0);
void Text(HDC dc, const std::wstring& text, RECT rect, int size = 14, COLORREF color = RGB(32,41,56), bool bold = false, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE);
void Fill(HDC dc, RECT rect, COLORREF color);
void RoundBox(HDC dc, RECT rect, COLORREF fill, COLORREF border, int radius = 10);
int MessageLoop(HWND dialog = nullptr);
struct ComApartment { ComApartment(); ~ComApartment(); };
constexpr COLORREF Blue = RGB(59,123,248), Ink = RGB(32,41,56), Muted = RGB(89,102,121), Canvas = RGB(247,249,252);
}
