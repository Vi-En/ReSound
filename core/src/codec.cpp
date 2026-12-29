#include "resound/codec.hpp"

#include <opus/opus.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace resound {

uint8_t effective_frame_ms_x10(CodecType codec, uint8_t requested_ms_x10, uint8_t channels) noexcept {
    // Valid Opus frame durations: 2.5, 5, 10, 20 ms
    uint8_t ms = requested_ms_x10;
    if (ms != 25 && ms != 50 && ms != 100 && ms != 200) {
        ms = 50;
    }
    if (codec == CodecType::Pcm16) {
        // Max bytes <= 1200 to leave room for header + AEAD tag inside 1350B UDP payload
        if (channels >= 2 && ms > 50) return 50; // 240*2*2 = 960B
        if (channels == 1 && ms > 100) return 100; // 480*1*2 = 960B
    } else if (codec == CodecType::Pcm32F) {
        if (channels >= 2 && ms > 25) return 25; // 120*2*4 = 960B
        if (channels == 1 && ms > 50) return 50; // 240*1*4 = 960B
    }
    return ms;
}

// --- AudioEncoder ---

AudioEncoder::~AudioEncoder() {
    reset();
}

void AudioEncoder::reset() {
    if (opus_) {
        opus_encoder_destroy(opus_);
        opus_ = nullptr;
    }
    initialized_ = false;
}

bool AudioEncoder::init(CodecType codec, uint32_t sample_rate, uint8_t channels,
                        uint8_t frame_ms_x10, uint32_t bitrate, bool enable_fec) {
    reset();
    if (channels < 1 || channels > 2 || sample_rate != 48000) return false;

    codec_ = codec;
    sample_rate_ = sample_rate;
    channels_ = channels;
    frame_ms_x10_ = effective_frame_ms_x10(codec, frame_ms_x10, channels);
    frame_samples_ = frame_samples(frame_ms_x10_, sample_rate_);

    if (codec_ == CodecType::Opus) {
        int err = OPUS_OK;
        opus_ = opus_encoder_create(static_cast<opus_int32>(sample_rate_),
                                    static_cast<int>(channels_),
                                    OPUS_APPLICATION_RESTRICTED_LOWDELAY,
                                    &err);
        if (!opus_ || err != OPUS_OK) {
            opus_ = nullptr;
            return false;
        }
        const int clamped_br = static_cast<int>(std::clamp<uint32_t>(bitrate, 16000u, 510000u));
        opus_encoder_ctl(opus_, OPUS_SET_BITRATE(clamped_br));
        opus_encoder_ctl(opus_, OPUS_SET_COMPLEXITY(5));
        opus_encoder_ctl(opus_, OPUS_SET_INBAND_FEC(enable_fec ? 1 : 0));
        opus_encoder_ctl(opus_, OPUS_SET_PACKET_LOSS_PERC(enable_fec ? 5 : 0));
        opus_encoder_ctl(opus_, OPUS_SET_SIGNAL(channels_ == 1 ? OPUS_SIGNAL_VOICE : OPUS_SIGNAL_MUSIC));
        opus_encoder_ctl(opus_, OPUS_SET_DTX(0));
    }

    initialized_ = true;
    return true;
}

bool AudioEncoder::set_bitrate(uint32_t bitrate) {
    if (!initialized_) return false;
    if (codec_ != CodecType::Opus || !opus_) return true;
    const int clamped_br = static_cast<int>(std::clamp<uint32_t>(bitrate, 16000u, 510000u));
    return opus_encoder_ctl(opus_, OPUS_SET_BITRATE(clamped_br)) == OPUS_OK;
}

