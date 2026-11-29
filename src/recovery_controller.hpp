#pragma once
#include "recovery_ui.hpp"

namespace zbox {
class ConfirmedRecovery {
    friend std::optional<ConfirmedRecovery> AskRecovery(InstalledNativeSupervisor&,const std::string&,HWND,const std::wstring&,const ui::ReminderContext&);
    InstalledNativeSupervisor::RecoveryPrompt prompt_;
    explicit ConfirmedRecovery(InstalledNativeSupervisor::RecoveryPrompt prompt):prompt_(std::move(prompt)){}
public:
    const InstalledNativeSupervisor::RecoveryPrompt& Prompt()const{return prompt_;}
};
// UI thread phase: capture session identity before showing any prompt. No stop,
// restart or state write on Keep, Esc, Enter, window close or dialog failure.
std::optional<ConfirmedRecovery> AskRecovery(InstalledNativeSupervisor&,const std::string& id,HWND owner,const std::wstring& name,const ui::ReminderContext& context={});
enum class RecoveryStatus { Disabled, StateNotSaved, Failed };
struct RecoveryResult {RecoveryStatus status;std::string error;};
// Worker phase. UI renders StateNotSaved with RecoveryStateNotSaved after joining
// the result; the same confirmation may retry persistence without a new process.
RecoveryResult CompleteRecovery(InstalledNativeSupervisor&,const ConfirmedRecovery&,DWORD timeout=2000);
}
