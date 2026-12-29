#pragma once

#include "resound/crypto.hpp"
#include "resound/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace resound {

struct PairingInfo {
    std::string host;
    uint16_t port = DEFAULT_PORT;
    std::string psk_b64_or_pin;
    std::string name;
    StreamMode mode = StreamMode::FullDuplex;
    TransportType transport = TransportType::Udp;
};

std::string url_encode(std::string_view input);
std::string url_decode(std::string_view input);

std::string format_pairing_uri(const PairingInfo& info);
bool parse_pairing_uri(std::string_view uri, PairingInfo& out);

// Returns best local LAN IPv4 address (prefers 192.168/10/172.16-31, skips lo/docker/veth).
std::string detect_local_lan_ip();
std::string get_system_hostname();

// Loads or creates a persistent 256-bit PairingKey at ~/.config/resound/pairing.key (chmod 0600).
PairingKey load_or_create_pairing_key();
bool save_pairing_key(const PairingKey& key);

} // namespace resound
