#include "resound/transport.hpp"
#include "resound/lan_guard.hpp"
#include "resound/protocol.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <unordered_map>

namespace resound {

namespace {

bool set_nonblocking(int fd) noexcept {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

} // namespace

uint64_t monotonic_now_us() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

uint64_t monotonic_now_ms() noexcept {
    return monotonic_now_us() / 1000ULL;
}

// --- UdpSocket ---

UdpSocket::~UdpSocket() {
    close();
}

UdpSocket::UdpSocket(UdpSocket&& other) noexcept
    : fd_(other.fd_), local_port_(other.local_port_), allow_broadcast_(other.allow_broadcast_) {
    other.fd_ = -1;
    other.local_port_ = 0;
    other.allow_broadcast_ = false;
}

UdpSocket& UdpSocket::operator=(UdpSocket&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        local_port_ = other.local_port_;
        allow_broadcast_ = other.allow_broadcast_;
        other.fd_ = -1;
        other.local_port_ = 0;
        other.allow_broadcast_ = false;
    }
    return *this;
}

bool UdpSocket::bind(uint16_t port, bool enable_broadcast, const std::string& bind_ip) {
    close();
    if (!bind_ip.empty() && bind_ip != "0.0.0.0" && !is_strictly_lan_ip(bind_ip)) {
        record_blocked_non_lan();
        return false;
    }

    fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ < 0) return false;

    int yes = 1;
    ::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    allow_broadcast_ = enable_broadcast;
    if (enable_broadcast) {
        ::setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    }

    apply_lan_only_socket_opts(fd_, true);

    // Best-effort low-latency DSCP EF (0xB8) QoS marking
    int tos = 0xB8;
    ::setsockopt(fd_, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));

    int buf_sz = 262144;
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &buf_sz, sizeof(buf_sz));
    ::setsockopt(fd_, SOL_SOCKET, SO_SNDBUF, &buf_sz, sizeof(buf_sz));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (bind_ip.empty() || bind_ip == "0.0.0.0") {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    } else if (::inet_pton(AF_INET, bind_ip.c_str(), &addr.sin_addr) != 1) {
        close();
        return false;
    }

    if (::bind(fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close();
        return false;
    }

    if (!set_nonblocking(fd_)) {
        close();
        return false;
    }

    socklen_t alen = sizeof(addr);
    if (::getsockname(fd_, reinterpret_cast<struct sockaddr*>(&addr), &alen) == 0) {
        local_port_ = ntohs(addr.sin_port);
    } else {
        local_port_ = port;
    }
    return true;
}

void UdpSocket::close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    local_port_ = 0;
    allow_broadcast_ = false;
}

bool UdpSocket::send_to(const Endpoint& dst, const uint8_t* data, size_t len) const {
    if (fd_ < 0 || !data || len == 0) return false;
    const bool allowed = allow_broadcast_
                             ? is_allowed_discovery_dest(dst.ip)
                             : is_strictly_lan_ip(dst.ip);
    if (!allowed) {
        record_blocked_non_lan();
        return false;
    }

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(dst.port);
    if (::inet_pton(AF_INET, dst.ip.c_str(), &addr.sin_addr) != 1) return false;

    const ssize_t sent = ::sendto(fd_, data, len, MSG_NOSIGNAL,
                                  reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr));
    return sent == static_cast<ssize_t>(len);
}

ssize_t UdpSocket::recv_from(uint8_t* buf, size_t max_len, Endpoint& out_src) const {
    if (fd_ < 0 || !buf || max_len == 0) return -1;
    struct sockaddr_in addr{};
    socklen_t alen = sizeof(addr);
    const ssize_t n = ::recvfrom(fd_, buf, max_len, 0,
                                 reinterpret_cast<struct sockaddr*>(&addr), &alen);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return 0;
        }
        return -1;
    }
    char ipbuf[INET_ADDRSTRLEN]{};
    ::inet_ntop(AF_INET, &addr.sin_addr, ipbuf, sizeof(ipbuf));
    if (!is_strictly_lan_ip(ipbuf)) {
        record_blocked_non_lan();
        return 0;
    }
    out_src.ip = ipbuf;
    out_src.port = ntohs(addr.sin_port);
    return n;
}

// --- TcpConnection ---

TcpConnection::TcpConnection(int fd, Endpoint peer) : fd_(fd), peer_(std::move(peer)) {
    if (fd_ >= 0) {
        set_nonblocking(fd_);
        apply_low_latency_opts();
    }
}

TcpConnection::~TcpConnection() {
    close();
}

