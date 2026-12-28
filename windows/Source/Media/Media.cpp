#include "Media.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace mt::Media {

namespace {

std::string ffError (int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror (code, buf, sizeof (buf));
    return buf;
}

struct Input {
    AVFormatContext* fmt = nullptr;
    ~Input() { if (fmt) avformat_close_input (&fmt); }
    bool open (const Path& p, std::string* error) {
        auto u = utf8 (p);   // FFmpeg takes UTF-8 file names on Windows
        if (int r = avformat_open_input (&fmt, u.c_str(), nullptr, nullptr); r < 0) { if (error) *error = "Could not open " + u + ": " + ffError (r); fmt = nullptr; return false; }
        if (int r = avformat_find_stream_info (fmt, nullptr); r < 0) { if (error) *error = "Could not read " + u + ": " + ffError (r); return false; }
        return true;
    }
};

struct Decoder {
    AVCodecContext* ctx = nullptr;
    ~Decoder() { if (ctx) avcodec_free_context (&ctx); }
    bool open (AVStream* s) {
        auto* codec = avcodec_find_decoder (s->codecpar->codec_id);
        if (! codec) return false;
        ctx = avcodec_alloc_context3 (codec);
        if (! ctx || avcodec_parameters_to_context (ctx, s->codecpar) < 0) return false;
        ctx->thread_count = 0;   // as many as useful
        return avcodec_open2 (ctx, codec, nullptr) >= 0;
    }
};

struct Packet { AVPacket* p = av_packet_alloc(); ~Packet() { av_packet_free (&p); } };
struct FramePtr { AVFrame* f = av_frame_alloc(); ~FramePtr() { av_frame_free (&f); } };

} // namespace

