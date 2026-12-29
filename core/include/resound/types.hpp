#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace resound {

inline constexpr uint16_t DEFAULT_PORT = 59100;
inline constexpr uint16_t DISCOVERY_PORT = 59101;
inline constexpr uint32_t SAMPLE_RATE = 48000;
inline constexpr size_t MAX_UDP_PAYLOAD = 1350;
inline constexpr size_t MAX_PACKET_SIZE = 4096;
inline constexpr uint8_t PROTOCOL_VERSION = 1;
inline constexpr const char* VERSION_STRING = "1.0.0";

enum class Role : uint8_t {
    Server = 0,
    Client = 1,
};

enum class StreamMode : uint8_t {
    SpeakerOnly = 0, // PC -> Phone speaker
    MicOnly = 1,     // Phone -> PC virtual mic
    FullDuplex = 2,  // Simultaneous headset mode
};

enum class CaptureSource : uint8_t {
    SystemMonitor = 0,      // Monitor default desktop sink
    VirtualSpeakerSink = 1, // Dedicated virtual PipeWire sink
};

enum class CodecType : uint8_t {
    Opus = 0,
    Pcm16 = 1,
    Pcm32F = 2,
};

enum class TransportType : uint8_t {
    Udp = 0, // Wi-Fi / LAN / USB tethering
    Tcp = 1, // Framed TCP for adb reverse USB cable
};

enum class LatencyPreset : uint8_t {
    UltraLow = 0, // 5 - 30 ms
    Low = 1,      // 10 - 60 ms
    Balanced = 2, // 20 - 100 ms
    Stable = 3,   // 40 - 160 ms
};

inline constexpr uint8_t MODE_FLAG_SPEAKER = 1u << 0;
inline constexpr uint8_t MODE_FLAG_MIC = 1u << 1;
inline constexpr uint8_t MODE_FLAG_DUPLEX = 1u << 2;

struct AudioConfig {
    uint32_t sample_rate = SAMPLE_RATE;
    uint8_t downlink_channels = 2;
    uint8_t uplink_channels = 1;
    CodecType codec = CodecType::Opus;
    uint8_t frame_ms_x10 = 50; // 25=2.5ms, 50=5ms, 100=10ms, 200=20ms
    uint32_t opus_bitrate = 192000;
    uint32_t mic_bitrate = 64000;
    LatencyPreset latency = LatencyPreset::Low;
    bool enable_fec = true;
    bool enable_rnnoise = false;
};

inline constexpr size_t frame_samples(uint8_t frame_ms_x10, uint32_t sr = SAMPLE_RATE) {
    return static_cast<size_t>(sr) * static_cast<size_t>(frame_ms_x10) / 10000u;
}

inline constexpr double latency_min_ms(LatencyPreset preset) {
    switch (preset) {
        case LatencyPreset::UltraLow: return 5.0;
        case LatencyPreset::Low:      return 10.0;
        case LatencyPreset::Balanced: return 20.0;
        case LatencyPreset::Stable:   return 40.0;
    }
    return 10.0;
}

inline constexpr double latency_max_ms(LatencyPreset preset) {
    switch (preset) {
        case LatencyPreset::UltraLow: return 30.0;
        case LatencyPreset::Low:      return 60.0;
        case LatencyPreset::Balanced: return 100.0;
        case LatencyPreset::Stable:   return 160.0;
    }
    return 60.0;
}

inline const char* to_string(StreamMode mode) {
    switch (mode) {
        case StreamMode::SpeakerOnly: return "speaker";
        case StreamMode::MicOnly:     return "mic";
        case StreamMode::FullDuplex:  return "duplex";
    }
    return "duplex";
}

inline const char* to_string(CodecType codec) {
    switch (codec) {
        case CodecType::Opus:   return "opus";
        case CodecType::Pcm16:  return "pcm16";
        case CodecType::Pcm32F: return "pcm32f";
    }
    return "opus";
}

inline const char* to_string(TransportType t) {
    switch (t) {
        case TransportType::Udp: return "udp";
        case TransportType::Tcp: return "tcp";
    }
    return "udp";
}

inline const char* to_string(LatencyPreset preset) {
    switch (preset) {
        case LatencyPreset::UltraLow: return "ultra";
        case LatencyPreset::Low:      return "low";
        case LatencyPreset::Balanced: return "balanced";
        case LatencyPreset::Stable:   return "stable";
    }
    return "low";
}

struct PeerStats {
    uint32_t session_id = 0;
    std::string name;
    std::string address;
    TransportType transport = TransportType::Udp;
    StreamMode mode = StreamMode::FullDuplex;
    std::string sas_code;
    double rtt_ms = 0.0;
    double jitter_ms = 0.0;
    double loss_percent = 0.0;
    double rx_kbps = 0.0;
    double tx_kbps = 0.0;
    double buffer_ms = 0.0;
    uint64_t packets_sent = 0;
    uint64_t packets_recv = 0;
    uint64_t packets_lost = 0;
    float volume = 1.0f;
    bool muted = false;
};

struct EngineStats {
    bool running = false;
    bool connected = false;
    Role role = Role::Server;
    std::string audio_backend;
    std::string status_message;
    std::string local_lan_ip;
    uint16_t bound_port = 0;
    uint64_t blocked_non_lan_packets = 0;
    float downlink_peak_l = 0.0f;
    float downlink_peak_r = 0.0f;
    float uplink_peak = 0.0f;
    std::vector<PeerStats> peers;
};

struct DiscoveredServer {
    std::string name;
    std::string host;
    uint16_t port = DEFAULT_PORT;
    std::string backend;
    std::string key_fingerprint;
    uint8_t supported_modes = MODE_FLAG_SPEAKER | MODE_FLAG_MIC | MODE_FLAG_DUPLEX;
    uint64_t last_seen_ms = 0;
};

} // namespace resound
