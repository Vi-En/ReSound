#pragma once

#include "resound/protocol.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace resound {

void ensure_crypto_init();

class PairingKey {
public:
    static constexpr size_t kSize = 32;

    PairingKey();
    ~PairingKey();

    PairingKey(const PairingKey& other) noexcept;
    PairingKey& operator=(const PairingKey& other) noexcept;
    PairingKey(PairingKey&& other) noexcept;
    PairingKey& operator=(PairingKey&& other) noexcept;

    static PairingKey generate_random();
    static PairingKey from_secret_string(std::string_view input);

    const std::array<uint8_t, kSize>& bytes() const noexcept { return key_; }
    std::string to_base64url() const;
    std::string fingerprint_hex() const;
    bool equals(const PairingKey& other) const noexcept;

private:
    std::array<uint8_t, kSize> key_{};
};

// Sliding 64-packet anti-replay window.
// Call check_only() BEFORE AEAD verification, and commit() ONLY AFTER AEAD succeeds.
class ReplayWindow {
public:
    ReplayWindow() = default;

    void reset() noexcept {
        initialized_ = false;
        highest_seq_ = 0;
        bitmap_ = 0;
    }

    bool check_only(uint64_t seq) const noexcept;
    bool check_and_commit(uint64_t seq) noexcept;
    void commit(uint64_t seq) noexcept;

private:
    bool initialized_ = false;
    uint64_t highest_seq_ = 0;
    uint64_t bitmap_ = 0; // bit 0 corresponds to highest_seq_, bit 63 to highest_seq_ - 63
};

struct EphemeralKeypair {
    std::array<uint8_t, 32> pub{};
    std::array<uint8_t, 32> sec{};

    EphemeralKeypair() = default;
    ~EphemeralKeypair();

    EphemeralKeypair(const EphemeralKeypair&) = delete;
    EphemeralKeypair& operator=(const EphemeralKeypair&) = delete;
    EphemeralKeypair(EphemeralKeypair&& other) noexcept;
    EphemeralKeypair& operator=(EphemeralKeypair&& other) noexcept;

    static EphemeralKeypair generate();
};

class SessionCrypto {
public:
    static constexpr size_t kAeadTagSize = 16;

    SessionCrypto() = default;
    ~SessionCrypto();

    SessionCrypto(const SessionCrypto&) = delete;
    SessionCrypto& operator=(const SessionCrypto&) = delete;
    SessionCrypto(SessionCrypto&& other) noexcept;
    SessionCrypto& operator=(SessionCrypto&& other) noexcept;

    static std::array<uint8_t, 16> generate_nonce();
    static uint32_t generate_session_id();

    static std::array<uint8_t, 32> compute_client_auth(
        const PairingKey& psk,
        const std::array<uint8_t, 32>& client_pk,
        const std::array<uint8_t, 16>& client_nonce);

    static bool verify_client_auth(
        const PairingKey& psk,
        const std::array<uint8_t, 32>& client_pk,
        const std::array<uint8_t, 16>& client_nonce,
        const std::array<uint8_t, 32>& provided_tag);

    static std::array<uint8_t, 32> compute_server_auth(
        const PairingKey& psk,
        const std::array<uint8_t, 32>& server_pk,
        const std::array<uint8_t, 32>& client_pk,
        const std::array<uint8_t, 16>& server_nonce,
        const std::array<uint8_t, 16>& client_nonce);

    static bool verify_server_auth(
        const PairingKey& psk,
        const std::array<uint8_t, 32>& server_pk,
        const std::array<uint8_t, 32>& client_pk,
        const std::array<uint8_t, 16>& server_nonce,
        const std::array<uint8_t, 16>& client_nonce,
        const std::array<uint8_t, 32>& provided_tag);

    // Derives directional XChaCha20-Poly1305 session keys & salts + 6-digit SAS code.
    // Returns false if peer_pk is a low-order / invalid Curve25519 point.
    bool derive_session_keys(
        bool is_server,
        const PairingKey& psk,
        EphemeralKeypair& my_kp,
        const std::array<uint8_t, 32>& peer_pk,
        const std::array<uint8_t, 16>& client_nonce,
        const std::array<uint8_t, 16>& server_nonce,
        uint32_t session_id);

    bool is_established() const noexcept { return established_; }
    uint32_t session_id() const noexcept { return session_id_; }
    const std::string& sas_code() const noexcept { return sas_code_; }

    uint64_t next_tx_seq() noexcept { return tx_seq_++; }

    bool encrypt_packet(const PacketHeader& hdr,
                        const uint8_t* plaintext,
                        size_t plaintext_len,
                        std::vector<uint8_t>& out_packet) const;

    // Verifies header, session_id, replay window check, AEAD tag, and ONLY commits
    // the sequence number into the replay window after authentication succeeds.
    bool decrypt_packet(const uint8_t* raw,
                        size_t raw_len,
                        PacketHeader& out_hdr,
                        std::vector<uint8_t>& out_plaintext);

    void clear() noexcept;

private:
    bool established_ = false;
    uint32_t session_id_ = 0;
    uint64_t tx_seq_ = 1;
    std::array<uint8_t, 32> tx_key_{};
    std::array<uint8_t, 12> tx_salt_{};
    std::array<uint8_t, 32> rx_key_{};
    std::array<uint8_t, 12> rx_salt_{};
    std::string sas_code_;
    ReplayWindow replay_window_;
};

} // namespace resound
