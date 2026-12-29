#pragma once

#include "resound/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace resound {

struct Endpoint {
    std::string ip;
    uint16_t port = 0;

    bool operator==(const Endpoint& other) const noexcept {
        return ip == other.ip && port == other.port;
    }

    std::string to_string() const {
        return ip + ":" + std::to_string(port);
    }
};

uint64_t monotonic_now_us() noexcept;
uint64_t monotonic_now_ms() noexcept;

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket();

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    UdpSocket(UdpSocket&& other) noexcept;
    UdpSocket& operator=(UdpSocket&& other) noexcept;

    bool bind(uint16_t port, bool enable_broadcast = false, const std::string& bind_ip = "0.0.0.0");
    void close() noexcept;
    bool is_open() const noexcept { return fd_ >= 0; }
    int fd() const noexcept { return fd_; }
    uint16_t local_port() const noexcept { return local_port_; }

    bool send_to(const Endpoint& dst, const uint8_t* data, size_t len) const;
    // Returns >0 bytes read, 0 if would block, -1 on error.
    ssize_t recv_from(uint8_t* buf, size_t max_len, Endpoint& out_src) const;

private:
    int fd_ = -1;
    uint16_t local_port_ = 0;
    bool allow_broadcast_ = false;
};

class TcpConnection {
public:
    TcpConnection() = default;
    explicit TcpConnection(int fd, Endpoint peer);
    ~TcpConnection();

    TcpConnection(const TcpConnection&) = delete;
    TcpConnection& operator=(const TcpConnection&) = delete;
    TcpConnection(TcpConnection&& other) noexcept;
    TcpConnection& operator=(TcpConnection&& other) noexcept;

    bool connect_nonblocking(const std::string& host, uint16_t port, int timeout_ms = 2500);
    void close() noexcept;
    bool is_open() const noexcept { return fd_ >= 0; }
    int fd() const noexcept { return fd_; }
    const Endpoint& peer() const noexcept { return peer_; }

    // Sends a 2-byte big-endian length-prefixed frame. Returns false on fatal error.
    bool send_frame(const uint8_t* data, size_t len);
    // Flushes any pending outbound bytes. Returns false on fatal error.
    bool flush_send();
    // Receives complete frames into out_frames. Returns false if connection closed/broken.
    bool recv_frames(std::vector<std::vector<uint8_t>>& out_frames);

private:
    void apply_low_latency_opts() const;

    int fd_ = -1;
    Endpoint peer_;
    std::vector<uint8_t> rx_buf_;
    std::vector<uint8_t> tx_buf_;
    size_t tx_offset_ = 0;
};

class TcpListener {
public:
    TcpListener() = default;
    ~TcpListener();

    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;

    bool listen(uint16_t port, const std::string& bind_ip = "0.0.0.0");
    void close() noexcept;
    bool is_open() const noexcept { return fd_ >= 0; }
    int fd() const noexcept { return fd_; }
    uint16_t local_port() const noexcept { return local_port_; }

    // Non-blocking accept; returns empty/closed TcpConnection if none ready.
    TcpConnection accept();

private:
    int fd_ = -1;
    uint16_t local_port_ = 0;
};

// UDP LAN discovery helper
class DiscoveryClient {
public:
    // Sends discovery probes to broadcast + loopback and listens for timeout_ms.
    static std::vector<DiscoveredServer> scan(uint16_t discovery_port = DISCOVERY_PORT,
                                              int timeout_ms = 500,
                                              bool include_loopback = true);
};

} // namespace resound
