#include "resound/crypto.hpp"

#include <sodium.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>

namespace resound {

namespace {

std::once_flag g_sodium_once;

void blake2b_keyed(const uint8_t* key, size_t key_len,
                   const char* domain,
                   const std::vector<std::pair<const uint8_t*, size_t>>& parts,
                   uint8_t* out, size_t out_len) {
    crypto_generichash_state st;
    crypto_generichash_init(&st, key, key_len, out_len);
    if (domain && domain[0] != '\0') {
        crypto_generichash_update(&st, reinterpret_cast<const uint8_t*>(domain), std::strlen(domain));
    }
    for (const auto& [ptr, sz] : parts) {
        if (ptr && sz > 0) {
            crypto_generichash_update(&st, ptr, sz);
        }
    }
    crypto_generichash_final(&st, out, out_len);
    sodium_memzero(&st, sizeof(st));
}

void build_nonce(const std::array<uint8_t, 12>& salt,
                 uint32_t session_id,
                 uint64_t seq_num,
                 uint8_t out[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES]) noexcept {
    std::memcpy(out, salt.data(), 12);
    write_u32_be(out + 12, session_id);
    write_u64_be(out + 16, seq_num);
}

} // namespace

void ensure_crypto_init() {
    std::call_once(g_sodium_once, []() {
        if (sodium_init() < 0) {
            throw std::runtime_error("libsodium initialization failed");
        }
    });
}

// --- PairingKey ---

PairingKey::PairingKey() {
    ensure_crypto_init();
}

PairingKey::~PairingKey() {
    sodium_memzero(key_.data(), key_.size());
}

PairingKey::PairingKey(const PairingKey& other) noexcept : key_(other.key_) {}

PairingKey& PairingKey::operator=(const PairingKey& other) noexcept {
    if (this != &other) {
        key_ = other.key_;
    }
    return *this;
}

PairingKey::PairingKey(PairingKey&& other) noexcept : key_(other.key_) {
    sodium_memzero(other.key_.data(), other.key_.size());
}

PairingKey& PairingKey::operator=(PairingKey&& other) noexcept {
    if (this != &other) {
        key_ = other.key_;
        sodium_memzero(other.key_.data(), other.key_.size());
    }
    return *this;
}

PairingKey PairingKey::generate_random() {
    ensure_crypto_init();
    PairingKey k;
    randombytes_buf(k.key_.data(), k.key_.size());
    return k;
}

PairingKey PairingKey::from_secret_string(std::string_view input) {
    ensure_crypto_init();
    PairingKey k;

    // Trim leading/trailing whitespace
    while (!input.empty() && (input.front() == ' ' || input.front() == '\t' ||
                              input.front() == '\r' || input.front() == '\n')) {
        input.remove_prefix(1);
    }
    while (!input.empty() && (input.back() == ' ' || input.back() == '\t' ||
                              input.back() == '\r' || input.back() == '\n')) {
        input.remove_suffix(1);
    }

    size_t bin_len = 0;
    std::array<uint8_t, kSize> decoded{};
    if (!input.empty() &&
        sodium_base642bin(decoded.data(), decoded.size(), input.data(), input.size(),
                          nullptr, &bin_len, nullptr,
                          sodium_base64_VARIANT_URLSAFE_NO_PADDING) == 0 &&
        bin_len == kSize) {
        k.key_ = decoded;
        sodium_memzero(decoded.data(), decoded.size());
        return k;
    }

    // Also accept standard base64 with padding
    if (!input.empty() &&
        sodium_base642bin(decoded.data(), decoded.size(), input.data(), input.size(),
                          nullptr, &bin_len, nullptr,
                          sodium_base64_VARIANT_ORIGINAL) == 0 &&
        bin_len == kSize) {
        k.key_ = decoded;
        sodium_memzero(decoded.data(), decoded.size());
        return k;
    }

    // Otherwise derive a 256-bit key from PIN or passphrase using domain-separated BLAKE2b
    blake2b_keyed(nullptr, 0, "RESOUND-V1-PIN-KDF",
                  {{reinterpret_cast<const uint8_t*>(input.data()), input.size()}},
                  k.key_.data(), k.key_.size());
    return k;
}

std::string PairingKey::to_base64url() const {
    const size_t max_len = sodium_base64_ENCODED_LEN(kSize, sodium_base64_VARIANT_URLSAFE_NO_PADDING);
    std::string out(max_len, '\0');
    sodium_bin2base64(out.data(), out.size(), key_.data(), key_.size(),
                      sodium_base64_VARIANT_URLSAFE_NO_PADDING);
    out.resize(std::strlen(out.c_str()));
    return out;
}

std::string PairingKey::fingerprint_hex() const {
    std::array<uint8_t, 16> digest{};
    blake2b_keyed(nullptr, 0, "RESOUND-V1-FP", {{key_.data(), key_.size()}},
                  digest.data(), digest.size());
    char hex[9];
    std::snprintf(hex, sizeof(hex), "%02x%02x%02x%02x",
                  digest[0], digest[1], digest[2], digest[3]);
    return std::string(hex);
}

bool PairingKey::equals(const PairingKey& other) const noexcept {
    return sodium_memcmp(key_.data(), other.key_.data(), kSize) == 0;
}

// --- ReplayWindow ---

bool ReplayWindow::check_only(uint64_t seq) const noexcept {
    if (!initialized_) return true;
    if (seq > highest_seq_) return true;
    const uint64_t diff = highest_seq_ - seq;
    if (diff >= 64) return false;
    return ((bitmap_ >> diff) & 1ULL) == 0;
}

void ReplayWindow::commit(uint64_t seq) noexcept {
    if (!initialized_) {
        initialized_ = true;
        highest_seq_ = seq;
        bitmap_ = 1ULL;
        return;
    }
    if (seq > highest_seq_) {
        const uint64_t shift = seq - highest_seq_;
        if (shift >= 64) {
            bitmap_ = 1ULL;
        } else {
            bitmap_ = (bitmap_ << shift) | 1ULL;
        }
        highest_seq_ = seq;
    } else {
        const uint64_t diff = highest_seq_ - seq;
        if (diff < 64) {
            bitmap_ |= (1ULL << diff);
        }
    }
}

bool ReplayWindow::check_and_commit(uint64_t seq) noexcept {
    if (!check_only(seq)) return false;
    commit(seq);
    return true;
}

// --- EphemeralKeypair ---

EphemeralKeypair::~EphemeralKeypair() {
    sodium_memzero(sec.data(), sec.size());
}

EphemeralKeypair::EphemeralKeypair(EphemeralKeypair&& other) noexcept
    : pub(other.pub), sec(other.sec) {
    sodium_memzero(other.sec.data(), other.sec.size());
}

EphemeralKeypair& EphemeralKeypair::operator=(EphemeralKeypair&& other) noexcept {
    if (this != &other) {
        pub = other.pub;
        sec = other.sec;
        sodium_memzero(other.sec.data(), other.sec.size());
    }
    return *this;
}

EphemeralKeypair EphemeralKeypair::generate() {
    ensure_crypto_init();
    EphemeralKeypair kp;
    randombytes_buf(kp.sec.data(), kp.sec.size());
    crypto_scalarmult_base(kp.pub.data(), kp.sec.data());
    return kp;
}

// --- SessionCrypto ---

SessionCrypto::~SessionCrypto() {
    clear();
}

SessionCrypto::SessionCrypto(SessionCrypto&& other) noexcept
    : established_(other.established_),
      session_id_(other.session_id_),
      tx_seq_(other.tx_seq_),
      tx_key_(other.tx_key_),
      tx_salt_(other.tx_salt_),
      rx_key_(other.rx_key_),
      rx_salt_(other.rx_salt_),
      sas_code_(std::move(other.sas_code_)),
      replay_window_(other.replay_window_) {
    other.clear();
}

SessionCrypto& SessionCrypto::operator=(SessionCrypto&& other) noexcept {
    if (this != &other) {
        clear();
        established_ = other.established_;
        session_id_ = other.session_id_;
        tx_seq_ = other.tx_seq_;
        tx_key_ = other.tx_key_;
        tx_salt_ = other.tx_salt_;
        rx_key_ = other.rx_key_;
        rx_salt_ = other.rx_salt_;
        sas_code_ = std::move(other.sas_code_);
        replay_window_ = other.replay_window_;
        other.clear();
    }
    return *this;
}

void SessionCrypto::clear() noexcept {
    established_ = false;
    session_id_ = 0;
    tx_seq_ = 1;
    sodium_memzero(tx_key_.data(), tx_key_.size());
    sodium_memzero(tx_salt_.data(), tx_salt_.size());
    sodium_memzero(rx_key_.data(), rx_key_.size());
    sodium_memzero(rx_salt_.data(), rx_salt_.size());
    sas_code_.clear();
    replay_window_.reset();
}

std::array<uint8_t, 16> SessionCrypto::generate_nonce() {
    ensure_crypto_init();
    std::array<uint8_t, 16> n{};
    randombytes_buf(n.data(), n.size());
    return n;
}

uint32_t SessionCrypto::generate_session_id() {
    ensure_crypto_init();
    uint32_t id = 0;
    while (id == 0) {
        id = randombytes_random();
    }
    return id;
}

std::array<uint8_t, 32> SessionCrypto::compute_client_auth(
    const PairingKey& psk,
    const std::array<uint8_t, 32>& client_pk,
    const std::array<uint8_t, 16>& client_nonce) {
    ensure_crypto_init();
    std::array<uint8_t, 32> tag{};
    blake2b_keyed(psk.bytes().data(), psk.bytes().size(), "RESOUND-V1-CLIENT-AUTH",
                  {{client_pk.data(), client_pk.size()},
                   {client_nonce.data(), client_nonce.size()}},
                  tag.data(), tag.size());
    return tag;
}

bool SessionCrypto::verify_client_auth(
    const PairingKey& psk,
    const std::array<uint8_t, 32>& client_pk,
    const std::array<uint8_t, 16>& client_nonce,
    const std::array<uint8_t, 32>& provided_tag) {
    const auto expected = compute_client_auth(psk, client_pk, client_nonce);
    return sodium_memcmp(expected.data(), provided_tag.data(), expected.size()) == 0;
}

std::array<uint8_t, 32> SessionCrypto::compute_server_auth(
    const PairingKey& psk,
    const std::array<uint8_t, 32>& server_pk,
    const std::array<uint8_t, 32>& client_pk,
    const std::array<uint8_t, 16>& server_nonce,
    const std::array<uint8_t, 16>& client_nonce) {
    ensure_crypto_init();
    std::array<uint8_t, 32> tag{};
    blake2b_keyed(psk.bytes().data(), psk.bytes().size(), "RESOUND-V1-SERVER-AUTH",
                  {{server_pk.data(), server_pk.size()},
                   {client_pk.data(), client_pk.size()},
                   {server_nonce.data(), server_nonce.size()},
                   {client_nonce.data(), client_nonce.size()}},
                  tag.data(), tag.size());
    return tag;
}

bool SessionCrypto::verify_server_auth(
    const PairingKey& psk,
    const std::array<uint8_t, 32>& server_pk,
    const std::array<uint8_t, 32>& client_pk,
    const std::array<uint8_t, 16>& server_nonce,
    const std::array<uint8_t, 16>& client_nonce,
    const std::array<uint8_t, 32>& provided_tag) {
    const auto expected = compute_server_auth(psk, server_pk, client_pk, server_nonce, client_nonce);
    return sodium_memcmp(expected.data(), provided_tag.data(), expected.size()) == 0;
}

bool SessionCrypto::derive_session_keys(
    bool is_server,
    const PairingKey& psk,
    EphemeralKeypair& my_kp,
    const std::array<uint8_t, 32>& peer_pk,
    const std::array<uint8_t, 16>& client_nonce,
    const std::array<uint8_t, 16>& server_nonce,
    uint32_t session_id) {
    ensure_crypto_init();
    clear();

    std::array<uint8_t, 32> shared{};
    if (crypto_scalarmult(shared.data(), my_kp.sec.data(), peer_pk.data()) != 0) {
        sodium_memzero(my_kp.sec.data(), my_kp.sec.size());
        sodium_memzero(shared.data(), shared.size());
        return false;
    }

    // Immediately wipe ephemeral secret key
    sodium_memzero(my_kp.sec.data(), my_kp.sec.size());

    const auto& client_pk = is_server ? peer_pk : my_kp.pub;
    const auto& server_pk = is_server ? my_kp.pub : peer_pk;

    std::array<uint8_t, 32> master{};
    blake2b_keyed(psk.bytes().data(), psk.bytes().size(), "RESOUND-V1-MASTER",
                  {{shared.data(), shared.size()},
                   {client_pk.data(), client_pk.size()},
                   {server_pk.data(), server_pk.size()},
                   {client_nonce.data(), client_nonce.size()},
                   {server_nonce.data(), server_nonce.size()}},
                  master.data(), master.size());

    std::array<uint8_t, 32> s2c_key{};
    std::array<uint8_t, 12> s2c_salt{};
    std::array<uint8_t, 32> c2s_key{};
    std::array<uint8_t, 12> c2s_salt{};

    blake2b_keyed(master.data(), master.size(), "RESOUND-V1-S2C-KEY", {}, s2c_key.data(), s2c_key.size());
    blake2b_keyed(master.data(), master.size(), "RESOUND-V1-S2C-SALT", {}, s2c_salt.data(), s2c_salt.size());
    blake2b_keyed(master.data(), master.size(), "RESOUND-V1-C2S-KEY", {}, c2s_key.data(), c2s_key.size());
    blake2b_keyed(master.data(), master.size(), "RESOUND-V1-C2S-SALT", {}, c2s_salt.data(), c2s_salt.size());

    std::array<uint8_t, 4> sas_raw{};
    blake2b_keyed(master.data(), master.size(), "RESOUND-V1-SAS", {}, sas_raw.data(), sas_raw.size());
    const uint32_t sas_num = read_u32_be(sas_raw.data()) % 1000000u;
    char sas_buf[8];
    std::snprintf(sas_buf, sizeof(sas_buf), "%03u-%03u", sas_num / 1000u, sas_num % 1000u);
    sas_code_ = sas_buf;

    if (is_server) {
        tx_key_ = s2c_key;
        tx_salt_ = s2c_salt;
        rx_key_ = c2s_key;
        rx_salt_ = c2s_salt;
    } else {
        tx_key_ = c2s_key;
        tx_salt_ = c2s_salt;
        rx_key_ = s2c_key;
        rx_salt_ = s2c_salt;
    }

    sodium_memzero(shared.data(), shared.size());
    sodium_memzero(master.data(), master.size());
    sodium_memzero(s2c_key.data(), s2c_key.size());
    sodium_memzero(c2s_key.data(), c2s_key.size());

    session_id_ = session_id;
    tx_seq_ = 1;
    replay_window_.reset();
    established_ = true;
    return true;
}

bool SessionCrypto::encrypt_packet(const PacketHeader& hdr,
                                   const uint8_t* plaintext,
                                   size_t plaintext_len,
                                   std::vector<uint8_t>& out_packet) const {
    if (!established_) return false;
    PacketHeader enc_hdr = hdr;
    enc_hdr.flags |= FLAG_ENCRYPTED;

    out_packet.resize(PACKET_HEADER_SIZE + plaintext_len + kAeadTagSize);
    serialize_header(enc_hdr, out_packet.data());

    uint8_t nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    build_nonce(tx_salt_, enc_hdr.session_id, enc_hdr.seq_num, nonce);

    unsigned long long ct_len = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_encrypt(
        out_packet.data() + PACKET_HEADER_SIZE,
        &ct_len,
        plaintext,
        plaintext_len,
        out_packet.data(),
        PACKET_HEADER_SIZE,
        nullptr,
        nonce,
        tx_key_.data());

    sodium_memzero(nonce, sizeof(nonce));
    if (rc != 0) {
        out_packet.clear();
        return false;
    }
    out_packet.resize(PACKET_HEADER_SIZE + static_cast<size_t>(ct_len));
    return true;
}

bool SessionCrypto::decrypt_packet(const uint8_t* raw,
                                   size_t raw_len,
                                   PacketHeader& out_hdr,
                                   std::vector<uint8_t>& out_plaintext) {
    if (!established_ || !raw || raw_len < PACKET_HEADER_SIZE + kAeadTagSize) {
        return false;
    }

    if (!parse_header(raw, raw_len, out_hdr)) return false;
    if ((out_hdr.flags & FLAG_ENCRYPTED) == 0) return false;
    if (out_hdr.session_id != session_id_) return false;

    // Check replay window WITHOUT mutating it yet.
    if (!replay_window_.check_only(out_hdr.seq_num)) return false;

    const size_t ct_len = raw_len - PACKET_HEADER_SIZE;
    out_plaintext.resize(ct_len - kAeadTagSize);

    uint8_t nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    build_nonce(rx_salt_, out_hdr.session_id, out_hdr.seq_num, nonce);

    unsigned long long pt_len = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
        out_plaintext.data(),
        &pt_len,
        nullptr,
        raw + PACKET_HEADER_SIZE,
        ct_len,
        raw,
        PACKET_HEADER_SIZE,
        nonce,
        rx_key_.data());

    sodium_memzero(nonce, sizeof(nonce));
    if (rc != 0) {
        out_plaintext.clear();
        return false;
    }

    // ONLY commit sequence number AFTER AEAD authentication succeeds!
    replay_window_.commit(out_hdr.seq_num);
    out_plaintext.resize(static_cast<size_t>(pt_len));
    return true;
}

} // namespace resound
