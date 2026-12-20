#include "hot_news.hpp"
#include "common.hpp"
#include <winhttp.h>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <mutex>
#include <string_view>

namespace zbox::news {
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t limit = 4 * 1024 * 1024;
struct Endpoint {
    std::string_view source;
    int step;
    const wchar_t* host;
    const wchar_t* path;
    int timeout = 10000;
};
// Keep in step with the ordered parsers in hot-news/feeds.js. Never send a
// request to an article link, an address from a feed or a user supplied host.
constexpr Endpoint sources[] = {
    {"weibo", 0, L"weibo.com", L"/ajax/side/hotSearch", 2000},
    {"weibo", 1, L"soso.re", L"/weibo", 3500},
    {"weibo", 2, L"solarhell.github.io", L"/hot-search-crawler/latest.json", 3500},
    {"weibo", 3, L"60s.viki.moe", L"/v2/weibo", 3500},
    {"zhihu", 0, L"www.zhihu.com", L"/api/v3/feed/topstory/hot-list-web?limit=50&desktop=true", 3000},
    {"zhihu", 1, L"api.zhihu.com", L"/topstory/hot-lists/total?limit=50", 3000},
    {"zhihu", 2, L"soso.re", L"/zhihu", 4000},
    {"baidu", 0, L"top.baidu.com", L"/api/board?platform=pc&tab=realtime"},
    {"github", 0, L"github.com", L"/trending?since=daily", 15000},
    {"ai", 0, L"aihot.news", L"/api/v1/hot-topics"},
    {"douyin", 0, L"www.iesdouyin.com", L"/web/api/v2/hotsearch/billboard/word/"},
    {"red", 0, L"xtikapi.com", L"/zh/trends/xiaohongshu"},
    {"kuaishou", 0, L"www.kuaishou.com", L"/brilliant", 5000},
    {"kuaishou", 1, L"soso.re", L"/kuaishou", 4000},
    {"x", 0, L"sopilot.net", L"/zh/rank/tweets?range=24h"},
    {"x", 1, L"sopilot.net", L"/rank/tweets?range=24h&category=English"},
    {"sina", 0, L"newsapp.sina.cn", L"/api/hotlist"},
    {"hn", 0, L"news.ycombinator.com", L"/"},
};

void Require(bool ok, const char* message = "network_error") {
    if (!ok) throw std::runtime_error(message);
}

// WinHTTP completes one operation at a time on the worker thread's behalf.
// Keep both its read buffer and context alive until HANDLE_CLOSING.
struct Completion {
    Handle ready{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle closed{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::atomic<DWORD> status{}, count{};
    char buffer[16384]{};
    static void CALLBACK Notify(HINTERNET, DWORD_PTR context, DWORD status, void*, DWORD size) {
        if (!context) return;
        auto& state = *reinterpret_cast<Completion*>(context);
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
            SetEvent(state.closed.get());
        } else if (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE ||
                   status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE ||
                   status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE ||
                   status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) {
            state.count = size;
            state.status = status;
            SetEvent(state.ready.get());
        }
    }
};

struct Internet {
    HINTERNET handle;
    Completion* callback = nullptr;
    ~Internet() {
        if (handle && WinHttpCloseHandle(handle) && callback)
            WaitForSingleObject(callback->closed.get(), INFINITE);
    }
    operator HINTERNET() const { return handle; }
};

std::wstring Header(HINTERNET request, DWORD field) {
    wchar_t text[4096]{};
    DWORD size = sizeof(text);
    if (!WinHttpQueryHeaders(request, field, nullptr, text, &size, nullptr)) return {};
    return {text, size / sizeof(wchar_t)};
}

// AIHOT supports short-lived in-memory caching and conditional GET.
struct Conditional {
    std::wstring etag;
    std::string bytes;
    Clock::time_point expires{};
};
std::mutex cacheMutex;
Conditional ai;

void Remember(HINTERNET request, Conditional value) {
    auto policy = Header(request, WINHTTP_QUERY_CACHE_CONTROL);
    std::transform(policy.begin(), policy.end(), policy.begin(), [](wchar_t c) { return std::towlower(c); });
    auto etag = Header(request, WINHTTP_QUERY_ETAG);
    if (!etag.empty() && etag.find_first_of(L"\r\n") == etag.npos) value.etag = etag;
    unsigned long age = 0;
    auto start = policy.find(L"max-age=");
    if (start != policy.npos && policy.find(L"no-cache") == policy.npos)
        age = std::min(86400ul, std::wcstoul(policy.c_str() + start + 8, nullptr, 10));
    value.expires = Clock::now() + std::chrono::seconds(age);
    std::lock_guard lock(cacheMutex);
    ai = policy.find(L"no-store") == policy.npos ? std::move(value) : Conditional{};
}

std::string Download(const Endpoint& site, std::stop_token stop) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(site.timeout);
    std::wstring headers;
    Conditional previous;
    if (site.source == "ai") {
        std::lock_guard lock(cacheMutex);
        if (ai.expires > Clock::now()) return ai.bytes;
        previous = ai;
        if (!previous.etag.empty()) headers = L"If-None-Match: " + previous.etag + L"\r\n";
    }
    if (site.source == "github") headers = L"Accept-Language: en-US\r\n";
    if (site.source == "x") headers = L"Cache-Control: no-store\r\n";
    Internet session{WinHttpOpen(L"ZBox/1.1 (Windows; Hot News Reader)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC)};
    Require(session.handle != nullptr);
    Internet connection{WinHttpConnect(session, site.host, INTERNET_DEFAULT_HTTPS_PORT, 0)};
    Require(connection.handle != nullptr);
    std::wstring route = site.path;
    for (int redirect = 0; redirect <= 3; ++redirect) {
        Require(!stop.stop_requested(), "cancelled");
        Completion signal;
        Require(signal.ready && signal.closed);
        Internet request{WinHttpOpenRequest(connection, L"GET", route.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)};
        Require(request.handle != nullptr);
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION | WINHTTP_DISABLE_COOKIES;
        Require(WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) != FALSE);
        DWORD compression = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
        Require(WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &compression, sizeof(compression)) != FALSE);
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&signal);
        Require(WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) != FALSE);
        Require(WinHttpSetStatusCallback(request, Completion::Notify, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                     WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK);
        request.callback = &signal;
        auto wait = [&](BOOL sent, DWORD expected) {
            Require(sent || GetLastError() == ERROR_IO_PENDING);
            for (;;) {
                Require(!stop.stop_requested(), "cancelled");
                Require(Clock::now() < deadline, "timeout");
                const auto result = WaitForSingleObject(signal.ready.get(), 40);
                if (result == WAIT_TIMEOUT) continue;
                Require(result == WAIT_OBJECT_0 && signal.status == expected);
                return signal.count.load();
            }
        };
        wait(WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()), nullptr, 0, 0, context),
             WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE);
        wait(WinHttpReceiveResponse(request, nullptr), WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE);
        DWORD status = 0, size = sizeof(status);
        Require(WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    nullptr, &status, &size, nullptr) != FALSE);
        if (status == 304 && site.source == "ai" && !previous.bytes.empty()) {
            Remember(request, previous);
            return previous.bytes;
        }
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            route = Header(request, WINHTTP_QUERY_LOCATION);
            const auto origin = std::wstring(L"https://") + site.host;
            if (route.starts_with(origin + L"/")) route.erase(0, origin.size());
            Require(route.starts_with(L"/") && !route.starts_with(L"//") &&
                    route.find_first_of(L"\\\r\n#") == route.npos, "redirect_denied");
            continue;
        }
        Require(status == 200);
        std::string bytes;
        for (;;) {
            const auto n = wait(WinHttpReadData(request, signal.buffer, sizeof(signal.buffer), nullptr),
                                WINHTTP_CALLBACK_STATUS_READ_COMPLETE);
            if (!n) break;
            Require(bytes.size() + n <= limit, "output_too_large");
            bytes.append(signal.buffer, n);
        }
        Require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                    static_cast<int>(bytes.size()), nullptr, 0) > 0, "invalid_data");
        if (site.source == "ai") Remember(request, {L"", bytes});
        return bytes;
    }
    throw std::runtime_error("redirect_denied");
}
}

std::string Fetch(std::string source, int step, std::stop_token stop) {
    Require(!stop.stop_requested(), "cancelled");
    for (const auto& site : sources)
        if (source == site.source && step == site.step) return Download(site, stop);
    throw std::runtime_error("invalid_arguments");
}
}
