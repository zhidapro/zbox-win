#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <winhttp.h>
#include <objbase.h>
#include <climits>
#include "network_assistant.hpp"
#include "user_models.hpp"
#include <array>
#include <atomic>
#include <charconv>
#include <fstream>
#include <future>
#include <mutex>
#include <regex>
#include <sstream>
#include <thread>

namespace zbox::assistant {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using models::Quote;
using models::String;
using Document = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
constexpr size_t BodyLimit = 16384;

void Require(bool condition, const char* error = "invalid_arguments") {
    if (!condition) throw std::runtime_error(error);
}
Document Parse(std::string_view bytes) {
    return Document(yyjson_read(bytes.data(), bytes.size(), 0), yyjson_doc_free);
}

struct Link { const char* name; const char* english; const char* domain; };
constexpr Link Links[] = {
    {"字节跳动", "ByteDance", "www.bytedance.com"}, {"哔哩哔哩", "Bilibili", "www.bilibili.com"},
    {"微信", "WeChat", "weixin.qq.com"}, {"淘宝", "Taobao", "www.taobao.com"},
    {"GitHub", "GitHub", "github.com"}, {"X/Twitter", "X/Twitter", "x.com"},
    {"Cloudflare", "Cloudflare", "www.cloudflare.com"}, {"YouTube", "YouTube", "www.youtube.com"}
};

// Keep the destinations in the native allowlist. Even a modified sites.json
// cannot introduce a new host, port or path. Positions are the stable rN IDs.
enum class Format { Timing, Geo, Ip138, IpCn, Plain, Trace, Bilibili, Tencent, Taobao, Alibaba, Sogou, DeepSeek, Header };
struct Site {
    std::string host;
    Format format = Format::Timing;
    std::string path = "/", header = "";
};
const Site Sites[] = {
    {"www.baidu.com"},
    {"www.google.com"},
    {"api.bilibili.com", Format::Bilibili, "/x/web-interface/zone"},
    {"www.youtube.com"},
    {"www.pinterest.com"},
    {"www.producthunt.com", Format::Trace, "/cdn-cgi/trace"},
    {"www.reddit.com"},
    {"www.facebook.com"},
    {"gemini.google.com"},
    {"chat.deepseek.com", Format::DeepSeek, "/"},
    {"chatgpt.com", Format::Trace, "/cdn-cgi/trace"},
    {"weibo.com"},
    {"www.xiaohongshu.com", Format::Header, "/", "xhs-real-ip"},
    {"www.zhihu.com", Format::Header, "/", "x-request-ip"},
    {"www.douyin.com", Format::Header, "/", "x-request-ip"},
    {"www.netflix.com"},
    {"x.com", Format::Trace, "/cdn-cgi/trace"},
    {"www.instagram.com"},
    {"www.doubao.com", Format::Header, "/", "x-request-ip"},
    {"claude.ai", Format::Trace, "/cdn-cgi/trace"},
    {"discord.com", Format::Trace, "/cdn-cgi/trace"},
    {"www.sogou.com", Format::Sogou, "/"},
    {"www.so.com"},
    {"m.sm.cn"},
    {"www.bing.com"},
    {"duckduckgo.com"},
    {"search.yahoo.com"},
    {"search.brave.com"},
    {"yandex.com"},
    {"www.naver.com"},
    {"www.ecosia.org"},
    {"wx.qq.com"},
    {"tieba.baidu.com"},
    {"www.douban.com"},
    {"web.okjike.com"},
    {"qzone.qq.com"},
    {"www.threads.com"},
    {"www.linkedin.com"},
    {"web.telegram.org"},
    {"web.whatsapp.com"},
    {"www.snapchat.com"},
    {"news.ycombinator.com"},
    {"medium.com", Format::Trace, "/cdn-cgi/trace"},
    {"www.tumblr.com"},
    {"bsky.app"},
    {"www.kuaishou.com", Format::Header, "/", "x-ksclient-ip"},
    {"www.iqiyi.com"},
    {"v.qq.com", Format::Header, "/", "x-client-ip"},
    {"www.youku.com"},
    {"www.mgtv.com"},
    {"music.163.com", Format::Header, "/", "cdn-user-ip"},
    {"y.qq.com"},
    {"www.kugou.com"},
    {"www.huya.com"},
    {"www.douyu.com"},
    {"www.tiktok.com"},
    {"www.twitch.tv"},
    {"open.spotify.com"},
    {"www.disneyplus.com"},
    {"www.primevideo.com"},
    {"music.apple.com"},
    {"tv.apple.com"},
    {"music.youtube.com"},
    {"www.hulu.com"},
    {"store.steampowered.com"},
    {"www.qianwen.com"},
    {"www.kimi.com"},
    {"yuanbao.tencent.com"},
    {"yiyan.baidu.com"},
    {"chatglm.cn", Format::Header, "/", "x-request-ip"},
    {"klingai.kuaishou.com"},
    {"jimeng.jianying.com", Format::Header, "/", "x-request-ip"},
    {"xinghuo.xfyun.cn"},
    {"copilot.microsoft.com"},
    {"www.perplexity.ai", Format::Trace, "/cdn-cgi/trace"},
    {"grok.com", Format::Trace, "/cdn-cgi/trace"},
    {"openai.com", Format::Trace, "/cdn-cgi/trace"},
    {"aistudio.google.com"},
    {"notebooklm.google.com"},
    {"www.midjourney.com", Format::Trace, "/cdn-cgi/trace"},
    {"huggingface.co"},
    {"poe.com", Format::Trace, "/cdn-cgi/trace"},
    {"sora.com", Format::Trace, "/cdn-cgi/trace"},
    {"www.anthropic.com", Format::Trace, "/cdn-cgi/trace"},
    {"dns-detect.alicdn.com", Format::Alibaba, "/api/detect/DescribeDNSLookup?cb=networkTest"},
    {"www.163.com", Format::Header, "/", "cdn-user-ip"},
    {"r.inews.qq.com", Format::Tencent, "/api/ip2city"},
    {"perfops.byte-test.com", Format::Header, "/500b-bench.jpg", "x-request-ip"},
    {"www.taobao.com", Format::Taobao, "/help/getip.php"},
    {"www.jd.com"},
    {"www.amazon.com"},
    {"www.wikipedia.org"},
    {"gitee.com"},
    {"registry.npmmirror.com"},
    {"www.cloudflare.com", Format::Trace, "/cdn-cgi/trace"},
    {"github.com"},
    {"gitlab.com", Format::Trace, "/cdn-cgi/trace"},
    {"cdn.jsdelivr.net", Format::Trace, "/cdn-cgi/trace"},
    {"registry.npmjs.org", Format::Trace, "/cdn-cgi/trace"},
    {"cdnjs.cloudflare.com", Format::Trace, "/cdn-cgi/trace"},
};
static_assert(std::size(Sites) == 100);

std::string Catalog(const std::filesystem::path& root) {
    std::ifstream file(root / L"sites.json", std::ios::binary | std::ios::ate);
    Require(file && file.tellg() > 0 && file.tellg() <= 65536, "invalid_catalog");
    std::string json(static_cast<size_t>(file.tellg()), '\0');
    Require(bool(file.seekg(0).read(json.data(), json.size())), "invalid_catalog");
    auto doc = Parse(json);
    auto rows = yyjson_doc_get_root(doc.get());
    Require(yyjson_arr_size(rows) == std::size(Sites), "invalid_catalog");
    std::string timing, links;
    for (size_t i = 0; i < std::size(Sites); ++i) {
        auto row = yyjson_arr_get(rows, i);
        auto id = "r" + std::to_string(i);
        Require(String(row, "id") == id && String(row, "domain") == Sites[i].host, "invalid_catalog");
        for (auto key : {"name", "english", "type", "g", "alias"}) Require(yyjson_is_str(yyjson_obj_get(row, key)), "invalid_catalog");
        if (Sites[i].format == Format::Timing) {
            if (!timing.empty()) timing += ',';
            timing += Quote(id);
        }
    }
    for (size_t i = 0; i < std::size(Links); ++i) {
        if (i) links += ',';
        const auto& item = Links[i];
        links += "{\"id\":\"l" + std::to_string(i) + "\",\"name\":" + Quote(item.name)
            + ",\"english\":" + Quote(item.english) + ",\"domain\":" + Quote(item.domain) + "}";
    }
    return "{\"sites\":" + json + ",\"timingOnly\":[" + timing + "],\"connectivity\":[" + links + "]}";
}

std::string Nonce() {
    GUID id{};
    Require(SUCCEEDED(CoCreateGuid(&id)), "failed");
    wchar_t text[40]{};
    StringFromGUID2(id, text, 40);
    return Utf8(text).substr(1, 36);
}

Site Target(bool home, const std::string& id) {
    if (home) {
        if (id == "local") return {""};
        if (id == "v4") return {"api-ipv4.ip.sb", Format::Geo, "/geoip"};
        if (id == "s0") {
            SYSTEMTIME time{};
            GetLocalTime(&time);
            return {std::to_string(time.wYear) + ".ip138.com", Format::Ip138};
        }
        if (id == "s1") return {"my.ip.cn", Format::IpCn};
        if (id == "s2") return {"www.cloudflare.com", Format::Trace, "/cdn-cgi/trace"};
        if (id == "s3") return {"api.ipinfo.io", Format::Plain, "/ip"};
        Require(id.size() == 2 && id[0] == 'l' && id[1] >= '0' && id[1] <= '7');
        return {Links[id[1] - '0'].domain};
    }
    Require(id.starts_with('r') && id.size() >= 2 && id.size() <= 3);
    unsigned index = 0;
    auto result = std::from_chars(id.data() + 1, id.data() + id.size(), index);
    Require(result.ec == std::errc{} && result.ptr == id.data() + id.size()
        && index < std::size(Sites) && id == "r" + std::to_string(index));
    return Sites[index];
}

std::string IPv4(IN_ADDR address) {
    char value[INET_ADDRSTRLEN]{};
    return InetNtopA(AF_INET, &address, value, sizeof(value)) ? value : "";
}

// Never forward a private, special-use or malformed address to IP.SB.
std::string PublicAddress(const std::string& input) {
    if (input.empty() || input.size() >= INET6_ADDRSTRLEN || input.find('\0') != input.npos) return {};
    if (input.find(':') != input.npos) {
        IN6_ADDR a{};
        if (InetPtonA(AF_INET6, input.c_str(), &a) != 1) return {};
        auto p = a.s6_addr;
        uint32_t prefix = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
        if ((prefix >> 29) != 1 || prefix == 0x20010db8 || (prefix >> 16) == 0x2002
            || (prefix >> 12) == 0x3fff0 || (prefix >> 9) == (0x20010000 >> 9)) return {};
        char text[INET6_ADDRSTRLEN]{};
        return InetNtopA(AF_INET6, &a, text, sizeof(text)) ? text : "";
    }
    IN_ADDR address{};
    if (InetPtonA(AF_INET, input.c_str(), &address) != 1 || IPv4(address) != input) return {};
    auto ip = ntohl(address.s_addr);
    static constexpr std::pair<uint32_t,uint32_t> excluded[] = {
        {0,0x00ffffff}, {0x0a000000,0x0affffff}, {0x64400000,0x647fffff}, {0x7f000000,0x7fffffff},
        {0xa9fe0000,0xa9feffff}, {0xac100000,0xac1fffff}, {0xc0000000,0xc00000ff}, {0xc0000200,0xc00002ff},
        {0xc0586300,0xc05863ff}, {0xc0a80000,0xc0a8ffff}, {0xc6120000,0xc613ffff}, {0xc6336400,0xc63364ff},
        {0xcb007100,0xcb0071ff}, {0xe0000000,0xffffffff}
    };
    for (auto [begin,end] : excluded) if (ip >= begin && ip <= end) return {};
    return input;
}

std::string LocalAddress(const SOCKET_ADDRESS& socket) {
    if (!socket.lpSockaddr || socket.lpSockaddr->sa_family != AF_INET) return {};
    auto addr = reinterpret_cast<const SOCKADDR_IN*>(socket.lpSockaddr)->sin_addr;
    auto ip = ntohl(addr.s_addr);
    auto first = ip >> 24;
    if (!first || first == 127 || first >= 224 || (ip >> 16) == 0xa9fe) return {};
    return IPv4(addr);
}

std::string Local() {
    // Obtain address, mask and router from the same adapter snapshot. A
    // VPN may own the default route but must not supply the LAN gateway.
    const std::string missing = R"({"error":"noLocalIP"})";
    std::vector<unsigned char> data;
    ULONG size = 16384;
    ULONG status = ERROR_BUFFER_OVERFLOW;
    PIP_ADAPTER_ADDRESSES list = nullptr;
    constexpr ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST
        | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    for (int i = 0; i < 3 && status == ERROR_BUFFER_OVERFLOW && size <= 4 * 1024 * 1024; ++i) {
        data.resize(size);
        list = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(data.data());
        status = GetAdaptersAddresses(AF_INET, flags, nullptr, list, &size);
    }
    if (status != NO_ERROR) return missing;
    std::pair<bool,ULONG> best{true, ULONG_MAX};
    std::string result = missing;
    for (auto it = list; it; it = it->Next) {
        bool wifi = it->IfType == IF_TYPE_IEEE80211;
        if ((!wifi && it->IfType != IF_TYPE_ETHERNET_CSMACD) || it->OperStatus != IfOperStatusUp) continue;
        MIB_IF_ROW2 row{};
        row.InterfaceLuid = it->Luid;
        if (GetIfEntry2(&row) != NO_ERROR || !row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
        for (auto addr = it->FirstUnicastAddress; addr; addr = addr->Next) {
            if (addr->DadState != IpDadStatePreferred) continue;
            auto ip = LocalAddress(addr->Address);
            if (ip.empty()) continue;
            std::string gateway, mask;
            for (auto router = it->FirstGatewayAddress; router; router = router->Next) {
                gateway = LocalAddress(router->Address);
                if (gateway != ip && !gateway.empty()) break;
                gateway.clear();
            }
            std::pair<bool,ULONG> rank{gateway.empty(), it->Ipv4Metric};
            if (rank >= best) break;
            best = rank;
            auto prefix = addr->OnLinkPrefixLength;
            if (prefix && prefix <= 32) {
                IN_ADDR value{};
                value.s_addr = htonl(0xffffffffu << (32 - prefix));
                mask = IPv4(value);
            }
            result = "{\"ip\":" + Quote(ip) + ",\"local\":{\"ip\":" + Quote(ip) + ",\"kind\":"
                + Quote(wifi ? "wifi" : "ethernet") + ",\"interface\":" + Quote(Utf8(it->FriendlyName ? it->FriendlyName : L""))
                + ",\"mask\":" + Quote(mask) + ",\"gateway\":" + Quote(gateway) + "}}";
            break;
        }
    }
    return result;
}

std::string Field(yyjson_val* object, const char* name) {
    auto value = yyjson_obj_get(object, name);
    if (!yyjson_is_str(value) || yyjson_get_len(value) > 256) return {};
    std::string field(yyjson_get_str(value), yyjson_get_len(value));
    if (std::any_of(field.begin(),field.end(),[](unsigned char c) {return c < 32 || c == 127;})) return {};
    return field;
}

std::string Trim(std::string_view text) {
    constexpr auto spaces = " \r\n\t\f\v";
    auto start = text.find_first_not_of(spaces);
    return start == text.npos ? "" : std::string(text.substr(start, text.find_last_not_of(spaces) - start + 1));
}

std::string Capture(const std::string& text, const char* pattern) {
    std::smatch match;
    return std::regex_search(text, match, std::regex(pattern, std::regex::icase)) ? match[1].str() : "";
}

bool Equals(yyjson_val* obj, const char* name, int number) {
    auto item = yyjson_obj_get(obj, name);
    return yyjson_is_int(item) && yyjson_get_sint(item) == number;
}

std::string Extract(const Site& site, const Reply& reply, std::string& region) {
    const auto& text = reply.body;
    switch (site.format) {
    case Format::Timing: return {};
    case Format::Header: return reply.header;
    case Format::Plain: return Trim(text);
    case Format::Ip138: return Capture(text, R"(iplookup\.php\?ip=([a-f0-9:.]{1,45})[&"])");
    case Format::IpCn: return Capture(Trim(text), R"(^IP(?:：|:)\s{0,16}([a-f0-9:.]{1,45})(?:\s|$))");
    case Format::Taobao: return Capture(Trim(text), R"(^ipCallback\(\s{0,16}\{\s{0,16}["']?ip["']?\s{0,16}:\s{0,16}["']([a-f0-9:.]{1,45})["'])");
    case Format::Sogou: return Capture(text, R"((?:^|\n)[\t ]{0,50}window\.lead_ip\s{0,16}=\s{0,16}['"]([a-f0-9:.]{1,45})['"])");
    case Format::DeepSeek: return Capture(text, R"(<meta\s{1,16}name=["']ip["']\s{1,16}content=["']([a-f0-9:.]{1,45})["']\s{0,16}/?>)");
    case Format::Alibaba: {
        auto payload = Trim(text);
        if (!payload.starts_with("networkTest(") || !payload.ends_with(')')) return {};
        auto doc = Parse(std::string_view(payload).substr(12, payload.size() - 13));
        auto root = yyjson_doc_get_root(doc.get());
        if (!Equals(root, "retCode", 200) && Field(root, "retCode") != "200") return {};
        return Field(yyjson_obj_get(root, "content"), "localIp");
    }
    case Format::Trace: {
        // Never accept an echo from a redirected site, or choose arbitrarily
        // among ambiguous IPs in a trace.
        std::istringstream lines(text);
        std::string line, ip;
        int hosts = 0, addresses = 0;
        while (std::getline(lines, line)) {
            if (line.ends_with('\r')) line.pop_back();
            if (line.starts_with("h=") && (++hosts > 1 || line.substr(2) != site.host)) return {};
            if (line.starts_with("ip=")) { ++addresses; ip = line.substr(3); }
            if (line.starts_with("loc=") && line.size() == 6) region = line.substr(4);
        }
        return hosts == 1 && addresses == 1 ? ip : "";
    }
    default: {
        auto doc = Parse(text);
        auto obj = yyjson_doc_get_root(doc.get());
        if (site.format == Format::Bilibili) return Equals(obj,"code",0) ? Field(yyjson_obj_get(obj,"data"),"addr") : "";
        if (site.format == Format::Tencent && !Equals(obj, "ret", 0)) return {};
        return Field(obj, "ip");
    }
    }
}

// Optional IP.SB fields must describe the exact same, canonical public IP.
std::string Location(const std::string& ip, const std::string& bytes) {
    auto doc = Parse(bytes);
    auto obj = yyjson_doc_get_root(doc.get());
    if (PublicAddress(Field(obj, "ip")) != ip) return {};
    auto city = Field(obj,"city"), isp = Field(obj,"isp"), asn = Field(obj,"asn");
    if (city.empty()) city = Field(obj,"region");
    if (isp.empty()) isp = Field(obj,"asn_organization");
    if (isp.empty()) isp = Field(obj,"organization");
    auto number = yyjson_obj_get(obj, "asn");
    if (yyjson_is_uint(number)) asn = std::to_string(yyjson_get_uint(number));
    uint32_t value{};
    auto result = std::from_chars(asn.data(), asn.data() + asn.size(), value);
    asn = result.ec == std::errc{} && result.ptr == asn.data() + asn.size() ? "AS" + std::to_string(value) : "";
    if (city.empty() && Field(obj,"country").empty() && Field(obj,"country_code").empty() && isp.empty() && asn.empty()) return {};
    return ",\"countryCode\":" + Quote(Field(obj,"country_code")) + ",\"country\":" + Quote(Field(obj,"country"))
        + ",\"city\":" + Quote(city) + ",\"isp\":" + Quote(isp) + ",\"asn\":" + Quote(asn);
}

struct Completion {
    Handle finished{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle closed{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::atomic<DWORD> error{0}, count{0};
};
void CALLBACK Completed(HINTERNET, DWORD_PTR context, DWORD status, void* data, DWORD length) {
    auto* signal = reinterpret_cast<Completion*>(context);
    if (!signal) return;
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        SetEvent(signal->closed.get());
    } else if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR || status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE
            || status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE || status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) {
        if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
            signal->error = data ? static_cast<WINHTTP_ASYNC_RESULT*>(data)->dwError : ERROR_WINHTTP_CONNECTION_ERROR;
        signal->count = length;
        SetEvent(signal->finished.get());
    }
}

struct Internet {
    HINTERNET handle;
    Completion* signal = nullptr;
    ~Internet() {
        if (handle && WinHttpCloseHandle(handle) && signal) WaitForSingleObject(signal->closed.get(), INFINITE);
    }
    operator HINTERNET() const { return handle; }
};

void CheckTime(Deadline deadline, std::stop_token stop) {
    Require(!stop.stop_requested(), "cancelled");
    Require(Clock::now() < deadline, "timeout");
}

Reply Send(const Check& check, Deadline deadline, std::stop_token stop) {
    CheckTime(deadline, stop);
    // Honor the Windows proxy/PAC configuration, with normal TLS validation
    // and a fresh session that cannot send cookies or cached credentials.
    Internet session{WinHttpOpen(L"ZBox/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC)};
    Require(session.handle != nullptr, "failed");
    Internet connection{WinHttpConnect(session, Wide(check.host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0)};
    Require(connection.handle != nullptr, "failed");
    Completion completion;
    std::array<char, BodyLimit + 1> buffer{};
    Internet request{WinHttpOpenRequest(connection, check.head ? L"HEAD" : L"GET", Wide(check.path).c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)};
    Require(request.handle && completion.finished && completion.closed, "failed");
    DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    Require(WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)), "failed");
    auto context = reinterpret_cast<DWORD_PTR>(&completion);
    Require(WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)), "failed");
    Require(WinHttpSetStatusCallback(request, Completed, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0)
        != WINHTTP_INVALID_STATUS_CALLBACK, "failed");
    request.signal = &completion;
    auto wait = [&](BOOL issued) {
        Require(issued || GetLastError() == ERROR_IO_PENDING, "failed");
        for (;;) {
            CheckTime(deadline, stop);
            auto code = WaitForSingleObject(completion.finished.get(), 25);
            if (code == WAIT_TIMEOUT) continue;
            Require(code == WAIT_OBJECT_0, "failed");
            if (completion.error.load() == ERROR_WINHTTP_TIMEOUT) throw std::runtime_error("timeout");
            Require(!completion.error.load(), "failed");
            return completion.count.load();
        }
    };
    wait(WinHttpSendRequest(request, L"Cache-Control: no-store, no-cache\r\n", DWORD(-1), nullptr, 0, 0, context));
    wait(WinHttpReceiveResponse(request, nullptr));
    Reply reply;
    DWORD length = sizeof(reply.status);
    Require(WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                &reply.status, &length, nullptr), "failed");
    if (!check.header.empty()) {
        auto field = [&](const std::string& name) {
            wchar_t data[128]{};
            DWORD size = sizeof(data);
            if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, Wide(name).c_str(), data, &size, nullptr)) return std::string{};
            return Utf8(std::wstring(data, size / sizeof(wchar_t)));
        };
        reply.header = field(check.header);
        if (reply.header.empty() && check.host == "perfops.byte-test.com") reply.header = field("x-response-cinfo");
    } else if (!check.head && reply.status == 200) {
        const auto limit = check.prefixOnly ? BodyLimit : BodyLimit + 1;
        size_t total = 0;
        while (total < limit) {
            DWORD count = wait(WinHttpReadData(request, buffer.data() + total, static_cast<DWORD>(limit - total), nullptr));
            if (!count) break;
            total += count;
        }
        if (total <= BodyLimit) reply.body.assign(buffer.data(), total);
    }
    return reply;
}

