/*
*******************  This software uses FFmpeg licensed under the GPL.******************************
 * Copyright [2025] [codeboxqc]
 *
 * This file is part of  cheetah .
 *
 * cheetah is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * cheetah is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Cheetah.  If not, see <https://www.gnu.org/licenses/>.
 */

#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>

// =============================================================================
// GLOBALS & STRUCTURES
// =============================================================================

static AVFormatContext* ifmt_ctx = NULL;
static AVFormatContext* ofmt_ctx = NULL;
static FILE* debug_log = NULL;

typedef void (*ProgressCallback)(int64_t current_frame, int64_t total_frames,
    double fps, int64_t elapsed_ms, int64_t file_size);
static ProgressCallback g_progress_callback = NULL;

static int64_t g_total_frames = 0;
static int64_t g_current_frame = 0;
static int64_t g_start_time = 0;
static int64_t g_last_progress_time = 0;
static const char* g_output_filename = NULL;
static const char* g_output_format = "mp4";
static volatile LONG g_cancel_requested = 0;

typedef enum {
    ENCODE_H265_ARCHIVE = 1,
    ENCODE_H264_HIGH = 2,
    ENCODE_H264_BALANCED = 3,
    ENCODE_H264_SMALL = 4
} EncodingOption;

static EncodingOption g_encoding_option = ENCODE_H264_HIGH;

typedef struct FilteringContext {
    AVFilterContext* buffersink_ctx;
    AVFilterContext* buffersrc_ctx;
    AVFilterGraph* filter_graph;
    AVPacket* enc_pkt;
    AVFrame* filtered_frame;
} FilteringContext;
static FilteringContext* filter_ctx = NULL;

typedef struct StreamContext {
    AVCodecContext* dec_ctx;
    AVCodecContext* enc_ctx;
    AVFrame* dec_frame;
    int out_stream_index;
    int64_t last_pts;
} StreamContext;
static StreamContext* stream_ctx = NULL;

// =============================================================================
// EXPORTS & HELPER FUNCTIONS
// =============================================================================

void set_progress_callback(ProgressCallback callback) {
    g_progress_callback = callback;
}

void set_encoding_option(int option) {
    if (option >= 1 && option <= 4) {
        g_encoding_option = (EncodingOption)option;
    }
}

void set_output_format(int format) {
    switch (format) {
    case 1: g_output_format = "mp4"; break;
    case 2: g_output_format = "matroska"; break;
    case 3: g_output_format = "webm"; break;
    case 4: g_output_format = "mov"; break;
    default: g_output_format = "mp4"; break;
    }
}

void request_transcode_cancel(void) {
    InterlockedExchange(&g_cancel_requested, 1);
}

void reset_transcode_cancel(void) {
    InterlockedExchange(&g_cancel_requested, 0);
}

static int is_cancel_requested(void) {
    return InterlockedCompareExchange(&g_cancel_requested, 0, 0) != 0;
}

static int64_t get_time_ms(void) {
    LARGE_INTEGER frequency, counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (counter.QuadPart * 1000) / frequency.QuadPart;
}

static int64_t get_file_size(const char* utf8_filename) {
    if (!utf8_filename) return 0;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_filename, -1, NULL, 0);
    if (wlen <= 0) return 0;

    wchar_t* wpath = (wchar_t*)av_malloc((size_t)wlen * sizeof(wchar_t));
    if (!wpath) return 0;
    MultiByteToWideChar(CP_UTF8, 0, utf8_filename, -1, wpath, wlen);

    HANDLE hFile = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    av_free(wpath);
    if (hFile == INVALID_HANDLE_VALUE) return 0;

    LARGE_INTEGER size;
    if (!GetFileSizeEx(hFile, &size)) {
        CloseHandle(hFile);
        return 0;
    }
    CloseHandle(hFile);
    return size.QuadPart;
}

static void update_progress(int force) {
    if (!g_progress_callback) return;

    int64_t now = get_time_ms();
    if (!force && (now - g_last_progress_time) < 120) {
        return;
    }
    g_last_progress_time = now;

    int64_t elapsed = now - g_start_time;
    if (elapsed <= 0) elapsed = 1;

    double fps = (g_current_frame * 1000.0) / elapsed;
    int64_t file_size = g_output_filename ? get_file_size(g_output_filename) : 0;

    g_progress_callback(g_current_frame, g_total_frames, fps, elapsed, file_size);
}

static void log_debug(const char* fmt, ...) {
    if (debug_log) {
        va_list args;
        va_start(args, fmt);
        vfprintf(debug_log, fmt, args);
        fprintf(debug_log, "\n");
        fflush(debug_log);
        va_end(args);
    }
}

static void log_av_error(int err, const char* context) {
    char errbuf[256];
    av_strerror(err, errbuf, sizeof(errbuf));
    log_debug("ERROR [%s]: %s (%d)", context, errbuf, err);
}

// =============================================================================
// QUALITY CONFIGURATION
// =============================================================================

static void configure_vp9_quality(AVCodecContext* enc_ctx, EncodingOption option) {
    av_opt_set(enc_ctx->priv_data, "deadline", "good", 0);
    av_opt_set_int(enc_ctx->priv_data, "row-mt", 1, 0);
    av_opt_set_int(enc_ctx->priv_data, "b", 0, 0);

    switch (option) {
    case ENCODE_H265_ARCHIVE:
        av_opt_set_int(enc_ctx->priv_data, "cpu-used", 2, 0);
        av_opt_set_int(enc_ctx->priv_data, "crf", 20, 0);
        break;
    case ENCODE_H264_HIGH:
        av_opt_set_int(enc_ctx->priv_data, "cpu-used", 2, 0);
        av_opt_set_int(enc_ctx->priv_data, "crf", 22, 0);
        break;
    case ENCODE_H264_BALANCED:
        av_opt_set_int(enc_ctx->priv_data, "cpu-used", 3, 0);
        av_opt_set_int(enc_ctx->priv_data, "crf", 28, 0);
        break;
    case ENCODE_H264_SMALL:
        av_opt_set_int(enc_ctx->priv_data, "cpu-used", 4, 0);
        av_opt_set_int(enc_ctx->priv_data, "crf", 36, 0);
        break;
    }
}

