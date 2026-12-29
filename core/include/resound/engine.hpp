#pragma once

#include "resound/audio_backend.hpp"
#include "resound/codec.hpp"
#include "resound/crypto.hpp"
#include "resound/denoiser.hpp"
#include "resound/jitter_buffer.hpp"
#include "resound/pairing.hpp"
#include "resound/ring_buffer.hpp"
#include "resound/transport.hpp"
#include "resound/types.hpp"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace resound {

struct ServerConfig {
    std::string bind_ip = "0.0.0.0";
    uint16_t port = DEFAULT_PORT;
    uint16_t discovery_port = DISCOVERY_PORT;
    bool enable_discovery = true;
    std::string server_name;
    StreamMode mode = StreamMode::FullDuplex;
    CaptureSource capture_source = CaptureSource::SystemMonitor;
    AudioConfig audio;
    PairingKey pairing_key = PairingKey::generate_random();
    bool has_explicit_key = false;
};

struct ClientConfig {
    std::string host;
    uint16_t port = DEFAULT_PORT;
    TransportType transport = TransportType::Udp;
    std::string client_name;
    StreamMode mode = StreamMode::FullDuplex;
    AudioConfig audio;
    PairingKey pairing_key = PairingKey::generate_random();
};

class ReSoundEngine {
public:
    explicit ReSoundEngine(std::shared_ptr<AudioBackend> audio_backend);
    ~ReSoundEngine();

    ReSoundEngine(const ReSoundEngine&) = delete;
    ReSoundEngine& operator=(const ReSoundEngine&) = delete;

    bool start_server(const ServerConfig& cfg);
    bool start_client(const ClientConfig& cfg);
    void stop();

    bool is_running() const noexcept { return running_.load(std::memory_order_acquire); }
    Role role() const noexcept { return role_; }
    uint16_t actual_port() const noexcept { return bound_port_.load(std::memory_order_acquire); }

    EngineStats stats() const;

    void set_pairing_key(const PairingKey& key);
    PairingKey pairing_key() const;
    PairingKey rotate_pairing_key();
    std::string pairing_uri(const std::string& host_override = "") const;

    void set_master_volume(float vol);
    void set_mic_volume(float vol);
    void set_muted(bool muted);
    void set_mic_muted(bool muted);
    void set_rnnoise_enabled(bool enabled);

    void kick_peer(uint32_t session_id);

private:
    struct ServerPeer {
        uint32_t session_id = 0;
        std::string name;
        Endpoint endpoint;
        TransportType transport = TransportType::Udp;
        int tcp_fd = -1;
        StreamMode mode = StreamMode::FullDuplex;
        CodecType codec = CodecType::Opus;
        uint8_t frame_ms_x10 = 50;
        uint8_t downlink_channels = 2;
        uint8_t uplink_channels = 1;
        uint32_t sample_rate = SAMPLE_RATE;

        SessionCrypto crypto;
        AdaptiveJitterBuffer uplink_jb;
        AudioDecoder uplink_decoder;
        RnnoiseDenoiser denoiser;

        uint64_t last_seen_us = 0;
        uint64_t last_ping_us = 0;
        uint64_t packets_sent = 0;
        uint64_t packets_recv = 0;
        uint64_t bytes_sent = 0;
        uint64_t bytes_recv = 0;
        uint64_t rate_window_start_us = 0;
        uint64_t rate_window_tx_bytes = 0;
        uint64_t rate_window_rx_bytes = 0;
        double tx_kbps = 0.0;
        double rx_kbps = 0.0;
        double rtt_ms = 0.0;
        double remote_jitter_ms = 0.0;
        double remote_loss_pct = 0.0;
        double remote_buffer_ms = 0.0;
        float volume = 1.0f;
        bool muted = false;
    };

    struct AuthRateLimit {
        int failures = 0;
        uint64_t window_start_us = 0;
    };

    void run_server_loop();
    void run_client_loop();

    void handle_server_datagram(const uint8_t* data, size_t len, const Endpoint& src,
                                TransportType transport, int tcp_fd);
    void handle_server_hello(const uint8_t* payload, size_t len, const Endpoint& src,
                             TransportType transport, int tcp_fd);
    void send_server_packet(ServerPeer& peer, const std::vector<uint8_t>& pkt);
    void remove_server_peer(uint32_t session_id);
    void broadcast_server_audio(const float* pcm, size_t frames, uint8_t channels);

    void send_client_hello(SessionCrypto& crypto, EphemeralKeypair& kp,
                           std::array<uint8_t, 16>& client_nonce);
    void send_client_raw(const std::vector<uint8_t>& pkt);

    static float compute_peak(const float* samples, size_t count) noexcept;
    static void decay_peak(std::atomic<float>& peak, float new_val) noexcept;
    void set_status(const std::string& msg);

    std::shared_ptr<AudioBackend> audio_;

    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::atomic<uint16_t> bound_port_{0};
    Role role_ = Role::Server;

    ServerConfig server_cfg_;
    ClientConfig client_cfg_;

    mutable std::mutex key_mutex_;
    PairingKey pairing_key_;

    std::atomic<float> master_volume_{1.0f};
    std::atomic<float> mic_volume_{1.0f};
    std::atomic<bool> muted_{false};
    std::atomic<bool> mic_muted_{false};
    std::atomic<bool> rnnoise_enabled_{false};

    std::atomic<float> downlink_peak_l_{0.0f};
    std::atomic<float> downlink_peak_r_{0.0f};
    std::atomic<float> uplink_peak_{0.0f};

    mutable std::mutex status_mutex_;
    std::string status_message_ = "Idle";

    mutable std::mutex stats_mutex_;
    std::vector<PeerStats> cached_peers_;

    std::mutex kick_mutex_;
    std::vector<uint32_t> pending_kicks_;

    // Lock-free audio ring buffers (65536 floats = ~682ms stereo @ 48kHz)
    SpscRingBuffer<float, 65536> capture_ring_;
    SpscRingBuffer<float, 65536> playback_ring_;

    // Networking sockets owned by worker thread
    UdpSocket udp_sock_;
    UdpSocket discovery_sock_;
    TcpListener tcp_listener_;
    TcpConnection client_tcp_;
    std::vector<TcpConnection> server_tcp_clients_;

    // Server peer map (worker thread only)
    std::unordered_map<uint32_t, std::unique_ptr<ServerPeer>> server_peers_;
    std::unordered_map<std::string, AuthRateLimit> auth_limits_;
    AudioEncoder server_encoder_;

    std::thread worker_thread_;
};

} // namespace resound
