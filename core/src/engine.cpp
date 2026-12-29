#include "resound/engine.hpp"
#include "resound/lan_guard.hpp"

#include <poll.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace resound {

namespace {

constexpr uint64_t kPeerTimeoutUs = 8'000'000ULL;
constexpr uint64_t kPingIntervalUs = 1'000'000ULL;
constexpr uint64_t kRateWindowUs = 500'000ULL;
constexpr uint64_t kAuthWindowUs = 10'000'000ULL;
constexpr int kMaxAuthFailuresPerWindow = 8;

inline uint8_t supported_modes_mask() noexcept {
    return MODE_FLAG_SPEAKER | MODE_FLAG_MIC | MODE_FLAG_DUPLEX;
}

} // namespace

ReSoundEngine::ReSoundEngine(std::shared_ptr<AudioBackend> audio_backend)
    : audio_(std::move(audio_backend)) {
    ensure_crypto_init();
}

ReSoundEngine::~ReSoundEngine() {
    stop();
}

float ReSoundEngine::compute_peak(const float* samples, size_t count) noexcept {
    float p = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        const float a = std::fabs(samples[i]);
        if (a > p) p = a;
    }
    return std::min(p, 1.0f);
}

void ReSoundEngine::decay_peak(std::atomic<float>& peak, float new_val) noexcept {
    const float prev = peak.load(std::memory_order_relaxed);
    const float next = (new_val > prev) ? new_val : (prev * 0.85f);
    peak.store(next, std::memory_order_relaxed);
}

void ReSoundEngine::set_status(const std::string& msg) {
    std::lock_guard<std::mutex> lock(status_mutex_);
    status_message_ = msg;
}

void ReSoundEngine::set_pairing_key(const PairingKey& key) {
    std::lock_guard<std::mutex> lock(key_mutex_);
    pairing_key_ = key;
}

PairingKey ReSoundEngine::pairing_key() const {
    std::lock_guard<std::mutex> lock(key_mutex_);
    return pairing_key_;
}

PairingKey ReSoundEngine::rotate_pairing_key() {
    PairingKey k = PairingKey::generate_random();
    set_pairing_key(k);
    return k;
}

std::string ReSoundEngine::pairing_uri(const std::string& host_override) const {
    PairingInfo info;
    info.host = host_override.empty() ? detect_local_lan_ip() : host_override;
    const uint16_t p = bound_port_.load(std::memory_order_acquire);
    info.port = (p != 0) ? p : server_cfg_.port;
    info.psk_b64_or_pin = pairing_key().to_base64url();
    info.name = server_cfg_.server_name.empty() ? get_system_hostname() : server_cfg_.server_name;
    info.mode = server_cfg_.mode;
    info.transport = TransportType::Udp;
    return format_pairing_uri(info);
}

void ReSoundEngine::set_master_volume(float vol) {
    master_volume_.store(std::clamp(vol, 0.0f, 2.0f), std::memory_order_relaxed);
}

void ReSoundEngine::set_mic_volume(float vol) {
    mic_volume_.store(std::clamp(vol, 0.0f, 2.0f), std::memory_order_relaxed);
}

void ReSoundEngine::set_muted(bool muted) {
    muted_.store(muted, std::memory_order_relaxed);
}

void ReSoundEngine::set_mic_muted(bool muted) {
    mic_muted_.store(muted, std::memory_order_relaxed);
}

void ReSoundEngine::set_rnnoise_enabled(bool enabled) {
    rnnoise_enabled_.store(enabled, std::memory_order_relaxed);
}

void ReSoundEngine::kick_peer(uint32_t session_id) {
    std::lock_guard<std::mutex> lock(kick_mutex_);
    pending_kicks_.push_back(session_id);
}

EngineStats ReSoundEngine::stats() const {
    EngineStats s;
    s.running = running_.load(std::memory_order_acquire);
    s.connected = connected_.load(std::memory_order_acquire);
    s.role = role_;
    s.audio_backend = audio_ ? audio_->name() : "None";
    s.local_lan_ip = detect_local_lan_ip();
    s.bound_port = bound_port_.load(std::memory_order_acquire);
    s.blocked_non_lan_packets = blocked_non_lan_count();
    s.downlink_peak_l = downlink_peak_l_.load(std::memory_order_relaxed);
    s.downlink_peak_r = downlink_peak_r_.load(std::memory_order_relaxed);
    s.uplink_peak = uplink_peak_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(status_mutex_);
        s.status_message = status_message_;
    }
    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        s.peers = cached_peers_;
    }
    return s;
}

