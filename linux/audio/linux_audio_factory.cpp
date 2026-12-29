#include "linux_audio_factory.hpp"

#include "pipewire_backend.h"
#include "pulse_backend.h"

#include <algorithm>
#include <mutex>

namespace resound {

namespace {

class PipeWireAudioBackend final : public AudioBackend {
public:
    PipeWireAudioBackend() : ctx_(resound_pw_create()) {}
    ~PipeWireAudioBackend() override {
        if (ctx_) {
            resound_pw_destroy(ctx_);
            ctx_ = nullptr;
        }
    }

    bool valid() const noexcept { return ctx_ != nullptr; }
    std::string name() const override { return "PipeWire"; }

    bool start_capture(CaptureSource source,
                       uint32_t sample_rate,
                       uint8_t channels,
                       uint32_t quantum_frames,
                       CaptureCallback cb) override {
        if (!ctx_) return false;
        {
            std::lock_guard<std::mutex> lock(cap_mu_);
            cap_cb_ = std::move(cb);
        }
        const auto mode = (source == CaptureSource::VirtualSpeakerSink)
                              ? RESOUND_PW_CAPTURE_VIRTUAL_SINK
                              : RESOUND_PW_CAPTURE_MONITOR;
        return resound_pw_start_capture(ctx_, mode, sample_rate, channels, quantum_frames,
                                      &PipeWireAudioBackend::cap_trampoline, this) == 0;
    }

    void stop_capture() override {
        if (ctx_) resound_pw_stop_capture(ctx_);
        std::lock_guard<std::mutex> lock(cap_mu_);
        cap_cb_ = nullptr;
    }

    bool start_output(bool virtual_mic_source,
                      uint32_t sample_rate,
                      uint8_t channels,
                      uint32_t quantum_frames,
                      RenderCallback cb) override {
        if (!ctx_) return false;
        {
            std::lock_guard<std::mutex> lock(out_mu_);
            out_cb_ = std::move(cb);
        }
        const auto mode = virtual_mic_source
                              ? RESOUND_PW_OUTPUT_VIRTUAL_MIC
                              : RESOUND_PW_OUTPUT_PLAYBACK;
        return resound_pw_start_output(ctx_, mode, sample_rate, channels, quantum_frames,
                                     &PipeWireAudioBackend::out_trampoline, this) == 0;
    }

    void stop_output() override {
        if (ctx_) resound_pw_stop_output(ctx_);
        std::lock_guard<std::mutex> lock(out_mu_);
        out_cb_ = nullptr;
    }

private:
    static void cap_trampoline(const float* samples, size_t frames, uint8_t ch, void* ud) {
        auto* self = static_cast<PipeWireAudioBackend*>(ud);
        if (self->cap_cb_) {
            self->cap_cb_(samples, frames, ch);
        }
    }

    static void out_trampoline(float* out, size_t frames, uint8_t ch, void* ud) {
        auto* self = static_cast<PipeWireAudioBackend*>(ud);
        if (self->out_cb_) {
            self->out_cb_(out, frames, ch);
        } else {
            std::fill_n(out, frames * ch, 0.0f);
        }
    }

    resound_pw_ctx_t* ctx_ = nullptr;
    std::mutex cap_mu_;
    std::mutex out_mu_;
    CaptureCallback cap_cb_;
    RenderCallback out_cb_;
};

class PulseAudioBackend final : public AudioBackend {
public:
    PulseAudioBackend() : ctx_(resound_pa_create()) {}
    ~PulseAudioBackend() override {
        if (ctx_) {
            resound_pa_destroy(ctx_);
            ctx_ = nullptr;
        }
    }

    bool valid() const noexcept { return ctx_ != nullptr; }
    std::string name() const override { return "PulseAudio"; }

    bool start_capture(CaptureSource /*source*/,
                       uint32_t sample_rate,
                       uint8_t channels,
                       uint32_t quantum_frames,
                       CaptureCallback cb) override {
        if (!ctx_) return false;
        {
            std::lock_guard<std::mutex> lock(cap_mu_);
            cap_cb_ = std::move(cb);
        }
        return resound_pa_start_capture(ctx_, sample_rate, channels, quantum_frames,
                                      &PulseAudioBackend::cap_trampoline, this) == 0;
    }

    void stop_capture() override {
        if (ctx_) resound_pa_stop_capture(ctx_);
        std::lock_guard<std::mutex> lock(cap_mu_);
        cap_cb_ = nullptr;
    }

    bool start_output(bool /*virtual_mic_source*/,
                      uint32_t sample_rate,
                      uint8_t channels,
                      uint32_t quantum_frames,
                      RenderCallback cb) override {
        if (!ctx_) return false;
        {
            std::lock_guard<std::mutex> lock(out_mu_);
            out_cb_ = std::move(cb);
        }
        return resound_pa_start_output(ctx_, sample_rate, channels, quantum_frames,
                                     &PulseAudioBackend::out_trampoline, this) == 0;
    }

    void stop_output() override {
        if (ctx_) resound_pa_stop_output(ctx_);
        std::lock_guard<std::mutex> lock(out_mu_);
        out_cb_ = nullptr;
    }

private:
    static void cap_trampoline(const float* samples, size_t frames, uint8_t ch, void* ud) {
        auto* self = static_cast<PulseAudioBackend*>(ud);
        if (self->cap_cb_) {
            self->cap_cb_(samples, frames, ch);
        }
    }

    static void out_trampoline(float* out, size_t frames, uint8_t ch, void* ud) {
        auto* self = static_cast<PulseAudioBackend*>(ud);
        if (self->out_cb_) {
            self->out_cb_(out, frames, ch);
        } else {
            std::fill_n(out, frames * ch, 0.0f);
        }
    }

    resound_pa_ctx_t* ctx_ = nullptr;
    std::mutex cap_mu_;
    std::mutex out_mu_;
    CaptureCallback cap_cb_;
    RenderCallback out_cb_;
};

class NullAudioBackend final : public AudioBackend {
public:
    std::string name() const override { return "Null"; }
    bool start_capture(CaptureSource, uint32_t, uint8_t, uint32_t, CaptureCallback) override { return true; }
    void stop_capture() override {}
    bool start_output(bool, uint32_t, uint8_t, uint32_t, RenderCallback) override { return true; }
    void stop_output() override {}
};

} // namespace

bool is_pipewire_available() {
    return resound_pw_available() != 0;
}

bool is_pulseaudio_available() {
    return resound_pa_available() != 0;
}

std::shared_ptr<AudioBackend> create_linux_audio_backend(std::string_view preferred) {
    if (preferred == "null") {
        return std::make_shared<NullAudioBackend>();
    }
    if (preferred == "pipewire") {
        auto pw = std::make_shared<PipeWireAudioBackend>();
        if (pw->valid()) return pw;
        return std::make_shared<NullAudioBackend>();
    }
    if (preferred == "pulse") {
        auto pa = std::make_shared<PulseAudioBackend>();
        if (pa->valid()) return pa;
        return std::make_shared<NullAudioBackend>();
    }

    // Auto: prefer PipeWire (Arch Linux / CachyOS standard), fall back to PulseAudio
    if (is_pipewire_available()) {
        auto pw = std::make_shared<PipeWireAudioBackend>();
        if (pw->valid()) return pw;
    }
    if (is_pulseaudio_available()) {
        auto pa = std::make_shared<PulseAudioBackend>();
        if (pa->valid()) return pa;
    }
    return std::make_shared<NullAudioBackend>();
}

} // namespace resound