TcpConnection::TcpConnection(TcpConnection&& other) noexcept
    : fd_(other.fd_),
      peer_(std::move(other.peer_)),
      rx_buf_(std::move(other.rx_buf_)),
      tx_buf_(std::move(other.tx_buf_)),
      tx_offset_(other.tx_offset_) {
    other.fd_ = -1;
    other.tx_offset_ = 0;
}

TcpConnection& TcpConnection::operator=(TcpConnection&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        peer_ = std::move(other.peer_);
        rx_buf_ = std::move(other.rx_buf_);
        tx_buf_ = std::move(other.tx_buf_);
        tx_offset_ = other.tx_offset_;
        other.fd_ = -1;
        other.tx_offset_ = 0;
    }
    return *this;
}

void TcpConnection::apply_low_latency_opts() const {
    if (fd_ < 0) return;
    int yes = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
#ifdef TCP_QUICKACK
    ::setsockopt(fd_, IPPROTO_TCP, TCP_QUICKACK, &yes, sizeof(yes));
#endif
    int buf_sz = 262144;
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &buf_sz, sizeof(buf_sz));
    ::setsockopt(fd_, SOL_SOCKET, SO_SNDBUF, &buf_sz, sizeof(buf_sz));
}

bool TcpConnection::connect_nonblocking(const std::string& host, uint16_t port, int timeout_ms) {
    close();

    // Strictly parse numeric IPv4 literal only (no DNS lookups) and enforce LAN-only range.
    uint32_t host_order = 0;
    if (!parse_ipv4_literal(host, host_order) || !is_strictly_lan_ipv4(host_order)) {
        record_blocked_non_lan();
        return false;
    }

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(host_order);

    int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return false;
    }

    apply_lan_only_socket_opts(sock, false);

    if (!set_nonblocking(sock)) {
        ::close(sock);
        return false;
    }

    int rc = ::connect(sock, reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr));
    if (rc != 0 && errno != EINPROGRESS) {
        ::close(sock);
        return false;
    }

    if (rc != 0) {
        struct pollfd pfd{};
        pfd.fd = sock;
        pfd.events = POLLOUT;
        const int pr = ::poll(&pfd, 1, timeout_ms);
        if (pr <= 0) {
            ::close(sock);
            return false;
        }
        int so_err = 0;
        socklen_t elen = sizeof(so_err);
        if (::getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &elen) != 0 || so_err != 0) {
            ::close(sock);
            return false;
        }
    }

    char ipbuf[INET_ADDRSTRLEN]{};
    ::inet_ntop(AF_INET, &addr.sin_addr, ipbuf, sizeof(ipbuf));
    peer_.ip = ipbuf;
    peer_.port = port;

    fd_ = sock;
    apply_low_latency_opts();
    return true;
}

void TcpConnection::close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    rx_buf_.clear();
    tx_buf_.clear();
    tx_offset_ = 0;
}

bool TcpConnection::send_frame(const uint8_t* data, size_t len) {
    if (fd_ < 0 || !data || len == 0 || len > MAX_PACKET_SIZE) return false;
    // Prevent unbounded send backlog on stalled peer
    if (tx_buf_.size() - tx_offset_ > 131072) return false;

    uint8_t hdr[2];
    write_u16_be(hdr, static_cast<uint16_t>(len));
    tx_buf_.insert(tx_buf_.end(), hdr, hdr + 2);
    tx_buf_.insert(tx_buf_.end(), data, data + len);
    return flush_send();
}

