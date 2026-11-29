#include "plugin_manifest.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace zbox;
namespace fs = std::filesystem;
std::string Replace(std::string value, const std::string& from, const std::string& to) {
    auto pos = value.find(from); if (pos == std::string::npos) throw std::runtime_error("fixture mismatch");
    value.replace(pos, from.size(), to); return value;
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    const fs::path fixture = argv[1], root = argv[2];
    std::ifstream stream(fixture, std::ios::binary); if (!stream) return 2;
    const std::string valid{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    auto parse = [&](const std::string& text, HostCompatibility h = {"0.1.0", "windows-x86_64", 1}) {
        return ReadPluginManifest(text, h, PackageSource::LocalImport, root);
    };
    auto reject = [&](const std::string& text, const std::string& field, const std::string& code = "") {
        try { (void)parse(text); } catch (const ManifestError& e) {
            if (e.field == field && (code.empty() || e.code == code)) return;
            throw std::runtime_error(std::string("unexpected rejection: ") + e.what());
        }
        throw std::runtime_error("accepted invalid declaration: " + field);
    };
    try {
#ifdef ZBOX_WEB_ADMISSION_TESTING
        auto m = parse(valid); if (m.runtime != "web" || m.entry != "index.html" || m.capabilities.at(0) != "clipboard.writeText") throw std::runtime_error("valid fixture mismatch");
        (void)parse(valid, {"0.2.0", "windows-x86_64", 1});
        reject(Replace(valid,"index.html","../index.html"),"$.entry","unsafe_path");
        reject(Replace(valid,"index.html","C:/index.html"),"$.entry","unsafe_path");
        reject(Replace(valid,"index.html","index.html:stream"),"$.entry","unsafe_path");
        reject(Replace(valid,"index.html","missing.html"),"$.entry","missing_file");
        reject(Replace(valid,"index.html","tool.exe"),"$.entry","web_html_required");
        reject(Replace(valid,"clipboard.writeText","network.fetch"),"$.web.networkResources","missing_network_resources");
        reject(Replace(valid,"clipboard.writeText","screen.capture"),"$.capabilities[0]","unsupported_capability");
        reject(Replace(valid,"\"requiresUI\":true","\"requiresUI\":false"),"$.actions[0].requiresUI","web_requires_ui");
        reject(Replace(valid,"\"runtime\": \"web\"","\"runtime\": \"web\", \"web\": {}"),"$.web","unsupported_configuration");
        reject(Replace(valid,"\"runtime\": \"web\"","\"runtime\": \"web\", \"background\": {}"),"$.background","unsupported_configuration");
        reject(Replace(valid,"\"runtime\": \"web\"","\"runtime\": \"web\", \"unexpected\": true"),"$.unexpected","unsupported_field");
        reject(Replace(valid,"windows-x86_64","macos"),"$.platforms","incompatible_platform");
        reject(Replace(valid,"0.1.0","0.1.1"),"$.minimumHostVersion","host_too_old");
        reject(Replace(valid,"0.2.0","0.0.9"),"$.maximumHostVersion","inverted_range");
        reject(Replace(valid,"\"hostProtocol\": 1","\"hostProtocol\": 2"),"$.hostProtocol","incompatible_protocol");
        reject(Replace(valid,"\"id\": \"example.web\"","\"id\": \"example.web\", \"id\": \"example.web\""),"$.id","duplicate_key");
        (void)parse(Replace(valid,"[\"clipboard.writeText\"]","[]"));
#else
        reject(valid,"$.runtime","unsupported_runtime");
#endif
        std::cout << "web manifest checks passed\n"; return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
