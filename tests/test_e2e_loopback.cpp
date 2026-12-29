#include "resound/engine.hpp"
#include "resound/loopback_audio.hpp"
#include "resound/transport.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

using namespace resound;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

namespace {

// Single-bin Goertzel DFT magnitude at target_freq_hz on channel 0 of interleaved audio
double goertzel_energy(const std::vector<float>& interleaved, uint8_t ch, uint32_t sr, double target_freq_hz) {
    if (interleaved.size() < static_cast<size_t>(ch) * 480) return 0.0;
    const size_t total_frames = interleaved.size() / ch;
    // Inspect last 9600 frames (~200 ms) where stream has stabilized
    const size_t win = std::min<size_t>(total_frames, 9600);
    const size_t start = total_frames - win;

    constexpr double kTwoPi = 6.28318530717958647692;
    const double omega = kTwoPi * target_freq_hz / static_cast<double>(sr);
    const double coeff = 2.0 * std::cos(omega);
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = 0; i < win; ++i) {
        const double x = interleaved[(start + i) * ch];
        const double s0 = x + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
    return std::sqrt(std::max(0.0, power)) / static_cast<double>(win);
}

bool wait_for(const std::function<bool()>& pred, int timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return pred();
}

int test_duplex(TransportType transport, const char* label) {
    auto srv_audio = std::make_shared<LoopbackAudioBackend>("SrvLoop", 440.0, 0.5f);
    auto cli_audio = std::make_shared<LoopbackAudioBackend>("CliLoop", 880.0, 0.5f);

    ReSoundEngine server(srv_audio);
    ReSoundEngine client(cli_audio);

    const PairingKey key = PairingKey::generate_random();

    ServerConfig sc;
    sc.bind_ip = "127.0.0.1";
    sc.port = 0;
    sc.enable_discovery = false;
    sc.server_name = "TestHost";
    sc.mode = StreamMode::FullDuplex;
    sc.audio.codec = CodecType::Opus;
    sc.audio.frame_ms_x10 = 50;
    sc.audio.latency = LatencyPreset::Low;
    sc.pairing_key = key;
    CHECK(server.start_server(sc), std::string(label) + ": start_server");

    ClientConfig cc;
    cc.host = "127.0.0.1";
    cc.port = server.actual_port();
    cc.transport = transport;
    cc.client_name = "TestPhone";
    cc.mode = StreamMode::FullDuplex;
    cc.audio.codec = CodecType::Opus;
    cc.audio.frame_ms_x10 = 50;
    cc.audio.latency = LatencyPreset::Low;
    cc.pairing_key = key;
    CHECK(client.start_client(cc), std::string(label) + ": start_client");

    CHECK(wait_for([&]() {
        return server.stats().connected && client.stats().connected;
    }, 3000), std::string(label) + ": handshake connected");

    // Let audio flow for ~1.2s so ping/pong & Opus streams stabilize
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));

    const auto ss = server.stats();
    const auto cs = client.stats();
    CHECK(!ss.peers.empty() && !cs.peers.empty(), std::string(label) + ": peer stats present");
    CHECK(ss.peers.front().sas_code == cs.peers.front().sas_code, std::string(label) + ": SAS mismatch");
    CHECK(cs.peers.front().rtt_ms > 0.0 || ss.peers.front().rtt_ms > 0.0, std::string(label) + ": RTT > 0");
    CHECK(cs.peers.front().rx_kbps > 10.0, std::string(label) + ": client rx_kbps > 10");

    // Verify dominant frequencies in both directions!
    const auto cli_rec = cli_audio->take_recorded_samples();
    const double e440 = goertzel_energy(cli_rec, cli_audio->recorded_channels(), SAMPLE_RATE, 440.0);
    const double e880_wrong = goertzel_energy(cli_rec, cli_audio->recorded_channels(), SAMPLE_RATE, 880.0);
    CHECK(e440 > 0.08 && e440 > e880_wrong * 4.0, std::string(label) + ": downlink 440Hz tone clean");

    const auto srv_rec = srv_audio->take_recorded_samples();
    const double e880 = goertzel_energy(srv_rec, srv_audio->recorded_channels(), SAMPLE_RATE, 880.0);
    const double e440_wrong = goertzel_energy(srv_rec, srv_audio->recorded_channels(), SAMPLE_RATE, 440.0);
    CHECK(e880 > 0.08 && e880 > e440_wrong * 4.0, std::string(label) + ": uplink 880Hz mic tone clean");

    client.stop();
    server.stop();
    std::cout << "[PASS] " << label << " (SAS=" << ss.peers.front().sas_code
              << ", RTT=" << ss.peers.front().rtt_ms << "ms, DL=" << e440
              << ", UL=" << e880 << ")\n";
    return 0;
}

} // namespace