static void configure_nvenc_quality(AVCodecContext* enc_ctx, EncodingOption option) {
    av_opt_set(enc_ctx->priv_data, "rc", "vbr", 0);
    av_opt_set_int(enc_ctx->priv_data, "spatial-aq", 1, 0);
    av_opt_set_int(enc_ctx->priv_data, "temporal-aq", 1, 0);
    av_opt_set_int(enc_ctx->priv_data, "rc-lookahead", 16, 0);

    switch (option) {
    case ENCODE_H265_ARCHIVE:
        av_opt_set(enc_ctx->priv_data, "preset", "p7", 0);
        av_opt_set(enc_ctx->priv_data, "multipass", "fullres", 0);
        av_opt_set_int(enc_ctx->priv_data, "cq", 19, 0);
        break;
    case ENCODE_H264_HIGH:
        av_opt_set(enc_ctx->priv_data, "preset", "p6", 0);
        av_opt_set(enc_ctx->priv_data, "multipass", "fullres", 0);
        av_opt_set_int(enc_ctx->priv_data, "cq", 18, 0);
        break;
    case ENCODE_H264_BALANCED:
        av_opt_set(enc_ctx->priv_data, "preset", "p4", 0);
        av_opt_set_int(enc_ctx->priv_data, "cq", 22, 0);
        break;
    case ENCODE_H264_SMALL:
        av_opt_set(enc_ctx->priv_data, "preset", "p2", 0);
        av_opt_set_int(enc_ctx->priv_data, "cq", 27, 0);
        break;
    }
}

static void configure_amf_quality(AVCodecContext* enc_ctx, EncodingOption option) {
    av_opt_set(enc_ctx->priv_data, "rc", "cqp", 0);
    int qp = 22;
    switch (option) {
    case ENCODE_H265_ARCHIVE:
        av_opt_set(enc_ctx->priv_data, "quality", "quality", 0);
        qp = 20;
        break;
    case ENCODE_H264_HIGH:
        av_opt_set(enc_ctx->priv_data, "quality", "quality", 0);
        qp = 18;
        break;
    case ENCODE_H264_BALANCED:
        av_opt_set(enc_ctx->priv_data, "quality", "balanced", 0);
        qp = 22;
        break;
    case ENCODE_H264_SMALL:
        av_opt_set(enc_ctx->priv_data, "quality", "speed", 0);
        qp = 27;
        break;
    }
    av_opt_set_int(enc_ctx->priv_data, "qp_i", qp, 0);
    av_opt_set_int(enc_ctx->priv_data, "qp_p", qp, 0);
    av_opt_set_int(enc_ctx->priv_data, "qp_b", qp, 0);
}

static void configure_qsv_quality(AVCodecContext* enc_ctx, EncodingOption option) {
    switch (option) {
    case ENCODE_H265_ARCHIVE:
        av_opt_set(enc_ctx->priv_data, "preset", "slow", 0);
        av_opt_set_int(enc_ctx->priv_data, "global_quality", 20, 0);
        break;
    case ENCODE_H264_HIGH:
        av_opt_set(enc_ctx->priv_data, "preset", "slow", 0);
        av_opt_set_int(enc_ctx->priv_data, "global_quality", 18, 0);
        break;
    case ENCODE_H264_BALANCED:
        av_opt_set(enc_ctx->priv_data, "preset", "medium", 0);
        av_opt_set_int(enc_ctx->priv_data, "global_quality", 23, 0);
        break;
    case ENCODE_H264_SMALL:
        av_opt_set(enc_ctx->priv_data, "preset", "fast", 0);
        av_opt_set_int(enc_ctx->priv_data, "global_quality", 28, 0);
        break;
    }
}

static void configure_mf_quality(AVCodecContext* enc_ctx, EncodingOption option) {
    int64_t pixels = (int64_t)enc_ctx->width * enc_ctx->height;
    int64_t base_bitrate = pixels > (1920 * 1080) ? 16000000 :
                           pixels > (1280 * 720)  ? 8000000  : 4000000;
    switch (option) {
    case ENCODE_H265_ARCHIVE:  enc_ctx->bit_rate = base_bitrate; break;
    case ENCODE_H264_HIGH:     enc_ctx->bit_rate = (base_bitrate * 5) / 4; break;
    case ENCODE_H264_BALANCED: enc_ctx->bit_rate = (base_bitrate * 3) / 4; break;
    case ENCODE_H264_SMALL:    enc_ctx->bit_rate = base_bitrate / 2; break;
    }
}

static void configure_software_quality(AVCodecContext* enc_ctx, EncodingOption option) {
    switch (option) {
    case ENCODE_H265_ARCHIVE:
        av_opt_set(enc_ctx->priv_data, "preset", "slow", 0);
        av_opt_set(enc_ctx->priv_data, "crf", "20", 0);
        break;
    case ENCODE_H264_HIGH:
        av_opt_set(enc_ctx->priv_data, "preset", "slow", 0);
        av_opt_set(enc_ctx->priv_data, "crf", "18", 0);
        break;
    case ENCODE_H264_BALANCED:
        av_opt_set(enc_ctx->priv_data, "preset", "medium", 0);
        av_opt_set(enc_ctx->priv_data, "crf", "22", 0);
        break;
    case ENCODE_H264_SMALL:
        av_opt_set(enc_ctx->priv_data, "preset", "fast", 0);
        av_opt_set(enc_ctx->priv_data, "crf", "27", 0);
        break;
    }
}

