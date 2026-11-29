#pragma once
#include "initialization_plan.hpp"
#include "recovery_ui.hpp"

namespace zbox::ui {
bool ConfirmInitialization(HWND,const InitializationPlan&,const ReminderContext& context={});
}
