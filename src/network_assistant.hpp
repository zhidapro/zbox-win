#pragma once
#include <chrono>
#include <filesystem>
#include <stop_token>
#include <string>

namespace zbox::assistant {
using Deadline = std::chrono::steady_clock::time_point;
struct Check {
    std::string host, path, header;
    bool head = false, prefixOnly = false;
};
struct Reply {
    unsigned status = 200;
    std::string body, header;
};
using Transport = Reply (*)(const Check&, Deadline, std::stop_token);

// The WebView supplies only page, batch and catalog IDs. The transport
// parameter lets offline tests exercise the same parsing and batch logic.
std::string Request(const std::filesystem::path& app, const std::string& json,
                    std::stop_token stop, Transport transport = nullptr);
}