std::optional<Audio> decodeAudio (const Path& path, std::string* error, double maxSeconds) {
    Input in;
    if (! in.open (path, error)) return {};
    int si = av_find_best_stream (in.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (si < 0) { if (error) *error = "No sound in " + utf8 (path); return {}; }
    Decoder dec;
    if (! dec.open (in.fmt->streams[si])) { if (error) *error = "Cannot decode the sound in " + utf8 (path); return {}; }

    SwrContext* swr = nullptr;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    AVChannelLayout inLayout {};
    if (dec.ctx->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default (&inLayout, dec.ctx->ch_layout.nb_channels);
    else av_channel_layout_copy (&inLayout, &dec.ctx->ch_layout);
    // A mono file goes to both sides at full level, as AVAudioConverter does, not 3 dB down.
    bool mono = inLayout.nb_channels == 1;
    if (swr_alloc_set_opts2 (&swr, &stereo, AV_SAMPLE_FMT_FLTP, (int) sampleRate, &inLayout, dec.ctx->sample_fmt, dec.ctx->sample_rate, 0, nullptr) < 0 || ! swr) {
        av_channel_layout_uninit (&inLayout);
        if (error) *error = "Cannot convert the sound in " + utf8 (path);
        return {};
    }
    if (mono) {
        // Left = right = the one channel, unattenuated.
        double matrix[2] = { 1.0, 1.0 };
        swr_set_matrix (swr, matrix, 1);
    }
    av_opt_set_int (swr, "filter_size", 32, 0);
    av_opt_set_int (swr, "phase_shift", 10, 0);
    av_opt_set_int (swr, "linear_interp", 1, 0);
    swr_init (swr);
    av_channel_layout_uninit (&inLayout);

    Audio out;
    const size_t limit = maxSeconds > 0 ? (size_t) (maxSeconds * sampleRate) : 0;
    if (in.fmt->duration > 0 && ! limit) {
        auto expect = (size_t) ((double) in.fmt->duration / AV_TIME_BASE * sampleRate) + 4096;
        out.left.reserve (expect); out.right.reserve (expect);
    }
    Packet pkt;
    FramePtr frame;
    std::vector<float> l, r;
    auto drainFrame = [&] (AVFrame* f) {
        int maxOut = swr_get_out_samples (swr, f ? f->nb_samples : 0);
        if (maxOut <= 0) return;
        l.resize ((size_t) maxOut); r.resize ((size_t) maxOut);
        uint8_t* outs[2] = { (uint8_t*) l.data(), (uint8_t*) r.data() };
        int n = swr_convert (swr, outs, maxOut, f ? (const uint8_t**) f->extended_data : nullptr, f ? f->nb_samples : 0);
        if (n > 0) { out.left.insert (out.left.end(), l.begin(), l.begin() + n); out.right.insert (out.right.end(), r.begin(), r.begin() + n); }
    };
    auto receive = [&] {
        while (avcodec_receive_frame (dec.ctx, frame.f) == 0) { drainFrame (frame.f); av_frame_unref (frame.f); }
    };
    while ((! limit || out.left.size() < limit) && av_read_frame (in.fmt, pkt.p) >= 0) {
        if (pkt.p->stream_index == si && avcodec_send_packet (dec.ctx, pkt.p) >= 0) receive();
        av_packet_unref (pkt.p);
    }
    avcodec_send_packet (dec.ctx, nullptr);
    receive();
    drainFrame (nullptr);   // what the resampler still holds
    swr_free (&swr);
    if (limit && out.left.size() > limit) { out.left.resize (limit); out.right.resize (limit); }
    if (out.left.empty()) { if (error) *error = "No sound could be read from " + utf8 (path); return {}; }
    return out;
}

std::optional<std::vector<std::vector<float>>> decodeChannels (const Path& path, double maxSeconds, std::string* error) {
    Input in;
    if (! in.open (path, error)) return {};
    int si = av_find_best_stream (in.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (si < 0) { if (error) *error = "No sound in " + utf8 (path); return {}; }
    Decoder dec;
    if (! dec.open (in.fmt->streams[si])) { if (error) *error = "Cannot decode the sound in " + utf8 (path); return {}; }
    const int n = dec.ctx->ch_layout.nb_channels;
    if (n <= 0) { if (error) *error = "Cannot decode the sound in " + utf8 (path); return {}; }

    // Out in the same layout as in: only the rate and sample format change, every channel stays where it was.
    AVChannelLayout layout {};
    if (dec.ctx->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default (&layout, n);
    else av_channel_layout_copy (&layout, &dec.ctx->ch_layout);
    SwrContext* swr = nullptr;
    if (swr_alloc_set_opts2 (&swr, &layout, AV_SAMPLE_FMT_FLTP, (int) sampleRate, &layout, dec.ctx->sample_fmt, dec.ctx->sample_rate, 0, nullptr) < 0 || ! swr) {
        av_channel_layout_uninit (&layout);
        if (error) *error = "Cannot convert the sound in " + utf8 (path);
        return {};
    }
    av_opt_set_int (swr, "filter_size", 32, 0);
    av_opt_set_int (swr, "phase_shift", 10, 0);
    av_opt_set_int (swr, "linear_interp", 1, 0);
    swr_init (swr);
    av_channel_layout_uninit (&layout);

    std::vector<std::vector<float>> out ((size_t) n), buf ((size_t) n);
    const size_t limit = maxSeconds > 0 ? (size_t) (maxSeconds * sampleRate) : 0;
    Packet pkt;
    FramePtr frame;
    std::vector<uint8_t*> outs ((size_t) n);
    auto drainFrame = [&] (AVFrame* f) {
        int maxOut = swr_get_out_samples (swr, f ? f->nb_samples : 0);
        if (maxOut <= 0) return;
        for (int c = 0; c < n; ++c) { buf[(size_t) c].resize ((size_t) maxOut); outs[(size_t) c] = (uint8_t*) buf[(size_t) c].data(); }
        int got = swr_convert (swr, outs.data(), maxOut, f ? (const uint8_t**) f->extended_data : nullptr, f ? f->nb_samples : 0);
        if (got > 0) for (int c = 0; c < n; ++c) out[(size_t) c].insert (out[(size_t) c].end(), buf[(size_t) c].begin(), buf[(size_t) c].begin() + got);
    };
    auto receive = [&] {
        while (avcodec_receive_frame (dec.ctx, frame.f) == 0) { drainFrame (frame.f); av_frame_unref (frame.f); }
    };
    while ((! limit || out[0].size() < limit) && av_read_frame (in.fmt, pkt.p) >= 0) {
        if (pkt.p->stream_index == si && avcodec_send_packet (dec.ctx, pkt.p) >= 0) receive();
        av_packet_unref (pkt.p);
    }
    avcodec_send_packet (dec.ctx, nullptr);
    receive();
    drainFrame (nullptr);
    swr_free (&swr);
    if (limit) for (auto& ch : out) if (ch.size() > limit) ch.resize (limit);
    if (out[0].empty()) { if (error) *error = "No sound could be read from " + utf8 (path); return {}; }
    return out;
}

int channelCount (const Path& path) {
    Input in;
    if (! in.open (path, nullptr)) return 0;
    int si = av_find_best_stream (in.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    return si < 0 ? 0 : in.fmt->streams[si]->codecpar->ch_layout.nb_channels;
}

double duration (const Path& path) {
    Input in;
    if (! in.open (path, nullptr)) return 0;
    if (in.fmt->duration > 0) return (double) in.fmt->duration / AV_TIME_BASE;
    return 0;
}

std::optional<VideoInfo> probeVideo (const Path& path) {
    Input in;
    if (! in.open (path, nullptr)) return {};
    int vi = av_find_best_stream (in.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vi < 0) return {};
    auto* s = in.fmt->streams[vi];
    VideoInfo info;
    info.width = s->codecpar->width;
    info.height = s->codecpar->height;
    auto rate = s->avg_frame_rate.num > 0 ? s->avg_frame_rate : s->r_frame_rate;
    info.fps = rate.num > 0 && rate.den > 0 ? av_q2d (rate) : 30;
    info.duration = s->duration > 0 ? (double) s->duration * av_q2d (s->time_base) : (in.fmt->duration > 0 ? (double) in.fmt->duration / AV_TIME_BASE : 0);
    info.hasAudio = av_find_best_stream (in.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0) >= 0;
    return info;
}

// MARK: - Video frames

struct VideoReader::Impl {
    Input in;
    Decoder dec;
    int stream = -1;
    AVStream* s = nullptr;
    SwsContext* sws = nullptr;
    int swsW = 0, swsH = 0, swsSrcW = 0, swsSrcH = 0, swsFmt = -1;
    Packet pkt;
    FramePtr frame;
    VideoInfo info;
    bool eof = false;

    ~Impl() { if (sws) sws_freeContext (sws); }

    double timeOf (const AVFrame* f) const {
        auto ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
        if (ts == AV_NOPTS_VALUE) return 0;
        double start = s->start_time != AV_NOPTS_VALUE ? (double) s->start_time * av_q2d (s->time_base) : 0;
        return (double) ts * av_q2d (s->time_base) - start;
    }

    /// Decodes the next frame into `frame`. False at the end.
    bool decodeNext() {
        while (true) {
            int r = avcodec_receive_frame (dec.ctx, frame.f);
            if (r == 0) return true;
            if (r == AVERROR_EOF) return false;
            if (eof) return false;
            if (av_read_frame (in.fmt, pkt.p) < 0) { eof = true; avcodec_send_packet (dec.ctx, nullptr); continue; }
            if (pkt.p->stream_index == stream) avcodec_send_packet (dec.ctx, pkt.p);
            av_packet_unref (pkt.p);
        }
    }

    Frame convert (const AVFrame* f, int maxW, int maxH) {
        int w = f->width, h = f->height;
        if (maxW > 0 && maxH > 0) {
            double k = std::min ({ 1.0, (double) maxW / w, (double) maxH / h });
            w = std::max (1, (int) std::lround (w * k)); h = std::max (1, (int) std::lround (h * k));
        }
        if (! sws || swsW != w || swsH != h || swsSrcW != f->width || swsSrcH != f->height || swsFmt != f->format) {
            if (sws) sws_freeContext (sws);
            sws = sws_getContext (f->width, f->height, (AVPixelFormat) f->format, w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
            swsW = w; swsH = h; swsSrcW = f->width; swsSrcH = f->height; swsFmt = f->format;
        }
        Frame out;
        if (! sws) return out;
        out.width = w; out.height = h; out.time = timeOf (f);
        out.rgba.resize ((size_t) w * h * 4);
        uint8_t* dst[4] = { out.rgba.data(), nullptr, nullptr, nullptr };
        int stride[4] = { w * 4, 0, 0, 0 };
        sws_scale (sws, f->data, f->linesize, 0, f->height, dst, stride);
        return out;
    }
};

VideoReader::VideoReader (const Path& p) : impl (std::make_unique<Impl>()) {
    if (! impl->in.open (p, nullptr)) { impl.reset(); return; }
    impl->stream = av_find_best_stream (impl->in.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (impl->stream < 0) { impl.reset(); return; }
    impl->s = impl->in.fmt->streams[impl->stream];
    for (unsigned i = 0; i < impl->in.fmt->nb_streams; ++i)
        if ((int) i != impl->stream) impl->in.fmt->streams[i]->discard = AVDISCARD_ALL;   // read only the picture
    if (! impl->dec.open (impl->s)) { impl.reset(); return; }
    if (auto info = probeVideo (p)) impl->info = *info;
}

VideoReader::~VideoReader() = default;
bool VideoReader::ok() const { return impl != nullptr; }
VideoInfo VideoReader::info() const { return impl ? impl->info : VideoInfo {}; }

Frame VideoReader::frameAt (double t, int maxW, int maxH) {
    if (! impl) return {};
    auto& m = *impl;
    double start = m.s->start_time != AV_NOPTS_VALUE ? (double) m.s->start_time * av_q2d (m.s->time_base) : 0;
    auto target = (int64_t) std::llround ((std::max (0.0, t) + start) / av_q2d (m.s->time_base));
    av_seek_frame (m.in.fmt, m.stream, target, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers (m.dec.ctx);
    m.eof = false;
    // Decode forward to the last frame that starts at or before t (half a frame of slack for rounding in the file).
    double slack = 0.5 / std::max (1.0, m.info.fps);
    FramePtr held;
    bool have = false;
    while (m.decodeNext()) {
        double ft = m.timeOf (m.frame.f);
        if (ft > t + slack && have) { av_frame_unref (m.frame.f); break; }
        av_frame_unref (held.f);
        av_frame_move_ref (held.f, m.frame.f);   // only the frame finally shown is converted to RGBA
        have = true;
        if (ft > t + slack) break;
    }
    return have ? m.convert (held.f, maxW, maxH) : Frame {};
}

Frame VideoReader::next (int maxW, int maxH) {
    if (! impl || ! impl->decodeNext()) return {};
    auto f = impl->convert (impl->frame.f, maxW, maxH);
    av_frame_unref (impl->frame.f);
    return f;
}

} // namespace mt::Media
