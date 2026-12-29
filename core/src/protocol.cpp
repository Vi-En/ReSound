#include "resound/protocol.hpp"

#include <algorithm>
#include <cstring>

namespace resound {

void write_u16_be(uint8_t* dst, uint16_t v) noexcept {
    dst[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[1] = static_cast<uint8_t>(v & 0xFFu);
}

void write_u32_be(uint8_t* dst, uint32_t v) noexcept {
    dst[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[3] = static_cast<uint8_t>(v & 0xFFu);
}

void write_u64_be(uint8_t* dst, uint64_t v) noexcept {
    for (int i = 7; i >= 0; --i) {
        dst[7 - i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFu);
    }
}

void write_f32_be(uint8_t* dst, float v) noexcept {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    write_u32_be(dst, bits);
}

uint16_t read_u16_be(const uint8_t* src) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(src[0]) << 8) |
                                 static_cast<uint16_t>(src[1]));
}

uint32_t read_u32_be(const uint8_t* src) noexcept {
    return (static_cast<uint32_t>(src[0]) << 24) |
           (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8) |
           static_cast<uint32_t>(src[3]);
}

uint64_t read_u64_be(const uint8_t* src) noexcept {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v = (v << 8) | static_cast<uint64_t>(src[i]);
    }
    return v;
}