bool ReSoundEngine::start_server(const ServerConfig& cfg) {
    stop();
    role_ = Role::Server;
    server_cfg_ = cfg;
    if (server_cfg_.server_name.empty()) {
        server_cfg_.server_name = get_system_hostname();
    }
    server_cfg_.audio.frame_ms_x10 = effective_frame_ms_x10(
        server_cfg_.audio.codec, server_cfg_.audio.frame_ms_x10, server_cfg_.audio.downlink_channels);
    set_pairing_key(server_cfg_.pairing_key);
    rnnoise_enabled_.store(server_cfg_.audio.enable_rnnoise, std::memory_order_relaxed);

    if (!udp_sock_.bind(server_cfg_.port, false, server_cfg_.bind_ip)) {
        set_status("Failed to bind UDP port " + std::to_string(server_cfg_.port));
        return false;
    }

    const uint16_t actual = udp_sock_.local_port();
    if (!tcp_listener_.listen(actual, server_cfg_.bind_ip)) {
        // Fallback only if ephemeral port collided with an unrelated TCP socket
        if (server_cfg_.port != 0 || !tcp_listener_.listen(0, server_cfg_.bind_ip)) {
            udp_sock_.close();
            set_status("Failed to bind TCP port " + std::to_string(actual));
            return false;
        }
    }

    if (server_cfg_.enable_discovery && server_cfg_.discovery_port > 0) {
        discovery_sock_.bind(server_cfg_.discovery_port, true, "0.0.0.0");
    }

    bound_port_.store(actual, std::memory_order_release);
    capture_ring_.clear();
    playback_ring_.clear();
    server_peers_.clear();
    server_tcp_clients_.clear();
    auth_limits_.clear();

    const size_t q = frame_samples(server_cfg_.audio.frame_ms_x10, server_cfg_.audio.sample_rate);
    if (!server_encoder_.init(server_cfg_.audio.codec, server_cfg_.audio.sample_rate,
                              server_cfg_.audio.downlink_channels, server_cfg_.audio.frame_ms_x10,
                              server_cfg_.audio.opus_bitrate, server_cfg_.audio.enable_fec)) {
        udp_sock_.close();
        tcp_listener_.close();
        discovery_sock_.close();
        set_status("Failed to initialize audio encoder");
        return false;
    }

    if (audio_) {
        if (server_cfg_.mode == StreamMode::SpeakerOnly || server_cfg_.mode == StreamMode::FullDuplex) {
            const uint8_t ch = server_cfg_.audio.downlink_channels;
            audio_->start_capture(server_cfg_.capture_source, server_cfg_.audio.sample_rate, ch,
                                  static_cast<uint32_t>(q),
                                  [this](const float* samples, size_t frames, uint8_t channels) {
                                      if (!samples || frames == 0) return;
                                      capture_ring_.push(samples, frames * channels);
                                      if (channels >= 2) {
                                          float pl = 0.0f, pr = 0.0f;
                                          for (size_t i = 0; i < frames; ++i) {
                                              pl = std::max(pl, std::fabs(samples[i * channels]));
                                              pr = std::max(pr, std::fabs(samples[i * channels + 1]));
                                          }
                                          decay_peak(downlink_peak_l_, std::min(pl, 1.0f));
                                          decay_peak(downlink_peak_r_, std::min(pr, 1.0f));
                                      } else {
                                          const float p = compute_peak(samples, frames);
                                          decay_peak(downlink_peak_l_, p);
                                          decay_peak(downlink_peak_r_, p);
                                      }
                                  });
        }

        if (server_cfg_.mode == StreamMode::MicOnly || server_cfg_.mode == StreamMode::FullDuplex) {
            const uint8_t ch = server_cfg_.audio.uplink_channels;
            audio_->start_output(true, server_cfg_.audio.sample_rate, ch,
                                 static_cast<uint32_t>(q),
                                 [this](float* out, size_t frames, uint8_t channels) {
                                     const size_t need = frames * channels;
                                     const size_t got = playback_ring_.pop(out, need);
                                     if (got < need) {
                                         std::fill(out + got, out + need, 0.0f);
                                     }
                                     decay_peak(uplink_peak_, compute_peak(out, need));
                                 });
        }
    }

    running_.store(true, std::memory_order_release);
    connected_.store(false, std::memory_order_release);
    set_status("Listening on port " + std::to_string(actual) + " (UDP + TCP)");
    worker_thread_ = std::thread(&ReSoundEngine::run_server_loop, this);
    return true;
}

bool ReSoundEngine::start_client(const ClientConfig& cfg) {
    stop();
    if (cfg.host.empty() || cfg.port == 0) {
        set_status("Invalid host or port");
        return false;
    }
    if (!is_strictly_lan_ip(cfg.host)) {
        record_blocked_non_lan();
        set_status("Blocked non-LAN address");
        return false;
    }

    role_ = Role::Client;
    client_cfg_ = cfg;
    if (client_cfg_.client_name.empty()) {
        client_cfg_.client_name = get_system_hostname();
    }
    client_cfg_.audio.frame_ms_x10 = effective_frame_ms_x10(
        client_cfg_.audio.codec, client_cfg_.audio.frame_ms_x10, client_cfg_.audio.downlink_channels);
    set_pairing_key(client_cfg_.pairing_key);

    if (client_cfg_.transport == TransportType::Udp) {
        if (!udp_sock_.bind(0, false, "0.0.0.0")) {
            set_status("Failed to open UDP socket");
            return false;
        }
        bound_port_.store(udp_sock_.local_port(), std::memory_order_release);
    } else {
        if (!client_tcp_.connect_nonblocking(client_cfg_.host, client_cfg_.port, 3000)) {
            set_status("Failed to connect TCP to " + client_cfg_.host + ":" + std::to_string(client_cfg_.port));
            return false;
        }
        bound_port_.store(client_cfg_.port, std::memory_order_release);
    }

    capture_ring_.clear();
    playback_ring_.clear();
    running_.store(true, std::memory_order_release);
    connected_.store(false, std::memory_order_release);
    set_status("Connecting to " + client_cfg_.host + ":" + std::to_string(client_cfg_.port) + "...");
    worker_thread_ = std::thread(&ReSoundEngine::run_client_loop, this);
    return true;
}

void ReSoundEngine::stop() {
    const bool was_running = running_.exchange(false, std::memory_order_acq_rel);
    if (worker_thread_.joinable()) {
        worker_thread_.join();
    }

    if (audio_) {
        audio_->stop_capture();
        audio_->stop_output();
    }

    udp_sock_.close();
    discovery_sock_.close();
    tcp_listener_.close();
    client_tcp_.close();
    server_tcp_clients_.clear();
    server_peers_.clear();
    server_encoder_.reset();

    connected_.store(false, std::memory_order_release);
    bound_port_.store(0, std::memory_order_release);
    downlink_peak_l_.store(0.0f, std::memory_order_relaxed);
    downlink_peak_r_.store(0.0f, std::memory_order_relaxed);
    uplink_peak_.store(0.0f, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        cached_peers_.clear();
    }
    if (was_running) {
        set_status("Stopped");
    }
}

void ReSoundEngine::send_server_packet(ServerPeer& peer, const std::vector<uint8_t>& pkt) {
    if (pkt.empty()) return;
    bool ok = false;
    if (peer.transport == TransportType::Udp) {
        ok = udp_sock_.send_to(peer.endpoint, pkt.data(), pkt.size());
    } else {
        for (auto& conn : server_tcp_clients_) {
            if (conn.fd() == peer.tcp_fd) {
                ok = conn.send_frame(pkt.data(), pkt.size());
                break;
            }
        }
    }
    if (ok) {
        ++peer.packets_sent;
        peer.bytes_sent += pkt.size();
        peer.rate_window_tx_bytes += pkt.size();
    }
}

void ReSoundEngine::remove_server_peer(uint32_t session_id) {
    auto it = server_peers_.find(session_id);
    if (it == server_peers_.end()) return;
    if (it->second->transport == TransportType::Tcp && it->second->tcp_fd >= 0) {
        const int fd = it->second->tcp_fd;
        for (auto cit = server_tcp_clients_.begin(); cit != server_tcp_clients_.end(); ++cit) {
            if (cit->fd() == fd) {
                cit->close();
                server_tcp_clients_.erase(cit);
                break;
            }
        }
    }
    server_peers_.erase(it);
}

