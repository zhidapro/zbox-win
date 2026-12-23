#pragma once
#include "plugin_package.hpp"
#include <functional>
namespace zbox {
enum class InstallIntent { Install, Update, AutomaticUpdate, InstallEnabled, Rollback, Repair };
struct InstalledPlugin {
    std::string id,version,sha256;
    PackageSource source=PackageSource::LocalImport;
    bool enabled=false,installed=true;
    // Only a local offline Web generation can carry grants and a rollback receipt.
    std::vector<std::string> grants;
    std::string previousVersion,previousSha256,highestVersion;
    int64_t dataVersion=0;
    bool opened=false;
    // Derived from the verified manifest, not separate persisted authorities.
    std::string runtime;
    std::vector<std::string> storageDirectories;
    std::string highestSha256;
    bool needsRepair=false; // Only set for review of the matching original archive.
};
struct InstallError : std::runtime_error {
    std::string code;
    std::filesystem::path transaction;
    uint32_t win32Error=0;
    InstallError(std::string reason,std::filesystem::path pending={},uint32_t nativeError=0);
};
// Pins an admitted installed generation and an exclusive per-ID run lease.
// The session owner must retain this until its child has exited.
class InstalledPluginLease {
    friend class PluginInstaller;
    friend class InstalledNativeSession;
    struct State;
    std::unique_ptr<State> state_;
    explicit InstalledPluginLease(std::unique_ptr<State>);
    void MarkOpened() noexcept;
    InstalledPlugin DisableAfterStop(); // Only the owning session may bridge close to state commit.
public:
    ~InstalledPluginLease();
    InstalledPluginLease(InstalledPluginLease&&) noexcept;
    InstalledPluginLease(const InstalledPluginLease&)=delete;
    InstalledPluginLease& operator=(const InstalledPluginLease&)=delete;
    const PluginManifest& Manifest() const;
    const std::filesystem::path& Executable() const;
};
// Caller supplies an existing trusted local NTFS root and a quiescent runtime.
// Uses plugins/<id>/{current,record.json}; business/ is never opened.
// All readers must use this lock/recovery boundary before consuming current.
class PluginInstaller {
public:
    static std::vector<std::string> OfflineGrants(const PluginManifest& candidate,const InstalledPlugin* previous);
    static std::optional<InstalledPlugin> ReviewLocal(const std::filesystem::path& root,const PreparedPlugin&,bool rollback=false);
    static InstalledPlugin Install(const PreparedPlugin&,const std::filesystem::path& root,
        const HostCompatibility&,InstallIntent,bool running=false);
    static PreparedPlugin PrepareRollback(const std::filesystem::path& root,const std::string& id,
        const std::filesystem::path& staging,const HostCompatibility&);
    static InstalledPlugin SetGrants(const std::filesystem::path& root,const std::string& id,
        const std::vector<std::string>& grants);
    static std::optional<InstalledPlugin> Read(const std::filesystem::path& root,const std::string& id);
    using ManifestVisitor=std::function<void(const InstalledPlugin&,const std::string&,const std::filesystem::path&)>;
    static std::optional<InstalledPlugin> Inspect(const std::filesystem::path& root,const std::string& id,const ManifestVisitor&);
    static PluginManifest Describe(const std::filesystem::path& root,const std::string& id,const HostCompatibility&);
    static std::vector<std::string> InstalledIDs(const std::filesystem::path& root,std::map<std::string,std::string>* failures=nullptr);
    static std::vector<InstalledPlugin> InstalledRecords(const std::filesystem::path& root,std::map<std::string,std::string>* failures=nullptr,
        const ManifestVisitor& visit={});
    // Explicit state change only: no launch/stop, installation or data removal.
    // Active run leases are refused, including no-op requests.
    static InstalledPlugin SetEnabled(const std::filesystem::path& root,const std::string& id,bool enabled);
    // Quiescent only. Keeps an uninstalled record; business data and usage remain.
    static InstalledPlugin Uninstall(const std::filesystem::path& root,const std::string& id);
    static void Recover(const std::filesystem::path& root,const std::string& id);
    static InstalledPluginLease AcquireForRun(const std::filesystem::path& root,const std::string& id,const HostCompatibility&);
};
#ifdef ZBOX_INSTALL_TESTING
// Separate test library only. A thrown exception exercises rollback;
// child-process ExitProcess at a hook exercises restart recovery.
using InstallTestHook=std::function<void(const char*)>;
void SetInstallTestHook(InstallTestHook hook);
#endif
}