int main() {
    // Case 1: UDP Full-Duplex
    if (test_duplex(TransportType::Udp, "E2E UDP Full-Duplex") != 0) return 1;

    // Case 2: TCP Full-Duplex (USB adb reverse tunnel transport)
    if (test_duplex(TransportType::Tcp, "E2E TCP Full-Duplex") != 0) return 1;

    // Case 3: Multi-device fan-out (2 valid clients + 1 wrong-PSK attacker)
    {
        auto srv_audio = std::make_shared<LoopbackAudioBackend>("FanOutSrv", 440.0, 0.5f);
        auto c1_audio = std::make_shared<LoopbackAudioBackend>("FanOutC1", 880.0, 0.3f);
        auto c2_audio = std::make_shared<LoopbackAudioBackend>("FanOutC2", 660.0, 0.3f);
        auto bad_audio = std::make_shared<LoopbackAudioBackend>("BadCli", 220.0, 0.3f);

        ReSoundEngine server(srv_audio);
        ReSoundEngine c1(c1_audio);
        ReSoundEngine c2(c2_audio);
        ReSoundEngine bad(bad_audio);

        const PairingKey key = PairingKey::generate_random();
        const PairingKey wrong_key = PairingKey::generate_random();

        ServerConfig sc;
        sc.bind_ip = "127.0.0.1";
        sc.port = 0;
        sc.discovery_port = 59199;
        sc.enable_discovery = true;
        sc.server_name = "FanOutHost";
        sc.mode = StreamMode::SpeakerOnly;
        sc.pairing_key = key;
        CHECK(server.start_server(sc), "FanOut server start");

        ClientConfig cc;
        cc.host = "127.0.0.1";
        cc.port = server.actual_port();
        cc.transport = TransportType::Udp;
        cc.mode = StreamMode::SpeakerOnly;
        cc.pairing_key = key;
        cc.client_name = "Phone1";
        CHECK(c1.start_client(cc), "Client 1 start");

        cc.client_name = "Phone2";
        CHECK(c2.start_client(cc), "Client 2 start");

        ClientConfig bc = cc;
        bc.client_name = "Attacker";
        bc.pairing_key = wrong_key;
        CHECK(bad.start_client(bc), "Wrong-PSK client launched");

        CHECK(wait_for([&]() {
            return server.stats().peers.size() == 2 && c1.stats().connected && c2.stats().connected;
        }, 3000), "Both valid clients connected");

        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        CHECK(!bad.stats().connected, "Wrong-PSK client rejected");
        CHECK(server.stats().peers.size() == 2, "Only 2 authorized peers on server");

        const double e1 = goertzel_energy(c1_audio->take_recorded_samples(), 2, SAMPLE_RATE, 440.0);
        const double e2 = goertzel_energy(c2_audio->take_recorded_samples(), 2, SAMPLE_RATE, 440.0);
        CHECK(e1 > 0.08 && e2 > 0.08, "Both fan-out clients received 440Hz audio");

        // Case 4: LAN Discovery over loopback
        const auto found = DiscoveryClient::scan(59199, 400, true);
        bool saw_server = false;
        for (const auto& s : found) {
            if (s.name == "FanOutHost" && s.port == server.actual_port()) {
                saw_server = true;
                break;
            }
        }
        CHECK(saw_server, "Discovery found FanOutHost over loopback");

        bad.stop();
        c1.stop();
        c2.stop();
        server.stop();
        std::cout << "[PASS] E2E Multi-Device Fan-Out + Security Rejection + Discovery (e1="
                  << e1 << ", e2=" << e2 << ")\n";
    }

    return 0;
}
