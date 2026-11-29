#pragma once
#include "common.hpp"

namespace zbox {
struct DataRootError : std::runtime_error {
    std::string code;DWORD win32Error;
    explicit DataRootError(std::string reason,DWORD error=0);
};
struct DataRootInspection {
    std::filesystem::path formalRoot;
    bool formalExists=false;
};
// Neither lookup nor inspection creates a data directory.
std::filesystem::path LocalAppDataDirectory();
std::filesystem::path PreparePortableLocalDirectory(const std::filesystem::path& executableDirectory);
DataRootInspection InspectDataRoot(const std::filesystem::path& localAppData);
}