struct Batch {
    uint64_t generation = 0;
    int timeout = 5;
    unsigned active = 0;
    std::stop_source close;
    std::map<std::string,Site> jobs;
    std::map<std::string,std::shared_future<std::string>> locations;
    std::mutex geoMutex;
    Deadline nextLookup{};
};

Reply Fetch(Transport send, const Check& check, Deadline deadline, std::stop_token stop) {
    CheckTime(deadline, stop);
    auto response = send(check, deadline, stop);
    CheckTime(deadline, stop);
    Require(response.status >= 200 && response.status < 500 && response.status != 407, "failed");
    if (response.status != 200 || check.head || !check.header.empty()) response.body.clear();
    if (response.body.size() > BodyLimit) response.body.resize(check.prefixOnly ? BodyLimit : 0);
    return response;
}

// Each distinct measured exit gets at most one lookup in this batch. A
// lookup failure or timeout never invalidates the underlying measurement.
std::string Lookup(Batch& batch, const std::string& ip, Deadline deadline, Transport send) {
    auto stop = batch.close.get_token();
    std::unique_lock lock(batch.geoMutex);
    auto it = batch.locations.find(ip);
    if (it != batch.locations.end()) {
        auto existing = it->second;
        lock.unlock();
        while (!stop.stop_requested() && Clock::now() < deadline) {
            if (existing.wait_for(20ms) == std::future_status::ready) return existing.get();
        }
        return {};
    }
    auto start = std::max(Clock::now(), batch.nextLookup);
    if (start + 100ms >= deadline) return {};
    batch.nextLookup = start + 250ms;
    std::promise<std::string> pending;
    batch.locations.emplace(ip, pending.get_future().share());
    lock.unlock();
    std::string fields;
    try {
        while (Clock::now() < start) {
            CheckTime(deadline, stop);
            std::this_thread::sleep_for(20ms);
        }
        auto reply = Fetch(send, {"api.ip.sb", "/geoip/" + ip, ""}, deadline, stop);
        fields = Location(ip, reply.body);
    } catch (const std::exception&) {}
    pending.set_value(fields);
    return fields;
}

