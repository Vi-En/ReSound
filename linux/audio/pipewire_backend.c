#define _GNU_SOURCE
#include "pipewire_backend.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/props.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct resound_pw_ctx {
    struct pw_thread_loop* loop;

    struct pw_stream* cap_stream;
    resound_pw_capture_cb cap_cb;
    void* cap_userdata;
    uint8_t cap_channels;

    struct pw_stream* out_stream;
    resound_pw_render_cb out_cb;
    void* out_userdata;
    uint8_t out_channels;
};

static int g_pw_inited = 0;

static void ensure_pw_init(void) {
    if (!g_pw_inited) {
        pw_init(NULL, NULL);
        g_pw_inited = 1;
    }
}

int resound_pw_available(void) {
    ensure_pw_init();
    struct pw_main_loop* ml = pw_main_loop_new(NULL);
    if (!ml) return 0;
    struct pw_context* pctx = pw_context_new(pw_main_loop_get_loop(ml), NULL, 0);
    if (!pctx) {
        pw_main_loop_destroy(ml);
        return 0;
    }
    struct pw_core* core = pw_context_connect(pctx, NULL, 0);
    int ok = (core != NULL) ? 1 : 0;
    if (core) pw_core_disconnect(core);
    pw_context_destroy(pctx);
    pw_main_loop_destroy(ml);
    return ok;
}

static void on_capture_process(void* userdata) {
    resound_pw_ctx_t* ctx = (resound_pw_ctx_t*)userdata;
    if (!ctx || !ctx->cap_stream) return;

    struct pw_buffer* b = pw_stream_dequeue_buffer(ctx->cap_stream);
    if (!b) return;

    struct spa_buffer* buf = b->buffer;
    if (buf && buf->datas && buf->datas[0].data && buf->datas[0].chunk) {
        const uint8_t* raw = (const uint8_t*)buf->datas[0].data;
        const uint32_t offset = buf->datas[0].chunk->offset;
        const uint32_t size = buf->datas[0].chunk->size;
        const uint32_t maxsz = buf->datas[0].maxsize;

        if (offset < maxsz && size > 0 && (offset + size) <= maxsz) {
            const uint32_t stride = sizeof(float) * (uint32_t)ctx->cap_channels;
            if (stride > 0) {
                const size_t n_frames = size / stride;
                if (n_frames > 0 && ctx->cap_cb) {
                    const float* samples = (const float*)(raw + offset);
                    ctx->cap_cb(samples, n_frames, ctx->cap_channels, ctx->cap_userdata);
                }
            }
        }
    }

    pw_stream_queue_buffer(ctx->cap_stream, b);
}

static void on_output_process(void* userdata) {
    resound_pw_ctx_t* ctx = (resound_pw_ctx_t*)userdata;
    if (!ctx || !ctx->out_stream) return;

    struct pw_buffer* b = pw_stream_dequeue_buffer(ctx->out_stream);
    if (!b) return;

    struct spa_buffer* buf = b->buffer;
    if (buf && buf->datas && buf->datas[0].data && buf->datas[0].chunk) {
        const uint32_t stride = sizeof(float) * (uint32_t)ctx->out_channels;
        if (stride > 0) {
            uint32_t n_frames = buf->datas[0].maxsize / stride;
            if (b->requested > 0 && b->requested < n_frames) {
                n_frames = (uint32_t)b->requested;
            }
            float* dst = (float*)buf->datas[0].data;
            if (n_frames > 0) {
                if (ctx->out_cb) {
                    ctx->out_cb(dst, (size_t)n_frames, ctx->out_channels, ctx->out_userdata);
                } else {
                    memset(dst, 0, (size_t)n_frames * stride);
                }
            }
            buf->datas[0].chunk->offset = 0;
            buf->datas[0].chunk->stride = (int32_t)stride;
            buf->datas[0].chunk->size = n_frames * stride;
        }
    }

    pw_stream_queue_buffer(ctx->out_stream, b);
}

static const struct pw_stream_events g_capture_events = {
    PW_VERSION_STREAM_EVENTS,
    .process = on_capture_process,
};

static const struct pw_stream_events g_output_events = {
    PW_VERSION_STREAM_EVENTS,
    .process = on_output_process,
};

