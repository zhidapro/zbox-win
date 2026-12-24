#include "common.hpp"
#include <shellapi.h>
#include <bcrypt.h>
#include <objbase.h>
#include <sstream>

namespace zbox {
std::wstring Wide(const std::string& text) {
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(size, 0);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}
std::string Utf8(const std::wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, 0);
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}
std::filesystem::path ExeDirectory() {
    wchar_t path[32768]{};
    Check(GetModuleFileNameW(nullptr, path, ARRAYSIZE(path)), "GetModuleFileName");
    return std::filesystem::path(path).parent_path();
}
std::wstring RandomPipeName() {
    uint64_t bytes[2]{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(bytes), sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw std::runtime_error("Random pipe ID failed");
    std::wostringstream stream;
    stream << L"\\\\.\\pipe\\ZhidaPrototype-" << std::hex << bytes[0] << bytes[1];
    return stream.str();
}
std::wstring Argument(const wchar_t* name) {
    int count{};
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    std::wstring result;
    for (int i = 1; args && i + 1 < count; ++i) if (std::wstring(args[i]) == name) result = args[i + 1];
    if (args) LocalFree(args);
    return result;
}
HFONT Font(TextStyle style, UINT dpi) { return CreateFontW(-MulDiv(style.size, dpi, 96), 0, 0, 0, style.weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI"); }
HFONT Font(int size, bool bold, UINT dpi) { return Font({size, bold ? FW_SEMIBOLD : FW_NORMAL}, dpi); }
int Scale(HWND window, int value) { return MulDiv(value, GetDpiForWindow(window), 96); }
HWND Button(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h, DWORD style) {
    return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
        Scale(parent,x), Scale(parent,y), Scale(parent,w), Scale(parent,h), parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
}
void Text(HDC dc, const std::wstring& text, RECT rect, int size, COLORREF color, bool bold, UINT flags) {
    Text(dc, text, rect, {size, bold ? FW_SEMIBOLD : FW_NORMAL}, color, flags);
}
void Text(HDC dc, const std::wstring& text, RECT rect, TextStyle style, COLORREF color, UINT flags, UINT dpi) {
    if (!dpi) {
        auto window = WindowFromDC(dc);
        dpi = window ? GetDpiForWindow(window) : GetDpiForSystem();
    }
    auto font = Font(style, dpi);
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags);
    SelectObject(dc, old); DeleteObject(font);
}
void Fill(HDC dc, RECT rect, COLORREF color) { auto brush = CreateSolidBrush(color); FillRect(dc, &rect, brush); DeleteObject(brush); }
void RoundBox(HDC dc, RECT rect, COLORREF fill, COLORREF border, int radius) {
    auto brush = CreateSolidBrush(fill); auto pen = CreatePen(PS_SOLID, 1, border);
    auto oldB = SelectObject(dc, brush); auto oldP = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
    SelectObject(dc, oldB); SelectObject(dc, oldP); DeleteObject(brush); DeleteObject(pen);
}
int MessageLoop(HWND dialog) {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (dialog && IsDialogMessageW(dialog, &msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
ComApartment::ComApartment() { auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); if (FAILED(hr)) throw std::runtime_error("COM initialization failed"); }
ComApartment::~ComApartment() { CoUninitialize(); }
}