void ReSoundEngine::handle_server_hello(const uint8_t* payload, size_t len, const Endpoint& src,
                                      TransportType transport, int tcp_fd) {
    const uint64_t now_us = monotonic_now_us();

    // Per-IP handshake rate limiting against PIN brute-force attacks
    auto& rl = auth_limits_[src.ip];
    if (now_us - rl.window_start_us > kAuthWindowUs) {
        rl.window_start_us = now_us;
        rl.failures = 0;
    }
    if (rl.failures >= kMaxAuthFailuresPerWindow) {
        return;
    }

    HelloInitPayload init;
    if (!parse_hello_init(payload, len, init)) {
        ++rl.failures;
        return;
    }

    const PairingKey psk = pairing_key();
    if (!SessionCrypto::verify_client_auth(psk, init.client_pubkey, init.client_nonce, init.auth_tag)) {
        ++rl.failures;
        return;
    }

    // Remove any stale session from the same endpoint/fd
    for (auto it = server_peers_.begin(); it != server_peers_.end(); ) {
        const bool same_udp = (transport == TransportType::Udp &&
                               it->second->transport == TransportType::Udp &&
                               it->second->endpoint == src);
        const bool same_tcp = (transport == TransportType::Tcp &&
                               it->second->transport == TransportType::Tcp &&
                               it->second->tcp_fd == tcp_fd);
        if (same_udp || same_tcp) {
            it = server_peers_.erase(it);
        } else {
            ++it;
        }
    }

    auto peer = std::make_unique<ServerPeer>();
    peer->session_id = SessionCrypto::generate_session_id();
    peer->name = init.client_name.empty() ? src.ip : init.client_name;
    peer->endpoint = src;
    peer->transport = transport;
    peer->tcp_fd = tcp_fd;
    peer->mode = init.mode;
    peer->codec = server_cfg_.audio.codec;
    peer->frame_ms_x10 = server_cfg_.audio.frame_ms_x10;
    peer->downlink_channels = server_cfg_.audio.downlink_channels;
    peer->uplink_channels = server_cfg_.audio.uplink_channels;
    peer->sample_rate = server_cfg_.audio.sample_rate;
    peer->last_seen_us = now_us;
    peer->last_ping_us = now_us;
    peer->rate_window_start_us = now_us;

    EphemeralKeypair srv_kp = EphemeralKeypair::generate();
    const auto srv_nonce = SessionCrypto::generate_nonce();
    const auto srv_auth = SessionCrypto::compute_server_auth(
        psk, srv_kp.pub, init.client_pubkey, srv_nonce, init.client_nonce);

    if (!peer->crypto.derive_session_keys(true, psk, srv_kp, init.client_pubkey,
                                          init.client_nonce, srv_nonce, peer->session_id)) {
        return;
    }

    peer->uplink_jb.configure(server_cfg_.audio.latency, peer->frame_ms_x10, peer->sample_rate);
    peer->uplink_decoder.init(peer->codec, peer->sample_rate, peer->uplink_channels, peer->frame_ms_x10);
    peer->denoiser.set_enabled(rnnoise_enabled_.load(std::memory_order_relaxed));

    HelloAckPayload ack;
    ack.server_pubkey = srv_kp.pub;
    ack.server_nonce = srv_nonce;
    ack.auth_tag = srv_auth;
    ack.session_id = peer->session_id;
    ack.negotiated_codec = peer->codec;
    ack.negotiated_frame_ms_x10 = peer->frame_ms_x10;
    ack.downlink_channels = peer->downlink_channels;
    ack.uplink_channels = peer->uplink_channels;
    ack.sample_rate = peer->sample_rate;
    ack.server_name = server_cfg_.server_name;

    const auto ack_body = serialize_hello_ack(ack);
    PacketHeader hdr;
    hdr.type = PacketType::HelloAck;
    hdr.flags = codec_to_flag(peer->codec);
    hdr.session_id = peer->session_id;
    hdr.seq_num = 0;

    std::vector<uint8_t> pkt(PACKET_HEADER_SIZE + ack_body.size());
    serialize_header(hdr, pkt.data());
    std::memcpy(pkt.data() + PACKET_HEADER_SIZE, ack_body.data(), ack_body.size());

    const uint32_t sid = peer->session_id;
    send_server_packet(*peer, pkt);
    server_peers_[sid] = std::move(peer);
}

void ReSoundEngine::handle_server_datagram(const uint8_t* data, size_t len, const Endpoint& src,
                                         TransportType transport, int tcp_fd) {
    PacketHeader hdr;
    if (!parse_header(data, len, hdr)) return;

    if (hdr.type == PacketType::HelloInit) {
        handle_server_hello(data + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE, src, transport, tcp_fd);
        return;
    }

    auto it = server_peers_.find(hdr.session_id);
    if (it == server_peers_.end()) return;
    ServerPeer& peer = *it->second;

    if (peer.transport != transport) return;
    if (transport == TransportType::Tcp && peer.tcp_fd != tcp_fd) return;

    std::vector<uint8_t> pt;
    PacketHeader dec_hdr;
    if (!peer.crypto.decrypt_packet(data, len, dec_hdr, pt)) {
        return;
    }

    const uint64_t now_us = monotonic_now_us();
    peer.last_seen_us = now_us;
    ++peer.packets_recv;
    peer.bytes_recv += len;
    peer.rate_window_rx_bytes += len;
    if (transport == TransportType::Udp) {
        peer.endpoint = src;
    }

    switch (dec_hdr.type) {
        case PacketType::AudioUplink: {
            peer.uplink_jb.push(dec_hdr.seq_num, now_us, std::move(pt));
            break;
        }
        case PacketType::Ping: {
            PingPayload ping;
            if (parse_ping(pt.data(), pt.size(), ping)) {
                PongPayload pong;
                pong.echo_timestamp_us = ping.timestamp_us;
                pong.jitter_us = static_cast<uint32_t>(std::max(0.0, peer.uplink_jb.jitter_ms() * 1000.0));
                pong.loss_permille = static_cast<uint16_t>(std::clamp(peer.uplink_jb.loss_percent() * 10.0, 0.0, 1000.0));
                pong.buffer_ms_x10 = static_cast<uint16_t>(std::clamp(peer.uplink_jb.buffer_ms() * 10.0, 0.0, 65535.0));
                const auto body = serialize_pong(pong);
                PacketHeader ph;
                ph.type = PacketType::Pong;
                ph.session_id = peer.session_id;
                ph.seq_num = peer.crypto.next_tx_seq();
                std::vector<uint8_t> out;
                if (peer.crypto.encrypt_packet(ph, body.data(), body.size(), out)) {
                    send_server_packet(peer, out);
                }
            }
            break;
        }
        case PacketType::Pong: {
            PongPayload pong;
            if (parse_pong(pt.data(), pt.size(), pong)) {
                if (now_us >= pong.echo_timestamp_us) {
                    const double sample_rtt = static_cast<double>(now_us - pong.echo_timestamp_us) / 1000.0;
                    peer.rtt_ms = (peer.rtt_ms <= 0.001) ? sample_rtt : (peer.rtt_ms * 0.8 + sample_rtt * 0.2);
                }
                peer.remote_jitter_ms = static_cast<double>(pong.jitter_us) / 1000.0;
                peer.remote_loss_pct = static_cast<double>(pong.loss_permille) / 10.0;
                peer.remote_buffer_ms = static_cast<double>(pong.buffer_ms_x10) / 10.0;
            }
            break;
        }
        case PacketType::Control: {
            ControlPayload ctrl;
            if (parse_control(pt.data(), pt.size(), ctrl)) {
                if (ctrl.sub_type == ControlSubType::SetVolume) {
                    peer.volume = std::clamp(ctrl.value, 0.0f, 2.0f);
                } else if (ctrl.sub_type == ControlSubType::SetMute) {
                    peer.muted = (ctrl.flags != 0);
                } else if (ctrl.sub_type == ControlSubType::SetMode && ctrl.flags <= 2) {
                    peer.mode = static_cast<StreamMode>(ctrl.flags);
                }
            }
            break;
        }
        case PacketType::Disconnect: {
            remove_server_peer(peer.session_id);
            break;
        }
        default:
            break;
    }
}

