// Time stretch (Stretch.swift), with FFmpeg's atempo in place of AVAudioUnitTimePitch.
#include "DSP/Stretch.h"
#include "Media/Media.h"
#include "Engine/Exporter.h"
#include "Store.h"
#include <cmath>
#include <stdexcept>
#include <thread>

extern "C" {
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
}

namespace mt {

namespace TimeStretch {

std::string chain (double tempo) {
    tempo = std::clamp (tempo, 1.0 / 32, 32.0);
    std::string out;
    auto add = [&] (double t) { out += (out.empty() ? "" : ",") + fmt ("atempo=%.9g", t); };
    while (tempo > 2.0) { add (2.0); tempo /= 2.0; }
    while (tempo < 0.5) { add (0.5); tempo /= 0.5; }
    add (tempo);
    return out;
}

namespace {
struct Graph {
    AVFilterGraph* g = avfilter_graph_alloc();
    AVFilterInOut* ins = nullptr;
    AVFilterInOut* outs = nullptr;
    ~Graph() { avfilter_inout_free (&ins); avfilter_inout_free (&outs); avfilter_graph_free (&g); }
};
struct Frame {
    AVFrame* f = av_frame_alloc();
    ~Frame() { av_frame_free (&f); }
};
void need (int r, const char* what) {
    if (r < 0) {
        char buf[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror (r, buf, sizeof buf);
        throw std::runtime_error (std::string (what) + ": " + buf);
    }
}
} // namespace

double render (const Path& source, double factor, const Path& out) {
    if (! (factor > 0.0)) throw std::runtime_error ("The stretch must be more than nothing.");
    std::string err;
    auto audio = Media::decodeAudio (source, &err);
    if (! audio || audio->left.empty()) throw std::runtime_error ("The sound could not be read" + (err.empty() ? std::string (".") : ": " + err));
    const int rate = (int) Media::sampleRate;
    const size_t inFrames = audio->left.size();
    const size_t total = (size_t) std::llround ((double) inFrames * factor);

    Graph graph;
    if (! graph.g) throw std::runtime_error ("Could not make room to stretch the sound.");
    const AVFilter* abuffer = avfilter_get_by_name ("abuffer");
    const AVFilter* sinkF = avfilter_get_by_name ("abuffersink");
    if (! abuffer || ! sinkF || ! avfilter_get_by_name ("atempo")) throw std::runtime_error ("This FFmpeg has no atempo filter.");
    AVFilterContext* src = nullptr;
    AVFilterContext* sink = nullptr;
    const std::string args = fmt ("time_base=1/%d:sample_rate=%d:sample_fmt=fltp:channel_layout=stereo", rate, rate);
    need (avfilter_graph_create_filter (&src, abuffer, "in", args.c_str(), nullptr, graph.g), "abuffer");
    need (avfilter_graph_create_filter (&sink, sinkF, "out", nullptr, nullptr, graph.g), "abuffersink");
    graph.outs = avfilter_inout_alloc();
    graph.ins = avfilter_inout_alloc();
    graph.outs->name = av_strdup ("in"); graph.outs->filter_ctx = src; graph.outs->pad_idx = 0; graph.outs->next = nullptr;
    graph.ins->name = av_strdup ("out"); graph.ins->filter_ctx = sink; graph.ins->pad_idx = 0; graph.ins->next = nullptr;
    const std::string desc = chain (1.0 / factor) + ",aformat=sample_fmts=fltp:channel_layouts=stereo";
    need (avfilter_graph_parse_ptr (graph.g, desc.c_str(), &graph.ins, &graph.outs, nullptr), "atempo");
    need (avfilter_graph_config (graph.g, nullptr), "filter graph");

    Channels made (2);
    made[0].reserve (total + 4096); made[1].reserve (total + 4096);
    Frame got;
    auto drain = [&] {
        for (;;) {
            int r = av_buffersink_get_frame (sink, got.f);
            if (r == AVERROR (EAGAIN) || r == AVERROR_EOF) return;
            need (r, "atempo");
            const int n = got.f->nb_samples;
            const float* l = (const float*) got.f->extended_data[0];
            const float* rr = got.f->ch_layout.nb_channels > 1 ? (const float*) got.f->extended_data[1] : l;
            made[0].insert (made[0].end(), l, l + n);
            made[1].insert (made[1].end(), rr, rr + n);
            av_frame_unref (got.f);
        }
    };
    constexpr size_t block = 4096;
    for (size_t at = 0; at < inFrames; at += block) {
        const int n = (int) std::min (block, inFrames - at);
        Frame in;
        in.f->format = AV_SAMPLE_FMT_FLTP;
        in.f->sample_rate = rate;
        av_channel_layout_default (&in.f->ch_layout, 2);
        in.f->nb_samples = n;
        in.f->pts = (int64_t) at;
        need (av_frame_get_buffer (in.f, 0), "frame");
        std::copy (audio->left.data() + at, audio->left.data() + at + n, (float*) in.f->extended_data[0]);
        std::copy (audio->right.data() + at, audio->right.data() + at + n, (float*) in.f->extended_data[1]);
        need (av_buffersrc_add_frame_flags (src, in.f, 0), "atempo");
        drain();
    }
    need (av_buffersrc_add_frame_flags (src, nullptr, 0), "atempo");
    drain();
    if (made[0].empty()) throw std::runtime_error ("The sound could not be stretched.");
    // Exactly factor times the source's length, as the Mac writes it.
    for (auto& ch : made) ch.resize (total, 0.0f);
    std::error_code ec;
    std::filesystem::create_directories (out.parent_path(), ec);
    WAV::write (out, made);
    return (double) total / rate;
}

} // namespace TimeStretch

// MARK: - Store

std::optional<Clip> Store::layoutClip (const Uuid& id) const {
    auto l = project.locateClip (id);
    if (! l) return {};
    return project.tracks[(size_t) l->first].clips[(size_t) l->second];
}

void Store::removeStretch (const Uuid& id) {
    auto c0 = layoutClip (id);
    auto s = c0 ? c0->stretchSource() : std::nullopt;
    if (! s) { say ("That clip is not time stretched."); return; }
    mutate ([id, s] (Project& p) {
        auto l = p.locateClip (id);
        if (! l) return;
        Clip& c = p.tracks[(size_t) l->first].clips[(size_t) l->second];
        const double source = c.takes[(size_t) s->take].duration;
        c.activeTake = s->take;
        c.offset = std::min (std::max (0.0, source - 0.05), c.offset / s->factor);
        const double length = c.duration / s->factor;
        c.fadeIn = c.fadeIn / s->factor;
        c.fadeOut = c.fadeOut / s->factor;
        c.duration = c.loop ? length : std::min (length, std::max (0.05, source - c.offset));
        c.fadeIn = std::min (c.fadeIn, c.duration);
        c.fadeOut = std::min (c.fadeOut, std::max (0.0, c.duration - c.fadeIn));
    });
    say ("Time stretch removed. The clip is back to its own length and sound.");
}

void Store::stretchClip (const Uuid& id, double length, std::optional<Clip> before, bool undoable) {
    auto now = layoutClip (id);
    if (! now) return;
    const Clip o = before ? *before : *now;
    const Take* take = o.take();
    if (! take) { say ("That clip has no sound yet."); return; }
    // What is heard now runs o.duration seconds and uses o.duration × speed seconds of the source.
    const double factor = length / std::max (0.01, o.duration * o.speed());
    auto giveUp = [this, id, o, undoable] {
        // A drag that cannot be made: the clip goes back to how it was before the drag.
        if (! undoable) { live ([id, o] (Project& p) { if (auto l = p.locateClip (id)) p.tracks[(size_t) l->first].clips[(size_t) l->second] = o; }); commit(); }
    };
    if (! (length >= 0.05 && factor > 0.1 && factor < 10)) {
        giveUp();
        say ("That is too far to stretch in one go. Stay between a tenth and ten times the length.");
        return;
    }
    const std::string name = "stretch-" + newId().substr (0, 8) + ".wav";
    const Path out = folder / "Audio" / pathFrom (name);
    const Path source = urlFor (*take);
    const std::string takeFile = take->file;
    busy = "Stretching " + o.name;
    changed();

    auto finish = [this, id, o, length, factor, name, takeFile, undoable, giveUp] (double made, std::string error) {
        busy.clear();
        if (! error.empty()) { giveUp(); say ("Could not stretch that: " + error, true); return; }
        auto change = [=] (Project& p) {
            auto l = p.locateClip (id);
            if (! l) return;
            Clip c = o;
            Take stretched;
            stretched.file = "Audio/" + name;
            stretched.duration = made;
            stretched.stretchOf = takeFile;
            stretched.stretchBy = factor;
            c.takes.push_back (stretched);
            c.activeTake = (int) c.takes.size() - 1;
            c.rate.reset();
            c.offset = o.offset * factor;
            c.duration = std::min (length, std::max (0.05, made - c.offset));
            c.fadeIn = std::min (c.duration, o.fadeIn * length / std::max (0.01, o.duration));
            c.fadeOut = std::min (std::max (0.0, c.duration - c.fadeIn), o.fadeOut * length / std::max (0.01, o.duration));
            p.tracks[(size_t) l->first].clips[(size_t) l->second] = c;
        };
        if (undoable) mutate (change);
        else { live (change); commit(); }   // ends the drag's gesture: one undo step for the drag and the stretch
        say (fmt ("%s is now %.0f%% of its length, at the same pitch. The sound as it was is the take before it.", o.name.c_str(), factor * o.speed() * 100));
    };
    auto work = [source, factor, out] (double& made, std::string& error) {
        try { made = TimeStretch::render (source, factor, out); }
        catch (const std::exception& e) { error = e.what(); }
    };
    if (! postToUi) {
        double made = 0; std::string error;
        work (made, error);
        finish (made, error);
        return;
    }
    auto post = postToUi;
    std::thread ([work, finish, post] {
        double made = 0; std::string error;
        work (made, error);
        post ([finish, made, error] { finish (made, error); });
    }).detach();
}

} // namespace mt
