#pragma once

#include "resound/audio_backend.hpp"

#include <aaudio/AAudio.h>

#include <atomic>
#include <mutex>

namespace resound {

// Ultra-low-latency Android NDK AAudio backend.
// Tries EXCLUSIVE sharing mode first for lowest latency, falls back to SHARED automatically.
// Zero allocations or locks inside real-time data callbacks.
class AAudioBackend final : public AudioBackend {
public:
    AAudioBackend() = default;
    ~AAudioBackend() override;

    std::string name() const override { return "AAudio (NDK Low-Latency)"; }

    bool start_capture(CaptureSource source,
                       uint32_t sample_rate,
                       uint8_t channels,
                       uint32_t quantum_frames,
                       CaptureCallback cb) override;
    void stop_capture() override;

    bool start_output(bool virtual_mic_source,
                      uint32_t sample_rate,
                      uint8_t channels,
                      uint32_t quantum_frames,
                      RenderCallback cb) override;
    void stop_output() override;

private:
    static aaudio_data_callback_result_t on_capture_data(
        AAudioStream* stream, void* userData, void* audioData, int32_t numFrames);
    static aaudio_data_callback_result_t on_output_data(
        AAudioStream* stream, void* userData, void* audioData, int32_t numFrames);
    static void on_error(AAudioStream* stream, void* userData, aaudio_result_t error);

    bool open_stream(bool is_input, uint32_t sample_rate, uint8_t channels,
                     uint32_t quantum_frames, AAudioStream** out_stream);

    std::mutex mu_;
    AAudioStream* cap_stream_ = nullptr;
    AAudioStream* out_stream_ = nullptr;
    CaptureCallback cap_cb_;
    RenderCallback out_cb_;
    std::atomic<uint8_t> cap_channels_{1};
    std::atomic<uint8_t> out_channels_{2};
};

} // namespace resound