void ReSoundEngine::broadcast_server_audio(const float* pcm, size_t frames, uint8_t channels) {
    bool any_speaker_peer = false;
    for (const auto& [sid, peer] : server_peers_) {
        if (peer->mode == StreamMode::SpeakerOnly || peer->mode == StreamMode::FullDuplex) {
            any_speaker_peer = true;
            break;
        }
    }
    if (!any_speaker_peer) return;

    const float vol = muted_.load(std::memory_order_relaxed) ? 0.0f : master_volume_.load(std::memory_order_relaxed);
    std::vector<float> scaled(frames * channels);
    for (size_t i = 0; i < scaled.size(); ++i) {
        scaled[i] = std::clamp(pcm[i] * vol, -1.0f, 1.0f);
    }

    // Encode once, encrypt separately for every connected client with its unique session key!
    std::vector<uint8_t> encoded;
    if (!server_encoder_.encode(scaled.data(), frames, encoded)) return;

    uint16_t flags = codec_to_flag(server_cfg_.audio.codec);
    if (channels >= 2) flags |= FLAG_STEREO;
    if (server_cfg_.audio.enable_fec && server_cfg_.audio.codec == CodecType::Opus) flags |= FLAG_FEC;

    std::vector<uint8_t> encrypted;
    for (auto& [sid, peer] : server_peers_) {
        if (peer->mode != StreamMode::SpeakerOnly && peer->mode != StreamMode::FullDuplex) continue;
        PacketHeader hdr;
        hdr.type = PacketType::AudioDownlink;
        hdr.flags = flags;
        hdr.session_id = peer->session_id;
        hdr.seq_num = peer->crypto.next_tx_seq();
        if (peer->crypto.encrypt_packet(hdr, encoded.data(), encoded.size(), encrypted)) {
            send_server_packet(*peer, encrypted);
        }
    }
}

