#include "recovery_controller.hpp"

namespace zbox {
std::optional<ConfirmedRecovery> AskRecovery(InstalledNativeSupervisor& supervisor,const std::string& id,HWND owner,const std::wstring& name,const ui::ReminderContext& context){
    auto prompt=supervisor.PrepareRecovery(id);if(!prompt)return std::nullopt;
    if(!ui::ConfirmRecovery(owner,name,context))return std::nullopt;
    return ConfirmedRecovery(std::move(*prompt));
}
RecoveryResult CompleteRecovery(InstalledNativeSupervisor& supervisor,const ConfirmedRecovery& confirmation,DWORD timeout){
    try {supervisor.ConfirmEndAndDisable(confirmation.Prompt(),timeout);return {RecoveryStatus::Disabled,{}};}
    catch(const InstallError& e){return {RecoveryStatus::StateNotSaved,e.code};}
    catch(const ControlChannelError& e){return {RecoveryStatus::Failed,e.code};}
}
}
