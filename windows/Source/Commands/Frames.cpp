#include "Frames.h"
#include "Commands.h"
#include <cstdio>
#include <fstream>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace mt::frames {

VideoRef info (const Path& p) {
    auto v = Media::probeVideo (p);
    if (! v) throw CommandError ("That file has no video track.");
    VideoRef r;
    r.path = utf8 (p);
    r.duration = v->duration;
    r.fps = v->fps > 1 ? std::round (v->fps * 1000) / 1000 : 30;
    r.width = v->width;
    r.height = v->height;
    return r;
}

std::vector<std::pair<double, double>> differences (const Path& p) {
    Media::VideoReader reader (p);
    std::vector<std::pair<double, double>> samples;
    if (! reader.ok()) return samples;
    constexpr int w = 64, h = 36, n = w * h * 3;
    std::vector<uint8_t> prev (n), cur (n);
    bool hasPrev = false;
    auto f = reader.frameAt (0, w, w);
    while (! f.empty()) {
        // Nearest-neighbour onto the 64 × 36 grid the Mac reads at.
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int sx = std::min (f.width - 1, x * f.width / w), sy = std::min (f.height - 1, y * f.height / h);
                const uint8_t* s = &f.rgba[(size_t) (sy * f.width + sx) * 4];
                uint8_t* d = &cur[(size_t) (y * w + x) * 3];
                d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
            }
        if (hasPrev) {
            int64_t sum = 0;
            for (int i = 0; i < n; ++i) sum += std::abs ((int) cur[(size_t) i] - (int) prev[(size_t) i]);
            samples.push_back ({ f.time, (double) sum / n / 255 });
        }
        std::swap (prev, cur);
        hasPrev = true;
        f = reader.next (w, w);
    }
    std::sort (samples.begin(), samples.end());
    return samples;
}

std::vector<double> cuts (const std::vector<std::pair<double, double>>& s) {
    std::vector<double> out;
    for (size_t i = 0; i < s.size(); ++i) {
        std::vector<double> recent;
        for (size_t j = i >= 8 ? i - 8 : 0; j < i; ++j) recent.push_back (s[j].second);
        std::sort (recent.begin(), recent.end());
        double median = recent.empty() ? 0 : recent[recent.size() / 2];
        double d = s[i].second;
        double before = i > 0 ? s[i - 1].second : 0, after = i + 1 < s.size() ? s[i + 1].second : 0;
        bool big = d > 0.09 && d > (median + 0.012) * 3;
        bool isolated = d > 0.035 && d > 3.5 * std::max (before, after) + 0.01;
        if ((big || isolated) && s[i].first - (out.empty() ? 0 : out.back()) > 0.3 && s[i].first > 0.2) out.push_back (s[i].first);
    }
    return out;
}

std::vector<SceneRegion> scenes (const std::vector<double>& cuts, double duration) {
    std::vector<double> edges { 0.0 };
    for (double c : cuts) if (c > 0.05 && c < duration - 0.05) edges.push_back (c);
    edges.push_back (duration);
    std::vector<SceneRegion> out;
    for (size_t i = 0; i + 1 < edges.size(); ++i) {
        SceneRegion r;
        r.start = edges[i];
        r.end = edges[i + 1];
        r.name = "Shot " + std::to_string (i + 1);
        out.push_back (r);
    }
    return out;
}

namespace {
Image toRGB (const Media::Frame& f) {
    Image im;
    if (f.empty()) return im;
    im.width = f.width;
    im.height = f.height;
    im.rgb.resize ((size_t) f.width * f.height * 3);
    for (size_t i = 0, n = (size_t) f.width * f.height; i < n; ++i) {
        im.rgb[i * 3] = f.rgba[i * 4]; im.rgb[i * 3 + 1] = f.rgba[i * 4 + 1]; im.rgb[i * 3 + 2] = f.rgba[i * 4 + 2];
    }
    return im;
}

// A 5 × 7 font for the time labels: digits, point, minus, s and space.
const uint8_t* glyph (char c) {
    static const uint8_t digits[10][7] = {
        { 14, 17, 19, 21, 25, 17, 14 }, { 4, 12, 4, 4, 4, 4, 14 }, { 14, 17, 1, 2, 4, 8, 31 }, { 31, 2, 4, 2, 1, 17, 14 },
        { 2, 6, 10, 18, 31, 2, 2 }, { 31, 16, 30, 1, 1, 17, 14 }, { 6, 8, 16, 30, 17, 17, 14 }, { 31, 1, 2, 4, 8, 8, 8 },
        { 14, 17, 17, 14, 17, 17, 14 }, { 14, 17, 17, 15, 1, 2, 12 } };
    static const uint8_t dot[7] = { 0, 0, 0, 0, 0, 12, 12 }, minus[7] = { 0, 0, 0, 31, 0, 0, 0 },
                         s[7] = { 0, 0, 14, 16, 14, 1, 30 }, space[7] = {};
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == '.') return dot;
    if (c == '-') return minus;
    if (c == 's') return s;
    return space;
}
}

