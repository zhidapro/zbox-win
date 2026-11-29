#pragma once
#include "host_hotkeys_candidate.hpp"

namespace zbox {
using HostHotkeyCommit=hotkeys::candidate::Commit;
using HostHotkeyResult=hotkeys::candidate::Result;
using HostHotkeyApi=hotkeys::candidate::Api;
// Product facade over the bounded transaction and cleanup implementation.
class HostHotkeys final:public hotkeys::candidate::HostHotkeys {
public:
    using hotkeys::candidate::HostHotkeys::HostHotkeys;
};
}