bool TcpConnection::flush_send() {
    if (fd_ < 0) return false;
    while (tx_offset_ < tx_buf_.size()) {
        const ssize_t n = ::send(fd_, tx_buf_.data() + tx_offset_,
                                 tx_buf_.size() - tx_offset_, MSG_NOSIGNAL);
        if (n > 0) {
            tx_offset_ += static_cast<size_t>(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    if (tx_offset_ >= tx_buf_.size()) {
        tx_buf_.clear();
        tx_offset_ = 0;
    } else if (tx_offset_ > 16384) {
        tx_buf_.erase(tx_buf_.begin(), tx_buf_.begin() + static_cast<ptrdiff_t>(tx_offset_));
        tx_offset_ = 0;
    }
    return true;
}

bool TcpConnection::recv_frames(std::vector<std::vector<uint8_t>>& out_frames) {
    if (fd_ < 0) return false;
    uint8_t tmp[4096];
    for (;;) {
        const ssize_t n = ::recv(fd_, tmp, sizeof(tmp), 0);
        if (n > 0) {
            rx_buf_.insert(rx_buf_.end(), tmp, tmp + n);
            if (rx_buf_.size() > 262144) return false;
        } else if (n == 0) {
            return false; // orderly disconnect
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        } else if (errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }

    size_t consumed = 0;
    while (rx_buf_.size() - consumed >= 2) {
        const uint16_t frame_len = read_u16_be(rx_buf_.data() + consumed);
        if (frame_len == 0 || frame_len > MAX_PACKET_SIZE) {
            return false; // invalid/malicious frame length
        }
        if (rx_buf_.size() - consumed < 2u + frame_len) {
            break;
        }
        std::vector<uint8_t> frame(rx_buf_.begin() + static_cast<ptrdiff_t>(consumed + 2),
                                   rx_buf_.begin() + static_cast<ptrdiff_t>(consumed + 2 + frame_len));
        out_frames.push_back(std::move(frame));
        consumed += 2u + frame_len;
    }

    if (consumed > 0) {
        rx_buf_.erase(rx_buf_.begin(), rx_buf_.begin() + static_cast<ptrdiff_t>(consumed));
    }
#ifdef TCP_QUICKACK
    int yes = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_QUICKACK, &yes, sizeof(yes));
#endif
    return true;
}

// --- TcpListener ---

TcpListener::~TcpListener() {
    close();
}

bool TcpListener::listen(uint16_t port, const std::string& bind_ip) {
    close();
    if (!bind_ip.empty() && bind_ip != "0.0.0.0" && !is_strictly_lan_ip(bind_ip)) {
        record_blocked_non_lan();
        return false;
    }

    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) return false;

    int yes = 1;
    ::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    apply_lan_only_socket_opts(fd_, false);

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (bind_ip.empty() || bind_ip == "0.0.0.0") {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    } else if (::inet_pton(AF_INET, bind_ip.c_str(), &addr.sin_addr) != 1) {
        close();
        return false;
    }

    if (::bind(fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close();
        return false;
    }
    if (::listen(fd_, 16) != 0) {
        close();
        return false;
    }
    if (!set_nonblocking(fd_)) {
        close();
        return false;
    }

    socklen_t alen = sizeof(addr);
    if (::getsockname(fd_, reinterpret_cast<struct sockaddr*>(&addr), &alen) == 0) {
        local_port_ = ntohs(addr.sin_port);
    } else {
        local_port_ = port;
    }
    return true;
}

void TcpListener::close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    local_port_ = 0;
}

TcpConnection TcpListener::accept() {
    if (fd_ < 0) return TcpConnection();
    struct sockaddr_in addr{};
    socklen_t alen = sizeof(addr);
    const int cfd = ::accept(fd_, reinterpret_cast<struct sockaddr*>(&addr), &alen);
    if (cfd < 0) return TcpConnection();

    char ipbuf[INET_ADDRSTRLEN]{};
    ::inet_ntop(AF_INET, &addr.sin_addr, ipbuf, sizeof(ipbuf));
    if (!is_strictly_lan_ip(ipbuf)) {
        ::close(cfd);
        record_blocked_non_lan();
        return TcpConnection();
    }
    Endpoint peer{ipbuf, ntohs(addr.sin_port)};
    return TcpConnection(cfd, std::move(peer));
}

// --- DiscoveryClient ---

std::vector<DiscoveredServer> DiscoveryClient::scan(uint16_t discovery_port,
                                                    int timeout_ms,
                                                    bool include_loopback) {
    std::vector<DiscoveredServer> results;
    UdpSocket sock;
    if (!sock.bind(0, true)) {
        return results;
    }

    const auto query = serialize_discovery_query();
    sock.send_to(Endpoint{"255.255.255.255", discovery_port}, query.data(), query.size());
    if (include_loopback) {
        sock.send_to(Endpoint{"127.0.0.1", discovery_port}, query.data(), query.size());
    }

    const uint64_t deadline = monotonic_now_ms() + static_cast<uint64_t>(std::max(50, timeout_ms));
    std::unordered_map<std::string, size_t> seen;
    uint8_t buf[1024];

    while (monotonic_now_ms() < deadline) {
        const uint64_t now = monotonic_now_ms();
        const int wait_ms = static_cast<int>(std::min<uint64_t>(50, deadline - now));
        struct pollfd pfd{};
        pfd.fd = sock.fd();
        pfd.events = POLLIN;
        if (::poll(&pfd, 1, wait_ms) <= 0) continue;

        Endpoint src;
        const ssize_t n = sock.recv_from(buf, sizeof(buf), src);
        if (n <= 0) continue;

        DiscoveredServer srv;
        if (parse_discovery_reply(buf, static_cast<size_t>(n), src.ip, srv)) {
            srv.last_seen_ms = now;
            const std::string key = srv.host + ":" + std::to_string(srv.port);
            auto it = seen.find(key);
            if (it == seen.end()) {
                seen[key] = results.size();
                results.push_back(std::move(srv));
            } else {
                results[it->second] = std::move(srv);
            }
        }
    }

    return results;
}

} // namespace resound
