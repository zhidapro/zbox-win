#pragma once
#include "data_root.hpp"
#include "initialization_plan.hpp"

namespace zbox {
struct HostAlreadyRunning : std::runtime_error {
    HostAlreadyRunning():std::runtime_error("host_already_running"){}
};
class HostInstanceGuard {
    Handle mutex_;
public:
    explicit HostInstanceGuard(const wchar_t* mutexName=nullptr);
    HostInstanceGuard(const HostInstanceGuard&)=delete;
    HostInstanceGuard& operator=(const HostInstanceGuard&)=delete;
};
struct FormalRootError : std::runtime_error {
    std::string code;std::filesystem::path residualRoot;DWORD win32Error;
    explicit FormalRootError(std::string reason,std::filesystem::path residual={},DWORD error=0);
};
// Initialize a private candidate and commit it with a same-volume, no-replace rename.
std::filesystem::path InitializeFormalRoot(const HostInstanceGuard&,const std::filesystem::path& local,
    const std::filesystem::path& staging,const HostCompatibility&,
    const std::vector<std::reference_wrapper<const PreparedPlugin>>&);
bool HasInitializedFormalRoot(const std::filesystem::path& local);
#ifdef ZBOX_FORMAL_ROOT_TESTING
using FormalRootTestHook=std::function<void(const char*,const std::filesystem::path&)>;
void SetFormalRootTestHook(FormalRootTestHook);
#endif
}
