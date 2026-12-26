#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "computer_info.hpp"
#include "user_models.hpp"

namespace zbox::computer_info {
namespace {
using models::Quote;

// Consider VPN routes too, so a physical link is never labelled primary
// simply because the actual default interface is hidden.
const IP_ADAPTER_ADDRESSES* Primary(const IP_ADAPTER_ADDRESSES* list) {
    PMIB_IPFORWARD_TABLE2 routes{};
    if (GetIpForwardTable2(AF_UNSPEC, &routes) != NO_ERROR) return nullptr;
    std::pair<bool, uint64_t> best{true, UINT64_MAX};
    const IP_ADAPTER_ADDRESSES* result{};
    for (ULONG i = 0; i < routes->NumEntries; ++i) {
        const auto& route = routes->Table[i];
        if (route.DestinationPrefix.PrefixLength || !route.ValidLifetime || route.Loopback) continue;
        const bool v6 = route.DestinationPrefix.Prefix.si_family == AF_INET6;
        for (auto link = list; link; link = link->Next) {
            if (link->Luid.Value != route.InterfaceLuid.Value || link->OperStatus != IfOperStatusUp) continue;
            const uint64_t metric = v6 ? link->Ipv6Metric : link->Ipv4Metric;
            const auto rank = std::pair{v6, metric + route.Metric};
            if (rank < best) { best = rank; result = link; }
        }
    }
    FreeMibTable(routes);
    return result;
}

enum class Use { Host, Gateway, DNS };
std::string Address(const SOCKET_ADDRESS& socket, Use use) {
    const auto addr = socket.lpSockaddr;
    if (!addr) return {};
    char text[INET6_ADDRSTRLEN]{};
    if (addr->sa_family == AF_INET) {
        const auto& value = reinterpret_cast<const SOCKADDR_IN*>(addr)->sin_addr;
        const auto ip = ntohl(value.s_addr);
        const auto first = ip >> 24;
        if (!first || first >= 224 || (use != Use::DNS && (first == 127 || (ip >> 16) == 0xa9fe))) return {};
        InetNtopA(AF_INET, &value, text, sizeof(text));
    } else if (addr->sa_family == AF_INET6) {
        const auto& value = reinterpret_cast<const SOCKADDR_IN6*>(addr)->sin6_addr;
        if (IN6_IS_ADDR_UNSPECIFIED(&value) || IN6_IS_ADDR_MULTICAST(&value) || IN6_IS_ADDR_V4MAPPED(&value)
            || (use != Use::DNS && IN6_IS_ADDR_LOOPBACK(&value))
            || (use == Use::Host && IN6_IS_ADDR_LINKLOCAL(&value))) return {};
        InetNtopA(AF_INET6, &value, text, sizeof(text));
    }
    return text;
}

SOCKADDR_INET NativeAddress(const SOCKADDR* address) {
    SOCKADDR_INET result{};
    if (address->sa_family == AF_INET) result.Ipv4 = *reinterpret_cast<const SOCKADDR_IN*>(address);
    else result.Ipv6 = *reinterpret_cast<const SOCKADDR_IN6*>(address);
    return result;
}

// Query the local routing table only. Never send a probe to the gateway.
std::string GatewaySource(const IP_ADAPTER_ADDRESSES& link, ADDRESS_FAMILY family) {
    for (auto router = link.FirstGatewayAddress; router; router = router->Next) {
        if (Address(router->Address, Use::Gateway).empty() || router->Address.lpSockaddr->sa_family != family) continue;
        auto destination = NativeAddress(router->Address.lpSockaddr);
        auto luid = link.Luid;
        MIB_IPFORWARD_ROW2 route{};
        SOCKADDR_INET source{};
        if (GetBestRoute2(&luid, 0, nullptr, &destination, 0, &route, &source) == NO_ERROR)
            return Address({reinterpret_cast<SOCKADDR*>(&source), sizeof(source)}, Use::Host);
    }
    return {};
}

const IP_ADAPTER_UNICAST_ADDRESS* Source(const IP_ADAPTER_ADDRESSES& link, ADDRESS_FAMILY family) {
    const IP_ADAPTER_UNICAST_ADDRESS* first{};
    std::string preferred;
    for (auto addr = link.FirstUnicastAddress; addr; addr = addr->Next) {
        const auto socket = addr->Address.lpSockaddr;
        if (!socket || socket->sa_family != family || addr->DadState != IpDadStatePreferred) continue;
        auto ip = Address(addr->Address, Use::Host);
        if (ip.empty()) continue;
        MIB_UNICASTIPADDRESS_ROW row{};
        row.InterfaceLuid = link.Luid;
        row.Address = NativeAddress(socket);
        if (GetUnicastIpAddressEntry(&row) != NO_ERROR || row.SkipAsSource || row.DadState != IpDadStatePreferred) continue;
        if (!first) { first = addr; continue; }
        if (preferred.empty()) {
            preferred = GatewaySource(link, family);
            if (preferred.empty()) break;
        }
        if (ip == preferred) return addr;
    }
    return first;
}

std::string Interface(const IP_ADAPTER_ADDRESSES& link, bool primary) {
    const bool wifi = link.IfType == IF_TYPE_IEEE80211;
    if ((!wifi && link.IfType != IF_TYPE_ETHERNET_CSMACD) || link.OperStatus != IfOperStatusUp) return {};
    MIB_IF_ROW2 row{};
    row.InterfaceLuid = link.Luid;
    if (GetIfEntry2(&row) != NO_ERROR || !row.InterfaceAndOperStatusFlags.HardwareInterface) return {};

    // Keep address, prefix and resolver data on their originating adapter.
    std::string ipv4, ipv6, fields;
    for (auto addr : {Source(link, AF_INET), Source(link, AF_INET6)}) {
        if (!addr) continue;
        auto ip = Address(addr->Address, Use::Host);
        const auto prefix = addr->OnLinkPrefixLength;
        if (addr->Address.lpSockaddr->sa_family == AF_INET) {
            ipv4 = ip;
            fields += ",\"ipv4\":" + Quote(ip);
            if (addr->PrefixOrigin == IpPrefixOriginDhcp) fields += ",\"method\":\"DHCP\"";
            if (addr->PrefixOrigin == IpPrefixOriginManual) fields += ",\"method\":\"Manual\"";
            if (prefix && prefix <= 32) {
                IN_ADDR mask{};
                mask.s_addr = htonl(0xffffffffu << (32 - prefix));
                char text[INET_ADDRSTRLEN]{};
                if (InetNtopA(AF_INET, &mask, text, sizeof(text))) fields += ",\"mask\":" + Quote(text);
            }
        } else {
            ipv6 = ip;
            fields += ",\"ipv6\":" + Quote(ip);
            if (prefix <= 128) fields += ",\"prefixLength\":" + std::to_string(prefix);
        }
    }
    if (ipv4.empty() && ipv6.empty()) return {};
    for (auto router = link.FirstGatewayAddress; router; router = router->Next) {
        auto ip = Address(router->Address, Use::Gateway);
        if (ip.empty() || ip == ipv4 || ip == ipv6) continue;
        if (router->Address.lpSockaddr->sa_family != (ipv4.empty() ? AF_INET6 : AF_INET)) continue;
        fields += ",\"gateway\":" + Quote(ip);
        break;
    }
    std::string dns;
    for (auto server = link.FirstDnsServerAddress; server; server = server->Next) {
        auto ip = Address(server->Address, Use::DNS);
        if (ip.empty()) continue;
        if (!dns.empty()) dns += ',';
        dns += Quote(ip);
    }
    const auto mac = link.PhysicalAddress;
    if (link.PhysicalAddressLength == 6 && std::any_of(mac, mac + 6, [](BYTE b) { return b != 0; })) {
        char text[18]{};
        sprintf_s(text, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        fields += ",\"mac\":" + Quote(text);
    }
    if (link.Mtu) fields += ",\"mtu\":" + std::to_string(link.Mtu);
    return "{\"name\":" + Quote(Utf8(row.Alias)) + ",\"kind\":" + Quote(wifi ? "wifi" : "ethernet")
        + ",\"isPrimary\":" + (primary ? "true" : "false") + ",\"dns\":[" + dns + "]" + fields + "}";
}
}

std::string Network(std::stop_token stop) {
    constexpr ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
    std::vector<BYTE> data;
    ULONG size = 16384, status = ERROR_BUFFER_OVERFLOW;
    PIP_ADAPTER_ADDRESSES list{};
    for (int i = 0; i < 3 && status == ERROR_BUFFER_OVERFLOW && size <= 4 * 1024 * 1024; ++i) {
        if (stop.stop_requested()) return {};
        data.resize(size);
        list = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(data.data());
        status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, list, &size);
    }
    if (status == ERROR_NO_DATA) return "{\"interfaces\":[]}";
    if (status != NO_ERROR || stop.stop_requested()) return {};
    auto primary = Primary(list);
    std::string interfaces;
    for (auto link = list; link; link = link->Next) {
        if (stop.stop_requested()) return {};
        auto item = Interface(*link, link == primary);
        if (item.empty()) continue;
        if (interfaces.empty()) interfaces = item;
        else if (link == primary) interfaces = item + ',' + interfaces;
        else interfaces += ',' + item;
    }
    return "{\"interfaces\":[" + interfaces + "]}";
}
}
