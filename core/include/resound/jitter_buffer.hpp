#pragma once

#include "resound/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace resound {

class AdaptiveJitterBuffer {
public:
    static constexpr size_t kSlotCount = 128;

    AdaptiveJitterBuffer() = default;

    void configure(LatencyPreset preset, uint8_t frame_ms_x10, uint32_t sample_rate = SAMPLE_RATE);
    void reset();

    // Pushes an incoming encoded audio packet with its sequence number and arrival timestamp (us).
    void push(uint64_t seq, uint64_t arrival_us, std::vector<uint8_t> payload);

    // Pops the next frame to decode/play.
    // Returns false if still priming (caller should output silence or wait).
    // Returns true with is_plc == true if the expected sequence number is missing (caller runs PLC).
    bool pop_next(std::vector<uint8_t>& out_payload, bool& is_plc);

    size_t queued_frames() const noexcept;
    double buffer_ms() const noexcept;
    double target_buffer_ms() const noexcept;
    double jitter_ms() const noexcept { return jitter_us_ / 1000.0; }
    double loss_percent() const noexcept;
    uint64_t packets_received() const noexcept { return packets_recv_; }
    uint64_t packets_lost() const noexcept { return packets_lost_; }
    uint64_t packets_dropped_late() const noexcept { return packets_late_; }

private:
    struct Slot {
        bool occupied = false;
        uint64_t seq = 0;
        std::vector<uint8_t> payload;
    };

    size_t target_frames() const noexcept;
    size_t min_frames() const noexcept;
    size_t max_frames() const noexcept;

    LatencyPreset preset_ = LatencyPreset::Low;
    double frame_ms_ = 5.0;
    uint32_t sample_rate_ = SAMPLE_RATE;

    bool started_ = false;
    bool priming_ = true;
    uint64_t next_play_seq_ = 0;
    uint64_t highest_seq_ = 0;

    bool have_prev_arrival_ = false;
    uint64_t prev_arrival_us_ = 0;
    uint64_t prev_seq_ = 0;
    double jitter_us_ = 0.0;

    uint64_t packets_recv_ = 0;
    uint64_t packets_lost_ = 0;
    uint64_t packets_late_ = 0;
    uint64_t consecutive_plc_ = 0;

    std::array<Slot, kSlotCount> slots_{};
};

// Smooth fractional drift resampler to prevent long-term PC <-> phone clock drift.
// Adjusts playback rate within +/-0.15% (inaudible) based on buffer fill error.
class DriftResampler {
public:
    DriftResampler() = default;

    void configure(uint8_t channels);
    void reset();

    void update_ratio(double current_buffer_ms, double target_buffer_ms);
    double current_ratio() const noexcept { return ratio_; }

    // Resamples interleaved float input frames into out (appended/assigned).
    void process(const float* in_samples, size_t in_frames, std::vector<float>& out_samples);

private:
    uint8_t channels_ = 2;
    double ratio_ = 1.0;        // > 1.0 consumes input slightly faster (buffer too full)
    double phase_ = 0.0;
    bool has_prev_ = false;
    std::array<float, 2> prev_frame_{0.0f, 0.0f};
};

} // namespace resound
