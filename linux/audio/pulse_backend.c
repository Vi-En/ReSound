#include "pulse_backend.h"

#include <pulse/pulseaudio.h>

#include <stdlib.h>
#include <string.h>

struct resound_pa_ctx {
    pa_threaded_mainloop* ml;
    pa_context* pa;
    int ready;

    pa_stream* cap_stream;
    resound_pa_capture_cb cap_cb;
    void* cap_userdata;
    uint8_t cap_channels;

    pa_stream* out_stream;
    resound_pa_render_cb out_cb;
    void* out_userdata;
    uint8_t out_channels;
};

static void on_context_state(pa_context* c, void* userdata) {
    resound_pa_ctx_t* ctx = (resound_pa_ctx_t*)userdata;
    pa_context_state_t st = pa_context_get_state(c);
    if (st == PA_CONTEXT_READY) {
        ctx->ready = 1;
        pa_threaded_mainloop_signal(ctx->ml, 0);
    } else if (st == PA_CONTEXT_FAILED || st == PA_CONTEXT_TERMINATED) {
        ctx->ready = -1;
        pa_threaded_mainloop_signal(ctx->ml, 0);
    }
}

static void on_cap_read(pa_stream* s, size_t nbytes, void* userdata) {
    resound_pa_ctx_t* ctx = (resound_pa_ctx_t*)userdata;
    (void)nbytes;
    const void* data = NULL;
    size_t len = 0;
    while (pa_stream_peek(s, &data, &len) >= 0 && len > 0) {
        if (data && ctx->cap_cb) {
            const size_t stride = sizeof(float) * (size_t)ctx->cap_channels;
            const size_t frames = len / stride;
            if (frames > 0) {
                ctx->cap_cb((const float*)data, frames, ctx->cap_channels, ctx->cap_userdata);
            }
        }
        pa_stream_drop(s);
        data = NULL;
        len = 0;
    }
}

static void on_out_write(pa_stream* s, size_t nbytes, void* userdata) {
    resound_pa_ctx_t* ctx = (resound_pa_ctx_t*)userdata;
    size_t remaining = nbytes;
    const size_t stride = sizeof(float) * (size_t)ctx->out_channels;

    while (remaining >= stride) {
        void* dst = NULL;
        size_t chunk = remaining;
        if (pa_stream_begin_write(s, &dst, &chunk) < 0 || !dst || chunk < stride) {
            break;
        }
        const size_t frames = chunk / stride;
        const size_t used = frames * stride;
        if (ctx->out_cb) {
            ctx->out_cb((float*)dst, frames, ctx->out_channels, ctx->out_userdata);
        } else {
            memset(dst, 0, used);
        }
        pa_stream_write(s, dst, used, NULL, 0, PA_SEEK_RELATIVE);
        if (used >= remaining) break;
        remaining -= used;
    }
}

int resound_pa_available(void) {
    resound_pa_ctx_t* ctx = resound_pa_create();
    if (!ctx) return 0;
    resound_pa_destroy(ctx);
    return 1;
}

