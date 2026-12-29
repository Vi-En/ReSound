#include "aaudio_backend.hpp"

#include <android/log.h>

#include <algorithm>

#define LOG_TAG "ReSoundAAudio"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace resound {

AAudioBackend::~AAudioBackend() {
    stop_capture();
    stop_output();
}

aaudio_data_callback_result_t AAudioBackend::on_capture_data(
    AAudioStream*, void* userData, void* audioData, int32_t numFrames) {
    auto* self = static_cast<AAudioBackend*>(userData);
    if (!self || !audioData || numFrames <= 0) {
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    if (self->cap_cb_) {
        self->cap_cb_(static_cast<const float*>(audioData),
                      static_cast<size_t>(numFrames),
                      self->cap_channels_.load(std::memory_order_relaxed));
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

aaudio_data_callback_result_t AAudioBackend::on_output_data(
    AAudioStream*, void* userData, void* audioData, int32_t numFrames) {
    auto* self = static_cast<AAudioBackend*>(userData);
    if (!self || !audioData || numFrames <= 0) {
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    auto* out = static_cast<float*>(audioData);
    const uint8_t ch = self->out_channels_.load(std::memory_order_relaxed);
    if (self->out_cb_) {
        self->out_cb_(out, static_cast<size_t>(numFrames), ch);
    } else {
        std::fill_n(out, static_cast<size_t>(numFrames) * ch, 0.0f);
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void AAudioBackend::on_error(AAudioStream*, void*, aaudio_result_t error) {
    LOGW("AAudio stream error/route change: %s (%d)", AAudio_convertResultToText(error), error);
}

bool AAudioBackend::open_stream(bool is_input, uint32_t sample_rate, uint8_t channels,
                                uint32_t quantum_frames, AAudioStream** out_stream) {
    const aaudio_sharing_mode_t modes[] = {
        AAUDIO_SHARING_MODE_EXCLUSIVE,
        AAUDIO_SHARING_MODE_SHARED,
    };

    for (auto sharing : modes) {
        AAudioStreamBuilder* builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
            LOGE("Failed to create AAudioStreamBuilder");
            return false;
        }

        AAudioStreamBuilder_setDirection(builder, is_input ? AAUDIO_DIRECTION_INPUT : AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setSharingMode(builder, sharing);
        AAudioStreamBuilder_setSampleRate(builder, static_cast<int32_t>(sample_rate));
        AAudioStreamBuilder_setChannelCount(builder, static_cast<int32_t>(channels));
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        if (__builtin_available(android 28, *)) {
            if (is_input) {
                AAudioStreamBuilder_setInputPreset(builder, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
            } else {
                AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
                AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);
            }
        }
        AAudioStreamBuilder_setFramesPerDataCallback(builder, static_cast<int32_t>(quantum_frames));
        AAudioStreamBuilder_setDataCallback(
            builder, is_input ? &AAudioBackend::on_capture_data : &AAudioBackend::on_output_data, this);
        AAudioStreamBuilder_setErrorCallback(builder, &AAudioBackend::on_error, this);

        AAudioStream* stream = nullptr;
        aaudio_result_t res = AAudioStreamBuilder_openStream(builder, &stream);
        AAudioStreamBuilder_delete(builder);

        if (res != AAUDIO_OK || !stream) {
            LOGW("openStream failed (sharing=%d): %s", sharing, AAudio_convertResultToText(res));
            continue;
        }

        const int32_t burst = AAudioStream_getFramesPerBurst(stream);
        if (burst > 0) {
            AAudioStream_setBufferSizeInFrames(stream, burst * 2);
        }

        res = AAudioStream_requestStart(stream);
        if (res != AAUDIO_OK) {
            LOGW("requestStart failed: %s", AAudio_convertResultToText(res));
            AAudioStream_close(stream);
            continue;
        }

        LOGI("Opened %s AAudio stream: %u Hz, %u ch, burst=%d, sharing=%s",
             is_input ? "INPUT" : "OUTPUT",
             sample_rate, channels, burst,
             sharing == AAUDIO_SHARING_MODE_EXCLUSIVE ? "EXCLUSIVE" : "SHARED");
        *out_stream = stream;
        return true;
    }

    return false;
}

bool AAudioBackend::start_capture(CaptureSource, uint32_t sample_rate, uint8_t channels,
                                  uint32_t quantum_frames, CaptureCallback cb) {
    stop_capture();
    std::lock_guard<std::mutex> lock(mu_);
    cap_cb_ = std::move(cb);
    cap_channels_.store(channels, std::memory_order_relaxed);
    return open_stream(true, sample_rate, channels, quantum_frames, &cap_stream_);
}

void AAudioBackend::stop_capture() {
    std::lock_guard<std::mutex> lock(mu_);
    if (cap_stream_) {
        AAudioStream_requestStop(cap_stream_);
        AAudioStream_close(cap_stream_);
        cap_stream_ = nullptr;
    }
    cap_cb_ = nullptr;
}

bool AAudioBackend::start_output(bool, uint32_t sample_rate, uint8_t channels,
                                 uint32_t quantum_frames, RenderCallback cb) {
    stop_output();
    std::lock_guard<std::mutex> lock(mu_);
    out_cb_ = std::move(cb);
    out_channels_.store(channels, std::memory_order_relaxed);
    return open_stream(false, sample_rate, channels, quantum_frames, &out_stream_);
}

void AAudioBackend::stop_output() {
    std::lock_guard<std::mutex> lock(mu_);
    if (out_stream_) {
        AAudioStream_requestStop(out_stream_);
        AAudioStream_close(out_stream_);
        out_stream_ = nullptr;
    }
    out_cb_ = nullptr;
}

} // namespace resound
