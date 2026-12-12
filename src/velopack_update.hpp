#pragma once
#include "host_update.hpp"
#include <map>
namespace zbox::vupdates {
inline constexpr const char* PackageID="com.zhidapro.zBox";
struct Release : updates::Release {std::string fileName,sha1,catalogURL,catalogHash;uint64_t catalogBytes=0;std::optional<updates::Release> msi;};
struct Listing {std::string version,tag;std::map<std::string,std::string> assets;};
void Startup();
bool Installed();
void RepairOwnedShortcuts();
std::optional<Listing> ParseListing(const std::string&,const std::string& current);
Release ParseFeed(const std::string&,const Listing&);
std::string ParseMsiChecksum(const std::string&,const std::string& fileName);
updates::Release ParseMsiRelease(const Listing&,const std::string& checksums);
std::optional<Release> CheckLatest(const std::string& current,std::atomic<bool>& cancel);
std::filesystem::path Download(const Release&,const std::filesystem::path&,std::atomic<bool>&,std::atomic<unsigned>&);
void Apply(const std::filesystem::path&,const Release&,const std::filesystem::path& errorFile,const std::atomic<bool>& background);
}
