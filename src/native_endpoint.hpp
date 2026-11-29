#pragma once
#include "plugin_channel.hpp"

namespace zbox {
// Shared native light-app endpoint. Delivers owned requests to the UI thread;
// business implementations never read the pipe or create an alternative channel.
class NativeEndpoint {
    struct State;std::unique_ptr<State> state_;
public:
    NativeEndpoint(HWND owner,UINT requestMessage,UINT parentClosedMessage,const PluginManifest&);
    ~NativeEndpoint();
    NativeEndpoint(const NativeEndpoint&)=delete;
    NativeEndpoint& operator=(const NativeEndpoint&)=delete;
    std::unique_ptr<ControlMessage> Take(LPARAM);
    bool Reply(const ControlMessage&,std::map<std::string,std::string> values={});
    void Reject(const ControlMessage&,const std::string& code,const std::string& message);
    void PreparedClose(const ControlMessage&,bool allowed);
    void Event(const ControlMessage&,const std::string& action);
    void Usage(const std::string& windowID,bool opened);
    void Performed(uint64_t sequence);
    void OpenSettings();
    void RequestPaste();
    void PatchSettings(const std::map<std::string,std::string>&);
    DWORD ParentPid()const;
    static bool Requested();
};
PluginManifest ReadOwnNativeManifest();
}