resound_pw_ctx_t* resound_pw_create(void) {
    ensure_pw_init();
    resound_pw_ctx_t* ctx = (resound_pw_ctx_t*)calloc(1, sizeof(resound_pw_ctx_t));
    if (!ctx) return NULL;

    ctx->loop = pw_thread_loop_new("resound-pw", NULL);
    if (!ctx->loop) {
        free(ctx);
        return NULL;
    }

    if (pw_thread_loop_start(ctx->loop) != 0) {
        pw_thread_loop_destroy(ctx->loop);
        free(ctx);
        return NULL;
    }

    return ctx;
}

void resound_pw_destroy(resound_pw_ctx_t* ctx) {
    if (!ctx) return;
    resound_pw_stop_capture(ctx);
    resound_pw_stop_output(ctx);
    if (ctx->loop) {
        /* Always stop without holding the lock to avoid deadlock */
        pw_thread_loop_stop(ctx->loop);
        pw_thread_loop_destroy(ctx->loop);
        ctx->loop = NULL;
    }
    free(ctx);
}

static struct spa_pod* build_audio_format_pod(struct spa_pod_builder* b,
                                              uint32_t sample_rate,
                                              uint8_t channels) {
    struct spa_audio_info_raw info;
    memset(&info, 0, sizeof(info));
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = sample_rate;
    info.channels = channels;
    if (channels == 1) {
        info.position[0] = SPA_AUDIO_CHANNEL_MONO;
    } else {
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
    }
    return spa_format_audio_raw_build(b, SPA_PARAM_EnumFormat, &info);
}

int resound_pw_start_capture(resound_pw_ctx_t* ctx,
                           resound_pw_capture_mode_t mode,
                           uint32_t sample_rate,
                           uint8_t channels,
                           uint32_t quantum_frames,
                           resound_pw_capture_cb cb,
                           void* userdata) {
    if (!ctx || !ctx->loop || channels < 1 || channels > 2) return -1;
    resound_pw_stop_capture(ctx);

    char latency_buf[32];
    char ch_buf[8];
    snprintf(latency_buf, sizeof(latency_buf), "%u/%u",
             quantum_frames > 0 ? quantum_frames : 240u, sample_rate);
    snprintf(ch_buf, sizeof(ch_buf), "%u", (unsigned)channels);

    pw_thread_loop_lock(ctx->loop);

    ctx->cap_cb = cb;
    ctx->cap_userdata = userdata;
    ctx->cap_channels = channels;

    struct pw_properties* props = NULL;
    enum pw_stream_flags flags = PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS;

    if (mode == RESOUND_PW_CAPTURE_VIRTUAL_SINK) {
        props = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CLASS, "Audio/Sink",
            PW_KEY_NODE_VIRTUAL, "true",
            PW_KEY_NODE_NAME, "resound-speaker",
            PW_KEY_NODE_DESCRIPTION, "ReSound Virtual Speaker",
            PW_KEY_AUDIO_CHANNELS, ch_buf,
            PW_KEY_NODE_LATENCY, latency_buf,
            NULL);
    } else {
        props = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CATEGORY, "Capture",
            PW_KEY_MEDIA_ROLE, "Music",
            PW_KEY_STREAM_CAPTURE_SINK, "true",
            PW_KEY_NODE_NAME, "resound-capture",
            PW_KEY_NODE_DESCRIPTION, "ReSound System Capture",
            PW_KEY_NODE_LATENCY, latency_buf,
            NULL);
        flags |= PW_STREAM_FLAG_AUTOCONNECT;
    }

    ctx->cap_stream = pw_stream_new_simple(
        pw_thread_loop_get_loop(ctx->loop),
        mode == RESOUND_PW_CAPTURE_VIRTUAL_SINK ? "ReSound Virtual Speaker" : "ReSound System Capture",
        props,
        &g_capture_events,
        ctx);

    if (!ctx->cap_stream) {
        pw_thread_loop_unlock(ctx->loop);
        return -1;
    }

    uint8_t pod_buf[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(pod_buf, sizeof(pod_buf));
    const struct spa_pod* params[1];
    params[0] = build_audio_format_pod(&b, sample_rate, channels);

    int res = pw_stream_connect(
        ctx->cap_stream,
        PW_DIRECTION_INPUT,
        PW_ID_ANY,
        flags,
        params,
        1);

    if (res < 0) {
        pw_stream_destroy(ctx->cap_stream);
        ctx->cap_stream = NULL;
    }

    pw_thread_loop_unlock(ctx->loop);
    return res;
}