void label (Image& im, const std::string& text, int x0, int y0, int height) {
    const int k = std::max (1, height / 7);
    const int cw = 6 * k, w = (int) text.size() * cw + k, h = 9 * k;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int px = x0 + x, py = y0 + y;
            if (px < 0 || py < 0 || px >= im.width || py >= im.height) continue;
            uint8_t* d = &im.rgb[(size_t) (py * im.width + px) * 3];
            for (int c = 0; c < 3; ++c) d[c] = (uint8_t) (d[c] * 0.3);   // black at 70 %
        }
    for (size_t i = 0; i < text.size(); ++i) {
        auto* g = glyph (text[i]);
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col) {
                if (! (g[row] & (16 >> col))) continue;
                for (int a = 0; a < k; ++a)
                    for (int b = 0; b < k; ++b) {
                        int px = x0 + k + (int) i * cw + col * k + b, py = y0 + k + row * k + a;
                        if (px < 0 || py < 0 || px >= im.width || py >= im.height) continue;
                        uint8_t* d = &im.rgb[(size_t) (py * im.width + px) * 3];
                        d[0] = d[1] = d[2] = 255;
                    }
            }
    }
}

Image frame (Media::VideoReader& r, double t, int maxSize) { return toRGB (r.frameAt (t, maxSize, maxSize)); }

Image frame (Media::VideoReader& r, double t, double x, double y, double w, double h, int maxSize) {
    // Decoded large enough that the cut-out part still has detail.
    double scale = 1 / std::max (0.05, std::min (1.0, std::max (w, h)));
    auto full = frame (r, t, (int) std::min (3840.0, maxSize * scale));
    if (full.empty()) return full;
    int fx = (int) std::floor (x * full.width), fy = (int) std::floor (y * full.height);
    int fx2 = (int) std::ceil ((x + w) * full.width), fy2 = (int) std::ceil ((y + h) * full.height);
    fx = clamp (fx, 0, full.width); fy = clamp (fy, 0, full.height);
    fx2 = clamp (fx2, 0, full.width); fy2 = clamp (fy2, 0, full.height);
    if (fx2 - fx < 8 || fy2 - fy < 8) return full;
    Image out;
    out.width = fx2 - fx;
    out.height = fy2 - fy;
    out.rgb.resize ((size_t) out.width * out.height * 3);
    for (int row = 0; row < out.height; ++row)
        std::copy_n (&full.rgb[(size_t) ((fy + row) * full.width + fx) * 3], (size_t) out.width * 3, &out.rgb[(size_t) row * out.width * 3]);
    return out;
}

Image strip (Media::VideoReader& r, const std::vector<double>& times, int columns, int cell) {
    std::vector<std::pair<double, Image>> got;
    for (double t : times) { auto f = frame (r, t, cell); if (! f.empty()) got.push_back ({ t, std::move (f) }); }
    if (got.empty()) return {};
    const int cw = got[0].second.width, ch = got[0].second.height, gap = 4;
    const int cols = std::min (columns, (int) got.size()), rows = (int) std::ceil ((double) got.size() / cols);
    Image out;
    out.width = cols * cw + (cols - 1) * gap;
    out.height = rows * ch + (rows - 1) * gap;
    out.rgb.assign ((size_t) out.width * out.height * 3, 0);
    for (size_t i = 0; i < got.size(); ++i) {
        auto& img = got[i].second;
        const int x = (int) (i % cols) * (cw + gap), y = (int) (i / cols) * (ch + gap);
        for (int row = 0; row < std::min (ch, img.height); ++row)
            std::copy_n (&img.rgb[(size_t) row * img.width * 3], (size_t) std::min (cw, img.width) * 3, &out.rgb[(size_t) ((y + row) * out.width + x) * 3]);
        // The time at the cell's lower left, as the Mac draws it.
        const int th = std::max (13, cw / 22);
        label (out, fmt ("%.2f s", got[i].first), x + 6, y + ch - 6 - th * 9 / 7, th);
    }
    return out;
}

