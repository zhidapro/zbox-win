#include "network_assistant.hpp"
#include "yyjson.h"
#include <atomic>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace zbox::assistant;
using namespace std::chrono_literals;

namespace {
void Expect(bool ok, const char* label) {
    if (!ok) throw std::runtime_error(label);
}
std::atomic<int> lookups = 0, requests = 0, retries = 0;
std::atomic<bool> started = false;
std::string traceIP;
Reply Fixture(const Check& check, Deadline, std::stop_token stop) {
    ++requests;
    auto host = check.host;
    if (host == "api.ip.sb") {
        ++lookups;
        if (check.path == "/geoip/1.1.1.1") {
            std::this_thread::sleep_for(10ms);
            return {200, R"({"ip":"1.1.1.1","isp":"Example","asn":13335,"country_code":"AU","city":"Sydney"})", ""};
        }
        return {200, R"({"ip":"1.1.1.1","isp":"Wrong IP"})", ""};
    }
    if (host == "api-ipv4.ip.sb") return {200, R"({"ip":"2606:4700:4700::1111"})", ""};
    if (host == "www.baidu.com") throw std::runtime_error("timeout");
    if (host == "www.google.com") {
        started = true;
        while (!stop.stop_requested()) std::this_thread::sleep_for(5ms);
        throw std::runtime_error("cancelled");
    }
    if (host == "www.youtube.com" && check.head) return {403, "", ""};
    if (host == "www.facebook.com") return {407, "", ""};
    if (host.ends_with(".ip138.com")) return {200, R"(<a href="/iplookup.php?ip=1.1.1.1&amp;action=2">)", ""};
    if (host == "my.ip.cn") return {200, "IP：1.1.1.1  other 8.8.8.8", ""};
    if (host == "api.ipinfo.io") return {200, "  1.1.1.1\n", ""};
    if (host == "x.com" && check.path == "/" && check.head) return {302, "", ""};
    if (host == "api.bilibili.com" && check.path == "/x/web-interface/zone") return {200, R"({"code":0,"data":{"addr":"1.1.1.1"}})", ""};
    if (host == "www.zhihu.com" && check.header == "x-request-ip") {
        if (check.head) ++retries;
        return {200, "", check.head ? "1.1.1.1" : "127.0.0.1"};
    }
    if (host == "www.163.com" && check.header == "cdn-user-ip") return {200, "", "1.1.1.1"};
    if (host == "www.sogou.com") return {200, "window.lead_ip = '1.1.1.1';" + std::string(20000,' '), ""};
    if (host == "chat.deepseek.com") return {200, R"(<meta name="ip" content="1.1.1.1">)", ""};
    if (host == "r.inews.qq.com") return {200, R"({"ret":0,"ip":"1.1.1.1"})", ""};
    if (host == "www.taobao.com") return {200, R"(ipCallback({ ip: "1.1.1.1" });)", ""};
    if (host.ends_with(".dns-detect.alicdn.com") && check.path.ends_with("?cb=networkTest"))
        return {200, R"(networkTest({"retCode":200,"content":{"ldns":"8.8.8.8","localIp":"1.1.1.1"}}))", ""};
    if (host == "www.cloudflare.com") return {200, "h=www.cloudflare.com\nip=1.1.1.1\n", ""};
    if (host == "discord.com") return {200, "h=discord.com\nip=1.1.1.1\n" + std::string(20000,' '), ""};
    if (host == "medium.com") return {200, "h=x.com\nip=1.1.1.1\n", ""};
    if (host == "grok.com") return {200, "h=grok.com\r\nip=2606:4700:4700:0:0:0:0:1111\r\nloc=US\r\n", ""};
    if ((host == "claude.ai" || host == "x.com") && check.path.starts_with("/cdn-cgi/trace?zbox="))
        return {200, "h=" + host + "\nip=" + traceIP + "\n", ""};
    return {500, "", ""};
}

std::string Call(const std::string& json) {
    return Request({}, json, {}, Fixture);
}
void Reject(const std::string& json) {
    try { Call(json); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid request accepted");
}
void Begin(const std::string& page, const std::string& ids, int generation = 1) {
    Call("{\"action\":\"begin\",\"page\":\"" + page + "\",\"batch\":" + std::to_string(generation)
        + ",\"timeout\":5,\"ids\":[" + ids + "]}");
}
std::string Probe(const std::string& id, const std::string& page = "split", int generation = 1) {
    return Call("{\"action\":\"probe\",\"page\":\"" + page + "\",\"batch\":" + std::to_string(generation)
        + ",\"id\":\"" + id + "\"}");
}
void End(const std::string& page, int generation = 1) {
    Call("{\"action\":\"end\",\"page\":\"" + page + "\",\"batch\":" + std::to_string(generation) + "}");
}
}

int wmain(int argc, wchar_t* argv[]) {
    try {
        Expect(argc == 2, "missing app root");
        auto catalog = Request(argv[1], R"({"action":"ready"})", {}, Fixture);
        auto doc = yyjson_read(catalog.data(), catalog.size(), 0);
        auto root = yyjson_doc_get_root(doc);
        Expect(yyjson_arr_size(yyjson_obj_get(root, "sites")) == 100, "catalog size");
        Expect(yyjson_arr_size(yyjson_obj_get(root, "connectivity")) == 8, "connectivity size");
        auto timing = yyjson_arr_size(yyjson_obj_get(root, "timingOnly"));
        Expect(timing > 0 && timing <= 65, "timing-only count");
        yyjson_doc_free(doc);
        Reject("{}");
        for (std::string ids : {"", "\"r1\",\"r1\"", "\"local\"", "\"r100\"", "\"r01\"", "\"https://localhost\"", "\"r1\\u0000x\""})
            Reject("{\"action\":\"begin\",\"page\":\"split\",\"timeout\":3,\"batch\":1,\"ids\":[" + ids + "]}");
        Reject(R"({"action":"begin","page":"home","timeout":3,"batch":1,"ids":["r1"]})");
        Reject(R"({"action":"begin","page":"home","timeout":3,"batch":1,"ids":["s0"],"url":"https://example.com"})");
        Expect(requests == 0, "request before opt-in");
        Begin("home", R"("local","v4","s0","s1","s2","s3","l5")");
        auto local = Probe("local","home");
        Expect(requests == 0 && (local.find("\"local\"") != local.npos || local.find("noLocalIP") != local.npos), "local IP");
        Expect(Probe("v4","home").find("invalid") != std::string::npos, "IPv6 must not appear as public IPv4");
        for (auto id : {"s0","s1","s2","s3"}) Expect(Probe(id,"home").find("1.1.1.1") != std::string::npos, id);
        Expect(Probe("l5","home").starts_with("{\"ms\":"), "same-host HEAD response");
        Expect(lookups == 1, "one lookup per exit");
        End("home");

        Begin("split", R"("r0","r2","r3","r7","r9","r13","r16","r19","r20","r21","r42","r75","r84","r85","r86","r88")");
        traceIP = "1.1.1.1";
        auto first = std::async(std::launch::async, [] {return Probe("r16");});
        auto second = Probe("r19");
        Expect(first.get().find("AS13335") != std::string::npos && second.find("Example") != second.npos && lookups == 2,
               "shared lookup");
        Expect(Probe("r0").find("timeout") != std::string::npos, "timeout");
        for (auto id : {"r2","r9","r13","r21","r84","r85","r86","r88"}) Expect(Probe(id).find("1.1.1.1") != std::string::npos, id);
        Expect(retries == 1, "same-host HEAD retry");
        for (auto id : {"r3","r20","r42"}) Expect(Probe(id).find("noIP") != std::string::npos, id);
        Expect(Probe("r7").find("failed") != std::string::npos, "proxy authentication is not reachability");
        auto ipv6 = Probe("r75");
        Expect(ipv6.find("2606:4700:4700::1111") != ipv6.npos && ipv6.find("Wrong IP") == ipv6.npos &&
            ipv6.find("\"countryCode\":\"US\"") != ipv6.npos, "IPv6 and GeoIP isolation");
        Reject(R"({"action":"probe","page":"split","batch":1,"id":"r75"})");
        Reject(R"({"action":"probe","page":"split","batch":1,"id":"r5"})");
        End("split");

        auto previous = lookups.load();
        for (auto address : {"127.0.0.1","10.1.1.1","100.64.0.1","169.254.169.254","192.0.2.5","192.168.1.4","172.16.8.4",
            "198.18.1.1","198.51.100.1","203.0.113.42","224.0.0.4","::1","fe80::1","::ffff:1.1.1.1","2001:db8::1",
            "1.1.1.1\nip=8.8.8.8","8.8.8.8:443","8.8.8.8/24","8.8.8.8,1.1.1.1","1.1.1.1\nh=x.com"}) {
            traceIP = address;
            Begin("split", "\"r16\"");
            Expect(Probe("r16").find("noIP") != std::string::npos, address);
            End("split");
        }
        Expect(previous == lookups, "invalid IP must not be geolocated");

        Begin("split", "\"r1\"");
        auto waiting = std::async(std::launch::async, [] {
            try { Probe("r1"); } catch (const std::runtime_error& e) { return std::string_view(e.what()) == "cancelled"; }
            return false;
        });
        auto deadline = std::chrono::steady_clock::now() + 1s;
        while (!started && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(2ms);
        Begin("split", "\"r0\"", 2);
        End("split", 1);
        Expect(started && waiting.get(), "cancellation");
        Expect(Probe("r0","split",2).find("timeout") != std::string::npos, "late end must not affect new batch");
        End("split", 2);
        std::cout << "Network Assistant offline checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
