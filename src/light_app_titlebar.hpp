#pragma once
#include "ui.hpp"
#include <array>
#include <functional>
#include <optional>

namespace zbox::ui {
class LightAppTitleBar {
public:
    static constexpr int Height = 44;

    void Attach(HWND window, std::function<void()> openSettings, int extraWidth = 0);
    bool Attached() const { return window_ != nullptr; }
    int ControlsWidth() const;
    void SetAppearance(const ReminderContext& context);
    void Paint(HDC dc) const;
    std::optional<LRESULT> Message(UINT message, WPARAM wp, LPARAM lp);

private:
    enum Control { Settings, Minimize, Maximize, Close };
    static constexpr int FirstID = 0xE100;
    static constexpr int SettingsWidth = 44;
    static constexpr int CaptionWidth = 46;

    static LRESULT CALLBACK CaptionButtonProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void Layout();
    void Draw(const DRAWITEMSTRUCT& item) const;

    HWND window_{};
    HWND hoveredButton_{};
    std::array<HWND, 4> buttons_{};
    ReminderContext context_;
    std::function<void()> openSettings_;
    int extraWidth_ = 0;
};
}
