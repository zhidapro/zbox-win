#pragma once
#include "common.hpp"
namespace zbox::clipboard {
struct PasteTarget {HWND window{},focus{};DWORD pid{},thread{};std::vector<int> field;};
PasteTarget CaptureTarget();
// Consumes no clipboard data. Caller consumes its session-bound target exactly once.
bool PasteOnce(const PasteTarget&);
}