static enum AVPixelFormat pick_encoder_pix_fmt(const AVCodec* encoder, AVCodecContext* enc_ctx,
    enum AVPixelFormat dec_pix_fmt, enum AVPixelFormat preferred)
{
    const enum AVPixelFormat* pix_fmts = NULL;
    int num_fmts = 0;
    if (avcodec_get_supported_config(enc_ctx, encoder, AV_CODEC_CONFIG_PIX_FORMAT, 0,
            (const void**)&pix_fmts, &num_fmts) >= 0 && pix_fmts && num_fmts > 0) {
        for (int i = 0; i < num_fmts; i++) {
            if (pix_fmts[i] == dec_pix_fmt) return dec_pix_fmt;
        }
        for (int i = 0; i < num_fmts; i++) {
            if (pix_fmts[i] == preferred) return preferred;
        }
        return pix_fmts[0];
    }
    return preferred;
}

static int try_open_video_encoder(const char* name, AVCodecContext* dec_ctx,
    AVStream* in_stream, AVCodecContext** enc_ctx_out, const AVCodec** encoder_out)
{
    const AVCodec* encoder = avcodec_find_encoder_by_name(name);
    if (!encoder) {
        log_debug("Encoder not compiled/available: %s", name);
        return AVERROR_ENCODER_NOT_FOUND;
    }

    AVCodecContext* enc_ctx = avcodec_alloc_context3(encoder);
    if (!enc_ctx) return AVERROR(ENOMEM);

    // Ensure even dimensions for YUV420/NV12 encoders
    enc_ctx->width = (dec_ctx->width + 1) & ~1;
    enc_ctx->height = (dec_ctx->height + 1) & ~1;
    enc_ctx->sample_aspect_ratio = dec_ctx->sample_aspect_ratio;
    enc_ctx->thread_count = 0;

    // Preserve color metadata for accurate color reproduction
    enc_ctx->color_range = dec_ctx->color_range;
    enc_ctx->color_primaries = dec_ctx->color_primaries;
    enc_ctx->color_trc = dec_ctx->color_trc;
    enc_ctx->colorspace = dec_ctx->colorspace;
    enc_ctx->chroma_sample_location = dec_ctx->chroma_sample_location;

    AVRational guessed_fr = av_guess_frame_rate(ifmt_ctx, in_stream, NULL);
    if (dec_ctx->framerate.num > 0 && dec_ctx->framerate.den > 0) {
        enc_ctx->framerate = dec_ctx->framerate;
        enc_ctx->time_base = av_inv_q(dec_ctx->framerate);
    }
    else if (guessed_fr.num > 0 && guessed_fr.den > 0) {
        enc_ctx->framerate = guessed_fr;
        enc_ctx->time_base = av_inv_q(guessed_fr);
    }
    else {
        enc_ctx->time_base = in_stream->time_base;
        enc_ctx->framerate = av_inv_q(enc_ctx->time_base);
    }

    if (strstr(encoder->name, "nvenc")) {
        enc_ctx->pix_fmt = pick_encoder_pix_fmt(encoder, enc_ctx, dec_ctx->pix_fmt, AV_PIX_FMT_NV12);
        configure_nvenc_quality(enc_ctx, g_encoding_option);
    }
    else if (strstr(encoder->name, "amf")) {
        enc_ctx->pix_fmt = pick_encoder_pix_fmt(encoder, enc_ctx, dec_ctx->pix_fmt, AV_PIX_FMT_NV12);
        configure_amf_quality(enc_ctx, g_encoding_option);
    }
    else if (strstr(encoder->name, "qsv")) {
        enc_ctx->pix_fmt = pick_encoder_pix_fmt(encoder, enc_ctx, dec_ctx->pix_fmt, AV_PIX_FMT_NV12);
        configure_qsv_quality(enc_ctx, g_encoding_option);
    }
    else if (strstr(encoder->name, "_mf")) {
        enc_ctx->pix_fmt = pick_encoder_pix_fmt(encoder, enc_ctx, dec_ctx->pix_fmt, AV_PIX_FMT_NV12);
        configure_mf_quality(enc_ctx, g_encoding_option);
    }
    else if (strstr(encoder->name, "libvpx") || encoder->id == AV_CODEC_ID_VP9 || encoder->id == AV_CODEC_ID_VP8) {
        enc_ctx->pix_fmt = pick_encoder_pix_fmt(encoder, enc_ctx, dec_ctx->pix_fmt, AV_PIX_FMT_YUV420P);
        configure_vp9_quality(enc_ctx, g_encoding_option);
    }
    else {
        enc_ctx->pix_fmt = pick_encoder_pix_fmt(encoder, enc_ctx, dec_ctx->pix_fmt, AV_PIX_FMT_YUV420P);
        configure_software_quality(enc_ctx, g_encoding_option);
    }

    if (ofmt_ctx->oformat->flags & AVFMT_GLOBALHEADER)
        enc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    int ret = avcodec_open2(enc_ctx, encoder, NULL);
    if (ret < 0) {
        log_debug("Encoder '%s' unavailable on this system (%d), trying next...", name, ret);
        avcodec_free_context(&enc_ctx);
        return ret;
    }

    log_debug("Selected video encoder: %s (pix_fmt=%s)",
        encoder->name, av_get_pix_fmt_name(enc_ctx->pix_fmt));
    *enc_ctx_out = enc_ctx;
    *encoder_out = encoder;
    return 0;
}