resound_pa_ctx_t* resound_pa_create(void) {
    resound_pa_ctx_t* ctx = (resound_pa_ctx_t*)calloc(1, sizeof(resound_pa_ctx_t));
    if (!ctx) return NULL;

    ctx->ml = pa_threaded_mainloop_new();
    if (!ctx->ml) {
        free(ctx);
        return NULL;
    }

    pa_threaded_mainloop_lock(ctx->ml);
    ctx->pa = pa_context_new(pa_threaded_mainloop_get_api(ctx->ml), "ReSound");
    if (!ctx->pa) {
        pa_threaded_mainloop_unlock(ctx->ml);
        pa_threaded_mainloop_free(ctx->ml);
        free(ctx);
        return NULL;
    }

    pa_context_set_state_callback(ctx->pa, on_context_state, ctx);
    if (pa_context_connect(ctx->pa, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pa_context_unref(ctx->pa);
        pa_threaded_mainloop_unlock(ctx->ml);
        pa_threaded_mainloop_free(ctx->ml);
        free(ctx);
        return NULL;
    }

    if (pa_threaded_mainloop_start(ctx->ml) < 0) {
        pa_context_disconnect(ctx->pa);
        pa_context_unref(ctx->pa);
        pa_threaded_mainloop_unlock(ctx->ml);
        pa_threaded_mainloop_free(ctx->ml);
        free(ctx);
        return NULL;
    }

    while (ctx->ready == 0) {
        pa_threaded_mainloop_wait(ctx->ml);
    }

    const int ok = (ctx->ready == 1);
    pa_threaded_mainloop_unlock(ctx->ml);

    if (!ok) {
        resound_pa_destroy(ctx);
        return NULL;
    }
    return ctx;
}

void resound_pa_destroy(resound_pa_ctx_t* ctx) {
    if (!ctx) return;
    resound_pa_stop_capture(ctx);
    resound_pa_stop_output(ctx);

    if (ctx->ml) {
        pa_threaded_mainloop_lock(ctx->ml);
        if (ctx->pa) {
            pa_context_disconnect(ctx->pa);
            pa_context_unref(ctx->pa);
            ctx->pa = NULL;
        }
        pa_threaded_mainloop_unlock(ctx->ml);
        pa_threaded_mainloop_stop(ctx->ml);
        pa_threaded_mainloop_free(ctx->ml);
        ctx->ml = NULL;
    }
    free(ctx);
}

int resound_pa_start_capture(resound_pa_ctx_t* ctx,
                           uint32_t sample_rate,
                           uint8_t channels,
                           uint32_t quantum_frames,
                           resound_pa_capture_cb cb,
                           void* userdata) {
    if (!ctx || !ctx->ml || !ctx->pa || channels < 1 || channels > 2) return -1;
    resound_pa_stop_capture(ctx);

    pa_sample_spec ss;
    ss.format = PA_SAMPLE_FLOAT32LE;
    ss.rate = sample_rate;
    ss.channels = channels;

    const uint32_t bytes_per_quantum = (quantum_frames > 0 ? quantum_frames : 240u) *
                                       (uint32_t)(sizeof(float) * channels);
    pa_buffer_attr attr;
    attr.maxlength = (uint32_t)-1;
    attr.tlength = (uint32_t)-1;
    attr.prebuf = (uint32_t)-1;
    attr.minreq = (uint32_t)-1;
    attr.fragsize = bytes_per_quantum;

    pa_threaded_mainloop_lock(ctx->ml);
    ctx->cap_cb = cb;
    ctx->cap_userdata = userdata;
    ctx->cap_channels = channels;

    ctx->cap_stream = pa_stream_new(ctx->pa, "ReSound Capture", &ss, NULL);
    if (!ctx->cap_stream) {
        pa_threaded_mainloop_unlock(ctx->ml);
        return -1;
    }

    pa_stream_set_read_callback(ctx->cap_stream, on_cap_read, ctx);
    const int res = pa_stream_connect_record(
        ctx->cap_stream,
        "@DEFAULT_MONITOR@",
        &attr,
        PA_STREAM_ADJUST_LATENCY);
    if (res < 0) {
        pa_stream_unref(ctx->cap_stream);
        ctx->cap_stream = NULL;
    }
    pa_threaded_mainloop_unlock(ctx->ml);
    return res;
}

void resound_pa_stop_capture(resound_pa_ctx_t* ctx) {
    if (!ctx || !ctx->ml) return;
    pa_threaded_mainloop_lock(ctx->ml);
    if (ctx->cap_stream) {
        pa_stream_disconnect(ctx->cap_stream);
        pa_stream_unref(ctx->cap_stream);
        ctx->cap_stream = NULL;
    }
    ctx->cap_cb = NULL;
    ctx->cap_userdata = NULL;
    pa_threaded_mainloop_unlock(ctx->ml);
}

int resound_pa_start_output(resound_pa_ctx_t* ctx,
                          uint32_t sample_rate,
                          uint8_t channels,
                          uint32_t quantum_frames,
                          resound_pa_render_cb cb,
                          void* userdata) {
    if (!ctx || !ctx->ml || !ctx->pa || channels < 1 || channels > 2) return -1;
    resound_pa_stop_output(ctx);

    pa_sample_spec ss;
    ss.format = PA_SAMPLE_FLOAT32LE;
    ss.rate = sample_rate;
    ss.channels = channels;

    const uint32_t bytes_per_quantum = (quantum_frames > 0 ? quantum_frames : 240u) *
                                       (uint32_t)(sizeof(float) * channels);
    pa_buffer_attr attr;
    attr.maxlength = bytes_per_quantum * 4u;
    attr.tlength = bytes_per_quantum * 2u;
    attr.prebuf = (uint32_t)-1;
    attr.minreq = bytes_per_quantum;
    attr.fragsize = (uint32_t)-1;

    pa_threaded_mainloop_lock(ctx->ml);
    ctx->out_cb = cb;
    ctx->out_userdata = userdata;
    ctx->out_channels = channels;

    ctx->out_stream = pa_stream_new(ctx->pa, "ReSound Playback", &ss, NULL);
    if (!ctx->out_stream) {
        pa_threaded_mainloop_unlock(ctx->ml);
        return -1;
    }

    pa_stream_set_write_callback(ctx->out_stream, on_out_write, ctx);
    const int res = pa_stream_connect_playback(
        ctx->out_stream,
        NULL,
        &attr,
        PA_STREAM_ADJUST_LATENCY,
        NULL,
        NULL);
    if (res < 0) {
        pa_stream_unref(ctx->out_stream);
        ctx->out_stream = NULL;
    }
    pa_threaded_mainloop_unlock(ctx->ml);
    return res;
}

void resound_pa_stop_output(resound_pa_ctx_t* ctx) {
    if (!ctx || !ctx->ml) return;
    pa_threaded_mainloop_lock(ctx->ml);
    if (ctx->out_stream) {
        pa_stream_disconnect(ctx->out_stream);
        pa_stream_unref(ctx->out_stream);
        ctx->out_stream = NULL;
    }
    ctx->out_cb = NULL;
    ctx->out_userdata = NULL;
    pa_threaded_mainloop_unlock(ctx->ml);
}
