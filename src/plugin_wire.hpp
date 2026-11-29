#pragma once
#include "plugin_manifest.hpp"

namespace zbox {
inline constexpr size_t ControlMessageLimit=65536; // JSON bytes, excludes final LF.
inline constexpr size_t InvocationEncodedLimit=ControlMessageLimit-1024; // Strictly less.
struct WireError : std::runtime_error {
    std::string code,field;
    WireError(std::string reason,std::string location);
};
struct ControlMessage {
    int version=1;
    std::string id,action;
    std::map<std::string,std::string> values;
    bool operator==(const ControlMessage&) const=default;
};
// Encodes one bounded JSON object followed by LF. No transport or dispatch.
std::string EncodeControlMessage(const ControlMessage& message);
class ControlMessageDecoder {
    std::string pending_;
    bool failed_=false,finished_=false;
public:
    // Each supplied chunk <=64 KiB. No messages from this call escape on error.
    // Errors poison the decoder; create a new decoder for a new connection.
    std::vector<ControlMessage> Append(std::string_view bytes);
    void Finish(); // Reports an incomplete final frame; clean EOF is idempotent.
    size_t PendingBytes() const { return pending_.size(); }
};
struct PluginActionResult {
    int protocolVersion=1;
    std::string requestID,pluginID,action;
    bool ok=true;
    std::map<std::string,std::string> values;
    std::optional<std::string> code,message;
};
// Codable-shaped JSON documents (no LF), not new control-channel envelopes.
std::string EncodePluginInvocation(const PluginInvocation&,const PluginManifest&,bool forAgent);
PluginInvocation DecodePluginInvocation(std::string_view,const PluginManifest&,bool forAgent);
std::string EncodePluginActionResult(const PluginActionResult&,const PluginManifest&,const PluginInvocation&);
PluginActionResult DecodePluginActionResult(std::string_view,const PluginManifest&,const PluginInvocation&);
// Native requests carry the declared action in Message.action.
ControlMessage NativeActionMessage(const PluginInvocation&,const PluginManifest&,bool forAgent);
PluginActionResult NativeActionReply(const ControlMessage&,const PluginManifest&,const PluginInvocation&);
}
