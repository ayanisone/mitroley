// Offline renders and every export format: a port of Exporter.swift, the fold-down exports at the end of
// Downmix.swift, and Exporter.measure from BusDynamics.swift. File formats, channel orders, loudness targets and the
// hand-written ADM BWF are the Mac's, byte for byte. The movie is muxed with FFmpeg (libavformat): the video stream
// is copied as it is and the mix goes in as 24-bit PCM, as AVFoundation's passthrough export does on the Mac.
#pragma once

#include "MixGraph.h"
#include "DSP/Common.h"
#include <stdexcept>

namespace mt {

enum class ExportFormat { movie, stereo, stems, groupStems, binaural, bed714, surround51, stereoFold, speakers, mixdowns, adm };
const std::vector<ExportFormat>& allExportFormats();
std::string toString (ExportFormat);         // the Mac's raw value: "stereo", "bed714" …
std::optional<ExportFormat> exportFormatFrom (const std::string&);
std::string title (ExportFormat);
std::string detail (ExportFormat);
std::string extension (ExportFormat);
bool isFolder (ExportFormat);
std::string suffix (ExportFormat);

struct ExportError : std::runtime_error {
    explicit ExportError (const std::string& m) : std::runtime_error (m) {}
};

namespace Exporter {
    struct Mix { std::vector<float> l, r; };
    /// Renders one pass of the project offline.
    Mix render (const Project&, MonitorMode, const Stem& stem, double tail, const Resolver&);
    inline Mix render (const Project& p, MonitorMode m, const Resolver& r) { return render (p, m, Stem::full(), 2.5, r); }

    /// Runs the export and returns a short human summary. Throws ExportError.
    std::string run (const Project&, ExportFormat, const Path& to, const Path& video, const Resolver&);

    enum class Layout { bed714, adm };
    struct Immersive { Channels channels; std::vector<Track> objects; };
    /// Prints stems (dry bed, reverb, each object) and lays them out for 7.1.4 or for an ADM bed + objects.
    Immersive immersive (const Project&, Layout, const Resolver&);
    /// A copy of `x` that sounds the same but no longer lines up with it (velvet noise, 30 ms).
    std::vector<float> decorrelate (const std::vector<float>& x, uint64_t seed);
    void lowpass (std::vector<float>& x, double hz);
    Vec3 position (const Track&, const Project&, double t);
    /// Room-centric amplitude panner. Output order: L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr.
    std::vector<float> pan714 (const Vec3&);
    /// Scales the whole mix down if it would clip. Returns the trim in dB (0 if untouched).
    double protect (Channels&);
    std::string busNote (std::pair<double, double>);
    std::string summary (const Channels&, double trim);
    /// 5.1, Lo/Ro, the laptop-and-phone stereo and the mixdown set: each folded from the same 7.1.4 render.
    std::string exportFolds (const Project&, ExportFormat, const Path& to, const Resolver&);

    struct MixMeasure { std::string name; std::optional<double> lufs; double truePeak; };
    /// Renders the session once and measures every format it folds to.
    std::vector<MixMeasure> measure (const Project&, const Resolver&);

    /// The video's picture with `mix` (two channels, 48 kHz) as its only sound, written to `out` (.mov). The video
    /// stream is copied untouched; the audio is 24-bit PCM, or AAC (FFmpeg's own encoder) if the container will not
    /// take PCM. Throws ExportError.
    void mux (const Path& video, const Channels& mix, const Path& out);
}

namespace WAV {
    /// 24-bit PCM WAV. `channelMask` switches to WAVE_FORMAT_EXTENSIBLE; `extra` chunks go before the data.
    void write (const Path&, const Channels&, std::optional<uint32_t> channelMask = {},
                const std::vector<std::pair<std::string, std::vector<uint8_t>>>& extra = {});
}

namespace ADM {
    std::string time (int64_t frames);
    std::string esc (const std::string&);
    struct Built { std::vector<uint8_t> axml, chna; };
    Built build (const Project&, const std::vector<Track>& objects, int64_t frames);
}

} // namespace mt
