#pragma once
#include "plugin_install.hpp"

namespace zbox {
struct BundledUpdate { std::string id;std::filesystem::path archive;bool installIfNew=false; };
// A shared profile can also contain apps introduced by a different host build.
std::vector<InstalledPlugin> InstalledPluginsForHost(const std::filesystem::path& root,
    const std::vector<BundledUpdate>& bundles,std::map<std::string,std::string>& failures);
enum class BundledUpdateStatus { Updated, Current, NewerInstalled, NotInstalled, ThirdParty, Failed, CleanupPending };
struct BundledUpdateResult {
    std::string id,previousVersion,bundledVersion,error;
    BundledUpdateStatus status=BundledUpdateStatus::Failed;
    std::optional<PluginManifest> currentManifest;
    std::string verifiedSha256;
};
// Startup/retry coordinator only; calls the unified package/installer boundary.
// Invokes beforeReplace only for a validated newer bundled payload, before taking the install lease.
std::vector<BundledUpdateResult> UpdateInstalledBundles(const std::filesystem::path& root,
    const std::filesystem::path& staging,const HostCompatibility&,const std::vector<BundledUpdate>&,
    const std::function<void(const std::string&)>& beforeReplace={});
}
