#pragma once

#include "resound/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace resound {

inline constexpr std::array<uint8_t, 4> PACKET_MAGIC = {'R', 'S', 'N', 'D'};
inline constexpr size_t PACKET_HEADER_SIZE = 20;
inline constexpr size_t MAX_NAME_LEN = 64;
inline constexpr const char* DISCOVERY_QUERY_MAGIC = "RESOUNDDISC1?";
inline constexpr const char* DISCOVERY_REPLY_MAGIC = "RESOUNDDISC1!";

enum class PacketType : uint8_t {
    HelloInit = 1,
    HelloAck = 2,
    AudioDownlink = 3,
    AudioUplink = 4,
    Ping = 5,
    Pong = 6,
    Control = 7,
    Disconnect = 8,
};

inline constexpr uint16_t FLAG_ENCRYPTED = 1u << 0;
inline constexpr uint16_t FLAG_OPUS      = 1u << 1;
inline constexpr uint16_t FLAG_PCM16     = 1u << 2;
inline constexpr uint16_t FLAG_PCM32F    = 1u << 3;
inline constexpr uint16_t FLAG_STEREO    = 1u << 4;
inline constexpr uint16_t FLAG_FEC       = 1u << 5;

enum class ControlSubType : uint8_t {
    SetVolume = 1,
    SetMute = 2,
    SetMode = 3,
};

struct PacketHeader {
    uint8_t version = PROTOCOL_VERSION;
    PacketType type = PacketType::AudioDownlink;
    uint16_t flags = 0;
    uint32_t session_id = 0;
    uint64_t seq_num = 0;
};

struct HelloInitPayload {
    std::array<uint8_t, 32> client_pubkey{};
    std::array<uint8_t, 16> client_nonce{};
    std::array<uint8_t, 32> auth_tag{};
    StreamMode mode = StreamMode::FullDuplex;
    CodecType codec = CodecType::Opus;
    uint8_t frame_ms_x10 = 50;
    uint8_t downlink_channels = 2;
    uint8_t uplink_channels = 1;
    uint32_t sample_rate = SAMPLE_RATE;
    uint32_t opus_bitrate = 192000;
    std::string client_name;
};

struct HelloAckPayload {
    std::array<uint8_t, 32> server_pubkey{};
    std::array<uint8_t, 16> server_nonce{};
    std::array<uint8_t, 32> auth_tag{};
    uint32_t session_id = 0;
    CodecType negotiated_codec = CodecType::Opus;
    uint8_t negotiated_frame_ms_x10 = 50;
    uint8_t downlink_channels = 2;
    uint8_t uplink_channels = 1;
    uint32_t sample_rate = SAMPLE_RATE;
    std::string server_name;
};

struct PingPayload {
    uint64_t timestamp_us = 0;
};

struct PongPayload {
    uint64_t echo_timestamp_us = 0;
    uint32_t jitter_us = 0;
    uint16_t loss_permille = 0;
    uint16_t buffer_ms_x10 = 0;
};

struct ControlPayload {
    ControlSubType sub_type = ControlSubType::SetVolume;
    float value = 1.0f;
    uint32_t flags = 0;
};

// Strict bounds-checked big-endian wire helpers
void write_u16_be(uint8_t* dst, uint16_t v) noexcept;
void write_u32_be(uint8_t* dst, uint32_t v) noexcept;
void write_u64_be(uint8_t* dst, uint64_t v) noexcept;
void write_f32_be(uint8_t* dst, float v) noexcept;

uint16_t read_u16_be(const uint8_t* src) noexcept;
uint32_t read_u32_be(const uint8_t* src) noexcept;
uint64_t read_u64_be(const uint8_t* src) noexcept;
float read_f32_be(const uint8_t* src) noexcept;

void serialize_header(const PacketHeader& hdr, uint8_t out[PACKET_HEADER_SIZE]) noexcept;
bool parse_header(const uint8_t* data, size_t len, PacketHeader& out_hdr) noexcept;

std::vector<uint8_t> serialize_hello_init(const HelloInitPayload& p);
bool parse_hello_init(const uint8_t* data, size_t len, HelloInitPayload& out);

std::vector<uint8_t> serialize_hello_ack(const HelloAckPayload& p);
bool parse_hello_ack(const uint8_t* data, size_t len, HelloAckPayload& out);

std::vector<uint8_t> serialize_ping(const PingPayload& p);
bool parse_ping(const uint8_t* data, size_t len, PingPayload& out);

std::vector<uint8_t> serialize_pong(const PongPayload& p);
bool parse_pong(const uint8_t* data, size_t len, PongPayload& out);

std::vector<uint8_t> serialize_control(const ControlPayload& p);
bool parse_control(const uint8_t* data, size_t len, ControlPayload& out);

std::vector<uint8_t> serialize_discovery_query();
bool is_discovery_query(const uint8_t* data, size_t len) noexcept;

std::vector<uint8_t> serialize_discovery_reply(const DiscoveredServer& info);
bool parse_discovery_reply(const uint8_t* data, size_t len, const std::string& sender_ip,
                           DiscoveredServer& out);

uint16_t codec_to_flag(CodecType codec) noexcept;

} // namespace resound
