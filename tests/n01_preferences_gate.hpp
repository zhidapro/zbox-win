#pragma once
// Test-only policy; the verified preference snapshot remains the single data source.
namespace n01_validation {
inline bool BlockPreferenceCommand(bool unknown,int id,bool shortcutEditor) noexcept {
    return unknown&&(id==300||id==301||id==343||(id>=500&&id<=502)||(id>=650&&id<=675)||shortcutEditor);
}
inline bool BlockHomeReorder(bool unknown) noexcept {return unknown;}
}
