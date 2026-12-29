#include "resound/crypto.hpp"
#include "resound/pairing.hpp"
#include "resound/protocol.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace resound;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main() {
    ensure_crypto_init();

    // 1. PairingKey round-trip & PIN derivation
    PairingKey key = PairingKey::generate_random();
    const std::string b64 = key.to_base64url();
    PairingKey key2 = PairingKey::from_secret_string(b64);
    CHECK(key.equals(key2), "PairingKey base64url round-trip");
    CHECK(key.fingerprint_hex().size() == 8, "PairingKey fingerprint length");

    PairingKey pinA = PairingKey::from_secret_string("482913");
    PairingKey pinB = PairingKey::from_secret_string(" 482913 ");
    PairingKey pinC = PairingKey::from_secret_string("482914");
    CHECK(pinA.equals(pinB), "PIN KDF deterministic with whitespace trim");
    CHECK(!pinA.equals(pinC), "Different PIN produces different key");

    // 2. Handshake auth & X25519 ECDH + SAS match
    auto c_kp = EphemeralKeypair::generate();
    auto s_kp = EphemeralKeypair::generate();
    const auto c_nonce = SessionCrypto::generate_nonce();
    const auto s_nonce = SessionCrypto::generate_nonce();
    const uint32_t sid = SessionCrypto::generate_session_id();

    const auto c_auth = SessionCrypto::compute_client_auth(key, c_kp.pub, c_nonce);
    CHECK(SessionCrypto::verify_client_auth(key, c_kp.pub, c_nonce, c_auth), "Client auth valid");
    CHECK(!SessionCrypto::verify_client_auth(pinC, c_kp.pub, c_nonce, c_auth), "Wrong PSK rejected");

    const auto s_auth = SessionCrypto::compute_server_auth(key, s_kp.pub, c_kp.pub, s_nonce, c_nonce);
    CHECK(SessionCrypto::verify_server_auth(key, s_kp.pub, c_kp.pub, s_nonce, c_nonce, s_auth), "Server auth valid");
    CHECK(!SessionCrypto::verify_server_auth(pinC, s_kp.pub, c_kp.pub, s_nonce, c_nonce, s_auth), "Server auth wrong PSK rejected");

    std::array<uint8_t, 32> c_pub_copy = c_kp.pub;
    std::array<uint8_t, 32> s_pub_copy = s_kp.pub;

    SessionCrypto srv_crypto, cli_crypto;
    CHECK(srv_crypto.derive_session_keys(true, key, s_kp, c_pub_copy, c_nonce, s_nonce, sid), "Server key derivation");
    CHECK(cli_crypto.derive_session_keys(false, key, c_kp, s_pub_copy, c_nonce, s_nonce, sid), "Client key derivation");
    CHECK(srv_crypto.sas_code() == cli_crypto.sas_code(), "SAS codes match");
    CHECK(srv_crypto.sas_code().size() == 7 && srv_crypto.sas_code()[3] == '-', "SAS format XXX-XXX");

    // 3. Encrypt/decrypt round-trip (both directions)
    const std::string msg = "Hello ReSound encrypted audio payload!";
    PacketHeader tx_hdr;
    tx_hdr.type = PacketType::AudioDownlink;
    tx_hdr.flags = FLAG_OPUS | FLAG_STEREO;
    tx_hdr.session_id = sid;
    tx_hdr.seq_num = 100;

    std::vector<uint8_t> ct, pt;
    PacketHeader rx_hdr;
    CHECK(srv_crypto.encrypt_packet(tx_hdr, reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), ct),
          "Server encrypt");
    CHECK(cli_crypto.decrypt_packet(ct.data(), ct.size(), rx_hdr, pt), "Client decrypt");
    CHECK(std::string(pt.begin(), pt.end()) == msg, "Decrypted plaintext matches");
    CHECK(rx_hdr.seq_num == 100 && rx_hdr.session_id == sid, "Header preserved");

    // 4. Tampered ciphertext & AAD header rejection
    auto tampered = ct;
    tampered.back() ^= 0x01;
    CHECK(!cli_crypto.decrypt_packet(tampered.data(), tampered.size(), rx_hdr, pt), "Tampered tag rejected");

    auto tampered_hdr = ct;
    tampered_hdr[5] = static_cast<uint8_t>(PacketType::Ping); // change packet type in AAD
    CHECK(!cli_crypto.decrypt_packet(tampered_hdr.data(), tampered_hdr.size(), rx_hdr, pt), "Tampered AAD rejected");

    // 5. Anti-replay window: duplicate rejected, out-of-order accepted once, forged huge seq does NOT poison window!
    CHECK(!cli_crypto.decrypt_packet(ct.data(), ct.size(), rx_hdr, pt), "Duplicate replay rejected");

    // Forged packet with huge seq = 999999
    std::vector<uint8_t> forged = ct;
    write_u64_be(forged.data() + 12, 999999ULL);
    CHECK(!cli_crypto.decrypt_packet(forged.data(), forged.size(), rx_hdr, pt), "Forged high-seq rejected");

    // Legitimate packet seq=99 (out-of-order within window) MUST still succeed!
    tx_hdr.seq_num = 99;
    CHECK(srv_crypto.encrypt_packet(tx_hdr, reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), ct), "Encrypt seq 99");
    CHECK(cli_crypto.decrypt_packet(ct.data(), ct.size(), rx_hdr, pt), "Out-of-order seq 99 accepted (window not poisoned!)");
    CHECK(!cli_crypto.decrypt_packet(ct.data(), ct.size(), rx_hdr, pt), "Replayed seq 99 rejected");

    // Packet older than 64 behind highest (seq=35 vs highest=100) rejected
    tx_hdr.seq_num = 35;
    CHECK(srv_crypto.encrypt_packet(tx_hdr, reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), ct), "Encrypt seq 35");
    CHECK(!cli_crypto.decrypt_packet(ct.data(), ct.size(), rx_hdr, pt), "Old seq 35 outside 64-pkt window rejected");

    // 6. Pairing URI round-trip
    PairingInfo pi;
    pi.host = "192.168.1.42";
    pi.port = 59123;
    pi.psk_b64_or_pin = key.to_base64url();
    pi.name = "Arch CachyOS Rig";
    pi.mode = StreamMode::FullDuplex;
    pi.transport = TransportType::Tcp;
    const std::string uri = format_pairing_uri(pi);
    PairingInfo parsed;
    CHECK(parse_pairing_uri(uri, parsed), "Parse pairing URI");
    CHECK(parsed.host == pi.host && parsed.port == pi.port &&
              parsed.psk_b64_or_pin == pi.psk_b64_or_pin &&
              parsed.name == pi.name &&
              parsed.mode == pi.mode &&
              parsed.transport == pi.transport,
          "Pairing URI fields match");

    std::cout << "[PASS] test_crypto (X25519, XChaCha20-Poly1305, SAS=" << srv_crypto.sas_code()
              << ", ReplayWindow, PairingURI)\n";
    return 0;
}
