#pragma once
#include "host_hotkey_commit_candidate.hpp"

namespace zbox::host_hotkey_preferences {
using hotkeys::commit_candidate::SaveState;
using hotkeys::commit_candidate::SaveResult;
using hotkeys::commit_candidate::Save;
using hotkeys::commit_candidate::Snapshot;
inline bool BlockPreferenceCommand(bool unknown,int id,bool shortcutEditor)noexcept {
    return unknown&&(id==300||id==301||id==343||(id>=500&&id<=502)||(id>=650&&id<=675)||shortcutEditor);
}
}