void ReSoundEngine::run_server_loop() {
    const uint8_t dl_ch = server_cfg_.audio.downlink_channels;
    const uint8_t ul_ch = server_cfg_.audio.uplink_channels;
    const size_t f_samples = frame_samples(server_cfg_.audio.frame_ms_x10, server_cfg_.audio.sample_rate);
    const size_t dl_floats = f_samples * dl_ch;
    const size_t ul_floats = f_samples * ul_ch;

    std::vector<float> dl_buf(dl_floats, 0.0f);
    std::vector<float> ul_mix(ul_floats, 0.0f);
    std::vector<float> ul_decoded;
    std::vector<uint8_t> ul_pkt;
    uint8_t rx_buf[MAX_PACKET_SIZE];

    const uint64_t frame_period_us = static_cast<uint64_t>(server_cfg_.audio.frame_ms_x10) * 100ULL;
    uint64_t next_ul_tick = monotonic_now_us() + frame_period_us;
    uint64_t last_stats_us = monotonic_now_us();

    while (running_.load(std::memory_order_acquire)) {
        // Handle pending kicks from UI/CLI
        {
            std::vector<uint32_t> kicks;
            {
                std::lock_guard<std::mutex> lock(kick_mutex_);
                kicks.swap(pending_kicks_);
            }
            for (uint32_t sid : kicks) {
                auto it = server_peers_.find(sid);
                if (it != server_peers_.end()) {
                    PacketHeader dh;
                    dh.type = PacketType::Disconnect;
                    dh.session_id = sid;
                    dh.seq_num = it->second->crypto.next_tx_seq();
                    std::vector<uint8_t> out;
                    if (it->second->crypto.encrypt_packet(dh, nullptr, 0, out)) {
                        send_server_packet(*it->second, out);
                    }
                    remove_server_peer(sid);
                }
            }
        }

        // Poll sockets briefly (2 ms max for ultra-low latency)
        std::vector<struct pollfd> pfds;
        pfds.push_back({udp_sock_.fd(), POLLIN, 0});
        pfds.push_back({tcp_listener_.fd(), POLLIN, 0});
        const int disc_idx = discovery_sock_.is_open() ? static_cast<int>(pfds.size()) : -1;
        if (discovery_sock_.is_open()) {
            pfds.push_back({discovery_sock_.fd(), POLLIN, 0});
        }
        const size_t tcp_start = pfds.size();
        for (const auto& c : server_tcp_clients_) {
            pfds.push_back({c.fd(), POLLIN, 0});
        }

        ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), 2);

        // 1. Incoming UDP packets
        if (pfds[0].revents & POLLIN) {
            for (int iter = 0; iter < 64; ++iter) {
                Endpoint src;
                const ssize_t n = udp_sock_.recv_from(rx_buf, sizeof(rx_buf), src);
                if (n <= 0) break;
                handle_server_datagram(rx_buf, static_cast<size_t>(n), src, TransportType::Udp, -1);
            }
        }

        // 2. Incoming TCP connections (e.g. USB adb reverse)
        if (pfds[1].revents & POLLIN) {
            for (;;) {
                TcpConnection conn = tcp_listener_.accept();
                if (!conn.is_open()) break;
                server_tcp_clients_.push_back(std::move(conn));
            }
        }

        // 3. Discovery queries
        if (disc_idx >= 0 && (pfds[disc_idx].revents & POLLIN)) {
            Endpoint src;
            const ssize_t n = discovery_sock_.recv_from(rx_buf, sizeof(rx_buf), src);
            if (n > 0 && is_discovery_query(rx_buf, static_cast<size_t>(n))) {
                DiscoveredServer info;
                info.name = server_cfg_.server_name;
                info.port = bound_port_.load(std::memory_order_relaxed);
                info.backend = audio_ ? audio_->name() : "Core";
                info.key_fingerprint = pairing_key().fingerprint_hex();
                info.supported_modes = supported_modes_mask();
                const auto reply = serialize_discovery_reply(info);
                discovery_sock_.send_to(src, reply.data(), reply.size());
            }
        }

        // 4. Existing TCP client frames (snapshot fd/peer so Disconnect removal never invalidates refs)
        std::vector<std::pair<int, Endpoint>> readable_tcp;
        for (size_t i = 0; i < server_tcp_clients_.size(); ++i) {
            const size_t p_idx = tcp_start + i;
            if (p_idx < pfds.size() && (pfds[p_idx].revents & (POLLIN | POLLERR | POLLHUP))) {
                readable_tcp.emplace_back(server_tcp_clients_[i].fd(), server_tcp_clients_[i].peer());
            }
        }
        std::vector<int> dead_tcp_fds;
        for (const auto& [cfd, cpeer] : readable_tcp) {
            auto cit = std::find_if(server_tcp_clients_.begin(), server_tcp_clients_.end(),
                                    [cfd](const TcpConnection& c) { return c.fd() == cfd; });
            if (cit == server_tcp_clients_.end()) continue;
            std::vector<std::vector<uint8_t>> frames;
            if (!cit->recv_frames(frames)) {
                dead_tcp_fds.push_back(cfd);
                continue;
            }
            for (const auto& f : frames) {
                const bool still_here = std::any_of(
                    server_tcp_clients_.begin(), server_tcp_clients_.end(),
                    [cfd](const TcpConnection& c) { return c.fd() == cfd; });
                if (!still_here) break;
                handle_server_datagram(f.data(), f.size(), cpeer, TransportType::Tcp, cfd);
            }
        }
        for (auto cit = server_tcp_clients_.begin(); cit != server_tcp_clients_.end(); ) {
            const int cfd = cit->fd();
            const bool is_dead = (std::find(dead_tcp_fds.begin(), dead_tcp_fds.end(), cfd) != dead_tcp_fds.end());
            if (is_dead || !cit->flush_send()) {
                for (auto pit = server_peers_.begin(); pit != server_peers_.end(); ) {
                    if (pit->second->transport == TransportType::Tcp && pit->second->tcp_fd == cfd) {
                        pit = server_peers_.erase(pit);
                    } else {
                        ++pit;
                    }
                }
                cit = server_tcp_clients_.erase(cit);
            } else {
                ++cit;
            }
        }

        // 5. Drain captured desktop audio and fan out to connected clients
        while (capture_ring_.available_read() >= dl_floats) {
            const size_t popped = capture_ring_.pop(dl_buf.data(), dl_floats);
            if (popped == dl_floats) {
                broadcast_server_audio(dl_buf.data(), f_samples, dl_ch);
            }
        }

        // 6. Mix uplink microphone audio from clients into virtual mic output buffer
        const uint64_t now_us = monotonic_now_us();
        if (now_us >= next_ul_tick) {
            next_ul_tick += frame_period_us;
            if (now_us > next_ul_tick + frame_period_us * 4) {
                next_ul_tick = now_us + frame_period_us;
            }

            const bool global_mic_mute = mic_muted_.load(std::memory_order_relaxed);
            const float global_mic_vol = mic_volume_.load(std::memory_order_relaxed);
            const bool rnnoise_on = rnnoise_enabled_.load(std::memory_order_relaxed);

            std::fill(ul_mix.begin(), ul_mix.end(), 0.0f);
            bool any_mic_audio = false;

            for (auto& [sid, peer] : server_peers_) {
                if (peer->mode != StreamMode::MicOnly && peer->mode != StreamMode::FullDuplex) continue;
                peer->denoiser.set_enabled(rnnoise_on);

                bool is_plc = false;
                if (peer->uplink_jb.pop_next(ul_pkt, is_plc)) {
                    const uint8_t* ptr = is_plc ? nullptr : ul_pkt.data();
                    const size_t sz = is_plc ? 0 : ul_pkt.size();
                    if (peer->uplink_decoder.decode(ptr, sz, ul_decoded)) {
                        if (ul_ch == 1 && rnnoise_on) {
                            peer->denoiser.process_mono(ul_decoded.data(), ul_decoded.size());
                        }
                        if (!global_mic_mute && !peer->muted) {
                            const float gain = global_mic_vol * peer->volume;
                            const size_t n = std::min(ul_mix.size(), ul_decoded.size());
                            for (size_t i = 0; i < n; ++i) {
                                ul_mix[i] += ul_decoded[i] * gain;
                            }
                            any_mic_audio = true;
                        }
                    }
                }
            }

            if (any_mic_audio) {
                for (float& s : ul_mix) {
                    s = std::clamp(s, -1.0f, 1.0f);
                }
                playback_ring_.push(ul_mix.data(), ul_mix.size());
            }
        }

        // 7. Periodic pings, timeout cleanup & stats snapshot
        for (auto it = server_peers_.begin(); it != server_peers_.end(); ) {
            ServerPeer& peer = *it->second;
            if (now_us - peer.last_seen_us > kPeerTimeoutUs) {
                const int fd = (peer.transport == TransportType::Tcp) ? peer.tcp_fd : -1;
                it = server_peers_.erase(it);
                if (fd >= 0) {
                    for (auto cit = server_tcp_clients_.begin(); cit != server_tcp_clients_.end(); ++cit) {
                        if (cit->fd() == fd) {
                            cit->close();
                            server_tcp_clients_.erase(cit);
                            break;
                        }
                    }
                }
                continue;
            }
            if (now_us - peer.last_ping_us >= kPingIntervalUs) {
                peer.last_ping_us = now_us;
                PingPayload ping{now_us};
                const auto body = serialize_ping(ping);
                PacketHeader ph;
                ph.type = PacketType::Ping;
                ph.session_id = peer.session_id;
                ph.seq_num = peer.crypto.next_tx_seq();
                std::vector<uint8_t> out;
                if (peer.crypto.encrypt_packet(ph, body.data(), body.size(), out)) {
                    send_server_packet(peer, out);
                }
            }
            if (now_us - peer.rate_window_start_us >= kRateWindowUs) {
                const double sec = static_cast<double>(now_us - peer.rate_window_start_us) / 1e6;
                peer.tx_kbps = (static_cast<double>(peer.rate_window_tx_bytes) * 8.0 / 1000.0) / sec;
                peer.rx_kbps = (static_cast<double>(peer.rate_window_rx_bytes) * 8.0 / 1000.0) / sec;
                peer.rate_window_tx_bytes = 0;
                peer.rate_window_rx_bytes = 0;
                peer.rate_window_start_us = now_us;
            }
            ++it;
        }

        if (now_us - last_stats_us >= 150'000ULL) {
            last_stats_us = now_us;
            std::vector<PeerStats> snap;
            snap.reserve(server_peers_.size());
            for (const auto& [sid, p] : server_peers_) {
                PeerStats ps;
                ps.session_id = p->session_id;
                ps.name = p->name;
                ps.address = p->endpoint.to_string();
                ps.transport = p->transport;
                ps.mode = p->mode;
                ps.sas_code = p->crypto.sas_code();
                ps.rtt_ms = p->rtt_ms;
                ps.jitter_ms = p->remote_jitter_ms > 0.0 ? p->remote_jitter_ms : p->uplink_jb.jitter_ms();
                ps.loss_percent = p->remote_loss_pct > 0.0 ? p->remote_loss_pct : p->uplink_jb.loss_percent();
                ps.rx_kbps = p->rx_kbps;
                ps.tx_kbps = p->tx_kbps;
                ps.buffer_ms = p->remote_buffer_ms > 0.0 ? p->remote_buffer_ms : p->uplink_jb.buffer_ms();
                ps.packets_sent = p->packets_sent;
                ps.packets_recv = p->packets_recv;
                ps.packets_lost = p->uplink_jb.packets_lost();
                ps.volume = p->volume;
                ps.muted = p->muted;
                snap.push_back(std::move(ps));
            }
            connected_.store(!snap.empty(), std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                cached_peers_ = std::move(snap);
            }
        }
    }
}

