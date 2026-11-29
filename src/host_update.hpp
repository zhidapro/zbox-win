#pragma once
#include "common.hpp"
#include <atomic>
#include <optional>
#include <iosfwd>
namespace zbox::updates {
constexpr unsigned UnknownProgress=101;
// Shared bounded HTTPS transport; callers supply already validated attachment URLs.
std::string FetchNetwork(std::string url,uint64_t limit,std::ofstream* file=nullptr,std::atomic<bool>* cancel=nullptr,std::atomic<unsigned>* progress=nullptr,bool exactSize=true);
struct Release {std::string version,url,sha256;uint64_t bytes=0;std::string tag;};
enum class MsiScope { None, User, Machine };
bool WindowsMeetsMinimum(const std::string& minimum);
Release ParseManifest(const std::string&,const std::string& tag);
std::optional<Release> ParseRelease(const std::string&,const std::string& current,std::string& manifestURL);
std::optional<Release> CheckLatest(const std::string& current);
std::filesystem::path Download(const Release&,const std::filesystem::path&,std::atomic<bool>& cancel,std::atomic<unsigned>& progress);
void VerifyFile(const std::filesystem::path&,const Release&);
void VerifyMsi(const std::filesystem::path&,const Release&);
void LaunchInstaller(const std::filesystem::path&,const Release&,const std::filesystem::path& errorFile,MsiScope scope,const std::atomic<bool>& background);
}
