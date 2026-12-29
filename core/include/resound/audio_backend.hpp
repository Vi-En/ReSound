#pragma once

#include "resound/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace resound {

class AudioBackend {
public:
    using CaptureCallback = std::function<void(const float* samples, size_t frames, uint8_t channels)>;
    using RenderCallback = std::function<void(float* out_samples, size_t frames, uint8_t channels)>;

    virtual ~AudioBackend() = default;

    virtual std::string name() const = 0;

    virtual bool start_capture(CaptureSource source,
                               uint32_t sample_rate,
                               uint8_t channels,
                               uint32_t quantum_frames,
                               CaptureCallback cb) = 0;
    virtual void stop_capture() = 0;

    virtual bool start_output(bool virtual_mic_source,
                              uint32_t sample_rate,
                              uint8_t channels,
                              uint32_t quantum_frames,
                              RenderCallback cb) = 0;
    virtual void stop_output() = 0;
};

} // namespace resound
