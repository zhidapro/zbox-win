#pragma once
#include "input_source_core.hpp"
#include "recovery_ui.hpp"
namespace zbox::inputsource {
bool EditRule(HWND,const std::filesystem::path&,Rule,bool,const ui::ReminderContext&);
}