std::string Probe(Batch& batch, bool home, const Site& site, Transport send) {
    auto stop = batch.close.get_token();
    Require(!stop.stop_requested(), "cancelled");
    if (site.host.empty()) return Local();
    auto start = Clock::now();
    auto deadline = start + std::chrono::seconds(batch.timeout);
    Check check{site.host, site.path, site.header, site.format == Format::Timing,
                site.format == Format::DeepSeek || site.format == Format::Sogou};
    if (site.format == Format::Trace) check.path += "?zbox=" + Nonce();
    if (site.format == Format::Alibaba) check.host = Nonce() + "." + site.host;
    auto reply = Fetch(send, check, deadline, stop);
    std::string region;
    auto ip = PublicAddress(Extract(site, reply, region));
    if (site.format == Format::Geo && ip.find(':') != ip.npos) ip.clear();
    if (site.format == Format::Header && ip.empty() && Clock::now() + 100ms < deadline) {
        check.head = true;
        try { ip = PublicAddress(Fetch(send, check, deadline, stop).header); }
        catch (const std::exception&) {}
    }
    auto ms = std::max<int64_t>(1, std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
    std::string output = "{\"ms\":" + std::to_string(ms);
    if (home && site.format == Format::Timing) return output + "}";
    if (ip.empty()) return output + (home ? ",\"error\":\"invalid\"}" : ",\"error\":\"noIP\"}");
    auto fields = site.format == Format::Geo ? Location(ip, reply.body) : Lookup(batch, ip, deadline, send);
    if (!region.empty() && region.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == region.npos)
        fields += (fields.empty() ? ",\"countryCode\":" : ",\"traceRegion\":") + Quote(region);
    return output + ",\"ip\":" + Quote(ip) + fields + "}";
}

std::mutex state;
std::shared_ptr<Batch> overview, split;

std::shared_ptr<Batch> Begin(bool home, uint64_t generation, yyjson_val* obj) {
    auto ids = yyjson_obj_get(obj, "ids");
    Require(yyjson_arr_size(ids) > 0 && yyjson_arr_size(ids) <= (home ? std::size(Links) + 6 : std::size(Sites)));
    auto batch = std::make_shared<Batch>();
    batch->generation = generation;
    auto timeout = yyjson_get_uint(yyjson_obj_get(obj, "timeout"));
    if (timeout == 3 || timeout == 5 || timeout == 10 || timeout == 15) batch->timeout = static_cast<int>(timeout);
    size_t i, n;
    yyjson_val* value;
    yyjson_arr_foreach(ids, i, n, value) {
        Require(yyjson_is_str(value));
        std::string id(yyjson_get_str(value), yyjson_get_len(value));
        Require(batch->jobs.emplace(id, Target(home, id)).second);
    }
    return batch;
}

bool Offline() {
    NL_NETWORK_CONNECTIVITY_HINT hint{};
    return GetNetworkConnectivityHint(&hint) == NO_ERROR &&
        (hint.ConnectivityLevel == NetworkConnectivityLevelHintNone ||
         hint.ConnectivityLevel == NetworkConnectivityLevelHintLocalAccess);
}
}