static int open_video_encoder(AVCodecContext* dec_ctx, AVStream* in_stream,
    AVCodecContext** enc_ctx_out, const AVCodec** encoder_out)
{
    const char* webm_encoders[] = { "libvpx-vp9", "libvpx", NULL };
    const char* h265_encoders[] = { "hevc_nvenc", "hevc_amf", "hevc_qsv", "hevc_mf", "libx265", NULL };
    const char* h264_encoders[] = { "h264_nvenc", "h264_amf", "h264_qsv", "h264_mf", "libx264", NULL };

    const char** candidates = h264_encoders;
    if (strcmp(g_output_format, "webm") == 0) {
        candidates = webm_encoders;
    }
    else if (g_encoding_option == ENCODE_H265_ARCHIVE) {
        candidates = h265_encoders;
    }

    int last_err = AVERROR_ENCODER_NOT_FOUND;
    for (int i = 0; candidates[i]; i++) {
        last_err = try_open_video_encoder(candidates[i], dec_ctx, in_stream, enc_ctx_out, encoder_out);
        if (last_err == 0) return 0;
    }

    log_debug("CRITICAL: No usable video encoder found!");
    return last_err;
}

// =============================================================================
// INPUT / OUTPUT / FILTER SETUP
// =============================================================================

static int open_input_file(const char* filename)
{
    int ret;
    unsigned int i;

    log_debug("Opening input: %s", filename);

    ifmt_ctx = NULL;
    if ((ret = avformat_open_input(&ifmt_ctx, filename, NULL, NULL)) < 0) {
        log_av_error(ret, "avformat_open_input");
        return ret;
    }

    if ((ret = avformat_find_stream_info(ifmt_ctx, NULL)) < 0) {
        log_av_error(ret, "avformat_find_stream_info");
        avformat_close_input(&ifmt_ctx);
        return ret;
    }

    g_total_frames = 0;
    for (i = 0; i < ifmt_ctx->nb_streams; i++) {
        if (ifmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            g_total_frames = ifmt_ctx->streams[i]->nb_frames;
            if (g_total_frames <= 0 && ifmt_ctx->streams[i]->duration > 0) {
                AVRational frame_rate = ifmt_ctx->streams[i]->avg_frame_rate;
                if (frame_rate.num > 0 && frame_rate.den > 0) {
                    g_total_frames = (int64_t)(ifmt_ctx->streams[i]->duration *
                        av_q2d(frame_rate) *
                        av_q2d(ifmt_ctx->streams[i]->time_base));
                }
            }
            if (g_total_frames <= 0 && ifmt_ctx->duration > 0) {
                AVRational frame_rate = ifmt_ctx->streams[i]->avg_frame_rate;
                if (frame_rate.num > 0 && frame_rate.den > 0) {
                    g_total_frames = (int64_t)((ifmt_ctx->duration / (double)AV_TIME_BASE) * av_q2d(frame_rate));
                }
            }
            break;
        }
    }
    log_debug("Estimated frames: %lld", g_total_frames);

    stream_ctx = av_calloc(ifmt_ctx->nb_streams, sizeof(*stream_ctx));
    if (!stream_ctx) {
        avformat_close_input(&ifmt_ctx);
        return AVERROR(ENOMEM);
    }

    for (i = 0; i < ifmt_ctx->nb_streams; i++) {
        stream_ctx[i].dec_ctx = NULL;
        stream_ctx[i].enc_ctx = NULL;
        stream_ctx[i].dec_frame = NULL;
        stream_ctx[i].out_stream_index = -1;
        stream_ctx[i].last_pts = AV_NOPTS_VALUE;

        const AVCodec* dec = avcodec_find_decoder(ifmt_ctx->streams[i]->codecpar->codec_id);
        if (!dec) {
            log_debug("No decoder found for stream %u", i);
            continue;
        }

        stream_ctx[i].dec_ctx = avcodec_alloc_context3(dec);
        if (!stream_ctx[i].dec_ctx) {
            log_debug("ERROR: Failed to allocate decoder context for stream %u", i);
            continue;
        }

        ret = avcodec_parameters_to_context(stream_ctx[i].dec_ctx, ifmt_ctx->streams[i]->codecpar);
        if (ret < 0) {
            log_av_error(ret, "avcodec_parameters_to_context");
            avcodec_free_context(&stream_ctx[i].dec_ctx);
            continue;
        }

        stream_ctx[i].dec_ctx->pkt_timebase = ifmt_ctx->streams[i]->time_base;
        stream_ctx[i].dec_ctx->thread_count = 0;
        stream_ctx[i].dec_ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;

        ret = avcodec_open2(stream_ctx[i].dec_ctx, dec, NULL);
        if (ret < 0) {
            log_av_error(ret, "avcodec_open2");
            avcodec_free_context(&stream_ctx[i].dec_ctx);
            continue;
        }

        stream_ctx[i].dec_frame = av_frame_alloc();
        if (!stream_ctx[i].dec_frame) {
            log_debug("ERROR: Failed to allocate frame for stream %u", i);
            avcodec_free_context(&stream_ctx[i].dec_ctx);
            continue;
        }
    }

    av_dump_format(ifmt_ctx, 0, filename, 0);
    return 0;
}

static int pick_audio_sample_rate(const AVCodec* encoder, AVCodecContext* enc_ctx, int dec_rate) {
    if (encoder->id == AV_CODEC_ID_OPUS) return 48000;

    const int* rates = NULL;
    int num_rates = 0;
    if (avcodec_get_supported_config(enc_ctx, encoder, AV_CODEC_CONFIG_SAMPLE_RATE, 0,
            (const void**)&rates, &num_rates) >= 0 && rates && num_rates > 0) {
        for (int i = 0; i < num_rates; i++) {
            if (rates[i] == dec_rate) return dec_rate;
        }
        int best = rates[0];
        int best_diff = abs(rates[0] - dec_rate);
        for (int i = 1; i < num_rates; i++) {
            int diff = abs(rates[i] - dec_rate);
            if (diff < best_diff) {
                best = rates[i];
                best_diff = diff;
            }
        }
        return best;
    }
    return dec_rate > 0 ? dec_rate : 48000;
}

