#include "resound/denoiser.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#if defined(RESOUND_HAVE_RNNOISE) && RESOUND_HAVE_RNNOISE
#include <rnnoise.h>
#endif

namespace resound {

RnnoiseDenoiser::RnnoiseDenoiser() {
#if defined(RESOUND_HAVE_RNNOISE) && RESOUND_HAVE_RNNOISE
    state_ = rnnoise_create(nullptr);
    in_fifo_.reserve(kRnnoiseFrameSize * 4);
    out_fifo_.reserve(kRnnoiseFrameSize * 4);
#endif
}

RnnoiseDenoiser::~RnnoiseDenoiser() {
#if defined(RESOUND_HAVE_RNNOISE) && RESOUND_HAVE_RNNOISE
    if (state_) {
        rnnoise_destroy(state_);
        state_ = nullptr;
    }
#endif
}

bool RnnoiseDenoiser::is_supported() noexcept {
#if defined(RESOUND_HAVE_RNNOISE) && RESOUND_HAVE_RNNOISE
    return true;
#else
    return false;
#endif
}

void RnnoiseDenoiser::reset() {
    in_fifo_.clear();
    out_fifo_.clear();
#if defined(RESOUND_HAVE_RNNOISE) && RESOUND_HAVE_RNNOISE
    if (state_) {
        rnnoise_destroy(state_);
        state_ = rnnoise_create(nullptr);
    }
#endif
}

void RnnoiseDenoiser::process_mono(float* samples, size_t count) {
#if defined(RESOUND_HAVE_RNNOISE) && RESOUND_HAVE_RNNOISE
    if (!enabled_ || !state_ || !samples || count == 0) return;

    constexpr float kScaleUp = 32768.0f;
    constexpr float kScaleDown = 1.0f / 32768.0f;

    // Accumulate incoming normalized float samples into RNNoise FIFO
    for (size_t i = 0; i < count; ++i) {
        in_fifo_.push_back(std::clamp(samples[i], -1.0f, 1.0f) * kScaleUp);
    }

    // Process every full 480-sample (10 ms @ 48 kHz) chunk
    std::array<float, kRnnoiseFrameSize> out_chunk{};
    while (in_fifo_.size() >= kRnnoiseFrameSize) {
        rnnoise_process_frame(state_, out_chunk.data(), in_fifo_.data());
        for (size_t i = 0; i < kRnnoiseFrameSize; ++i) {
            float v = out_chunk[i] * kScaleDown;
            if (!std::isfinite(v)) v = 0.0f;
            out_fifo_.push_back(std::clamp(v, -1.0f, 1.0f));
        }
        in_fifo_.erase(in_fifo_.begin(),
                       in_fifo_.begin() + static_cast<ptrdiff_t>(kRnnoiseFrameSize));
    }

    // Emit denoised samples; pad leading startup latency with pass-through silence/original
    if (out_fifo_.size() >= count) {
        std::copy_n(out_fifo_.begin(), count, samples);
        out_fifo_.erase(out_fifo_.begin(),
                        out_fifo_.begin() + static_cast<ptrdiff_t>(count));
    } else {
        const size_t avail = out_fifo_.size();
        const size_t pad = count - avail;
        std::fill_n(samples, pad, 0.0f);
        if (avail > 0) {
            std::copy_n(out_fifo_.begin(), avail, samples + pad);
            out_fifo_.clear();
        }
    }
#else
    (void)samples;
    (void)count;
#endif
}

} // namespace resound
