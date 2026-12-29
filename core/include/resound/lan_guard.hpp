#pragma once

#include <cstdint>
#include <string_view>

namespace resound {

// Strict numeric IPv4 parsing without DNS resolution.
bool parse_ipv4_literal(std::string_view ip, uint32_t& out_host_order) noexcept;

// Allows only RFC 1918 private LAN, RFC 3927 link-local, and loopback (USB ADB).
// Rejects public IPs, CGNAT (100.64.0.0/10), multicast, 0.0.0.0, and hostnames.
bool is_strictly_lan_ipv4(uint32_t host_order_ip) noexcept;
bool is_strictly_lan_ip(std::string_view ip) noexcept;

// Broadcast is permitted exclusively for local discovery probes.
bool is_allowed_discovery_dest(std::string_view ip) noexcept;

// Sets IP_TTL=1 (and IP_MULTICAST_TTL=1 for UDP) so traffic cannot cross a router hop.
void apply_lan_only_socket_opts(int fd, bool is_udp) noexcept;

void record_blocked_non_lan() noexcept;
uint64_t blocked_non_lan_count() noexcept;
void reset_blocked_non_lan_count() noexcept;

} // namespace resound
