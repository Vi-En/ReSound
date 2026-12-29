#include "resound/crypto.hpp"
#include "resound/denoiser.hpp"
#include "resound/engine.hpp"
#include "resound/pairing.hpp"
#include "resound/transport.hpp"
#include "linux_audio_factory.hpp"

#include <qrencode.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace {

std::atomic<bool> g_stop_requested{false};

void handle_signal(int) {
    g_stop_requested.store(true, std::memory_order_release);
}

void print_terminal_qr(const std::string& text) {
    QRcode* qr = QRcode_encodeString(text.c_str(), 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    if (!qr) {
        std::cerr << "Failed to generate QR code.\n";
        return;
    }

    const int w = qr->width;
    const int margin = 2;
    const int total = w + margin * 2;

    auto is_dark = [&](int x, int y) -> bool {
        const int rx = x - margin;
        const int ry = y - margin;
        if (rx < 0 || ry < 0 || rx >= w || ry >= w) return false;
        return (qr->data[ry * w + rx] & 1) != 0;
    };

    // Use inverted colors for dark terminals (white quiet zone, dark modules)
    for (int y = 0; y < total; y += 2) {
        for (int x = 0; x < total; ++x) {
            const bool top = is_dark(x, y);
            const bool bot = (y + 1 < total) ? is_dark(x, y + 1) : false;
            if (!top && !bot) {
                std::cout << "█";
            } else if (!top && bot) {
                std::cout << "▀";
            } else if (top && !bot) {
                std::cout << "▄";
            } else {
                std::cout << " ";
            }
        }
        std::cout << "\n";
    }
    QRcode_free(qr);
}

resound::StreamMode parse_mode(const std::string& s) {
    if (s == "speaker") return resound::StreamMode::SpeakerOnly;
    if (s == "mic") return resound::StreamMode::MicOnly;
    return resound::StreamMode::FullDuplex;
}

resound::CodecType parse_codec(const std::string& s) {
    if (s == "pcm16") return resound::CodecType::Pcm16;
    if (s == "pcm32f" || s == "float32") return resound::CodecType::Pcm32F;
    return resound::CodecType::Opus;
}

resound::LatencyPreset parse_latency(const std::string& s) {
    if (s == "ultra" || s == "ultralow") return resound::LatencyPreset::UltraLow;
    if (s == "balanced") return resound::LatencyPreset::Balanced;
    if (s == "stable") return resound::LatencyPreset::Stable;
    return resound::LatencyPreset::Low;
}

uint8_t parse_frame_ms(const std::string& s) {
    if (s == "2.5") return 25;
    if (s == "10") return 100;
    if (s == "20") return 200;
    return 50;
}

void print_usage() {
    std::cout
        << "ReSound v" << resound::VERSION_STRING
        << " — LAN-only encrypted audio streaming\n\n"
        << "Usage: resound-cli <command> [options]\n\n"
        << "Commands:\n"
        << "  server                Start encrypted multi-client audio host (UDP + TCP)\n"
        << "  client                Connect to a ReSound host as speaker/mic/headset\n"
        << "  discover              Scan LAN for ReSound hosts\n"
        << "  qr                    Show persistent pairing URI and terminal QR code\n"
        << "  devices               Inspect available Linux audio backends\n\n"
        << "Server/Client options:\n"
        << "  --host <ip>           Host IP (client mode)\n"
        << "  --port <port>         Port (default: 59100)\n"
        << "  --tcp                 Use framed TCP transport (for adb reverse USB cable)\n"
        << "  --uri <resound://...>   Connect using a pairing URI (client mode)\n"
        << "  --psk <key|pin>       Pairing key (base64url) or passphrase/PIN\n"
        << "  --mode <m>            speaker | mic | duplex (default: duplex)\n"
        << "  --capture <src>       monitor | virtual-sink (server, default: monitor)\n"
        << "  --codec <c>           opus | pcm16 | pcm32f (default: opus)\n"
        << "  --frame-ms <ms>       2.5 | 5 | 10 | 20 (default: 5)\n"
        << "  --bitrate <kbps>      Opus bitrate 32..510 (default: 192)\n"
        << "  --latency <preset>    ultra | low | balanced | stable (default: low)\n"
        << "  --rnnoise             Enable AI microphone noise suppression (RNNoise)\n"
        << "  --backend <b>         auto | pipewire | pulse | null (default: auto)\n"
        << "  --name <label>        Custom device display name\n"
        << "  --qr                  Print terminal QR code when server starts\n"
        << "  -v, --version         Show version\n"
        << "  -h, --help            Show this help message\n";
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_usage();
        return 0;
    }

    const std::string cmd = argv[1];
    if (cmd == "-h" || cmd == "--help" || cmd == "help") {
        print_usage();
        return 0;
    }
    if (cmd == "-v" || cmd == "--version" || cmd == "version") {
        std::cout << "ReSound " << resound::VERSION_STRING
                  << " (Opus + libsodium XChaCha20-Poly1305"
                  << (resound::RnnoiseDenoiser::is_supported() ? " + RNNoise" : "")
                  << ")\n";
        return 0;
    }

    if (cmd == "devices") {
        std::cout << "Audio Backend Detection:\n"
                  << "  PipeWire:   " << (resound::is_pipewire_available() ? "available (preferred)" : "not running") << "\n"
                  << "  PulseAudio: " << (resound::is_pulseaudio_available() ? "available (fallback)" : "not running") << "\n"
                  << "  RNNoise:    " << (resound::RnnoiseDenoiser::is_supported() ? "enabled" : "disabled") << "\n"
                  << "  LAN IP:     " << resound::detect_local_lan_ip() << "\n"
                  << "  Hostname:   " << resound::get_system_hostname() << "\n";
        return 0;
    }

    if (cmd == "discover") {
        uint16_t disc_port = resound::DISCOVERY_PORT;
        for (int i = 2; i + 1 < argc; ++i) {
            if (std::string(argv[i]) == "--discovery-port") {
                disc_port = static_cast<uint16_t>(std::stoi(argv[++i]));
            }
        }
        std::cout << "Scanning LAN for ReSound servers (port " << disc_port << ")...\n";
        const auto servers = resound::DiscoveryClient::scan(disc_port, 700, true);
        if (servers.empty()) {
            std::cout << "No servers found.\n";
            return 0;
        }
        std::printf("%-22s %-22s %-12s %-10s %s\n", "NAME", "ADDRESS", "BACKEND", "KEY FP", "MODES");
        for (const auto& s : servers) {
            const std::string addr = s.host + ":" + std::to_string(s.port);
            std::string modes;
            if (s.supported_modes & resound::MODE_FLAG_SPEAKER) modes += "speaker ";
            if (s.supported_modes & resound::MODE_FLAG_MIC) modes += "mic ";
            if (s.supported_modes & resound::MODE_FLAG_DUPLEX) modes += "duplex";
            std::printf("%-22s %-22s %-12s %-10s %s\n",
                        s.name.c_str(), addr.c_str(), s.backend.c_str(),
                        s.key_fingerprint.c_str(), modes.c_str());
        }
        return 0;
    }

    if (cmd == "qr") {
        uint16_t port = resound::DEFAULT_PORT;
        std::string host = resound::detect_local_lan_ip();
        resound::StreamMode mode = resound::StreamMode::FullDuplex;
        resound::PairingKey key = resound::load_or_create_pairing_key();

        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--port" && i + 1 < argc) port = static_cast<uint16_t>(std::stoi(argv[++i]));
            else if (arg == "--host" && i + 1 < argc) host = argv[++i];
            else if (arg == "--mode" && i + 1 < argc) mode = parse_mode(argv[++i]);
            else if (arg == "--psk" && i + 1 < argc) key = resound::PairingKey::from_secret_string(argv[++i]);
            else if (arg == "--rotate") {
                key = resound::PairingKey::generate_random();
                resound::save_pairing_key(key);
            }
        }

        resound::PairingInfo info;
        info.host = host;
        info.port = port;
        info.psk_b64_or_pin = key.to_base64url();
        info.name = resound::get_system_hostname();
        info.mode = mode;
        info.transport = resound::TransportType::Udp;

        const std::string uri = resound::format_pairing_uri(info);
        std::cout << "ReSound Pairing URI (key fp: " << key.fingerprint_hex() << "):\n"
                  << uri << "\n\n";
        print_terminal_qr(uri);
        return 0;
    }

    std::string host;
    uint16_t port = resound::DEFAULT_PORT;
    bool use_tcp = false;
    std::string uri_str;
    std::string psk_str;
    std::string backend_pref = "auto";
    std::string name;
    bool show_qr = false;
    resound::StreamMode mode = resound::StreamMode::FullDuplex;
    resound::CaptureSource capture_src = resound::CaptureSource::SystemMonitor;
    resound::AudioConfig audio_cfg;

    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--host" && i + 1 < argc) host = argv[++i];
        else if (arg == "--port" && i + 1 < argc) port = static_cast<uint16_t>(std::stoi(argv[++i]));
        else if (arg == "--tcp") use_tcp = true;
        else if (arg == "--uri" && i + 1 < argc) uri_str = argv[++i];
        else if (arg == "--psk" && i + 1 < argc) psk_str = argv[++i];
        else if (arg == "--mode" && i + 1 < argc) mode = parse_mode(argv[++i]);
        else if (arg == "--capture" && i + 1 < argc) {
            const std::string v = argv[++i];
            capture_src = (v == "virtual-sink") ? resound::CaptureSource::VirtualSpeakerSink
                                                : resound::CaptureSource::SystemMonitor;
        } else if (arg == "--codec" && i + 1 < argc) audio_cfg.codec = parse_codec(argv[++i]);
        else if (arg == "--frame-ms" && i + 1 < argc) audio_cfg.frame_ms_x10 = parse_frame_ms(argv[++i]);
        else if (arg == "--bitrate" && i + 1 < argc) audio_cfg.opus_bitrate = static_cast<uint32_t>(std::stoi(argv[++i])) * 1000u;
        else if (arg == "--latency" && i + 1 < argc) audio_cfg.latency = parse_latency(argv[++i]);
        else if (arg == "--rnnoise") audio_cfg.enable_rnnoise = true;
        else if (arg == "--backend" && i + 1 < argc) backend_pref = argv[++i];
        else if (arg == "--name" && i + 1 < argc) name = argv[++i];
        else if (arg == "--qr") show_qr = true;
        else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 1;
        }
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    auto backend = resound::create_linux_audio_backend(backend_pref);
    resound::ReSoundEngine engine(backend);

    if (cmd == "server") {
        resound::ServerConfig cfg;
        cfg.port = port;
        cfg.server_name = name.empty() ? resound::get_system_hostname() : name;
        cfg.mode = mode;
        cfg.capture_source = capture_src;
        cfg.audio = audio_cfg;
        cfg.pairing_key = psk_str.empty() ? resound::load_or_create_pairing_key()
                                          : resound::PairingKey::from_secret_string(psk_str);

        if (!engine.start_server(cfg)) {
            std::cerr << "Error: " << engine.stats().status_message << "\n";
            return 1;
        }

        const std::string uri = engine.pairing_uri();
        std::cout << "ReSound Server running\n"
                  << "  Audio backend: " << backend->name() << "\n"
                  << "  Listening:     0.0.0.0:" << engine.actual_port() << " (UDP + TCP)\n"
                  << "  Mode / Codec:  " << resound::to_string(cfg.mode) << " / " << resound::to_string(cfg.audio.codec) << "\n"
                  << "  Encryption:    X25519 + XChaCha20-Poly1305 (key fp: " << cfg.pairing_key.fingerprint_hex() << ")\n"
                  << "  Pairing URI:   " << uri << "\n\n";
        if (show_qr) {
            print_terminal_qr(uri);
            std::cout << "\n";
        }
        std::cout << "Press Ctrl+C to stop.\n";
    } else if (cmd == "client") {
        resound::ClientConfig cfg;
        if (!uri_str.empty()) {
            resound::PairingInfo info;
            if (!resound::parse_pairing_uri(uri_str, info)) {
                std::cerr << "Invalid pairing URI.\n";
                return 1;
            }
            cfg.host = info.host;
            cfg.port = info.port;
            cfg.transport = info.transport;
            cfg.mode = info.mode;
            cfg.pairing_key = resound::PairingKey::from_secret_string(info.psk_b64_or_pin);
        } else {
            if (host.empty()) {
                std::cerr << "Error: --host or --uri is required for client mode.\n";
                return 1;
            }
            cfg.host = host;
            cfg.port = port;
            cfg.transport = use_tcp ? resound::TransportType::Tcp : resound::TransportType::Udp;
            cfg.mode = mode;
            if (psk_str.empty()) {
                std::cerr << "Error: --psk (or --uri) is required for authenticated client connection.\n";
                return 1;
            }
            cfg.pairing_key = resound::PairingKey::from_secret_string(psk_str);
        }
        cfg.client_name = name.empty() ? resound::get_system_hostname() : name;
        cfg.audio = audio_cfg;

        if (!engine.start_client(cfg)) {
            std::cerr << "Error: " << engine.stats().status_message << "\n";
            return 1;
        }
        std::cout << "Connecting to " << cfg.host << ":" << cfg.port
                  << " (" << resound::to_string(cfg.transport) << ")...\n";
    } else {
        std::cerr << "Unknown command: " << cmd << "\n";
        print_usage();
        return 1;
    }

    while (!g_stop_requested.load(std::memory_order_acquire) && engine.is_running()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const auto st = engine.stats();
        if (st.peers.empty()) {
            std::printf("\r[%s] Waiting for peer... (%s)          ",
                        st.audio_backend.c_str(), st.status_message.c_str());
        } else {
            const auto& p = st.peers.front();
            std::printf("\r[%zu peer(s)] %s | SAS %s | RTT %.1fms | Jitter %.1fms | Loss %.1f%% | TX %.0f / RX %.0f kbps   ",
                        st.peers.size(), p.name.c_str(), p.sas_code.c_str(),
                        p.rtt_ms, p.jitter_ms, p.loss_percent, p.tx_kbps, p.rx_kbps);
        }
        std::fflush(stdout);
    }

    std::cout << "\nShutting down ReSound...\n";
    engine.stop();
    return 0;
}
