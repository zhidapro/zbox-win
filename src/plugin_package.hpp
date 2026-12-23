#pragma once
#include "plugin_manifest.hpp"
#include <cstdint>
#include <memory>
#ifdef ZBOX_PACKAGE_TESTING
#include <functional>
#endif

namespace zbox {
inline constexpr uint64_t PluginArchiveLimit=128ULL*1024*1024;
inline constexpr uint64_t PluginExpandedLimit=256ULL*1024*1024;
inline constexpr uint32_t PluginEntryLimit=4096;
struct PackageError : std::runtime_error {
    std::string code;
    std::filesystem::path residualRoot;
    explicit PackageError(std::string reason,std::filesystem::path residual={});
};
class PreparedPlugin {
    friend class PluginInstaller;
    struct State;
    std::unique_ptr<State> state_;
    explicit PreparedPlugin(std::unique_ptr<State> state);
    // Installer-only copy from held handles into a fresh transaction generation.
    // No raw-path adoption/release API; the original remains owned and immutable.
    void CopyForInstall(const std::filesystem::path&,const HostCompatibility&,
        const std::filesystem::path& previousArchive,const std::string& previousHash) const;
    PackageSource Source() const;
    friend PreparedPlugin PreparePluginPackage(const std::filesystem::path&,const std::filesystem::path&,
        const HostCompatibility&,PackageSource);
public:
    ~PreparedPlugin();
    PreparedPlugin(PreparedPlugin&&) noexcept;
    PreparedPlugin& operator=(PreparedPlugin&&)=delete;
    PreparedPlugin(const PreparedPlugin&)=delete;
    PreparedPlugin& operator=(const PreparedPlugin&)=delete;
    const PluginManifest& Manifest() const;
    const std::filesystem::path& Root() const;
    const std::string& Sha256() const;
    std::vector<uint8_t> IconBytes() const;
    // Explicit cleanup reports failure; destructor is best effort only.
    void Discard();
};
// Used by file selection, package preparation and the bundled update fast path.
bool IsPluginPackagePath(const std::filesystem::path& path);
// Streams the same archive bytes the installer hashes, without staging files.
std::string PluginArchiveSha256(const std::filesystem::path& archive);
// Prepares a bounded snapshot in a fresh private child of an existing trusted
// staging directory. Holds handles until Discard/destruction. No registration,
// execution, persistent installation, or signature/publisher authentication.
PreparedPlugin PreparePluginPackage(const std::filesystem::path& archive,const std::filesystem::path& stagingRoot,
    const HostCompatibility& host,PackageSource source);
#ifdef ZBOX_PACKAGE_TESTING
// Only compiled into a separate test-support library, never zbox-package.
using PackageTestHook=std::function<void(const char*,const std::filesystem::path&,uint64_t)>;
void SetPackageTestHook(PackageTestHook hook);
#endif
}
