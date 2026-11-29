#pragma once
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace zbox {
struct ManifestError : std::runtime_error {
    std::string code, field;
    ManifestError(std::string code, std::string field);
};
struct PluginParameter { std::string description; bool required=false; };
struct PluginAction {
    std::string id, title;
    std::map<std::string,PluginParameter> input;
    std::map<std::string,std::string> output;
    bool requiresUI=true, agentCallable=false;
};
struct PluginManifest {
    struct Background {std::string action,enabledSetting;};
    int schemaVersion=1, hostProtocol=1;
    std::string id, name, version, runtime, entry;
    std::optional<std::string> minimumHostVersion, maximumHostVersion, summary, icon, hoverIcon;
    std::map<std::string,std::pair<std::string,std::string>> appearanceIcons;
    std::vector<std::string> platforms, capabilities;
    std::vector<PluginAction> actions;
    std::optional<bool> preparesClose;
    std::optional<Background> background;
    struct Web {
        struct RequestEndpoint {std::string id,url,method;std::map<std::string,std::string> headers;std::vector<std::string> queryKeys;bool sessionCookies=false;size_t responseLimit=131072;};
        std::vector<RequestEndpoint> requestEndpoints;
        bool userConfiguredModels=false;
        std::vector<std::string> storageDirectories;
        std::vector<std::string> networkResources;
        std::string storageRoot="web-storage";
        bool readOnly=false;
        int width=1080,height=760,minimumWidth=720,minimumHeight=556;
        double initialHeightFraction=0;
        std::string englishTitle;
    };
    std::optional<Web> web;
};
bool AllowsWebURL(const PluginManifest::Web& options,const std::string& url);
// The installer, not package JSON or its ID, must select the trusted source.
enum class PackageSource { Bundled, LocalImport };
struct HostCompatibility { std::string version, platform; int protocol=1; };
// Shared by manifest admission and archive preparation; lexical checks only.
std::filesystem::path ValidatePluginRelativePath(const std::string& text, const std::string& field);
int ComparePluginVersions(const std::string& left,const std::string& right);
// Read-only admission of an already extracted, caller-controlled immutable tree.
// Does not extract, install, execute, or prevent a concurrent filesystem replacement.
PluginManifest ReadPluginManifest(std::string_view json, const HostCompatibility& host,
    PackageSource source, const std::filesystem::path& root);
struct PluginInvocation {
    int protocolVersion=1;
    std::string requestID, pluginID, action;
    std::map<std::string,std::string> arguments;
};
// Declaration/argument validation only; no wire serialization, dispatch or UI.
void ValidatePluginInvocation(const PluginManifest& manifest, const PluginInvocation& request, bool forAgent);
}
