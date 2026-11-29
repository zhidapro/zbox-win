#pragma once
#include "plugin_package.hpp"
#include <functional>

namespace zbox {
enum class PayloadReadiness { Missing, Compatible, Incompatible };
struct InitialAppIntent {
    std::string id;
    PayloadReadiness payload=PayloadReadiness::Missing;
};
struct InitializationPlan {
    std::vector<InitialAppIntent> apps;
};
// Pure decision layer. Prepared payloads have already passed the unified package
// boundary; this plan neither installs nor re-enables anything. Commit revalidates.
InitializationPlan PlanInitialization(const std::vector<std::reference_wrapper<const PreparedPlugin>>&,const HostCompatibility&);
}
