#pragma once
#include "common.hpp"
#include "plugin_manifest.hpp"
#include "yyjson.h"
#include "web_export.hpp"
#include <map>
#include <span>
#include <stop_token>
#include <functional>

namespace zbox::webservices {
using Bytes=std::vector<unsigned char>;
std::string Quote(std::string_view text);
std::string ClipboardHTML(std::string_view html);
void WriteRichClipboard(HWND owner,std::string_view html,std::string_view text);
struct ImageDownload {Bytes bytes;std::string mime;};
ImageDownload DownloadImage(const std::string& url,std::stop_token stop={});
struct TextDownload {unsigned long status;std::string text;};
TextDownload FetchText(const std::string& url,std::stop_token stop={});
class Services {
    struct Transfer {size_t expected;Bytes bytes;};
    std::map<std::string,Transfer> transfers;
    size_t reserved=0;
    std::filesystem::path business,archive;
    std::string archiveName;
    PluginManifest manifest;
    HWND owner;
    std::function<void()> cancelSave;
    std::unique_ptr<ExportDirectory> exports;
    bool Has(const std::string& capability) const;
    std::filesystem::path Archive();
    std::string Save(yyjson_val* value,bool reusing);
    std::string Choose(bool migrate);

public:
    static constexpr size_t ItemLimit=20*1024*1024,TotalLimit=128*1024*1024,ChunkLimit=24*1024,CountLimit=256;
    Services(HWND owner,const PluginManifest& manifest,const std::filesystem::path& business,const std::filesystem::path& defaultParent);
    std::string ListArticles(std::stop_token stop={});
    std::string Call(const std::string& method,yyjson_val* value);
    void RevokeTransfers();
    std::string Insert(Bytes bytes,const std::string& mime="");
};
}