float read_f32_be(const uint8_t* src) noexcept {
    const uint32_t bits = read_u32_be(src);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

uint16_t codec_to_flag(CodecType codec) noexcept {
    switch (codec) {
        case CodecType::Opus:   return FLAG_OPUS;
        case CodecType::Pcm16:  return FLAG_PCM16;
        case CodecType::Pcm32F: return FLAG_PCM32F;
    }
    return FLAG_OPUS;
}

void serialize_header(const PacketHeader& hdr, uint8_t out[PACKET_HEADER_SIZE]) noexcept {
    std::memcpy(out, PACKET_MAGIC.data(), 4);
    out[4] = hdr.version;
    out[5] = static_cast<uint8_t>(hdr.type);
    write_u16_be(out + 6, hdr.flags);
    write_u32_be(out + 8, hdr.session_id);
    write_u64_be(out + 12, hdr.seq_num);
}

bool parse_header(const uint8_t* data, size_t len, PacketHeader& out_hdr) noexcept {
    if (!data || len < PACKET_HEADER_SIZE) return false;
    if (std::memcmp(data, PACKET_MAGIC.data(), 4) != 0) return false;
    if (data[4] != PROTOCOL_VERSION) return false;

    const uint8_t t = data[5];
    if (t < static_cast<uint8_t>(PacketType::HelloInit) ||
        t > static_cast<uint8_t>(PacketType::Disconnect)) {
        return false;
    }

    out_hdr.version = data[4];
    out_hdr.type = static_cast<PacketType>(t);
    out_hdr.flags = read_u16_be(data + 6);
    out_hdr.session_id = read_u32_be(data + 8);
    out_hdr.seq_num = read_u64_be(data + 12);
    return true;
}

std::vector<uint8_t> serialize_hello_init(const HelloInitPayload& p) {
    const size_t name_len = std::min<size_t>(p.client_name.size(), MAX_NAME_LEN);
    // 32 + 16 + 32 + 1 + 1 + 1 + 1 + 1 + 4 + 4 + 1 + name_len = 94 + name_len
    std::vector<uint8_t> buf(94 + name_len);
    size_t off = 0;
    std::memcpy(buf.data() + off, p.client_pubkey.data(), 32); off += 32;
    std::memcpy(buf.data() + off, p.client_nonce.data(), 16);  off += 16;
    std::memcpy(buf.data() + off, p.auth_tag.data(), 32);      off += 32;
    buf[off++] = static_cast<uint8_t>(p.mode);
    buf[off++] = static_cast<uint8_t>(p.codec);
    buf[off++] = p.frame_ms_x10;
    buf[off++] = p.downlink_channels;
    buf[off++] = p.uplink_channels;
    write_u32_be(buf.data() + off, p.sample_rate);  off += 4;
    write_u32_be(buf.data() + off, p.opus_bitrate); off += 4;
    buf[off++] = static_cast<uint8_t>(name_len);
    if (name_len > 0) {
        std::memcpy(buf.data() + off, p.client_name.data(), name_len);
    }
    return buf;
}

bool parse_hello_init(const uint8_t* data, size_t len, HelloInitPayload& out) {
    if (!data || len < 94) return false;
    size_t off = 0;
    std::memcpy(out.client_pubkey.data(), data + off, 32); off += 32;
    std::memcpy(out.client_nonce.data(), data + off, 16);  off += 16;
    std::memcpy(out.auth_tag.data(), data + off, 32);      off += 32;

    const uint8_t mode = data[off++];
    const uint8_t codec = data[off++];
    if (mode > static_cast<uint8_t>(StreamMode::FullDuplex)) return false;
    if (codec > static_cast<uint8_t>(CodecType::Pcm32F)) return false;

    out.mode = static_cast<StreamMode>(mode);
    out.codec = static_cast<CodecType>(codec);
    out.frame_ms_x10 = data[off++];
    out.downlink_channels = data[off++];
    out.uplink_channels = data[off++];
    out.sample_rate = read_u32_be(data + off);  off += 4;
    out.opus_bitrate = read_u32_be(data + off); off += 4;

    const uint8_t name_len = data[off++];
    if (name_len > MAX_NAME_LEN || off + name_len > len) return false;
    if (out.downlink_channels < 1 || out.downlink_channels > 2) return false;
    if (out.uplink_channels < 1 || out.uplink_channels > 2) return false;
    if (out.sample_rate != 48000) return false;

    out.client_name.assign(reinterpret_cast<const char*>(data + off), name_len);
    return true;
}

std::vector<uint8_t> serialize_hello_ack(const HelloAckPayload& p) {
    const size_t name_len = std::min<size_t>(p.server_name.size(), MAX_NAME_LEN);
    // 32 + 16 + 32 + 4 + 1 + 1 + 1 + 1 + 4 + 1 + name_len = 93 + name_len
    std::vector<uint8_t> buf(93 + name_len);
    size_t off = 0;
    std::memcpy(buf.data() + off, p.server_pubkey.data(), 32); off += 32;
    std::memcpy(buf.data() + off, p.server_nonce.data(), 16);  off += 16;
    std::memcpy(buf.data() + off, p.auth_tag.data(), 32);      off += 32;
    write_u32_be(buf.data() + off, p.session_id); off += 4;
    buf[off++] = static_cast<uint8_t>(p.negotiated_codec);
    buf[off++] = p.negotiated_frame_ms_x10;
    buf[off++] = p.downlink_channels;
    buf[off++] = p.uplink_channels;
    write_u32_be(buf.data() + off, p.sample_rate); off += 4;
    buf[off++] = static_cast<uint8_t>(name_len);
    if (name_len > 0) {
        std::memcpy(buf.data() + off, p.server_name.data(), name_len);
    }
    return buf;
}

bool parse_hello_ack(const uint8_t* data, size_t len, HelloAckPayload& out) {
    if (!data || len < 93) return false;
    size_t off = 0;
    std::memcpy(out.server_pubkey.data(), data + off, 32); off += 32;
    std::memcpy(out.server_nonce.data(), data + off, 16);  off += 16;
    std::memcpy(out.auth_tag.data(), data + off, 32);      off += 32;
    out.session_id = read_u32_be(data + off); off += 4;

    const uint8_t codec = data[off++];
    if (codec > static_cast<uint8_t>(CodecType::Pcm32F)) return false;
    out.negotiated_codec = static_cast<CodecType>(codec);
    out.negotiated_frame_ms_x10 = data[off++];
    out.downlink_channels = data[off++];
    out.uplink_channels = data[off++];
    out.sample_rate = read_u32_be(data + off); off += 4;

    const uint8_t name_len = data[off++];
    if (name_len > MAX_NAME_LEN || off + name_len > len) return false;
    if (out.session_id == 0) return false;
    if (out.downlink_channels < 1 || out.downlink_channels > 2) return false;
    if (out.uplink_channels < 1 || out.uplink_channels > 2) return false;
    if (out.sample_rate != 48000) return false;

    out.server_name.assign(reinterpret_cast<const char*>(data + off), name_len);
    return true;
}

std::vector<uint8_t> serialize_ping(const PingPayload& p) {
    std::vector<uint8_t> buf(8);
    write_u64_be(buf.data(), p.timestamp_us);
    return buf;
}

bool parse_ping(const uint8_t* data, size_t len, PingPayload& out) {
    if (!data || len < 8) return false;
    out.timestamp_us = read_u64_be(data);
    return true;
}

std::vector<uint8_t> serialize_pong(const PongPayload& p) {
    std::vector<uint8_t> buf(16);
    write_u64_be(buf.data(), p.echo_timestamp_us);
    write_u32_be(buf.data() + 8, p.jitter_us);
    write_u16_be(buf.data() + 12, p.loss_permille);
    write_u16_be(buf.data() + 14, p.buffer_ms_x10);
    return buf;
}

bool parse_pong(const uint8_t* data, size_t len, PongPayload& out) {
    if (!data || len < 16) return false;
    out.echo_timestamp_us = read_u64_be(data);
    out.jitter_us = read_u32_be(data + 8);
    out.loss_permille = read_u16_be(data + 12);
    out.buffer_ms_x10 = read_u16_be(data + 14);
    return true;
}

std::vector<uint8_t> serialize_control(const ControlPayload& p) {
    std::vector<uint8_t> buf(9);
    buf[0] = static_cast<uint8_t>(p.sub_type);
    write_f32_be(buf.data() + 1, p.value);
    write_u32_be(buf.data() + 5, p.flags);
    return buf;
}

bool parse_control(const uint8_t* data, size_t len, ControlPayload& out) {
    if (!data || len < 9) return false;
    const uint8_t st = data[0];
    if (st < static_cast<uint8_t>(ControlSubType::SetVolume) ||
        st > static_cast<uint8_t>(ControlSubType::SetMode)) {
        return false;
    }
    out.sub_type = static_cast<ControlSubType>(st);
    out.value = read_f32_be(data + 1);
    out.flags = read_u32_be(data + 5);
    return true;
}

std::vector<uint8_t> serialize_discovery_query() {
    const size_t n = std::strlen(DISCOVERY_QUERY_MAGIC);
    std::vector<uint8_t> buf(n);
    std::memcpy(buf.data(), DISCOVERY_QUERY_MAGIC, n);
    return buf;
}

bool is_discovery_query(const uint8_t* data, size_t len) noexcept {
    const size_t n = std::strlen(DISCOVERY_QUERY_MAGIC);
    return data && len == n && std::memcmp(data, DISCOVERY_QUERY_MAGIC, n) == 0;
}

std::vector<uint8_t> serialize_discovery_reply(const DiscoveredServer& info) {
    const size_t magic_len = std::strlen(DISCOVERY_REPLY_MAGIC);
    const size_t fp_len = std::min<size_t>(info.key_fingerprint.size(), 32);
    const size_t be_len = std::min<size_t>(info.backend.size(), 32);
    const size_t name_len = std::min<size_t>(info.name.size(), MAX_NAME_LEN);

    std::vector<uint8_t> buf(magic_len + 2 + 1 + 1 + fp_len + 1 + be_len + 1 + name_len);
    size_t off = 0;
    std::memcpy(buf.data() + off, DISCOVERY_REPLY_MAGIC, magic_len); off += magic_len;
    write_u16_be(buf.data() + off, info.port); off += 2;
    buf[off++] = info.supported_modes;
    buf[off++] = static_cast<uint8_t>(fp_len);
    std::memcpy(buf.data() + off, info.key_fingerprint.data(), fp_len); off += fp_len;
    buf[off++] = static_cast<uint8_t>(be_len);
    std::memcpy(buf.data() + off, info.backend.data(), be_len); off += be_len;
    buf[off++] = static_cast<uint8_t>(name_len);
    std::memcpy(buf.data() + off, info.name.data(), name_len);
    return buf;
}

bool parse_discovery_reply(const uint8_t* data, size_t len, const std::string& sender_ip,
                           DiscoveredServer& out) {
    const size_t magic_len = std::strlen(DISCOVERY_REPLY_MAGIC);
    if (!data || len < magic_len + 6) return false;
    if (std::memcmp(data, DISCOVERY_REPLY_MAGIC, magic_len) != 0) return false;

    size_t off = magic_len;
    out.host = sender_ip;
    out.port = read_u16_be(data + off); off += 2;
    out.supported_modes = data[off++];

    if (off >= len) return false;
    const size_t fp_len = data[off++];
    if (fp_len > 32 || off + fp_len >= len) return false;
    out.key_fingerprint.assign(reinterpret_cast<const char*>(data + off), fp_len);
    off += fp_len;

    const size_t be_len = data[off++];
    if (be_len > 32 || off + be_len >= len) return false;
    out.backend.assign(reinterpret_cast<const char*>(data + off), be_len);
    off += be_len;

    const size_t name_len = data[off++];
    if (name_len > MAX_NAME_LEN || off + name_len > len) return false;
    out.name.assign(reinterpret_cast<const char*>(data + off), name_len);
    return true;
}

} // namespace resound
