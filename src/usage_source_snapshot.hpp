#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace zbox::usage::prototype {
// Isolated test model only. The caller supplies a trusted fixture root and the
// complete, independently obtained ID set. No production root pinning or lock.
struct LegacySource {std::string id;bool exists=false;std::vector<std::uint8_t> bytes;};
struct SourceSnapshot {std::vector<LegacySource> sources;std::array<std::uint8_t,32> sha256{};std::uint64_t rootVolume=0;std::array<std::uint8_t,16> rootFileId{};};
SourceSnapshot CaptureSources(const std::filesystem::path& root,std::vector<std::string> ids,
    const std::function<void(std::size_t)>& afterRead={});
bool MatchesSources(const SourceSnapshot& snapshot,const std::filesystem::path& root,std::vector<std::string> ids);
}