bool writeJPEG (const Image& im, const Path& file, double quality) {
    if (im.empty()) return false;
    const int w = im.width & ~1, h = im.height & ~1;   // 4:2:0 needs even sides
    if (w < 2 || h < 2) return false;
    const AVCodec* codec = avcodec_find_encoder (AV_CODEC_ID_MJPEG);
    if (! codec) return false;
    AVCodecContext* ctx = avcodec_alloc_context3 (codec);
    ctx->width = w;
    ctx->height = h;
    ctx->pix_fmt = AV_PIX_FMT_YUVJ420P;
    ctx->color_range = AVCOL_RANGE_JPEG;
    ctx->time_base = { 1, 25 };
    ctx->flags |= AV_CODEC_FLAG_QSCALE;
    bool ok = false;
    AVFrame* f = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    SwsContext* sws = nullptr;
    if (avcodec_open2 (ctx, codec, nullptr) >= 0) {
        f->format = ctx->pix_fmt;
        f->width = w;
        f->height = h;
        if (av_frame_get_buffer (f, 0) >= 0) {
            sws = sws_getContext (w, h, AV_PIX_FMT_RGB24, w, h, AV_PIX_FMT_YUVJ420P, SWS_BICUBIC, nullptr, nullptr, nullptr);
            const uint8_t* src[1] = { im.rgb.data() };
            int stride[1] = { im.width * 3 };
            if (sws && sws_scale (sws, src, stride, 0, h, f->data, f->linesize) > 0) {
                // 0.8 is about qscale 4 on FFmpeg's 2…31 scale.
                const int q = clamp ((int) std::lround (2 + (1 - quality) * 10), 2, 31);
                f->quality = FF_QP2LAMBDA * q;
                f->pts = 0;
                if (avcodec_send_frame (ctx, f) >= 0 && avcodec_send_frame (ctx, nullptr) >= 0 && avcodec_receive_packet (ctx, pkt) >= 0) {
                    std::error_code ec;
                    std::filesystem::create_directories (file.parent_path(), ec);
                    std::ofstream out (file, std::ios::binary | std::ios::trunc);
                    out.write ((const char*) pkt->data, pkt->size);
                    ok = (bool) out;
                }
            }
        }
    }
    sws_freeContext (sws);
    av_packet_free (&pkt);
    av_frame_free (&f);
    avcodec_free_context (&ctx);
    return ok;
}

std::vector<Written> writeFrames (const Path& video, const Path& folder, const std::vector<double>& times, int maxSize) {
    std::vector<Written> out;
    Media::VideoReader r (video);
    if (! r.ok()) return out;
    for (double t : times) {
        auto file = folder / "Frames" / pathFrom (fmt ("frame_%07.2fs.jpg", t));
        if (writeJPEG (frame (r, t, maxSize), file)) out.push_back ({ t, utf8 (file) });
    }
    return out;
}

std::vector<Written> writeRegion (const Path& video, const Path& folder, const std::vector<double>& times, double x, double y, double w, double h, int maxSize) {
    std::vector<Written> out;
    Media::VideoReader r (video);
    if (! r.ok()) return out;
    for (double t : times) {
        auto file = folder / "Frames" / pathFrom (fmt ("zoom_%07.2fs.jpg", t));
        if (writeJPEG (frame (r, t, x, y, w, h, maxSize), file)) out.push_back ({ t, utf8 (file) });
    }
    return out;
}

std::vector<Strip> writeStrips (const Path& video, const Path& folder, const std::vector<std::pair<double, double>>& shots) {
    std::vector<Strip> out;
    Media::VideoReader r (video);
    if (! r.ok()) return out;
    for (size_t i = 0; i < shots.size(); ++i) {
        auto [s, e] = shots[i];
        const double length = e - s;
        const int n = length < 0.4 ? 2 : length < 0.9 ? 4 : 6;
        // Evenly through the shot, a little in from each cut so no frame shows the neighbouring shot.
        const double inset = std::min (0.06, length / 8);
        std::vector<double> times;
        for (int k = 0; k < n; ++k) times.push_back (s + inset + (length - 2 * inset) * k / std::max (1, n - 1));
        auto img = strip (r, times, 3, 448);
        auto file = folder / "Frames" / pathFrom (fmt ("shot_%03d.jpg", (int) i + 1));
        if (writeJPEG (img, file)) out.push_back ({ (int) i + 1, times, utf8 (file) });
    }
    return out;
}

} // namespace mt::frames
