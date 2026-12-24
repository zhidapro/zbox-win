#include "light_app_titlebar.hpp"
#include <commctrl.h>
#include <windowsx.h>
#pragma comment(lib, "comctl32.lib")

namespace zbox::ui {
LRESULT CALLBACK LightAppTitleBar::CaptionButtonProc(HWND button, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR state) {
    auto& bar = *reinterpret_cast<LightAppTitleBar*>(state);
    if (message == WM_MOUSEMOVE && bar.hoveredButton_ != button) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, button, 0};
        if (TrackMouseEvent(&track)) {
            if (bar.hoveredButton_) InvalidateRect(bar.hoveredButton_, nullptr, FALSE);
            bar.hoveredButton_ = button;
            InvalidateRect(button, nullptr, FALSE);
        }
    }
    if ((message == WM_MOUSELEAVE || message == WM_NCDESTROY) && bar.hoveredButton_ == button) {
        bar.hoveredButton_ = nullptr;
        InvalidateRect(button, nullptr, FALSE);
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(button, CaptionButtonProc, id);
    return DefSubclassProc(button, message, wp, lp);
}

void LightAppTitleBar::Attach(HWND window, std::function<void()> openSettings, int extraWidth) {
    window_ = window;
    openSettings_ = std::move(openSettings);
    extraWidth_ = extraWidth;
    const auto style = GetWindowLongPtrW(window_, GWL_STYLE);
    const bool available[] = {bool(openSettings_), bool(style & WS_MINIMIZEBOX), bool(style & WS_MAXIMIZEBOX), true};
    for (int index = 0; index < static_cast<int>(buttons_.size()); ++index) {
        buttons_[index] = available[index] ? Button(window_, FirstID + index, L"", 0, 0, 0, 0, BS_OWNERDRAW) : nullptr;
        Check(!available[index] || buttons_[index], "Light app title bar button");
        if (buttons_[index]) {
            SetWindowSubclass(buttons_[index], CaptionButtonProc, 1, reinterpret_cast<DWORD_PTR>(this));
        }
    }
    SetAppearance(context_);
    SetWindowPos(window_, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    Layout();
}

int LightAppTitleBar::ControlsWidth() const {
    const auto captionCount = std::count_if(buttons_.begin() + Minimize, buttons_.end(), [](HWND button) { return button != nullptr; });
    return static_cast<int>(captionCount) * CaptionWidth + (buttons_[Settings] ? SettingsWidth : 0);
}

void LightAppTitleBar::SetAppearance(const ReminderContext& context) {
    context_ = context;
    if (!window_) return;
    const wchar_t* zh[] = {L"打开当前轻应用设置", L"最小化", L"最大化 / 还原", L"关闭"};
    const wchar_t* en[] = {L"Open this app’s settings", L"Minimize", L"Maximize / restore", L"Close"};
    for (int index = 0; index < static_cast<int>(buttons_.size()); ++index) {
        if (!buttons_[index]) continue;
        SetWindowTextW(buttons_[index], context_.english ? en[index] : zh[index]);
        InvalidateRect(buttons_[index], nullptr, FALSE);
    }
    RECT bar{};
    GetClientRect(window_, &bar);
    bar.bottom = Scale(window_, Height);
    InvalidateRect(window_, &bar, FALSE);
}

void LightAppTitleBar::Layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const int barHeight = Scale(window_, Height);
    int right = client.right, used = 0;
    for (int index = Close; index >= Settings; --index) {
        if (!buttons_[index]) continue;
        const bool settings = index == Settings;
        used += settings ? SettingsWidth : CaptionWidth;
        const int left = std::max<LONG>(0, client.right - Scale(window_, used));
        const int height = Scale(window_, settings ? 34 : 32);
        MoveWindow(buttons_[index], left, (barHeight - height) / 2, right - left, height, TRUE);
        right = left;
    }
}

void LightAppTitleBar::Paint(HDC dc) const {
    if (!window_) return;
    RECT bar{};
    GetClientRect(window_, &bar);
    bar.bottom = Scale(window_, Height);
    const auto colors = Colors(context_);
    Fill(dc, bar, colors.surface);
    Fill(dc, {0, bar.bottom - 1, bar.right, bar.bottom}, colors.line);
    auto icon = reinterpret_cast<HICON>(SendMessageW(window_, WM_GETICON, ICON_SMALL, 0));
    if (icon) DrawIconEx(dc, Scale(window_, 14), Scale(window_, 12), icon, Scale(window_, 20), Scale(window_, 20), 0, nullptr, DI_NORMAL);
    wchar_t title[256]{};
    GetWindowTextW(window_, title, ARRAYSIZE(title));
    auto font = Font(type::badge, GetDpiForWindow(window_));
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, colors.ink);
    RECT text{Scale(window_, icon ? 43 : 14), 0, bar.right - Scale(window_, ControlsWidth() + extraWidth_ + 12), bar.bottom};
    DrawTextW(dc, title, -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(font);
}

