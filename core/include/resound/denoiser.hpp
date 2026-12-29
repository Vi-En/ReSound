#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct DenoiseState;

namespace resound {

// Wraps RNNoise (48 kHz mono, 480-sample chunks, +/-32768 float scale).
// Handles arbitrary input frame sizes via an internal FIFO.
// Acts as a clean pass-through when compiled without RESOUND_HAVE_RNNOISE.
class RnnoiseDenoiser {
public:
    static constexpr size_t kRnnoiseFrameSize = 480;

    RnnoiseDenoiser();
    ~RnnoiseDenoiser();

    RnnoiseDenoiser(const RnnoiseDenoiser&) = delete;
    RnnoiseDenoiser& operator=(const RnnoiseDenoiser&) = delete;

    static bool is_supported() noexcept;

    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }
    bool is_enabled() const noexcept { return enabled_; }
    void reset();

    // Processes mono 48 kHz float32 samples in [-1.0, 1.0] in-place.
    void process_mono(float* samples, size_t count);

private:
    bool enabled_ = false;
    DenoiseState* state_ = nullptr;
    std::vector<float> in_fifo_;
    std::vector<float> out_fifo_;
};

} // namespace resound
