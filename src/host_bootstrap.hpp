#pragma once
#include "host_version.h"
#include "formal_root.hpp"
#include "host_preferences.hpp"
#include "plugin_updates.hpp"
#include "initialization_ui.hpp"

namespace zbox {
inline const HostCompatibility WindowsHost{ZBOX_HOST_VERSION,"windows-x86_64",1};
std::vector<BundledUpdate> WindowsBundles();
struct HostBootstrapResult {
    std::filesystem::path root;
    bool firstUse;
};
// Returns no root after the user's safe cancel. Never starts light-app business.
std::optional<HostBootstrapResult> BootstrapHost(const HostInstanceGuard&,const std::filesystem::path& local,const std::filesystem::path& staging);
}