void LightAppTitleBar::Draw(const DRAWITEMSTRUCT& item) const {
    const auto colors = Colors(context_);
    const auto control = item.CtlID - FirstID;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool hovered = item.hwndItem == hoveredButton_;
    const auto normalInk = IsDark(context_) ? White : RGB(0, 0, 0);
    const bool keyboardFocus = (item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT);
    auto background = colors.surface;
    if (pressed && control == Settings) {
        background = colors.soft;
    } else if (pressed || hovered) {
        const int opacity = pressed ? 12 : 8;
        const auto blend = [opacity](int base, int over) { return (base * (100 - opacity) + over * opacity) / 100; };
        background = RGB(blend(GetRValue(background), GetRValue(normalInk)),
                         blend(GetGValue(background), GetGValue(normalInk)),
                         blend(GetBValue(background), GetBValue(normalInk)));
    }
    auto bounds = item.rcItem;
    Fill(item.hDC, bounds, background);
    if (control == Settings) {
        InflateRect(&bounds, -Scale(window_, 14), -Scale(window_, 9));
        Icon(item.hDC, L"settings", bounds, false, false, keyboardFocus ? colors.accent : colors.ink);
    } else {
        const auto ink = keyboardFocus ? colors.accent : GetActiveWindow() == window_ ? normalInk : colors.secondary;
        const wchar_t glyph = control == Minimize ? L'\uE921' :
                              control == Maximize ? (IsZoomed(window_) ? L'\uE923' : L'\uE922') : L'\uE8BB';
        auto font = CreateFontW(-Scale(window_, 10), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe Fluent Icons");
        auto old = SelectObject(item.hDC, font);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, ink);
        DrawTextW(item.hDC, &glyph, 1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item.hDC, old);
        DeleteObject(font);
    }
}

std::optional<LRESULT> LightAppTitleBar::Message(UINT message, WPARAM wp, LPARAM lp) {
    if (!window_) return {};
    if (message == WM_NCDESTROY) {
        window_ = nullptr;
        hoveredButton_ = nullptr;
        buttons_.fill(nullptr);
        return {};
    }
    if (message == WM_NCCALCSIZE) {
        auto& rect = wp ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0] : *reinterpret_cast<RECT*>(lp);
        const auto top = rect.top;
        DefWindowProcW(window_, message, wp, lp);
        const auto dpi = GetDpiForWindow(window_);
        rect.top = top + (IsZoomed(window_) ? GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) : 0);
        return 0;
    }
    if (message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(window_, &point);
        const auto hit = DefWindowProcW(window_, message, wp, lp);
        if (hit != HTCLIENT) return hit;
        const int edge = Scale(window_, 6);
        if (!IsZoomed(window_) && (GetWindowLongPtrW(window_, GWL_STYLE) & WS_THICKFRAME) && point.y < edge) {
            RECT rect{};
            GetClientRect(window_, &rect);
            if (point.x < edge) return HTTOPLEFT;
            if (point.x >= rect.right - edge) return HTTOPRIGHT;
            return HTTOP;
        }
        if (point.y >= 0 && point.y < Scale(window_, Height) &&
            ChildWindowFromPointEx(window_, point, CWP_SKIPINVISIBLE) == window_) return HTCAPTION;
        return HTCLIENT;
    }
    if (message == WM_SIZE) Layout();
    if (message == WM_NCACTIVATE) {
        for (int index = Minimize; index <= Close; ++index) {
            if (buttons_[index]) InvalidateRect(buttons_[index], nullptr, FALSE);
        }
    }
    if (message == WM_DRAWITEM) {
        auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (item.CtlID >= FirstID && item.CtlID < FirstID + buttons_.size() && buttons_[item.CtlID - FirstID] == item.hwndItem) {
            Draw(item);
            return TRUE;
        }
    }
    if (message == WM_COMMAND && HIWORD(wp) == BN_CLICKED) {
        const int index = LOWORD(wp) - FirstID;
        if (index >= 0 && index < static_cast<int>(buttons_.size()) && buttons_[index] && buttons_[index] == reinterpret_cast<HWND>(lp)) {
            if (index == Settings) openSettings_();
            else if (index == Minimize) ShowWindow(window_, SW_MINIMIZE);
            else if (index == Maximize) ShowWindow(window_, IsZoomed(window_) ? SW_RESTORE : SW_MAXIMIZE);
            else PostMessageW(window_, WM_CLOSE, 0, 0);
            return 0;
        }
    }
    return {};
}
}
