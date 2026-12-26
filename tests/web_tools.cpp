#include "host_preferences.hpp"
#include "hot_news.hpp"
#include "web_services.hpp"
#include "web_tools.hpp"
#include <wincrypt.h>
#include <fstream>
#include <iostream>

using namespace zbox;
using webservices::Quote;
using webservices::Services;
namespace fs = std::filesystem;

namespace {
constexpr auto News = "official.hot-news";
constexpr auto Prompts = "official.prompt-library";
constexpr auto Timestamp = "official.timestamp";
constexpr auto Assistant = "official.network-assistant";
constexpr auto Computer = "official.computer-info";
constexpr auto Library = "prompts/library.json";

void Expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class F> void Reject(std::string_view expected, F operation) {
    try { operation(); }
    catch (const std::exception& error) {
        if (error.what() == expected) return;
        throw std::runtime_error("Expected " + std::string(expected) + ", got " + error.what());
    }
    throw std::runtime_error("Expected rejection: " + std::string(expected));
}

std::string ReadFileBytes(const fs::path& file) {
    std::ifstream input(IoPath(file), std::ios::binary);
    Expect(bool(input), "Could not read the saved document");
    return {std::istreambuf_iterator<char>(input), {}};
}

PluginManifest App(const std::string& id) {
    PluginManifest manifest;
    manifest.id = id;
    manifest.runtime = "web";
    manifest.capabilities = {"settings.read"};
    manifest.web.emplace();
    if (id == Prompts || id == News) {
        manifest.capabilities.insert(manifest.capabilities.end(),
                                     {"storage.writeText", "storage.readText", "links.open"});
        manifest.web->storageRoot = "business";
        manifest.web->storageDirectories = {id == Prompts ? "prompts" : "cache"};
    }
    return manifest;
}

std::string Call(Services& service, const std::string& method, const std::string& json) {
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
    Expect(bool(doc), "Invalid test message");
    return service.Call(method, yyjson_doc_get_root(doc.get()));
}

std::string Read(Services& service, const std::string& path) {
    return Call(service, "storage.readText", "{\"path\":" + Quote(path) + "}");
}

void Write(Services& service, const std::string& path, const std::string& bytes) {
    const auto request = "{\"path\":" + Quote(path) + ",\"text\":" + Quote(bytes) + "}";
    Expect(Call(service, "storage.writeText", request) == "true", "Failed to write document");
}

std::string EncodeChunk(std::string_view bytes) {
    DWORD size = 0;
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    const auto* data = reinterpret_cast<const BYTE*>(bytes.data());
    const auto length = static_cast<DWORD>(bytes.size());
    Expect(CryptBinaryToStringA(data, length, flags, nullptr, &size), "Size base64 chunk");
    std::string encoded(size, '\0');
    Expect(CryptBinaryToStringA(data, length, flags, encoded.data(), &size), "Encode base64 chunk");
    encoded.resize(size);
    return encoded;
}

// Match toolbox.storage.writeText, including byte offsets and the bridge's
// per-message cap. Do not use Services::Insert, which skips transfer.begin.
std::string Upload(Services& service, std::string_view bytes) {
    const auto token = Call(service, "transfer.begin", "{\"size\":" + std::to_string(bytes.size()) + "}");
    for (size_t offset = 0; offset < bytes.size(); offset += Services::ChunkLimit) {
        const auto chunk = EncodeChunk(bytes.substr(offset, Services::ChunkLimit));
        const auto message = "{\"id\":" + token + ",\"offset\":" + std::to_string(offset) +
                             ",\"data\":" + Quote(chunk) + "}";
        Expect(message.size() < 65536, "Oversized bridge message");
        Expect(Call(service, "transfer.append", message) == "true", "Failed to upload chunk");
    }
    return token;
}

void SaveUpload(Services& service, const std::string& path, const std::string& token) {
    auto value = "{\"path\":" + Quote(path) + ",\"transfer\":" + token + "}";
    Expect(Call(service, "storage.writeText", value) == "true", "Failed to save upload");
}

void TestSettingsAndLinks(const fs::path& root) {
    using namespace webtools;
    for (auto app : {News, Prompts, Timestamp, Assistant, Computer}) {
        Expect(BuiltIn(app), "New built-in not recognized");
        Expect(!SettingAllowed(app, "apiKey"), "Unrelated setting exposed");
    }
    Expect(!BuiltIn("example.web") && !SettingAllowed("example.web", "start"), "Third-party access");
    Expect(SettingAllowed(News, "feed.weibo") && SettingAllowed(News, "feedOrder") &&
           SettingAllowed(News, "cacheRevision") && !SettingAllowed(News, "start"), "News settings");
    Expect(SettingAllowed(Prompts, "start") && !SettingAllowed(Prompts, "unit"), "Prompt settings");
    Expect(SettingAllowed(Timestamp, "unit") && SettingAllowed(Timestamp, "timeZone") &&
           !SettingAllowed(Timestamp, "timeout"), "Timestamp settings");
    Expect(SettingAllowed(Assistant, "timeout") && SettingAllowed(Assistant, "autoCheck") &&
           SettingAllowed(Assistant, "hideIP") && !SettingAllowed(Assistant, "timeZone"), "Assistant settings");

    Expect(SettingAllowed(Computer, "hideSensitive") && !SettingAllowed(Computer, "hideIP") &&
           !SettingAllowed(Assistant, "hideSensitive"), "Computer settings");
    for (auto app : {Assistant, Timestamp, Computer}) {
        Services service(nullptr, App(app), root / L"business" / Wide(app), root);
        Reject("permission_denied", [&] { Read(service, Library); });
        Reject("permission_denied", [&] { Write(service, "cache/ai.json", "{}"); });
        Reject("permission_denied", [&] { Call(service, "transfer.begin", R"({"size":1})"); });
        Expect(!AllowsLink(app, "https://example.org/"), "Non-link app opened external URL");
    }
    for (const auto& url : {"https://example.org/report?id=10#section", "https://news.ycombinator.com:443/item?id=3",
                            "https://www.baidu.com/s?wd=C%2B%2B%20%26%20AI"}) {
        Expect(AllowsLink(News, url) && AllowsLink(Prompts, url), "Rejected public HTTPS link");
    }
    for (const auto& url : {"", "file:///secret", "javascript:void(0)", "https://", "https://user@domain.com/",
                            "https://host.com/\"bad", "https://host.com/\nnext", "https://a.com\\path"}) {
        Expect(!AllowsLink(News, url) && !AllowsLink(Prompts, url), "Unsafe URL accepted");
    }
    for (const auto& url : {"http://example.org", "https://localhost/", "https://a.localhost/", "https://host.local/",
                            "https://127.0.0.1", "https://[::1]/", "https://host.com:8080", "https://a%2eb.org/"}) {
        Expect(!AllowsLink(News, url), "Unsafe external feed URL accepted");
    }
    Expect(AllowsLink(Prompts, "http://example.org/source"), "User-specified HTTP prompt source");
    const std::string nul = std::string("https://example.org/") + '\0' + "suffix";
    Expect(!AllowsLink(Prompts, nul) && !AllowsLink(News, std::string("https://example.org/") + std::string(8192, 'a')),
           "URL length and embedded NUL");
}

void TestNews(const fs::path& root) {
    const auto business = root / L"business" / Wide(News);
    Services service(nullptr, App(News), business, root);
    const auto key = "cache/zhihu.json";
    const auto file = business / L"cache" / L"zhihu.json";
    const std::string original = R"({"cacheRevision":"","fetched":42,"items":[{"title":"标题","url":"https://www.zhihu.com/question/9","kind":"question"}]})";
    Expect(Read(service, key) == "null", "New cache should be empty");
    Write(service, key, original);
    Expect(Read(service, key) == Quote(original) && ReadFileBytes(file) == original, "Initial cache round trip");
    for (auto path : {"cache/x.json", "cache/X.json", "cache/unknown.json", "cache/zhihu.txt", "cache/sub/ai.json"}) {
        Reject("permission_denied", [&] { Read(service, path); });
        Reject("permission_denied", [&] { Write(service, path, original); });
    }
    Expect(!fs::exists(business / L"cache" / L"x.json"), "X posts must not be cached");

    // The host cleared the cache while the previous response was in flight.
    const auto pending = Upload(service, original);
    SaveLightAppSettings(root, News, {{"cacheRevision", "after-clear"}, {"feed.zhihu", "true"}});
    Expect(fs::remove(file), "Remove only the synthetic feed fixture");
    Reject("configuration_changed", [&] { SaveUpload(service, key, pending); });
    Call(service, "transfer.discard", "{\"id\":" + pending + "}");
    Expect(!fs::exists(file), "Late response recreated deleted cache");
    auto current = original;
    current.insert(current.find("\"\"") + 1, "after-clear");
    Write(service, key, current);
    Reject("configuration_changed", [&] { Write(service, key, original); });
    Reject("invalid_arguments", [&] { Write(service, key, "{"); });
    Reject("invalid_arguments", [&] { Write(service, key, "{}"); });
    Expect(ReadFileBytes(file) == current, "Bad response damaged a valid cache");
    auto large = current;
    large.resize(1024 * 1024 + 1, ' '); // Legal JSON whitespace, exercising the news-specific byte limit.
    SaveUpload(service, key, Upload(service, large));
    Expect(Read(service, key) == Quote(large), "Large news cache round trip");
    Reject("transfer_failed", [&] { Call(service, "transfer.begin", R"({"size":4194305})"); });
    Expect(ReadFileBytes(file) == large, "Oversized transfer changed the cache");

    // Unknown source names, unsupported fallback steps and pre-cancelled
    // requests all fail locally. The tests never need outbound connectivity.
    for (auto [id, step] : {std::pair{"unknown", 0}, {"weibo", 4}, {"x", 2}, {"github", -1}})
        Reject("invalid_arguments", [&] { news::Fetch(id, step, {}); });
    std::stop_source cancelled;
    cancelled.request_stop();
    for (auto id : {"weibo", "zhihu", "baidu", "github", "ai", "douyin", "red", "kuaishou", "x", "sina", "hn"})
        Reject("cancelled", [&] { news::Fetch(id, 0, cancelled.get_token()); });
}

void TestPrompts(const fs::path& root) {
    const auto business = root / L"business" / Wide(Prompts);
    const auto file = promptsettings::Location(root);
    const std::string empty = R"({"version":1,"groups":[],"prompts":[]})";
    Services service(nullptr, App(Prompts), business, root);
    Expect(Read(service, Library) == "null", "Fresh library");
    Write(service, Library, empty);
    for (auto key : {"prompts/other.json", "prompts/library.bak", "settings.json", "cache/baidu.json"}) {
        Reject("permission_denied", [&] { Write(service, key, empty); });
        Reject("permission_denied", [&] { Read(service, key); });
    }

    // Force a multibyte character to straddle the first 24 KiB chunk boundary.
    std::string library = R"({"version":1,"groups":[],"prompts":[{"id":"d54b2e81-a991-4d4d-8d87-001122334455","title":"模板","text":")";
    library.append(Services::ChunkLimit - 1 - library.size(), 'a');
    library += "中文 {{主题}} 🎨";
    library.append(1024 * 1024, 'b');
    library += R"(","tags":["中文"],"source":"https://example.org","starred":true,"edited":10,"copyCount":1}]})";
    auto token = Upload(service, library);
    SaveUpload(service, Library, token);
    Reject("transfer_failed", [&] { SaveUpload(service, Library, token); });
    Reject("transfer_failed", [&] { Call(service, "transfer.begin", R"({"size":8388609})"); });
    Expect(ReadFileBytes(file) == library, "Large prompt bytes were truncated or changed");
    Services reopened(nullptr, App(Prompts), business, root);
    Expect(Read(reopened, Library) == Quote(library), "Reopened Web app sees different data");
    auto snapshot = promptsettings::Read(root);
    Expect(snapshot.count == 1 && snapshot.bytes == library, "Host and web storage disagree");

    auto view = App(Prompts);
    view.capabilities = {"storage.readText"};
    Services reader(nullptr, view, business, root);
    Expect(Read(reader, Library) == Quote(library), "Read permission missing");
    Reject("permission_denied", [&] { Write(reader, Library, empty); });
    Reject("permission_denied", [&] { Upload(reader, empty); });
    for (auto malformed : {"{", "{}", R"({"version":2,"groups":[],"prompts":[]})",
                           R"({"version":1,"groups":[],"prompts":[{"title":"missing fields"}]})"}) {
        Reject("invalid_prompt_library", [&] { Write(service, Library, malformed); });
    }
    auto invalid = Upload(service, library.substr(0, library.size() - 1));
    Reject("invalid_prompt_library", [&] { SaveUpload(service, Library, invalid); });
    Call(service, "transfer.discard", "{\"id\":" + invalid + "}");
    Expect(ReadFileBytes(file) == library, "Rejected prompt data overwrote the original");

    // An actual Windows sharing violation must leave the old bytes readable.
    Handle lock(CreateFileW(IoPath(file).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Expect(bool(lock), "Lock synthetic library");
    Reject("archive_failed", [&] { Write(service, Library, empty); });
    lock.reset();
    Expect(ReadFileBytes(file) == library, "Failed atomic update changed the original");
    Write(service, Library, empty);
    Expect(Read(reopened, Library) == Quote(empty), "Retry after file unlock");
}
}

int main() {
    try {
        ComApartment apartment;
        const auto root = (fs::temp_directory_path() / (L"zbox-web-tools-" +
            std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()))).lexically_normal();
        Expect(fs::create_directory(root), "Create unique fixture directory");
        TestSettingsAndLinks(root);
        TestNews(root);
        TestPrompts(root);
        Expect(fs::equivalent(fs::canonical(root).parent_path(), fs::temp_directory_path()),
               "Fixture moved outside its temporary parent");
        fs::remove_all(root);
        std::cout << "PASS Web tool settings, links, feed cache revisions, cancelled news requests, "
                     "chunked prompt data, restart, validation, file-lock rollback and retry\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
