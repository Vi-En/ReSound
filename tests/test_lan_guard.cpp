#include "resound/engine.hpp"
#include "resound/lan_guard.hpp"
#include "resound/loopback_audio.hpp"
#include "resound/pairing.hpp"
#include "resound/transport.hpp"

#include <iostream>
#include <memory>

using namespace resound;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main() {
    reset_blocked_non_lan_count();

    // Allowed private / link-local / loopback ranges
    CHECK(is_strictly_lan_ip("127.0.0.1"), "127.0.0.1 allowed");
    CHECK(is_strictly_lan_ip("10.0.0.1"), "10.0.0.1 allowed");
    CHECK(is_strictly_lan_ip("172.16.0.1"), "172.16.0.1 allowed");
    CHECK(is_strictly_lan_ip("172.31.255.254"), "172.31.255.254 allowed");
    CHECK(is_strictly_lan_ip("192.168.1.50"), "192.168.1.50 allowed");
    CHECK(is_strictly_lan_ip("169.254.1.2"), "169.254.1.2 allowed");

    // Rejected public, CGNAT, broadcast, unspecified, and domain names
    CHECK(!is_strictly_lan_ip("8.8.8.8"), "8.8.8.8 rejected");
    CHECK(!is_strictly_lan_ip("1.1.1.1"), "1.1.1.1 rejected");
    CHECK(!is_strictly_lan_ip("93.184.216.34"), "93.184.216.34 rejected");
    CHECK(!is_strictly_lan_ip("100.64.0.1"), "CGNAT 100.64.0.1 rejected");
    CHECK(!is_strictly_lan_ip("172.15.255.255"), "172.15.255.255 rejected");
    CHECK(!is_strictly_lan_ip("172.32.0.1"), "172.32.0.1 rejected");
    CHECK(!is_strictly_lan_ip("192.169.0.1"), "192.169.0.1 rejected");
    CHECK(!is_strictly_lan_ip("0.0.0.0"), "0.0.0.0 rejected");
    CHECK(!is_strictly_lan_ip("255.255.255.255"), "broadcast rejected for normal traffic");
    CHECK(!is_strictly_lan_ip("example.com"), "hostname rejected");
    CHECK(!is_strictly_lan_ip("localhost"), "non-numeric hostname rejected");

    // UDP send_to refuses public IP
    UdpSocket udp;
    CHECK(udp.bind(0, false, "127.0.0.1"), "UDP loopback bind");
    const uint8_t payload[4] = {1, 2, 3, 4};
    uint64_t before = blocked_non_lan_count();
    CHECK(!udp.send_to(Endpoint{"8.8.8.8", 59100}, payload, sizeof(payload)), "UDP send to 8.8.8.8 blocked");
    CHECK(blocked_non_lan_count() == before + 1, "UDP block counter incremented");

    // TCP connect refuses public IP and domain names immediately without DNS
    TcpConnection tcp;
    before = blocked_non_lan_count();
    CHECK(!tcp.connect_nonblocking("8.8.8.8", 59100, 100), "TCP connect to 8.8.8.8 blocked");
    CHECK(!tcp.connect_nonblocking("example.com", 59100, 100), "TCP connect to example.com blocked");
    CHECK(blocked_non_lan_count() == before + 2, "TCP block counter incremented");

    // Pairing URI rejects non-LAN host and accepts LAN host
    PairingInfo parsed;
    CHECK(!parse_pairing_uri("resound://pair?host=8.8.8.8&port=59100&psk=123456", parsed),
          "URI with 8.8.8.8 rejected");
    CHECK(!parse_pairing_uri("resound://pair?host=example.com&port=59100&psk=123456", parsed),
          "URI with example.com rejected");
    CHECK(parse_pairing_uri("resound://pair?host=192.168.1.10&port=59100&psk=123456", parsed),
          "URI with 192.168.1.10 accepted");

    // Engine client refuses public IP immediately
    auto audio = std::make_shared<LoopbackAudioBackend>("LanGuardLoop", 440.0, 0.2f);
    ReSoundEngine engine(audio);
    ClientConfig cc;
    cc.host = "1.1.1.1";
    cc.port = 59100;
    cc.transport = TransportType::Udp;
    cc.pairing_key = PairingKey::generate_random();
    before = blocked_non_lan_count();
    CHECK(!engine.start_client(cc), "Engine client refuses 1.1.1.1");
    CHECK(blocked_non_lan_count() == before + 1, "Engine block counter incremented");
    CHECK(engine.stats().blocked_non_lan_packets == blocked_non_lan_count(), "Stats exposes block counter");

    std::cout << "[PASS] test_lan_guard (strict RFC1918/link-local/loopback, UDP/TCP/URI/engine blocked="
              << blocked_non_lan_count() << ")\n";
    return 0;
}
