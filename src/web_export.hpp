#pragma once
#include "common.hpp"
#include <span>

namespace zbox::webservices {
// A selected directory is held open for this export batch; callers cannot pass paths from JS.
class ExportDirectory {
    std::filesystem::path directory,journal;
    Handle lease;
public:
    explicit ExportDirectory(const std::filesystem::path& business);
    void Select(const std::filesystem::path& path);
    void Choose(HWND owner);
    void Finish();
    std::string Write(const std::string& name,std::span<const unsigned char> bytes);
};
bool ValidExportName(const std::string& name);
bool ValidOfflineExport(const std::string& name);
}