static enum AVSampleFormat pick_audio_sample_fmt(const AVCodec* encoder, AVCodecContext* enc_ctx) {
    const enum AVSampleFormat* fmts = NULL;
    int num_fmts = 0;
    if (avcodec_get_supported_config(enc_ctx, encoder, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0,
            (const void**)&fmts, &num_fmts) >= 0 && fmts && num_fmts > 0) {
        return fmts[0];
    }
    return AV_SAMPLE_FMT_FLTP;
}

static int open_output_file(const char* filename)
{
    int ret;
    unsigned int i;
    int video_found = 0;

    log_debug("Opening output: %s", filename);

    avformat_alloc_output_context2(&ofmt_ctx, NULL, g_output_format, filename);
    if (!ofmt_ctx) return AVERROR_UNKNOWN;

    if (strcmp(g_output_format, "webm") != 0 && (ofmt_ctx->oformat->flags & AVFMT_GLOBALHEADER))
        ofmt_ctx->flags |= AVFMT_GLOBALHEADER;

    for (i = 0; i < ifmt_ctx->nb_streams; i++) {
        if (!stream_ctx[i].dec_ctx) continue;

        AVCodecContext* dec_ctx = stream_ctx[i].dec_ctx;
        enum AVMediaType type = dec_ctx->codec_type;

        if (type != AVMEDIA_TYPE_VIDEO && type != AVMEDIA_TYPE_AUDIO) continue;

        if (type == AVMEDIA_TYPE_VIDEO) {
            if (video_found) {
                log_debug("Skipping secondary video stream");
                continue;
            }
            video_found = 1;
        }

        AVCodecContext* enc_ctx = NULL;
        const AVCodec* encoder = NULL;

        if (type == AVMEDIA_TYPE_VIDEO) {
            ret = open_video_encoder(dec_ctx, ifmt_ctx->streams[i], &enc_ctx, &encoder);
            if (ret < 0) {
                return ret;
            }
        }
        else {
            if (strcmp(g_output_format, "webm") == 0) {
                encoder = avcodec_find_encoder(AV_CODEC_ID_OPUS);
                if (!encoder) encoder = avcodec_find_encoder(AV_CODEC_ID_VORBIS);
            }
            else {
                encoder = avcodec_find_encoder(AV_CODEC_ID_AAC);
            }

            if (!encoder) {
                log_debug("Audio encoder not found, skipping audio stream %u", i);
                continue;
            }

            enc_ctx = avcodec_alloc_context3(encoder);
            if (!enc_ctx) return AVERROR(ENOMEM);

            ret = av_channel_layout_copy(&enc_ctx->ch_layout, &dec_ctx->ch_layout);
            if (ret < 0) {
                log_debug("Failed to copy channel layout, defaulting to stereo");
                av_channel_layout_default(&enc_ctx->ch_layout, 2);
            }

            enc_ctx->sample_rate = pick_audio_sample_rate(encoder, enc_ctx, dec_ctx->sample_rate);
            enc_ctx->sample_fmt = pick_audio_sample_fmt(encoder, enc_ctx);
            enc_ctx->time_base = (AVRational){ 1, enc_ctx->sample_rate };

            if (encoder->id == AV_CODEC_ID_OPUS) {
                enc_ctx->bit_rate = 160000;
            }
            else {
                enc_ctx->bit_rate = (enc_ctx->ch_layout.nb_channels > 2) ? 256000 : 192000;
            }

            if (ofmt_ctx->oformat->flags & AVFMT_GLOBALHEADER)
                enc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

            ret = avcodec_open2(enc_ctx, encoder, NULL);
            if (ret < 0) {
                avcodec_free_context(&enc_ctx);
                log_av_error(ret, "Audio encoder open");
                continue;
            }
        }

        AVStream* out_stream = avformat_new_stream(ofmt_ctx, NULL);
        if (!out_stream) {
            avcodec_free_context(&enc_ctx);
            return AVERROR(ENOMEM);
        }

        ret = avcodec_parameters_from_context(out_stream->codecpar, enc_ctx);
        if (ret < 0) {
            avcodec_free_context(&enc_ctx);
            return ret;
        }

        // Copy stream-level side data (e.g., rotation displaymatrix)
        for (int s = 0; s < ifmt_ctx->streams[i]->codecpar->nb_coded_side_data; s++) {
            const AVPacketSideData* sd = &ifmt_ctx->streams[i]->codecpar->coded_side_data[s];
            av_packet_side_data_add(&out_stream->codecpar->coded_side_data,
                &out_stream->codecpar->nb_coded_side_data,
                sd->type, av_memdup(sd->data, sd->size), sd->size, 0);
        }

        out_stream->time_base = enc_ctx->time_base;
        stream_ctx[i].out_stream_index = out_stream->index;
        stream_ctx[i].enc_ctx = enc_ctx;
    }

    if (!video_found) {
        log_debug("ERROR: No video stream found in input file");
        return AVERROR_STREAM_NOT_FOUND;
    }

    av_dump_format(ofmt_ctx, 0, filename, 1);

    if (!(ofmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        if ((ret = avio_open(&ofmt_ctx->pb, filename, AVIO_FLAG_WRITE)) < 0) {
            log_av_error(ret, "File open");
            return ret;
        }
    }

    AVDictionary* mux_opts = NULL;
    if (strcmp(g_output_format, "mp4") == 0 || strcmp(g_output_format, "mov") == 0) {
        av_dict_set(&mux_opts, "movflags", "+faststart", 0);
    }

    ret = avformat_write_header(ofmt_ctx, &mux_opts);
    av_dict_free(&mux_opts);
    if (ret < 0) {
        log_av_error(ret, "avformat_write_header");
        return ret;
    }
    return 0;
}

static int init_filter(FilteringContext* fctx, AVCodecContext* dec_ctx,
    AVCodecContext* enc_ctx, const char* filter_spec)
{
    int ret;
    AVFilterInOut* outputs = avfilter_inout_alloc();
    AVFilterInOut* inputs = avfilter_inout_alloc();
    AVFilterGraph* graph = avfilter_graph_alloc();
    char args[512];

    if (!outputs || !inputs || !graph) {
        ret = AVERROR(ENOMEM);
        goto end;
    }

    const AVFilter* buffer_src = avfilter_get_by_name(dec_ctx->codec_type == AVMEDIA_TYPE_VIDEO ? "buffer" : "abuffer");
    const AVFilter* buffer_sink = avfilter_get_by_name(dec_ctx->codec_type == AVMEDIA_TYPE_VIDEO ? "buffersink" : "abuffersink");

    if (dec_ctx->codec_type == AVMEDIA_TYPE_VIDEO) {
        AVRational sar = dec_ctx->sample_aspect_ratio;
        if (sar.num <= 0 || sar.den <= 0) {
            sar = (AVRational){ 1, 1 };
        }
        snprintf(args, sizeof(args), "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=%d/%d",
            dec_ctx->width, dec_ctx->height, dec_ctx->pix_fmt,
            dec_ctx->pkt_timebase.num, dec_ctx->pkt_timebase.den,
            sar.num, sar.den);
    }
    else {
        char layout[64];
        av_channel_layout_describe(&dec_ctx->ch_layout, layout, sizeof(layout));
        snprintf(args, sizeof(args), "time_base=%d/%d:sample_rate=%d:sample_fmt=%s:channel_layout=%s",
            dec_ctx->pkt_timebase.num, dec_ctx->pkt_timebase.den, dec_ctx->sample_rate,
            av_get_sample_fmt_name(dec_ctx->sample_fmt), layout);
    }

    ret = avfilter_graph_create_filter(&fctx->buffersrc_ctx, buffer_src, "in", args, NULL, graph);
    if (ret < 0) goto end;

    ret = avfilter_graph_create_filter(&fctx->buffersink_ctx, buffer_sink, "out", NULL, NULL, graph);
    if (ret < 0) goto end;

    if (dec_ctx->codec_type == AVMEDIA_TYPE_VIDEO) {
        av_opt_set_bin(fctx->buffersink_ctx, "pixel_formats", (uint8_t*)&enc_ctx->pix_fmt, sizeof(enc_ctx->pix_fmt), AV_OPT_SEARCH_CHILDREN);
    }
    else {
        av_opt_set_bin(fctx->buffersink_ctx, "sample_formats", (uint8_t*)&enc_ctx->sample_fmt, sizeof(enc_ctx->sample_fmt), AV_OPT_SEARCH_CHILDREN);
        av_opt_set_bin(fctx->buffersink_ctx, "samplerates", (uint8_t*)&enc_ctx->sample_rate, sizeof(enc_ctx->sample_rate), AV_OPT_SEARCH_CHILDREN);
    }

    outputs->name = av_strdup("in");
    outputs->filter_ctx = fctx->buffersrc_ctx;
    outputs->pad_idx = 0;
    outputs->next = NULL;

    inputs->name = av_strdup("out");
    inputs->filter_ctx = fctx->buffersink_ctx;
    inputs->pad_idx = 0;
    inputs->next = NULL;

    if (!outputs->name || !inputs->name) {
        ret = AVERROR(ENOMEM);
        goto end;
    }

    if ((ret = avfilter_graph_parse_ptr(graph, filter_spec, &inputs, &outputs, NULL)) < 0) goto end;
    if ((ret = avfilter_graph_config(graph, NULL)) < 0) goto end;

    fctx->filter_graph = graph;
    ret = 0;

end:
    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);

    if (ret < 0 && graph) {
        avfilter_graph_free(&graph);
        fctx->filter_graph = NULL;
        fctx->buffersrc_ctx = NULL;
        fctx->buffersink_ctx = NULL;
    }

    return ret;
}

