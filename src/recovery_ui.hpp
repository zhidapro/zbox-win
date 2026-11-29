#pragma once
#include "plugin_session.hpp"
#include "ui.hpp"

namespace zbox::ui {
struct ReminderCopy {std::wstring title,body,detail,action,safe;};
void DrawReminderButton(HWND,const DRAWITEMSTRUCT&,const ReminderContext&,bool primary);
struct ReminderContent {ReminderCopy chinese,english;};
struct ReminderOption {std::wstring chinese,english;bool checked=false;};
// Shared reminder layout. Empty action means informational, safe-only. Enter,
// Escape and window close always return false, even when action has focus.
bool ConfirmReminder(HWND,const ReminderContent&,const ReminderContext& context={},ReminderOption* option=nullptr);
// Send synchronously on the UI thread with lParam pointing to ReminderContext.
constexpr UINT ReminderContextChanged=WM_APP+83;
constexpr wchar_t RecoveryWindowClass[]=L"zBox.RecoveryReminder";
// UI phase only. Caller keeps the supervisor and ticket, and runs the confirmed
// operation on a worker. Returning false never calls the runtime or installer.
bool ConfirmRecovery(HWND owner,const std::wstring& appName,const ReminderContext& context={});
// Registration failure after observed exit is reported separately from success.
void RecoveryStateNotSaved(HWND owner,const ReminderContext& context={});
}