void ReSoundEngine::send_client_hello(SessionCrypto& /*crypto*/, EphemeralKeypair& kp,
                                    std::array<uint8_t, 16>& client_nonce) {
    const PairingKey psk = pairing_key();
    HelloInitPayload init;
    init.client_pubkey = kp.pub;
    init.client_nonce = client_nonce;
    init.auth_tag = SessionCrypto::compute_client_auth(psk, kp.pub, client_nonce);
    init.mode = client_cfg_.mode;
    init.codec = client_cfg_.audio.codec;
    init.frame_ms_x10 = client_cfg_.audio.frame_ms_x10;
    init.downlink_channels = client_cfg_.audio.downlink_channels;
    init.uplink_channels = client_cfg_.audio.uplink_channels;
    init.sample_rate = client_cfg_.audio.sample_rate;
    init.opus_bitrate = client_cfg_.audio.opus_bitrate;
    init.client_name = client_cfg_.client_name;

    const auto body = serialize_hello_init(init);
    PacketHeader hdr;
    hdr.type = PacketType::HelloInit;
    hdr.flags = codec_to_flag(init.codec);
    hdr.session_id = 0;
    hdr.seq_num = 0;

    std::vector<uint8_t> pkt(PACKET_HEADER_SIZE + body.size());
    serialize_header(hdr, pkt.data());
    std::memcpy(pkt.data() + PACKET_HEADER_SIZE, body.data(), body.size());
    send_client_raw(pkt);
}

void ReSoundEngine::send_client_raw(const std::vector<uint8_t>& pkt) {
    if (pkt.empty()) return;
    if (client_cfg_.transport == TransportType::Udp) {
        udp_sock_.send_to(Endpoint{client_cfg_.host, client_cfg_.port}, pkt.data(), pkt.size());
    } else {
        client_tcp_.send_frame(pkt.data(), pkt.size());
    }
}