std::string Request(const std::filesystem::path& app, const std::string& json, std::stop_token stop, Transport transport) {
    Require(!stop.stop_requested(), "cancelled");
    Require(json.size() <= 4096);
    auto doc = Parse(json);
    auto obj = yyjson_doc_get_root(doc.get());
    Require(yyjson_is_obj(obj));
    auto action = String(obj, "action");
    if (action == "ready") {
        Require(yyjson_obj_size(obj) == 1);
        return Catalog(app);
    }
    auto page = String(obj, "page");
    Require(page == "home" || page == "split");
    auto generation = yyjson_get_uint(yyjson_obj_get(obj, "batch"));
    Require(generation > 0 && generation <= 9007199254740991ULL);
    bool home = page == "home";
    auto& slot = home ? overview : split;
    std::unique_lock lock(state);
    if (action == "begin") {
        Require(yyjson_obj_size(obj) == 5 && yyjson_obj_get(obj, "timeout") && (!slot || generation > slot->generation));
        auto next = Begin(home, generation, obj);
        if (slot) slot->close.request_stop();
        slot = std::move(next);
        return "true";
    }
    if (action == "end") {
        Require(yyjson_obj_size(obj) == 3);
        if (slot && slot->generation == generation) {
            slot->close.request_stop();
            slot.reset();
        }
        return "true";
    }
    Require(action == "probe" && yyjson_obj_size(obj) == 4 && slot && generation == slot->generation && slot->active < 6);
    auto batch = slot;
    auto job = batch->jobs.extract(String(obj, "id"));
    Require(!job.empty());
    ++batch->active;
    lock.unlock();
    struct Release {
        Batch& batch;
        ~Release() { std::lock_guard guard(state); --batch.active; }
    } release{*batch};
    std::stop_callback cancel(stop, [&] { batch->close.request_stop(); });
    try {
        auto output = Probe(*batch, home, job.mapped(), transport ? transport : Send);
        Require(!batch->close.stop_requested(), "cancelled");
        return output;
    } catch (const std::exception& error) {
        Require(!batch->close.stop_requested(), "cancelled");
        if (std::string_view(error.what()) == "timeout") return R"({"error":"timeout"})";
        if (!transport && Offline()) return R"({"error":"offline"})";
        return R"({"error":"failed"})";
    }
}
}