static int init_filters(void)
{
    char filter_spec[512];
    unsigned int i;

    filter_ctx = av_calloc(ifmt_ctx->nb_streams, sizeof(*filter_ctx));
    if (!filter_ctx) {
        log_debug("ERROR: Failed to allocate filter context array");
        return AVERROR(ENOMEM);
    }

    for (i = 0; i < ifmt_ctx->nb_streams; i++) {
        filter_ctx[i].filter_graph = NULL;
        filter_ctx[i].buffersrc_ctx = NULL;
        filter_ctx[i].buffersink_ctx = NULL;
        filter_ctx[i].enc_pkt = NULL;
        filter_ctx[i].filtered_frame = NULL;

        if (stream_ctx[i].out_stream_index < 0 || !stream_ctx[i].enc_ctx) {
            continue;
        }

        if (ifmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            if (stream_ctx[i].dec_ctx->pix_fmt == AV_PIX_FMT_NONE) {
                log_debug("ERROR: Invalid pixel format for stream %u", i);
                return AVERROR_INVALIDDATA;
            }
            const char* fmt_name = av_get_pix_fmt_name(stream_ctx[i].enc_ctx->pix_fmt);
            int enc_w = stream_ctx[i].enc_ctx->width;
            int enc_h = stream_ctx[i].enc_ctx->height;
            int dec_w = stream_ctx[i].dec_ctx->width;
            int dec_h = stream_ctx[i].dec_ctx->height;

            if (enc_w != dec_w || enc_h != dec_h) {
                snprintf(filter_spec, sizeof(filter_spec), "scale=%d:%d:flags=lanczos,format=%s",
                    enc_w, enc_h, fmt_name ? fmt_name : "yuv420p");
            }
            else if (stream_ctx[i].dec_ctx->pix_fmt == stream_ctx[i].enc_ctx->pix_fmt) {
                snprintf(filter_spec, sizeof(filter_spec), "null");
            }
            else {
                snprintf(filter_spec, sizeof(filter_spec), "format=%s", fmt_name ? fmt_name : "yuv420p");
            }
        }
        else if (ifmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (stream_ctx[i].dec_ctx->sample_rate <= 0) {
                log_debug("ERROR: Invalid sample rate for stream %u", i);
                return AVERROR_INVALIDDATA;
            }

            int target_rate = stream_ctx[i].enc_ctx->sample_rate;
            int frame_size = stream_ctx[i].enc_ctx->frame_size;
            if (frame_size > 0 && frame_size < 8192) {
                snprintf(filter_spec, sizeof(filter_spec),
                    "aresample=%d:async=1,asetnsamples=n=%d:p=0", target_rate, frame_size);
            }
            else {
                snprintf(filter_spec, sizeof(filter_spec), "aresample=%d:async=1", target_rate);
            }
        }
        else {
            continue;
        }

        int ret = init_filter(&filter_ctx[i], stream_ctx[i].dec_ctx, stream_ctx[i].enc_ctx, filter_spec);
        if (ret < 0) {
            log_av_error(ret, "init_filter");
            return ret;
        }

        filter_ctx[i].enc_pkt = av_packet_alloc();
        filter_ctx[i].filtered_frame = av_frame_alloc();

        if (!filter_ctx[i].enc_pkt || !filter_ctx[i].filtered_frame) {
            log_debug("ERROR: Failed to allocate packet/frame for stream %u", i);
            return AVERROR(ENOMEM);
        }
    }
    return 0;
}