void ReSoundEngine::run_client_loop() {
    SessionCrypto crypto;
    EphemeralKeypair kp = EphemeralKeypair::generate();
    std::array<uint8_t, 16> client_nonce = SessionCrypto::generate_nonce();

    AdaptiveJitterBuffer jb;
    AudioDecoder decoder;
    AudioEncoder mic_encoder;
    DriftResampler resampler;
    RnnoiseDenoiser denoiser;

    std::string server_name = client_cfg_.host;
    CodecType neg_codec = client_cfg_.audio.codec;
    uint8_t neg_frame_ms = client_cfg_.audio.frame_ms_x10;
    uint8_t dl_ch = client_cfg_.audio.downlink_channels;
    uint8_t ul_ch = client_cfg_.audio.uplink_channels;
    uint32_t sr = client_cfg_.audio.sample_rate;

    uint64_t now_us = monotonic_now_us();
    uint64_t last_hello_us = 0;
    uint64_t last_seen_us = now_us;
    uint64_t last_ping_us = now_us;
    uint64_t rate_window_start = now_us;
    uint64_t tx_bytes_win = 0, rx_bytes_win = 0;
    uint64_t packets_sent = 0, packets_recv = 0;
    double tx_kbps = 0.0, rx_kbps = 0.0, rtt_ms = 0.0;
    uint64_t next_play_tick = now_us;
    uint64_t last_stats_us = now_us;
    bool audio_started = false;
    bool handshake_failed_timeout = false;
    const uint64_t start_us = now_us;

    std::vector<uint8_t> pkt_buf;
    std::vector<float> dec_pcm;
    std::vector<float> resampled_pcm;
    std::vector<float> mic_buf;
    uint8_t rx_raw[MAX_PACKET_SIZE];

    auto process_incoming = [&](const uint8_t* data, size_t len) {
        PacketHeader hdr;
        if (!parse_header(data, len, hdr)) return;

        if (!crypto.is_established()) {
            if (hdr.type != PacketType::HelloAck) return;
            HelloAckPayload ack;
            if (!parse_hello_ack(data + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE, ack)) return;

            const PairingKey psk = pairing_key();
            if (!SessionCrypto::verify_server_auth(psk, ack.server_pubkey, kp.pub,
                                                   ack.server_nonce, client_nonce, ack.auth_tag)) {
                set_status("Server authentication failed (wrong pairing key?)");
                return;
            }
            if (!crypto.derive_session_keys(false, psk, kp, ack.server_pubkey,
                                            client_nonce, ack.server_nonce, ack.session_id)) {
                set_status("Key agreement failed");
                return;
            }

            server_name = ack.server_name.empty() ? client_cfg_.host : ack.server_name;
            neg_codec = ack.negotiated_codec;
            neg_frame_ms = ack.negotiated_frame_ms_x10;
            dl_ch = ack.downlink_channels;
            ul_ch = ack.uplink_channels;
            sr = ack.sample_rate;

            jb.configure(client_cfg_.audio.latency, neg_frame_ms, sr);
            decoder.init(neg_codec, sr, dl_ch, neg_frame_ms);
            resampler.configure(dl_ch);
            mic_encoder.init(neg_codec, sr, ul_ch, neg_frame_ms,
                             client_cfg_.audio.mic_bitrate, client_cfg_.audio.enable_fec);
            mic_buf.assign(frame_samples(neg_frame_ms, sr) * ul_ch, 0.0f);
            denoiser.set_enabled(client_cfg_.audio.enable_rnnoise);

            if (audio_ && !audio_started) {
                const uint32_t q = static_cast<uint32_t>(frame_samples(neg_frame_ms, sr));
                if (client_cfg_.mode == StreamMode::SpeakerOnly || client_cfg_.mode == StreamMode::FullDuplex) {
                    audio_->start_output(false, sr, dl_ch, q,
                                         [this](float* out, size_t frames, uint8_t channels) {
                                             const size_t need = frames * channels;
                                             const size_t got = playback_ring_.pop(out, need);
                                             if (got < need) {
                                                 std::fill(out + got, out + need, 0.0f);
                                             }
                                             if (channels >= 2) {
                                                 float pl = 0.0f, pr = 0.0f;
                                                 for (size_t i = 0; i < frames; ++i) {
                                                     pl = std::max(pl, std::fabs(out[i * channels]));
                                                     pr = std::max(pr, std::fabs(out[i * channels + 1]));
                                                 }
                                                 decay_peak(downlink_peak_l_, std::min(pl, 1.0f));
                                                 decay_peak(downlink_peak_r_, std::min(pr, 1.0f));
                                             } else {
                                                 const float p = compute_peak(out, need);
                                                 decay_peak(downlink_peak_l_, p);
                                                 decay_peak(downlink_peak_r_, p);
                                             }
                                         });
                }
                if (client_cfg_.mode == StreamMode::MicOnly || client_cfg_.mode == StreamMode::FullDuplex) {
                    audio_->start_capture(CaptureSource::SystemMonitor, sr, ul_ch, q,
                                          [this](const float* samples, size_t frames, uint8_t channels) {
                                              if (!samples || frames == 0) return;
                                              capture_ring_.push(samples, frames * channels);
                                              decay_peak(uplink_peak_, compute_peak(samples, frames * channels));
                                          });
                }
                audio_started = true;
            }

            const uint64_t t = monotonic_now_us();
            last_seen_us = t;
            last_ping_us = t;
            next_play_tick = t;
            connected_.store(true, std::memory_order_release);
            set_status("Connected to " + server_name + " (SAS " + crypto.sas_code() + ")");
            return;
        }

        PacketHeader dec_hdr;
        std::vector<uint8_t> pt;
        if (!crypto.decrypt_packet(data, len, dec_hdr, pt)) return;

        const uint64_t t = monotonic_now_us();
        last_seen_us = t;
        ++packets_recv;
        rx_bytes_win += len;

        switch (dec_hdr.type) {
            case PacketType::AudioDownlink:
                jb.push(dec_hdr.seq_num, t, std::move(pt));
                break;
            case PacketType::Ping: {
                PingPayload ping;
                if (parse_ping(pt.data(), pt.size(), ping)) {
                    PongPayload pong;
                    pong.echo_timestamp_us = ping.timestamp_us;
                    pong.jitter_us = static_cast<uint32_t>(std::max(0.0, jb.jitter_ms() * 1000.0));
                    pong.loss_permille = static_cast<uint16_t>(std::clamp(jb.loss_percent() * 10.0, 0.0, 1000.0));
                    pong.buffer_ms_x10 = static_cast<uint16_t>(std::clamp(jb.buffer_ms() * 10.0, 0.0, 65535.0));
                    const auto body = serialize_pong(pong);
                    PacketHeader ph;
                    ph.type = PacketType::Pong;
                    ph.session_id = crypto.session_id();
                    ph.seq_num = crypto.next_tx_seq();
                    std::vector<uint8_t> enc;
                    if (crypto.encrypt_packet(ph, body.data(), body.size(), enc)) {
                        send_client_raw(enc);
                        ++packets_sent;
                        tx_bytes_win += enc.size();
                    }
                }
                break;
            }
            case PacketType::Pong: {
                PongPayload pong;
                if (parse_pong(pt.data(), pt.size(), pong) && t >= pong.echo_timestamp_us) {
                    const double sample_rtt = static_cast<double>(t - pong.echo_timestamp_us) / 1000.0;
                    rtt_ms = (rtt_ms <= 0.001) ? sample_rtt : (rtt_ms * 0.8 + sample_rtt * 0.2);
                }
                break;
            }
            case PacketType::Disconnect:
                set_status("Disconnected by server");
                running_.store(false, std::memory_order_release);
                break;
            default:
                break;
        }
    };

    while (running_.load(std::memory_order_acquire)) {
        now_us = monotonic_now_us();

        if (!crypto.is_established()) {
            if (now_us - last_hello_us >= 250'000ULL) {
                last_hello_us = now_us;
                send_client_hello(crypto, kp, client_nonce);
            }
            if (now_us - start_us > 5'000'000ULL) {
                handshake_failed_timeout = true;
                set_status("Handshake timed out (check host, port, and pairing key)");
                break;
            }
        }

        const int fd = (client_cfg_.transport == TransportType::Udp) ? udp_sock_.fd() : client_tcp_.fd();
        struct pollfd pfd{fd, POLLIN, 0};
        ::poll(&pfd, 1, 2);

        if (client_cfg_.transport == TransportType::Udp) {
            if (pfd.revents & POLLIN) {
                for (int iter = 0; iter < 64; ++iter) {
                    Endpoint src;
                    const ssize_t n = udp_sock_.recv_from(rx_raw, sizeof(rx_raw), src);
                    if (n <= 0) break;
                    process_incoming(rx_raw, static_cast<size_t>(n));
                }
            }
        } else {
            std::vector<std::vector<uint8_t>> frames;
            bool ok = true;
            if (pfd.revents & (POLLIN | POLLERR | POLLHUP)) {
                ok = client_tcp_.recv_frames(frames);
            }
            for (const auto& f : frames) {
                process_incoming(f.data(), f.size());
            }
            if (ok) ok = client_tcp_.flush_send();
            if (!ok) {
                set_status("TCP connection lost");
                break;
            }
        }

        if (!crypto.is_established()) continue;

        now_us = monotonic_now_us();
        const uint64_t frame_period_us = static_cast<uint64_t>(neg_frame_ms) * 100ULL;

        // 1. Drain jitter buffer -> decode (or PLC) -> drift resample -> volume -> playback ring
        if ((client_cfg_.mode == StreamMode::SpeakerOnly || client_cfg_.mode == StreamMode::FullDuplex) &&
            now_us >= next_play_tick) {
            next_play_tick += frame_period_us;
            if (now_us > next_play_tick + frame_period_us * 4) {
                next_play_tick = now_us + frame_period_us;
            }

            bool is_plc = false;
            if (jb.pop_next(pkt_buf, is_plc)) {
                const uint8_t* ptr = is_plc ? nullptr : pkt_buf.data();
                const size_t sz = is_plc ? 0 : pkt_buf.size();
                if (decoder.decode(ptr, sz, dec_pcm)) {
                    resampler.update_ratio(jb.buffer_ms(), jb.target_buffer_ms());
                    resampler.process(dec_pcm.data(), dec_pcm.size() / dl_ch, resampled_pcm);
                    const float vol = muted_.load(std::memory_order_relaxed)
                                          ? 0.0f
                                          : master_volume_.load(std::memory_order_relaxed);
                    for (float& s : resampled_pcm) {
                        s = std::clamp(s * vol, -1.0f, 1.0f);
                    }
                    playback_ring_.push(resampled_pcm.data(), resampled_pcm.size());
                }
            }
        }

        // 2. Capture mic uplink -> optional RNNoise -> encode -> encrypt -> send
        if (client_cfg_.mode == StreamMode::MicOnly || client_cfg_.mode == StreamMode::FullDuplex) {
            const size_t mic_need = mic_buf.size();
            while (mic_need > 0 && capture_ring_.available_read() >= mic_need) {
                capture_ring_.pop(mic_buf.data(), mic_need);
                const float g = mic_muted_.load(std::memory_order_relaxed)
                                    ? 0.0f
                                    : mic_volume_.load(std::memory_order_relaxed);
                for (float& s : mic_buf) s = std::clamp(s * g, -1.0f, 1.0f);
                if (ul_ch == 1 && rnnoise_enabled_.load(std::memory_order_relaxed)) {
                    denoiser.set_enabled(true);
                    denoiser.process_mono(mic_buf.data(), mic_need);
                }
                std::vector<uint8_t> enc_audio;
                if (mic_encoder.encode(mic_buf.data(), mic_need / ul_ch, enc_audio)) {
                    PacketHeader hdr;
                    hdr.type = PacketType::AudioUplink;
                    hdr.flags = codec_to_flag(neg_codec);
                    if (ul_ch >= 2) hdr.flags |= FLAG_STEREO;
                    hdr.session_id = crypto.session_id();
                    hdr.seq_num = crypto.next_tx_seq();
                    std::vector<uint8_t> encrypted;
                    if (crypto.encrypt_packet(hdr, enc_audio.data(), enc_audio.size(), encrypted)) {
                        send_client_raw(encrypted);
                        ++packets_sent;
                        tx_bytes_win += encrypted.size();
                    }
                }
            }
        }

        // 3. Periodic ping & telemetry update
        if (now_us - last_ping_us >= kPingIntervalUs) {
            last_ping_us = now_us;
            PingPayload ping{now_us};
            const auto body = serialize_ping(ping);
            PacketHeader ph;
            ph.type = PacketType::Ping;
            ph.session_id = crypto.session_id();
            ph.seq_num = crypto.next_tx_seq();
            std::vector<uint8_t> enc;
            if (crypto.encrypt_packet(ph, body.data(), body.size(), enc)) {
                send_client_raw(enc);
                ++packets_sent;
                tx_bytes_win += enc.size();
            }
        }

        if (now_us - last_seen_us > kPeerTimeoutUs) {
            set_status("Connection timed out");
            break;
        }

        if (now_us - rate_window_start >= kRateWindowUs) {
            const double sec = static_cast<double>(now_us - rate_window_start) / 1e6;
            tx_kbps = (static_cast<double>(tx_bytes_win) * 8.0 / 1000.0) / sec;
            rx_kbps = (static_cast<double>(rx_bytes_win) * 8.0 / 1000.0) / sec;
            tx_bytes_win = 0;
            rx_bytes_win = 0;
            rate_window_start = now_us;
        }

        if (now_us - last_stats_us >= 150'000ULL) {
            last_stats_us = now_us;
            PeerStats ps;
            ps.session_id = crypto.session_id();
            ps.name = server_name;
            ps.address = client_cfg_.host + ":" + std::to_string(client_cfg_.port);
            ps.transport = client_cfg_.transport;
            ps.mode = client_cfg_.mode;
            ps.sas_code = crypto.sas_code();
            ps.rtt_ms = rtt_ms;
            ps.jitter_ms = jb.jitter_ms();
            ps.loss_percent = jb.loss_percent();
            ps.rx_kbps = rx_kbps;
            ps.tx_kbps = tx_kbps;
            ps.buffer_ms = jb.buffer_ms();
            ps.packets_sent = packets_sent;
            ps.packets_recv = packets_recv;
            ps.packets_lost = jb.packets_lost();
            ps.volume = master_volume_.load(std::memory_order_relaxed);
            ps.muted = muted_.load(std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(stats_mutex_);
            cached_peers_ = {ps};
        }
    }

    // Graceful disconnect packet
    if (crypto.is_established()) {
        PacketHeader dh;
        dh.type = PacketType::Disconnect;
        dh.session_id = crypto.session_id();
        dh.seq_num = crypto.next_tx_seq();
        std::vector<uint8_t> enc;
        if (crypto.encrypt_packet(dh, nullptr, 0, enc)) {
            send_client_raw(enc);
        }
    }

    connected_.store(false, std::memory_order_release);
    if (handshake_failed_timeout) {
        running_.store(false, std::memory_order_release);
    }
}

} // namespace resound