void resound_pw_stop_capture(resound_pw_ctx_t* ctx) {
    if (!ctx || !ctx->loop) return;
    pw_thread_loop_lock(ctx->loop);
    if (ctx->cap_stream) {
        pw_stream_destroy(ctx->cap_stream);
        ctx->cap_stream = NULL;
    }
    ctx->cap_cb = NULL;
    ctx->cap_userdata = NULL;
    pw_thread_loop_unlock(ctx->loop);
}

int resound_pw_start_output(resound_pw_ctx_t* ctx,
                          resound_pw_output_mode_t mode,
                          uint32_t sample_rate,
                          uint8_t channels,
                          uint32_t quantum_frames,
                          resound_pw_render_cb cb,
                          void* userdata) {
    if (!ctx || !ctx->loop || channels < 1 || channels > 2) return -1;
    resound_pw_stop_output(ctx);

    char latency_buf[32];
    char ch_buf[8];
    snprintf(latency_buf, sizeof(latency_buf), "%u/%u",
             quantum_frames > 0 ? quantum_frames : 240u, sample_rate);
    snprintf(ch_buf, sizeof(ch_buf), "%u", (unsigned)channels);

    pw_thread_loop_lock(ctx->loop);

    ctx->out_cb = cb;
    ctx->out_userdata = userdata;
    ctx->out_channels = channels;

    struct pw_properties* props = NULL;
    enum pw_stream_flags flags = PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS;

    if (mode == RESOUND_PW_OUTPUT_VIRTUAL_MIC) {
        props = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CLASS, "Audio/Source",
            PW_KEY_NODE_VIRTUAL, "true",
            PW_KEY_NODE_NAME, "resound-mic",
            PW_KEY_NODE_DESCRIPTION, "ReSound Virtual Microphone",
            PW_KEY_AUDIO_CHANNELS, ch_buf,
            PW_KEY_NODE_LATENCY, latency_buf,
            NULL);
    } else {
        props = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CATEGORY, "Playback",
            PW_KEY_MEDIA_ROLE, "Music",
            PW_KEY_NODE_NAME, "resound-playback",
            PW_KEY_NODE_DESCRIPTION, "ReSound Receiver Playback",
            PW_KEY_NODE_LATENCY, latency_buf,
            NULL);
        flags |= PW_STREAM_FLAG_AUTOCONNECT;
    }

    ctx->out_stream = pw_stream_new_simple(
        pw_thread_loop_get_loop(ctx->loop),
        mode == RESOUND_PW_OUTPUT_VIRTUAL_MIC ? "ReSound Virtual Microphone" : "ReSound Receiver Playback",
        props,
        &g_output_events,
        ctx);

    if (!ctx->out_stream) {
        pw_thread_loop_unlock(ctx->loop);
        return -1;
    }

    uint8_t pod_buf[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(pod_buf, sizeof(pod_buf));
    const struct spa_pod* params[1];
    params[0] = build_audio_format_pod(&b, sample_rate, channels);

    int res = pw_stream_connect(
        ctx->out_stream,
        PW_DIRECTION_OUTPUT,
        PW_ID_ANY,
        flags,
        params,
        1);

    if (res < 0) {
        pw_stream_destroy(ctx->out_stream);
        ctx->out_stream = NULL;
    }

    pw_thread_loop_unlock(ctx->loop);
    return res;
}

void resound_pw_stop_output(resound_pw_ctx_t* ctx) {
    if (!ctx || !ctx->loop) return;
    pw_thread_loop_lock(ctx->loop);
    if (ctx->out_stream) {
        pw_stream_destroy(ctx->out_stream);
        ctx->out_stream = NULL;
    }
    ctx->out_cb = NULL;
    ctx->out_userdata = NULL;
    pw_thread_loop_unlock(ctx->loop);
}