// =============================================================================
// ENCODING PIPELINE
// =============================================================================

static int encode_write(unsigned int index, AVFrame* frame)
{
    int ret;

    if (index >= ifmt_ctx->nb_streams || !stream_ctx[index].enc_ctx || !filter_ctx[index].enc_pkt) {
        return -1;
    }

    AVPacket* pkt = filter_ctx[index].enc_pkt;
    av_packet_unref(pkt);

    if (frame) {
        if (frame->time_base.num == 0 || frame->time_base.den == 0) {
            frame->time_base = stream_ctx[index].enc_ctx->time_base;
        }
        if (frame->pts != AV_NOPTS_VALUE) {
            frame->pts = av_rescale_q(frame->pts, frame->time_base,
                stream_ctx[index].enc_ctx->time_base);
        }
        if (stream_ctx[index].last_pts != AV_NOPTS_VALUE &&
            (frame->pts == AV_NOPTS_VALUE || frame->pts <= stream_ctx[index].last_pts)) {
            frame->pts = stream_ctx[index].last_pts + 1;
        }
        else if (frame->pts == AV_NOPTS_VALUE) {
            frame->pts = 0;
        }
        stream_ctx[index].last_pts = frame->pts;
    }

    ret = avcodec_send_frame(stream_ctx[index].enc_ctx, frame);
    if (ret < 0 && ret != AVERROR_EOF) {
        log_av_error(ret, "avcodec_send_frame");
        return ret;
    }

    while (1) {
        ret = avcodec_receive_packet(stream_ctx[index].enc_ctx, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            log_av_error(ret, "avcodec_receive_packet");
            return ret;
        }

        int out_idx = stream_ctx[index].out_stream_index;
        if (out_idx < 0 || out_idx >= (int)ofmt_ctx->nb_streams) {
            av_packet_unref(pkt);
            return -1;
        }

        pkt->stream_index = out_idx;
        av_packet_rescale_ts(pkt, stream_ctx[index].enc_ctx->time_base,
            ofmt_ctx->streams[out_idx]->time_base);

        ret = av_interleaved_write_frame(ofmt_ctx, pkt);
        av_packet_unref(pkt);
        if (ret < 0) {
            log_av_error(ret, "av_interleaved_write_frame");
            return ret;
        }
    }
    return 0;
}

static int filter_encode(unsigned int index, AVFrame* frame)
{
    int ret;

    if (index >= ifmt_ctx->nb_streams) return -1;
    if (!filter_ctx[index].filter_graph || !filter_ctx[index].buffersrc_ctx) return 0;

    ret = av_buffersrc_add_frame_flags(filter_ctx[index].buffersrc_ctx, frame, 0);
    if (ret < 0) {
        log_av_error(ret, "av_buffersrc_add_frame_flags");
        return ret;
    }

    while (1) {
        ret = av_buffersink_get_frame(filter_ctx[index].buffersink_ctx,
            filter_ctx[index].filtered_frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            log_av_error(ret, "av_buffersink_get_frame");
            return ret;
        }

        filter_ctx[index].filtered_frame->time_base =
            av_buffersink_get_time_base(filter_ctx[index].buffersink_ctx);

        ret = encode_write(index, filter_ctx[index].filtered_frame);
        av_frame_unref(filter_ctx[index].filtered_frame);

        if (ret < 0) return ret;
    }
    return 0;
}

int transcode_main(int argc, char** argv)
{
    int ret = 0;
    int header_written = 0;
    AVPacket* packet = NULL;

    // Reset all global state for clean re-entrancy
    ifmt_ctx = NULL;
    ofmt_ctx = NULL;
    filter_ctx = NULL;
    stream_ctx = NULL;
    g_total_frames = 0;
    g_current_frame = 0;
    g_last_progress_time = 0;
    g_output_filename = NULL;

    DWORD oldPriorityClass = GetPriorityClass(GetCurrentProcess());
    if (!SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS)) {
        log_debug("Warning: Failed to set process priority class.");
    }

#ifdef _WIN32
    fopen_s(&debug_log, "cheetah.log", "w");
#else
    debug_log = fopen("cheetah.log", "w");
