#include "resound/pairing.hpp"
#include "resound/lan_guard.hpp"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace resound {

namespace {

std::filesystem::path config_key_path() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0] != '\0') {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        base = (home && home[0] != '\0') ? std::filesystem::path(home) / ".config" : std::filesystem::path(".");
    }
    return base / "resound" / "pairing.key";
}

int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool is_private_lan_ip(uint32_t host_order_ip) noexcept {
    return is_strictly_lan_ipv4(host_order_ip);
}

} // namespace

std::string url_encode(std::string_view input) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size() * 3);
    for (unsigned char c : input) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string url_decode(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2 < input.size()) {
            const int hi = hex_val(input[i + 1]);
            const int lo = hex_val(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        } else if (input[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(input[i]);
    }
    return out;
}

std::string format_pairing_uri(const PairingInfo& info) {
    std::ostringstream oss;
    oss << "resound://pair?host=" << url_encode(info.host)
        << "&port=" << info.port
        << "&psk=" << url_encode(info.psk_b64_or_pin);
    if (!info.name.empty()) {
        oss << "&name=" << url_encode(info.name);
    }
    oss << "&mode=" << to_string(info.mode)
        << "&transport=" << to_string(info.transport);
    return oss.str();
}

bool parse_pairing_uri(std::string_view uri, PairingInfo& out) {
    constexpr std::string_view kPrefix = "resound://pair?";
    if (uri.size() <= kPrefix.size() || uri.substr(0, kPrefix.size()) != kPrefix) {
        return false;
    }

    PairingInfo parsed;
    std::string_view query = uri.substr(kPrefix.size());
    while (!query.empty()) {
        const size_t amp = query.find('&');
        const std::string_view pair = (amp == std::string_view::npos) ? query : query.substr(0, amp);
        const size_t eq = pair.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view k = pair.substr(0, eq);
            const std::string v = url_decode(pair.substr(eq + 1));
            if (k == "host") {
                parsed.host = v;
            } else if (k == "port") {
                try {
                    const int p = std::stoi(v);
                    if (p < 1 || p > 65535) return false;
                    parsed.port = static_cast<uint16_t>(p);
                } catch (...) {
                    return false;
                }
            } else if (k == "psk") {
                parsed.psk_b64_or_pin = v;
            } else if (k == "name") {
                parsed.name = v;
            } else if (k == "mode") {
                if (v == "speaker") parsed.mode = StreamMode::SpeakerOnly;
                else if (v == "mic") parsed.mode = StreamMode::MicOnly;
                else parsed.mode = StreamMode::FullDuplex;
            } else if (k == "transport") {
                parsed.transport = (v == "tcp") ? TransportType::Tcp : TransportType::Udp;
            }
        }
        if (amp == std::string_view::npos) break;
        query.remove_prefix(amp + 1);
    }

    if (parsed.host.empty() || parsed.psk_b64_or_pin.empty()) {
        return false;
    }
    if (!is_strictly_lan_ip(parsed.host)) {
        record_blocked_non_lan();
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::string detect_local_lan_ip() {
    struct ifaddrs* ifaddr = nullptr;
    if (getifaddrs(&ifaddr) != 0) {
        return "127.0.0.1";
    }

    std::string best_private;

    for (struct ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
        if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) continue;

        const std::string ifname = ifa->ifa_name ? ifa->ifa_name : "";
        if (ifname.rfind("docker", 0) == 0 ||
            ifname.rfind("veth", 0) == 0 ||
            ifname.rfind("virbr", 0) == 0 ||
            ifname.rfind("br-", 0) == 0) {
            continue;
        }

        const auto* sin = reinterpret_cast<const struct sockaddr_in*>(ifa->ifa_addr);
        char buf[INET_ADDRSTRLEN]{};
        if (!inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) continue;

        const uint32_t hip = ntohl(sin->sin_addr.s_addr);
        if (is_private_lan_ip(hip)) {
            if (best_private.empty() ||
                ifname.rfind("wl", 0) == 0 ||
                ifname.rfind("en", 0) == 0 ||
                ifname.rfind("eth", 0) == 0) {
                best_private = buf;
            }
        }
    }

    freeifaddrs(ifaddr);
    if (!best_private.empty()) return best_private;
    return "127.0.0.1";
}

std::string get_system_hostname() {
    char buf[128]{};
    if (gethostname(buf, sizeof(buf) - 1) == 0 && buf[0] != '\0') {
        return std::string(buf);
    }
    return "ReSound-Host";
}

PairingKey load_or_create_pairing_key() {
    const auto path = config_key_path();
    std::ifstream in(path);
    if (in.is_open()) {
        std::string line;
        std::getline(in, line);
        if (line.size() >= 16) {
            return PairingKey::from_secret_string(line);
        }
    }
    PairingKey key = PairingKey::generate_random();
    save_pairing_key(key);
    return key;
}

bool save_pairing_key(const PairingKey& key) {
    try {
        const auto path = config_key_path();
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::trunc);
        if (!out.is_open()) return false;
        out << key.to_base64url() << "\n";
        out.close();
        ::chmod(path.c_str(), S_IRUSR | S_IWUSR); // 0600
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace resound
