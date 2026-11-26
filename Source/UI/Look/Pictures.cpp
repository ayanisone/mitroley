#include "Pictures.h"
#include "embedded/momolay_backdrops.h"
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace mt::Pictures {

namespace {
AVCodecID codecFor (const uint8_t* d, size_t n) {
    if (n > 3 && d[0] == 0xff && d[1] == 0xd8) return AV_CODEC_ID_MJPEG;
    if (n > 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return AV_CODEC_ID_PNG;
    if (n > 12 && std::memcmp (d, "RIFF", 4) == 0 && std::memcmp (d + 8, "WEBP", 4) == 0) return AV_CODEC_ID_WEBP;
    return AV_CODEC_ID_NONE;
}

/// The 18-byte header of an uncompressed, top-down, 32-bit TGA.
void header (uint8_t* h, int w, int ht) {
    std::memset (h, 0, 18);
    h[2] = 2;                                   // uncompressed true colour
    h[12] = (uint8_t) (w & 0xff); h[13] = (uint8_t) (w >> 8);
    h[14] = (uint8_t) (ht & 0xff); h[15] = (uint8_t) (ht >> 8);
    h[16] = 32;
    h[17] = 0x28;                               // 8 bits of alpha, top row first
}
}

Rgba decode (const uint8_t* data, size_t size) {
    Rgba out;
    auto id = codecFor (data, size);
    if (id == AV_CODEC_ID_NONE) return out;
    const AVCodec* codec = avcodec_find_decoder (id);
    if (! codec) return out;
    AVCodecContext* ctx = avcodec_alloc_context3 (codec);
    AVPacket* pkt = av_packet_alloc();
    AVFrame* f = av_frame_alloc();
    std::vector<uint8_t> padded (size + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    std::memcpy (padded.data(), data, size);
    if (ctx && pkt && f && avcodec_open2 (ctx, codec, nullptr) >= 0) {
        pkt->data = padded.data();
        pkt->size = (int) size;
        bool got = avcodec_send_packet (ctx, pkt) >= 0 && avcodec_receive_frame (ctx, f) >= 0;
        if (! got) { avcodec_send_packet (ctx, nullptr); got = avcodec_receive_frame (ctx, f) >= 0; }
        if (got && f->width > 0 && f->height > 0) {
            if (auto* sws = sws_getContext (f->width, f->height, (AVPixelFormat) f->format, f->width, f->height, AV_PIX_FMT_RGBA,
                                            SWS_BILINEAR, nullptr, nullptr, nullptr)) {
                out.width = f->width; out.height = f->height;
                out.px.resize ((size_t) f->width * f->height * 4);
                uint8_t* dst[4] = { out.px.data(), nullptr, nullptr, nullptr };
                int stride[4] = { f->width * 4, 0, 0, 0 };
                sws_scale (sws, f->data, f->linesize, 0, f->height, dst, stride);
                sws_freeContext (sws);
            }
        }
    }
    av_frame_free (&f);
    pkt->data = nullptr; pkt->size = 0;
    av_packet_free (&pkt);
    avcodec_free_context (&ctx);
    return out;
}

Rgba decodeFile (const Path& p) {
    std::vector<uint8_t> bytes;
    if (! readBytes (p, bytes)) return {};
    return decode (bytes.data(), bytes.size());
}

Rgba scaled (const Rgba& src, double x0, double y0, double x1, double y1, int w, int h) {
    Rgba out;
    if (src.empty() || w <= 0 || h <= 0) return out;
    int sx = std::clamp ((int) std::floor (x0 * src.width), 0, src.width - 1);
    int sy = std::clamp ((int) std::floor (y0 * src.height), 0, src.height - 1);
    int sw = std::clamp ((int) std::ceil (x1 * src.width) - sx, 1, src.width - sx);
    int sh = std::clamp ((int) std::ceil (y1 * src.height) - sy, 1, src.height - sy);
    auto* sws = sws_getContext (sw, sh, AV_PIX_FMT_RGBA, w, h, AV_PIX_FMT_RGBA, SWS_AREA, nullptr, nullptr, nullptr);
    if (! sws) return out;
    out.width = w; out.height = h;
    out.px.resize ((size_t) w * h * 4);
    const uint8_t* srcData[4] = { src.px.data() + ((size_t) sy * src.width + sx) * 4, nullptr, nullptr, nullptr };
    int srcStride[4] = { src.width * 4, 0, 0, 0 };
    uint8_t* dst[4] = { out.px.data(), nullptr, nullptr, nullptr };
    int dstStride[4] = { w * 4, 0, 0, 0 };
    sws_scale (sws, srcData, srcStride, 0, sh, dst, dstStride);
    sws_freeContext (sws);
    return out;
}

Bytes tga (const Rgba& src, double x0, double y0, double x1, double y1, int w, int h, bool smooth) {
    if (src.empty() || w <= 0 || h <= 0) return {};
    int sx = std::clamp ((int) std::floor (x0 * src.width), 0, src.width - 1);
    int sy = std::clamp ((int) std::floor (y0 * src.height), 0, src.height - 1);
    int sw = std::clamp ((int) std::ceil (x1 * src.width) - sx, 1, src.width - sx);
    int sh = std::clamp ((int) std::ceil (y1 * src.height) - sy, 1, src.height - sy);
    auto out = std::make_shared<std::vector<uint8_t>> (18 + (size_t) w * h * 4);
    header (out->data(), w, h);
    auto* sws = sws_getContext (sw, sh, AV_PIX_FMT_RGBA, w, h, AV_PIX_FMT_BGRA, smooth ? SWS_BICUBIC : SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (! sws) return {};
    const uint8_t* srcData[4] = { src.px.data() + ((size_t) sy * src.width + sx) * 4, nullptr, nullptr, nullptr };
    int srcStride[4] = { src.width * 4, 0, 0, 0 };
    uint8_t* dst[4] = { out->data() + 18, nullptr, nullptr, nullptr };
    int dstStride[4] = { w * 4, 0, 0, 0 };
    sws_scale (sws, srcData, srcStride, 0, sh, dst, dstStride);
    sws_freeContext (sws);
    return out;
}

Bytes tga (const uint8_t* rgba, int w, int h) {
    if (! rgba || w <= 0 || h <= 0) return {};
    auto out = std::make_shared<std::vector<uint8_t>> (18 + (size_t) w * h * 4);
    header (out->data(), w, h);
    uint8_t* d = out->data() + 18;
    const size_t n = (size_t) w * h;
    for (size_t i = 0; i < n; ++i, d += 4, rgba += 4) { d[0] = rgba[2]; d[1] = rgba[1]; d[2] = rgba[0]; d[3] = rgba[3]; }
    return out;
}

} // namespace mt::Pictures

namespace mt::Backdrops {

namespace {
const char* kinds[] = { "jpg", "jpeg", "png", "webp" };
Path folder() { return appDataFolder() / "Backdrops"; }
std::optional<Path> find (const std::string& theme) {
    for (auto k : kinds) {
        auto p = folder() / pathFrom (theme + "." + k);
        if (std::filesystem::exists (p)) return p;
    }
    return std::nullopt;
}
/// Left in the folder when the picture a theme came with has been taken down, so it stays down.
Path bare (const std::string& theme) { return folder() / pathFrom (theme + ".none"); }
int stampValue = 0;
}

bool hasShipped (const std::string& theme) { return backdrops::fileByName (theme + "_jpg").data != nullptr; }
bool isOwn (const std::string& theme) { return find (theme).has_value(); }
int stamp() { return stampValue; }

std::shared_ptr<const std::vector<uint8_t>> picture (const std::string& theme) {
    if (auto own = find (theme)) {
        auto v = std::make_shared<std::vector<uint8_t>>();
        if (readBytes (*own, *v) && ! v->empty()) return v;
    }
    std::error_code ec;
    if (std::filesystem::exists (bare (theme), ec)) return {};
    auto f = backdrops::fileByName (theme + "_jpg");
    if (! f.data || f.size <= 0) return {};
    return std::shared_ptr<const std::vector<uint8_t>> (std::make_shared<std::vector<uint8_t>> (f.data, f.data + f.size));
}

void set (const Path& file, const std::string& theme) {
    std::error_code ec;
    std::filesystem::create_directories (folder(), ec);
    while (auto old = find (theme)) if (! std::filesystem::remove (*old, ec)) break;
    std::filesystem::remove (bare (theme), ec);
    if (! file.empty()) {
        auto ext = lower (utf8 (file.extension()));
        if (! ext.empty() && ext[0] == '.') ext.erase (0, 1);
        if (ext == "jpeg") ext = "jpg";
        std::filesystem::copy_file (file, folder() / pathFrom (theme + "." + ext), std::filesystem::copy_options::overwrite_existing, ec);
    } else if (hasShipped (theme)) {
        writeTextAtomic (bare (theme), "");
    }
    ++stampValue;
}

void restore (const std::string& theme) {
    std::error_code ec;
    while (auto old = find (theme)) if (! std::filesystem::remove (*old, ec)) break;
    std::filesystem::remove (bare (theme), ec);
    ++stampValue;
}

} // namespace mt::Backdrops
