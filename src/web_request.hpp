#pragma once
#include "user_models.hpp"
#include "plugin_manifest.hpp"
#include <stop_token>
namespace zbox::webrequest {
struct Plan {std::string url,method="POST",body;std::map<std::string,std::string> headers;int timeout=20;size_t responseLimit=131072;bool cookies=false,model=false;};
struct Reply {unsigned long status;std::string text;};
class Client {
    void* session=nullptr;
public:
    Client();~Client();Client(const Client&)=delete;
    Reply Send(Plan,std::stop_token={}) const;
};
Plan Prepare(const PluginManifest&,const std::filesystem::path& dataRoot,yyjson_val* value);
Plan ForModel(const std::string& app,const models::Model&,const std::string& body,const std::string& draftKey="");
}
