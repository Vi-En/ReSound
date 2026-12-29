#pragma once

#include "resound/types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

struct OpusEncoder;
struct OpusDecoder;

namespace resound {

// Clamps raw PCM frame sizes so UDP datagrams stay safely below MAX_UDP_PAYLOAD (1350B).
uint8_t effective_frame_ms_x10(CodecType codec, uint8_t requested_ms_x10, uint8_t channels) noexcept;

class AudioEncoder {
public:
    AudioEncoder() = default;
    ~AudioEncoder();

    AudioEncoder(const AudioEncoder&) = delete;
    AudioEncoder& operator=(const AudioEncoder&) = delete;

    bool init(CodecType codec, uint32_t sample_rate, uint8_t channels,
              uint8_t frame_ms_x10, uint32_t bitrate, bool enable_fec);
    void reset();

    bool set_bitrate(uint32_t bitrate);
    bool is_initialized() const noexcept { return initialized_; }
    CodecType codec() const noexcept { return codec_; }
    uint8_t channels() const noexcept { return channels_; }
    size_t frame_samples_count() const noexcept { return frame_samples_; }

    // Input must contain frame_samples_count() * channels() interleaved float32 samples.
    bool encode(const float* pcm_in, size_t frames, std::vector<uint8_t>& out_packet);

private:
    bool initialized_ = false;
    CodecType codec_ = CodecType::Opus;
    uint32_t sample_rate_ = SAMPLE_RATE;
    uint8_t channels_ = 2;
    uint8_t frame_ms_x10_ = 50;
    size_t frame_samples_ = 240;
    OpusEncoder* opus_ = nullptr;
};

class AudioDecoder {
public:
    AudioDecoder() = default;
    ~AudioDecoder();

    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    bool init(CodecType codec, uint32_t sample_rate, uint8_t channels, uint8_t frame_ms_x10);
    void reset();

    bool is_initialized() const noexcept { return initialized_; }
    CodecType codec() const noexcept { return codec_; }
    uint8_t channels() const noexcept { return channels_; }
    size_t frame_samples_count() const noexcept { return frame_samples_; }

    // Pass packet == nullptr or packet_len == 0 to invoke Packet Loss Concealment (PLC).
    bool decode(const uint8_t* packet, size_t packet_len, std::vector<float>& out_pcm);

private:
    bool initialized_ = false;
    CodecType codec_ = CodecType::Opus;
    uint32_t sample_rate_ = SAMPLE_RATE;
    uint8_t channels_ = 2;
    uint8_t frame_ms_x10_ = 50;
    size_t frame_samples_ = 240;
    OpusDecoder* opus_ = nullptr;
};

} // namespace resound
