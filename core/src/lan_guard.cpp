#include "resound/lan_guard.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <atomic>
#include <string>

namespace resound {

namespace {

std::atomic<uint64_t> g_blocked_non_lan{0};

} // namespace

bool parse_ipv4_literal(std::string_view ip, uint32_t& out_host_order) noexcept {
    if (ip.empty() || ip.size() >= INET_ADDRSTRLEN) {
        return false;
    }
    char buf[INET_ADDRSTRLEN]{};
    for (size_t i = 0; i < ip.size(); ++i) {
        buf[i] = ip[i];
    }
    struct in_addr addr{};
    if (::inet_pton(AF_INET, buf, &addr) != 1) {
        return false;
    }
    out_host_order = ntohl(addr.s_addr);
    return true;
}

bool is_strictly_lan_ipv4(uint32_t h) noexcept {
    const uint8_t a = static_cast<uint8_t>((h >> 24) & 0xFFu);
    const uint8_t b = static_cast<uint8_t>((h >> 16) & 0xFFu);

    // 127.0.0.0/8 loopback (USB ADB reverse tunnel)
    if (a == 127) return true;
    // 10.0.0.0/8 private LAN
    if (a == 10) return true;
    // 172.16.0.0/12 private LAN
    if (a == 172 && b >= 16 && b <= 31) return true;
    // 192.168.0.0/16 private LAN
    if (a == 192 && b == 168) return true;
    // 169.254.0.0/16 link-local (direct Ethernet / USB tether)
    if (a == 169 && b == 254) return true;

    return false;
}

bool is_strictly_lan_ip(std::string_view ip) noexcept {
    uint32_t host_order = 0;
    if (!parse_ipv4_literal(ip, host_order)) {
        return false;
    }
    return is_strictly_lan_ipv4(host_order);
}

bool is_allowed_discovery_dest(std::string_view ip) noexcept {
    if (ip == "255.255.255.255") {
        return true;
    }
    return is_strictly_lan_ip(ip);
}

void apply_lan_only_socket_opts(int fd, bool is_udp) noexcept {
    if (fd < 0) return;
    int ttl = 1;
    ::setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl));
    if (is_udp) {
        unsigned char mttl = 1;
        ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &mttl, sizeof(mttl));
    }
}

void record_blocked_non_lan() noexcept {
    g_blocked_non_lan.fetch_add(1, std::memory_order_relaxed);
}

uint64_t blocked_non_lan_count() noexcept {
    return g_blocked_non_lan.load(std::memory_order_relaxed);
}

void reset_blocked_non_lan_count() noexcept {
    g_blocked_non_lan.store(0, std::memory_order_relaxed);
}

} // namespace resound