#endif

    log_debug("=== Cheetah Transcode Started ===");
    avformat_network_init();

    if (argc != 3) {
        log_debug("Usage: %s <input> <output>", argv[0]);
        ret = -1;
        goto end;
    }

    ret = open_input_file(argv[1]);
    if (ret < 0) {
        log_debug("Failed to open input file");
        goto end;
    }

    ret = open_output_file(argv[2]);
    if (ret < 0) {
        log_debug("Failed to open output file");
        goto end;
    }
    header_written = 1;

    ret = init_filters();
    if (ret < 0) {
        log_debug("Failed to initialize filters");
        goto end;
    }

    packet = av_packet_alloc();
    if (!packet) {
        ret = AVERROR(ENOMEM);
        goto end;
    }

    g_current_frame = 0;
    g_start_time = get_time_ms();
    g_output_filename = argv[2];
    update_progress(1);

    log_debug("Starting main decode/encode loop...");
    while (1) {
        if (is_cancel_requested()) {
            log_debug("Transcode cancelled by user");
            ret = -2;
            goto end;
        }

        ret = av_read_frame(ifmt_ctx, packet);
        if (ret < 0) {
            if (ret == AVERROR_EOF) {
                log_debug("Reached end of file");
                ret = 0;
            }
            else {
                log_av_error(ret, "av_read_frame");
            }
            break;
        }

        unsigned int idx = (unsigned int)packet->stream_index;
        if (idx >= ifmt_ctx->nb_streams ||
            stream_ctx[idx].out_stream_index < 0 ||
            !stream_ctx[idx].dec_ctx) {
            av_packet_unref(packet);
            continue;
        }

        ret = avcodec_send_packet(stream_ctx[idx].dec_ctx, packet);
        av_packet_unref(packet);
        if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_EOF) {
            log_av_error(ret, "avcodec_send_packet");
            continue;
        }

        while (1) {
            ret = avcodec_receive_frame(stream_ctx[idx].dec_ctx, stream_ctx[idx].dec_frame);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                ret = 0;
                break;
            }
            if (ret < 0) {
                log_av_error(ret, "avcodec_receive_frame");
                ret = 0;
                break;
            }

            if (stream_ctx[idx].dec_frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                stream_ctx[idx].dec_frame->pts = stream_ctx[idx].dec_frame->best_effort_timestamp;
            }

            if (stream_ctx[idx].dec_ctx->codec_type == AVMEDIA_TYPE_VIDEO) {
                g_current_frame++;
                update_progress(0);
            }

            ret = filter_encode(idx, stream_ctx[idx].dec_frame);
            av_frame_unref(stream_ctx[idx].dec_frame);
            if (ret < 0) {
                log_av_error(ret, "filter_encode");
                goto end;
            }
        }
    }

    log_debug("=== Flushing Pipeline ===");
    for (unsigned int i = 0; i < ifmt_ctx->nb_streams; i++) {
        if (stream_ctx[i].out_stream_index < 0 || !stream_ctx[i].dec_ctx)
            continue;

        avcodec_send_packet(stream_ctx[i].dec_ctx, NULL);
        while (1) {
            ret = avcodec_receive_frame(stream_ctx[i].dec_ctx, stream_ctx[i].dec_frame);
            if (ret < 0) break;

            if (stream_ctx[i].dec_frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                stream_ctx[i].dec_frame->pts = stream_ctx[i].dec_frame->best_effort_timestamp;
            }
            if (stream_ctx[i].dec_ctx->codec_type == AVMEDIA_TYPE_VIDEO) {
                g_current_frame++;
            }

            ret = filter_encode(i, stream_ctx[i].dec_frame);
            av_frame_unref(stream_ctx[i].dec_frame);
            if (ret < 0) goto end;
        }

        if (filter_ctx && filter_ctx[i].filter_graph) {
            ret = filter_encode(i, NULL);
            if (ret < 0) goto end;
        }

        ret = encode_write(i, NULL);
        if (ret < 0) goto end;
    }

    if (ofmt_ctx && header_written) {
        ret = av_write_trailer(ofmt_ctx);
        if (ret < 0) {
            log_av_error(ret, "av_write_trailer");
            goto end;
        }
    }

    update_progress(1);
    log_debug("=== Transcode Complete ===");
    ret = 0;

end:
    if (packet) av_packet_free(&packet);

    if (filter_ctx && ifmt_ctx) {
        for (unsigned int i = 0; i < ifmt_ctx->nb_streams; i++) {
            if (filter_ctx[i].filter_graph)
                avfilter_graph_free(&filter_ctx[i].filter_graph);
            if (filter_ctx[i].enc_pkt)
                av_packet_free(&filter_ctx[i].enc_pkt);
            if (filter_ctx[i].filtered_frame)
                av_frame_free(&filter_ctx[i].filtered_frame);
        }
        av_free(filter_ctx);
        filter_ctx = NULL;
    }

    if (stream_ctx && ifmt_ctx) {
        for (unsigned int i = 0; i < ifmt_ctx->nb_streams; i++) {
            if (stream_ctx[i].dec_ctx) avcodec_free_context(&stream_ctx[i].dec_ctx);
            if (stream_ctx[i].enc_ctx) avcodec_free_context(&stream_ctx[i].enc_ctx);
            if (stream_ctx[i].dec_frame) av_frame_free(&stream_ctx[i].dec_frame);
        }
        av_free(stream_ctx);
        stream_ctx = NULL;
    }

    if (ifmt_ctx) {
        avformat_close_input(&ifmt_ctx);
        ifmt_ctx = NULL;
    }

    if (ofmt_ctx) {
        if (ofmt_ctx->pb && !(ofmt_ctx->oformat->flags & AVFMT_NOFILE)) {
            avio_closep(&ofmt_ctx->pb);
        }
        avformat_free_context(ofmt_ctx);
        ofmt_ctx = NULL;
    }

    if (debug_log) {
        fclose(debug_log);
        debug_log = NULL;
    }

    SetPriorityClass(GetCurrentProcess(), oldPriorityClass);

    return ret;
}