bool AudioEncoder::encode(const float* pcm_in, size_t frames, std::vector<uint8_t>& out_packet) {
    if (!initialized_ || !pcm_in || frames != frame_samples_) return false;

    const size_t total_samples = frames * channels_;

    if (codec_ == CodecType::Opus) {
        out_packet.resize(MAX_UDP_PAYLOAD);
        const opus_int32 nbytes = opus_encode_float(
            opus_,
            pcm_in,
            static_cast<int>(frames),
            out_packet.data(),
            static_cast<opus_int32>(out_packet.size()));
        if (nbytes < 0) {
            out_packet.clear();
            return false;
        }
        out_packet.resize(static_cast<size_t>(nbytes));
        return true;
    }

    if (codec_ == CodecType::Pcm16) {
        out_packet.resize(total_samples * 2);
        for (size_t i = 0; i < total_samples; ++i) {
            const float clamped = std::clamp(pcm_in[i], -1.0f, 1.0f);
            const int16_t s = static_cast<int16_t>(std::lrintf(clamped * 32767.0f));
            const uint16_t u = static_cast<uint16_t>(s);
            out_packet[i * 2] = static_cast<uint8_t>(u & 0xFFu);
            out_packet[i * 2 + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        }
        return true;
    }

    // Pcm32F (little-endian IEEE-754)
    out_packet.resize(total_samples * 4);
    std::memcpy(out_packet.data(), pcm_in, total_samples * 4);
    return true;
}

// --- AudioDecoder ---

AudioDecoder::~AudioDecoder() {
    reset();
}

void AudioDecoder::reset() {
    if (opus_) {
        opus_decoder_destroy(opus_);
        opus_ = nullptr;
    }
    initialized_ = false;
}

bool AudioDecoder::init(CodecType codec, uint32_t sample_rate, uint8_t channels, uint8_t frame_ms_x10) {
    reset();
    if (channels < 1 || channels > 2 || sample_rate != 48000) return false;

    codec_ = codec;
    sample_rate_ = sample_rate;
    channels_ = channels;
    frame_ms_x10_ = effective_frame_ms_x10(codec, frame_ms_x10, channels);
    frame_samples_ = frame_samples(frame_ms_x10_, sample_rate_);

    if (codec_ == CodecType::Opus) {
        int err = OPUS_OK;
        opus_ = opus_decoder_create(static_cast<opus_int32>(sample_rate_),
                                    static_cast<int>(channels_),
                                    &err);
        if (!opus_ || err != OPUS_OK) {
            opus_ = nullptr;
            return false;
        }
    }

    initialized_ = true;
    return true;
}

bool AudioDecoder::decode(const uint8_t* packet, size_t packet_len, std::vector<float>& out_pcm) {
    if (!initialized_) return false;
    const size_t total_samples = frame_samples_ * channels_;
    out_pcm.resize(total_samples);

    if (codec_ == CodecType::Opus) {
        const bool is_plc = (packet == nullptr || packet_len == 0);
        const int decoded = opus_decode_float(
            opus_,
            is_plc ? nullptr : packet,
            is_plc ? 0 : static_cast<opus_int32>(packet_len),
            out_pcm.data(),
            static_cast<int>(frame_samples_),
            0);
        if (decoded < 0) {
            std::fill(out_pcm.begin(), out_pcm.end(), 0.0f);
            return false;
        }
        out_pcm.resize(static_cast<size_t>(decoded) * channels_);
        return true;
    }

    if (codec_ == CodecType::Pcm16) {
        if (!packet || packet_len < total_samples * 2) {
            std::fill(out_pcm.begin(), out_pcm.end(), 0.0f);
            return false;
        }
        constexpr float kInv32767 = 1.0f / 32767.0f;
        for (size_t i = 0; i < total_samples; ++i) {
            const uint16_t u = static_cast<uint16_t>(packet[i * 2]) |
                               static_cast<uint16_t>(static_cast<uint16_t>(packet[i * 2 + 1]) << 8);
            const int16_t s = static_cast<int16_t>(u);
            out_pcm[i] = std::clamp(static_cast<float>(s) * kInv32767, -1.0f, 1.0f);
        }
        return true;
    }

    // Pcm32F
    if (!packet || packet_len < total_samples * 4) {
        std::fill(out_pcm.begin(), out_pcm.end(), 0.0f);
        return false;
    }
    std::memcpy(out_pcm.data(), packet, total_samples * 4);
    for (float& s : out_pcm) {
        if (!std::isfinite(s)) s = 0.0f;
        s = std::clamp(s, -1.0f, 1.0f);
    }
    return true;
}

} // namespace resound
