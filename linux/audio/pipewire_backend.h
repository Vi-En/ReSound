#ifndef RESOUND_PIPEWIRE_BACKEND_H
#define RESOUND_PIPEWIRE_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum resound_pw_capture_mode {
    RESOUND_PW_CAPTURE_MONITOR = 0,
    RESOUND_PW_CAPTURE_VIRTUAL_SINK = 1
} resound_pw_capture_mode_t;

typedef enum resound_pw_output_mode {
    RESOUND_PW_OUTPUT_PLAYBACK = 0,
    RESOUND_PW_OUTPUT_VIRTUAL_MIC = 1
} resound_pw_output_mode_t;

typedef void (*resound_pw_capture_cb)(const float* samples, size_t frames, uint8_t channels, void* userdata);
typedef void (*resound_pw_render_cb)(float* out_samples, size_t frames, uint8_t channels, void* userdata);

typedef struct resound_pw_ctx resound_pw_ctx_t;

int resound_pw_available(void);
resound_pw_ctx_t* resound_pw_create(void);
void resound_pw_destroy(resound_pw_ctx_t* ctx);

int resound_pw_start_capture(resound_pw_ctx_t* ctx,
                           resound_pw_capture_mode_t mode,
                           uint32_t sample_rate,
                           uint8_t channels,
                           uint32_t quantum_frames,
                           resound_pw_capture_cb cb,
                           void* userdata);
void resound_pw_stop_capture(resound_pw_ctx_t* ctx);

int resound_pw_start_output(resound_pw_ctx_t* ctx,
                          resound_pw_output_mode_t mode,
                          uint32_t sample_rate,
                          uint8_t channels,
                          uint32_t quantum_frames,
                          resound_pw_render_cb cb,
                          void* userdata);
void resound_pw_stop_output(resound_pw_ctx_t* ctx);

#ifdef __cplusplus
}
#endif

#endif
