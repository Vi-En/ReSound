#include "resound/jitter_buffer.hpp"

#include <algorithm>
#include <cmath>

namespace resound {

void AdaptiveJitterBuffer::configure(LatencyPreset preset, uint8_t frame_ms_x10, uint32_t sample_rate) {
    preset_ = preset;
    frame_ms_ = std::max(1.0, static_cast<double>(frame_ms_x10) / 10.0);
    sample_rate_ = sample_rate;
    reset();
}

void AdaptiveJitterBuffer::reset() {
    started_ = false;
    priming_ = true;
    next_play_seq_ = 0;
    highest_seq_ = 0;
    have_prev_arrival_ = false;
    prev_arrival_us_ = 0;
    prev_seq_ = 0;
    jitter_us_ = 0.0;
    packets_recv_ = 0;
    packets_lost_ = 0;
    packets_late_ = 0;
    consecutive_plc_ = 0;
    for (auto& s : slots_) {
        s.occupied = false;
        s.seq = 0;
        s.payload.clear();
    }
}

size_t AdaptiveJitterBuffer::min_frames() const noexcept {
    return std::max<size_t>(1, static_cast<size_t>(std::ceil(latency_min_ms(preset_) / frame_ms_)));
}

size_t AdaptiveJitterBuffer::max_frames() const noexcept {
    const size_t mf = static_cast<size_t>(std::ceil(latency_max_ms(preset_) / frame_ms_));
    return std::clamp<size_t>(mf, min_frames() + 2, kSlotCount - 4);
}

size_t AdaptiveJitterBuffer::target_frames() const noexcept {
    const double jitter_margin_ms = 2.5 * (jitter_us_ / 1000.0);
    const double desired_ms = std::clamp(latency_min_ms(preset_) + jitter_margin_ms,
                                         latency_min_ms(preset_),
                                         latency_max_ms(preset_));
    return std::clamp<size_t>(static_cast<size_t>(std::ceil(desired_ms / frame_ms_)),
                              min_frames(), max_frames());
}

void AdaptiveJitterBuffer::push(uint64_t seq, uint64_t arrival_us, std::vector<uint8_t> payload) {
    if (!started_) {
        started_ = true;
        priming_ = true;
        next_play_seq_ = seq;
        highest_seq_ = seq;
    }

    // RFC 3550 EWMA interarrival jitter estimation
    if (have_prev_arrival_ && seq != prev_seq_) {
        const double expected_delta_us =
            static_cast<double>(static_cast<int64_t>(seq - prev_seq_)) * frame_ms_ * 1000.0;
        const double actual_delta_us =
            static_cast<double>(static_cast<int64_t>(arrival_us - prev_arrival_us_));
        const double d = std::abs(actual_delta_us - expected_delta_us);
        if (d < 500000.0) { // ignore huge idle gaps
            jitter_us_ += (d - jitter_us_) / 16.0;
        }
    }
    have_prev_arrival_ = true;
    prev_arrival_us_ = arrival_us;
    prev_seq_ = seq;

    // Drop too-late packets
    if (seq < next_play_seq_) {
        ++packets_late_;
        return;
    }

    // Handle huge forward jump (e.g. sender restarted or long stall)
    if (seq >= next_play_seq_ + kSlotCount) {
        for (auto& s : slots_) {
            s.occupied = false;
            s.payload.clear();
        }
        next_play_seq_ = seq;
        highest_seq_ = seq;
        priming_ = true;
    }

    if (seq > highest_seq_) {
        highest_seq_ = seq;
    }

    Slot& slot = slots_[seq % kSlotCount];
    if (slot.occupied && slot.seq == seq) {
        // Duplicate
        return;
    }

    slot.occupied = true;
    slot.seq = seq;
    slot.payload = std::move(payload);
    ++packets_recv_;
}

size_t AdaptiveJitterBuffer::queued_frames() const noexcept {
    if (!started_) return 0;
    size_t count = 0;
    for (const auto& s : slots_) {
        if (s.occupied && s.seq >= next_play_seq_) {
            ++count;
        }
    }
    return count;
}

double AdaptiveJitterBuffer::buffer_ms() const noexcept {
    return static_cast<double>(queued_frames()) * frame_ms_;
}

double AdaptiveJitterBuffer::target_buffer_ms() const noexcept {
    return static_cast<double>(target_frames()) * frame_ms_;
}

double AdaptiveJitterBuffer::loss_percent() const noexcept {
    const uint64_t total = packets_recv_ + packets_lost_;
    if (total == 0) return 0.0;
    return (100.0 * static_cast<double>(packets_lost_)) / static_cast<double>(total);
}

bool AdaptiveJitterBuffer::pop_next(std::vector<uint8_t>& out_payload, bool& is_plc) {
    out_payload.clear();
    is_plc = false;

    if (!started_) return false;

    const size_t q = queued_frames();
    const size_t target = target_frames();

    if (priming_) {
        if (q < target) {
            return false;
        }
        priming_ = false;
    }

    // Gentle overrun protection: skip oldest frames only if strictly beyond max_frames().
    const size_t max_f = max_frames();
    if (highest_seq_ >= next_play_seq_ && (highest_seq_ - next_play_seq_ + 1) > max_f) {
        const uint64_t new_start = highest_seq_ - target + 1;
        while (next_play_seq_ < new_start) {
            Slot& old = slots_[next_play_seq_ % kSlotCount];
            if (old.occupied && old.seq == next_play_seq_) {
                old.occupied = false;
                old.payload.clear();
            }
            ++next_play_seq_;
        }
    }

    Slot& slot = slots_[next_play_seq_ % kSlotCount];
    if (slot.occupied && slot.seq == next_play_seq_) {
        out_payload = std::move(slot.payload);
        slot.occupied = false;
        slot.payload.clear();
        ++next_play_seq_;
        consecutive_plc_ = 0;
        is_plc = false;
        return true;
    }

    // Buffer completely empty? Re-prime if we already ran PLC several times.
    if (q == 0) {
        ++consecutive_plc_;
        if (consecutive_plc_ > 6) {
            priming_ = true;
            consecutive_plc_ = 0;
            return false;
        }
        is_plc = true;
        return true;
    }

    // Missing packet in sequence while newer packets are queued -> trigger PLC!
    ++next_play_seq_;
    ++packets_lost_;
    ++consecutive_plc_;
    is_plc = true;
    return true;
}

// --- DriftResampler ---

void DriftResampler::configure(uint8_t channels) {
    channels_ = std::clamp<uint8_t>(channels, 1, 2);
    reset();
}

void DriftResampler::reset() {
    ratio_ = 1.0;
    phase_ = 0.0;
    has_prev_ = false;
    prev_frame_ = {0.0f, 0.0f};
}

void DriftResampler::update_ratio(double current_buffer_ms, double target_buffer_ms) {
    // Proportional control clamped to +/-0.15% (inaudible pitch shift)
    const double error_ms = current_buffer_ms - target_buffer_ms;
    const double desired = std::clamp(1.0 + error_ms * 0.00004, 0.9985, 1.0015);
    // Smooth transitions
    ratio_ += (desired - ratio_) * 0.05;
    ratio_ = std::clamp(ratio_, 0.9985, 1.0015);
}

void DriftResampler::process(const float* in_samples, size_t in_frames, std::vector<float>& out_samples) {
    out_samples.clear();
    if (!in_samples || in_frames == 0) return;

    const size_t est_out = static_cast<size_t>(static_cast<double>(in_frames) / ratio_) + 4;
    out_samples.reserve(est_out * channels_);

    auto sample_at = [&](int64_t idx, uint8_t ch) -> float {
        if (idx < 0) {
            return has_prev_ ? prev_frame_[ch] : in_samples[ch];
        }
        if (static_cast<size_t>(idx) >= in_frames) {
            return in_samples[(in_frames - 1) * channels_ + ch];
        }
        return in_samples[static_cast<size_t>(idx) * channels_ + ch];
    };

    while (phase_ < static_cast<double>(in_frames)) {
        const double fidx = std::floor(phase_);
        const int64_t i0 = static_cast<int64_t>(fidx);
        const float frac = static_cast<float>(phase_ - fidx);
        for (uint8_t ch = 0; ch < channels_; ++ch) {
            const float a = sample_at(i0 - 1, ch);
            const float b = sample_at(i0, ch);
            out_samples.push_back(a + (b - a) * frac);
        }
        phase_ += ratio_;
    }

    phase_ -= static_cast<double>(in_frames);
    if (phase_ < 0.0) phase_ = 0.0;

    for (uint8_t ch = 0; ch < channels_; ++ch) {
        prev_frame_[ch] = in_samples[(in_frames - 1) * channels_ + ch];
    }
    has_prev_ = true;
}

} // namespace resound
