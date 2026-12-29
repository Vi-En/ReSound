#ifndef RESOUND_PULSE_BACKEND_H
#define RESOUND_PULSE_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*resound_pa_capture_cb)(const float* samples, size_t frames, uint8_t channels, void* userdata);
typedef void (*resound_pa_render_cb)(float* out_samples, size_t frames, uint8_t channels, void* userdata);

typedef struct resound_pa_ctx resound_pa_ctx_t;

int resound_pa_available(void);
resound_pa_ctx_t* resound_pa_create(void);
void resound_pa_destroy(resound_pa_ctx_t* ctx);

int resound_pa_start_capture(resound_pa_ctx_t* ctx,
                           uint32_t sample_rate,
                           uint8_t channels,
                           uint32_t quantum_frames,
                           resound_pa_capture_cb cb,
                           void* userdata);
void resound_pa_stop_capture(resound_pa_ctx_t* ctx);

int resound_pa_start_output(resound_pa_ctx_t* ctx,
                          uint32_t sample_rate,
                          uint8_t channels,
                          uint32_t quantum_frames,
                          resound_pa_render_cb cb,
                          void* userdata);
void resound_pa_stop_output(resound_pa_ctx_t* ctx);

#ifdef __cplusplus
}
#endif

#endif
