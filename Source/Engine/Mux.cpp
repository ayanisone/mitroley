// The movie export: the film's picture with the mix as its sound, written by FFmpeg's libavformat (LGPL build).
// As AVFoundation's passthrough export on the Mac: the video stream is copied packet for packet (never re-encoded),
// the film's own sound is left out, and the mix goes in as 24-bit PCM, cut to the length of the picture.
// Should the container refuse PCM, FFmpeg's native AAC encoder (LGPL) is used instead; never a GPL encoder.
#include "Exporter.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
}

namespace mt::Exporter {

namespace {

std::string averr (int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] {};
    av_strerror (e, buf, sizeof (buf));
    return buf;
}

struct Input {
    AVFormatContext* f = nullptr;
    ~Input() { if (f) avformat_close_input (&f); }
};
struct Output {
    AVFormatContext* f = nullptr;
    bool opened = false;
    ~Output() {
        if (f) {
            if (opened && ! (f->oformat->flags & AVFMT_NOFILE)) avio_closep (&f->pb);
            avformat_free_context (f);
        }
    }
};
struct Packet {
    AVPacket* p = av_packet_alloc();
    ~Packet() { av_packet_free (&p); }
};
struct Encoder {
    AVCodecContext* c = nullptr;
    ~Encoder() { if (c) avcodec_free_context (&c); }
};
struct Frame {
    AVFrame* f = av_frame_alloc();
    ~Frame() { av_frame_free (&f); }
};

/// One attempt at writing the file, with the audio as PCM or as AAC. Returns an empty string on success.
std::string write (const Path& video, const Channels& mix, const Path& out, bool aac) {
    Input in;
    const auto inName = utf8 (video), outName = utf8 (out);
    int e = avformat_open_input (&in.f, inName.c_str(), nullptr, nullptr);
    if (e < 0) return "Could not read the video: " + averr (e);
    if ((e = avformat_find_stream_info (in.f, nullptr)) < 0) return "Could not read the video: " + averr (e);
    const int vIndex = av_find_best_stream (in.f, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vIndex < 0) return "The video has no picture to put the mix with.";
    AVStream* vin = in.f->streams[vIndex];

    // Length of the picture: the audio is cut to it, as the Mac inserts min(audio, video).
    double vDur = 0;
    if (vin->duration > 0 && vin->duration != AV_NOPTS_VALUE) vDur = vin->duration * av_q2d (vin->time_base);
    else if (in.f->duration > 0) vDur = (double) in.f->duration / AV_TIME_BASE;
    const int64_t total = (int64_t) mix[0].size();
    const int64_t frames = vDur > 0 ? std::min (total, (int64_t) std::llround (vDur * kRate)) : total;

    Output o;
    e = avformat_alloc_output_context2 (&o.f, nullptr, "mov", outName.c_str());
    if (e < 0 || ! o.f) return "Could not start the movie export: " + averr (e);

    AVStream* vout = avformat_new_stream (o.f, nullptr);
    if (! vout) return "Could not start the movie export.";
    if ((e = avcodec_parameters_copy (vout->codecpar, vin->codecpar)) < 0) return "Could not copy the picture: " + averr (e);
    vout->codecpar->codec_tag = 0;
    vout->time_base = vin->time_base;
    vout->avg_frame_rate = vin->avg_frame_rate;
    vout->r_frame_rate = vin->r_frame_rate;
    vout->sample_aspect_ratio = vin->sample_aspect_ratio;
    av_dict_copy (&vout->metadata, vin->metadata, 0);

    AVStream* aout = avformat_new_stream (o.f, nullptr);
    if (! aout) return "Could not start the movie export.";
    Encoder enc;
    if (aac) {
        const AVCodec* codec = avcodec_find_encoder_by_name ("aac");
        if (! codec) return "FFmpeg has no AAC encoder.";
        enc.c = avcodec_alloc_context3 (codec);
        enc.c->sample_rate = (int) kRate;
        enc.c->sample_fmt = AV_SAMPLE_FMT_FLTP;
        av_channel_layout_default (&enc.c->ch_layout, 2);
        enc.c->bit_rate = 256000;
        enc.c->time_base = AVRational { 1, (int) kRate };
        if (o.f->oformat->flags & AVFMT_GLOBALHEADER) enc.c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if ((e = avcodec_open2 (enc.c, codec, nullptr)) < 0) return "Could not start the AAC encoder: " + averr (e);
        avcodec_parameters_from_context (aout->codecpar, enc.c);
    } else {
        auto* par = aout->codecpar;
        par->codec_type = AVMEDIA_TYPE_AUDIO;
        par->codec_id = AV_CODEC_ID_PCM_S24LE;
        par->sample_rate = (int) kRate;
        av_channel_layout_default (&par->ch_layout, 2);
        par->bits_per_coded_sample = 24;
        par->block_align = 6;
        par->bit_rate = (int64_t) kRate * 48;
    }
    aout->time_base = AVRational { 1, (int) kRate };

    if (! (o.f->oformat->flags & AVFMT_NOFILE)) {
        if ((e = avio_open (&o.f->pb, outName.c_str(), AVIO_FLAG_WRITE)) < 0) return "Could not write " + outName + ": " + averr (e);
        o.opened = true;
    }
    if ((e = avformat_write_header (o.f, nullptr)) < 0) return "The movie could not take this sound: " + averr (e);

    Packet pkt, apkt;
    Frame frame;
    int64_t audioAt = 0;           // next sample of the mix to write
    const int chunk = 1024;
    bool failed = false;
    std::string why;

    // Writes the mix up to sample `until` (or all of it with flush).
    auto writeAudio = [&] (int64_t until, bool flush) {
        until = std::min (until, frames);
        while (! failed && audioAt < until) {
            const int n = (int) std::min<int64_t> (chunk, until - audioAt);
            if (aac && n < enc.c->frame_size && ! flush && audioAt + n < frames) break;   // keep whole AAC frames
            if (aac) {
                av_frame_unref (frame.f);
                frame.f->nb_samples = n;
                frame.f->format = AV_SAMPLE_FMT_FLTP;
                frame.f->sample_rate = (int) kRate;
                av_channel_layout_default (&frame.f->ch_layout, 2);
                if ((e = av_frame_get_buffer (frame.f, 0)) < 0) { failed = true; why = averr (e); break; }
                for (int c = 0; c < 2; ++c) {
                    auto* d = reinterpret_cast<float*> (frame.f->data[c]);
                    for (int i = 0; i < n; ++i) d[i] = std::max (-1.0f, std::min (1.0f, mix[(size_t) c][(size_t) (audioAt + i)]));
                }
                frame.f->pts = audioAt;
                if ((e = avcodec_send_frame (enc.c, frame.f)) < 0) { failed = true; why = averr (e); break; }
                while ((e = avcodec_receive_packet (enc.c, apkt.p)) >= 0) {
                    apkt.p->stream_index = aout->index;
                    av_packet_rescale_ts (apkt.p, enc.c->time_base, aout->time_base);
                    if ((e = av_interleaved_write_frame (o.f, apkt.p)) < 0) { failed = true; why = averr (e); break; }
                }
            } else {
                // 24-bit little-endian, rounded as the WAV writer does.
                if ((e = av_new_packet (apkt.p, n * 6)) < 0) { failed = true; why = averr (e); break; }
                uint8_t* d = apkt.p->data;
                for (int i = 0; i < n; ++i)
                    for (int c = 0; c < 2; ++c) {
                        const float v = std::max (-1.0f, std::min (1.0f, mix[(size_t) c][(size_t) (audioAt + i)]));
                        const int32_t s = (int32_t) std::round (v * 8388607.0f);
                        *d++ = (uint8_t) s; *d++ = (uint8_t) (s >> 8); *d++ = (uint8_t) (s >> 16);
                    }
                apkt.p->pts = apkt.p->dts = av_rescale_q (audioAt, AVRational { 1, (int) kRate }, aout->time_base);
                apkt.p->duration = av_rescale_q (n, AVRational { 1, (int) kRate }, aout->time_base);
                apkt.p->stream_index = aout->index;
                if ((e = av_interleaved_write_frame (o.f, apkt.p)) < 0) { failed = true; why = averr (e); break; }
            }
            audioAt += n;
        }
    };

    // The picture's packets as they are, with the mix written alongside up to half a second ahead.
    const double startSec = vin->start_time != AV_NOPTS_VALUE ? vin->start_time * av_q2d (vin->time_base) : 0;
    while (! failed && av_read_frame (in.f, pkt.p) >= 0) {
        if (pkt.p->stream_index != vIndex) { av_packet_unref (pkt.p); continue; }
        const int64_t ts = pkt.p->dts != AV_NOPTS_VALUE ? pkt.p->dts : pkt.p->pts;
        if (ts != AV_NOPTS_VALUE) {
            const double t = ts * av_q2d (vin->time_base) - startSec;
            writeAudio ((int64_t) ((t + 0.5) * kRate), false);
        }
        av_packet_rescale_ts (pkt.p, vin->time_base, vout->time_base);
        pkt.p->stream_index = vout->index;
        pkt.p->pos = -1;
        if ((e = av_interleaved_write_frame (o.f, pkt.p)) < 0) { failed = true; why = averr (e); }
        av_packet_unref (pkt.p);
    }
    writeAudio (frames, true);
    if (aac && ! failed) {
        avcodec_send_frame (enc.c, nullptr);
        while (avcodec_receive_packet (enc.c, apkt.p) >= 0) {
            apkt.p->stream_index = aout->index;
            av_packet_rescale_ts (apkt.p, enc.c->time_base, aout->time_base);
            if ((e = av_interleaved_write_frame (o.f, apkt.p)) < 0) { failed = true; why = averr (e); break; }
        }
    }
    if (failed) return "The movie export failed: " + why;
    if ((e = av_write_trailer (o.f)) < 0) return "The movie export failed: " + averr (e);
    return {};
}

}

void mux (const Path& video, const Channels& mix, const Path& out) {
    if (mix.size() < 2 || mix[0].empty()) throw ExportError ("There is no mix to put in the movie.");
    auto tmp = out;
    tmp += ".part.mov";
    std::error_code ec;
    std::filesystem::remove (tmp, ec);
    auto why = write (video, mix, tmp, false);
    if (! why.empty()) {
        std::filesystem::remove (tmp, ec);
        why = write (video, mix, tmp, true);
    }
    if (! why.empty()) {
        std::filesystem::remove (tmp, ec);
        throw ExportError (why);
    }
    std::filesystem::rename (tmp, out, ec);
    if (ec) {
        std::filesystem::remove (tmp, ec);
        throw ExportError ("Could not write " + utf8 (out) + ".");
    }
}

} // namespace mt::Exporter
