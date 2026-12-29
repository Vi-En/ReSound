#pragma once

#include "resound/audio_backend.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace resound {

// Deterministic synthetic audio backend for headless testing and loopback verification.
// Capture emits a continuous sine wave at a configurable frequency; output records rendered samples.
class LoopbackAudioBackend final : public AudioBackend {
public:
    explicit LoopbackAudioBackend(std::string label = "LoopbackTest",
                                  double capture_freq_hz = 440.0,
                                  float capture_amplitude = 0.5f)
        : label_(std::move(label)),
          capture_freq_hz_(capture_freq_hz),
          capture_amplitude_(capture_amplitude) {}

    ~LoopbackAudioBackend() override {
        stop_capture();
        stop_output();
    }

    std::string name() const override { return label_; }

    void set_capture_tone(double freq_hz, float amplitude) {
        capture_freq_hz_.store(freq_hz, std::memory_order_relaxed);
        capture_amplitude_.store(amplitude, std::memory_order_relaxed);
    }

    bool start_capture(CaptureSource /*source*/,
                       uint32_t sample_rate,
                       uint8_t channels,
                       uint32_t quantum_frames,
                       CaptureCallback cb) override {
        stop_capture();
        capture_running_.store(true);
        capture_thread_ = std::thread([this, sample_rate, channels, quantum_frames, cb = std::move(cb)]() {
            const size_t q = std::max<size_t>(120, quantum_frames);
            std::vector<float> buf(q * channels, 0.0f);
            double phase = 0.0;
            constexpr double kTwoPi = 6.28318530717958647692;
            const auto period = std::chrono::microseconds(static_cast<int64_t>(1000000.0 * q / sample_rate));
            auto next_tick = std::chrono::steady_clock::now();

            while (capture_running_.load(std::memory_order_acquire)) {
                const double freq = capture_freq_hz_.load(std::memory_order_relaxed);
                const float amp = capture_amplitude_.load(std::memory_order_relaxed);
                const double phase_inc = kTwoPi * freq / static_cast<double>(sample_rate);
                for (size_t i = 0; i < q; ++i) {
                    const float s = amp * static_cast<float>(std::sin(phase));
                    phase += phase_inc;
                    if (phase >= kTwoPi) phase -= kTwoPi;
                    for (uint8_t ch = 0; ch < channels; ++ch) {
                        buf[i * channels + ch] = s;
                    }
                }
                if (cb) {
                    cb(buf.data(), q, channels);
                }
                next_tick += period;
                std::this_thread::sleep_until(next_tick);
            }
        });
        return true;
    }

    void stop_capture() override {
        capture_running_.store(false, std::memory_order_release);
        if (capture_thread_.joinable()) {
            capture_thread_.join();
        }
    }

    bool start_output(bool /*virtual_mic_source*/,
                      uint32_t sample_rate,
                      uint8_t channels,
                      uint32_t quantum_frames,
                      RenderCallback cb) override {
        stop_output();
        output_channels_.store(channels);
        output_sample_rate_.store(sample_rate);
        output_running_.store(true);
        output_thread_ = std::thread([this, sample_rate, channels, quantum_frames, cb = std::move(cb)]() {
            const size_t q = std::max<size_t>(120, quantum_frames);
            std::vector<float> buf(q * channels, 0.0f);
            const auto period = std::chrono::microseconds(static_cast<int64_t>(1000000.0 * q / sample_rate));
            auto next_tick = std::chrono::steady_clock::now();

            while (output_running_.load(std::memory_order_acquire)) {
                std::fill(buf.begin(), buf.end(), 0.0f);
                if (cb) {
                    cb(buf.data(), q, channels);
                }
                {
                    std::lock_guard<std::mutex> lock(rec_mutex_);
                    recorded_.insert(recorded_.end(), buf.begin(), buf.end());
                    // Keep last ~5 seconds max to bound memory during long tests.
                    const size_t max_samples = static_cast<size_t>(sample_rate) * channels * 5;
                    if (recorded_.size() > max_samples) {
                        recorded_.erase(recorded_.begin(),
                                        recorded_.begin() + static_cast<ptrdiff_t>(recorded_.size() - max_samples));
                    }
                }
                next_tick += period;
                std::this_thread::sleep_until(next_tick);
            }
        });
        return true;
    }

    void stop_output() override {
        output_running_.store(false, std::memory_order_release);
        if (output_thread_.joinable()) {
            output_thread_.join();
        }
    }

    std::vector<float> take_recorded_samples() {
        std::lock_guard<std::mutex> lock(rec_mutex_);
        return recorded_;
    }

    void clear_recorded_samples() {
        std::lock_guard<std::mutex> lock(rec_mutex_);
        recorded_.clear();
    }

    uint8_t recorded_channels() const noexcept { return output_channels_.load(); }
    uint32_t recorded_sample_rate() const noexcept { return output_sample_rate_.load(); }

private:
    std::string label_;
    std::atomic<double> capture_freq_hz_{440.0};
    std::atomic<float> capture_amplitude_{0.5f};

    std::atomic<bool> capture_running_{false};
    std::thread capture_thread_;

    std::atomic<bool> output_running_{false};
    std::thread output_thread_;
    std::atomic<uint8_t> output_channels_{2};
    std::atomic<uint32_t> output_sample_rate_{SAMPLE_RATE};

    std::mutex rec_mutex_;
    std::vector<float> recorded_;
};

} // namespace resound
