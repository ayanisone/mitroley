#include "SelfTest.h"
#include "Model/Model.h"
#include "Media/Media.h"
#include <cstdio>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace mt::SelfTest {

int run (const std::string& folder) {
    int failures = 0;
    auto check = [&] (const std::string& name, bool ok, const std::string& detail) {
        std::printf ("%s%s - %s\n", ok ? "PASS  " : "FAIL  ", name.c_str(), detail.c_str());
        std::fflush (stdout);
        if (! ok) ++failures;
    };

    // Session format: a project survives a write and a read unchanged, and keys only the Mac knows are kept.
    {
        auto p = Project::starter();
        Clip c;
        c.name = "rain";
        c.takes.push_back ({ newId(), "audio/rain.wav", 12.5, {} });
        c.fadeInShape = FadeShape::sCurve;
        p.tracks[0].clips.push_back (c);
        p.tracks[1].automation["x"] = { { newId(), 0, -1, std::string ("smooth"), {} }, { newId(), 8, 1, {}, {} } };
        auto v = toJSON (p);
        v["macOnly"] = 42;
        v["tracks"][0]["macTrackKey"] = "kept";
        auto text = writeJSON (v);
        auto q = projectFromJSON (Json::parse (text));
        auto again = writeJSON (toJSON (q));
        bool ok = again == text && q.tracks[0].clips[0].takes[0].duration == 12.5 && q.tracks[0].clips[0].inShape() == FadeShape::sCurve
                  && q.tracks[1].keys (AutoParam::x).size() == 2 && q.raw.contains ("macOnly");
        check ("session format round-trips", ok, std::to_string (again.size()) + " bytes, unknown keys kept");
    }

    // Swift's encoder: sorted keys, " : " separators, two-space indent, escaped slashes, whole numbers without a point.
    {
        Json v = Json::object();
        v["b"] = 30.0; v["a"] = "x/y"; v["c"] = 0.1;
        auto s = writeJSON (v);
        check ("writes JSON as Swift does", s == "{\n  \"a\" : \"x\\/y\",\n  \"b\" : 30,\n  \"c\" : 0.1\n}", s);
    }

    // FFmpeg is loaded, and it is an LGPL build: a GPL one would make momolay GPL.
    {
        std::string licence = avutil_license(), formatLicence = avformat_license(), codecLicence = avcodec_license();
        bool lgpl = startsWith (licence, "LGPL") && startsWith (formatLicence, "LGPL") && startsWith (codecLicence, "LGPL");
        check ("FFmpeg loads and is an LGPL build", lgpl && (avformat_version() >> 16) >= 62,
               licence + ", avformat " + std::to_string (avformat_version() >> 16) + "." + std::to_string ((avformat_version() >> 8) & 0xff));
    }

    // Decoding: a mono 44.1 kHz file comes back at 48 kHz on both sides, the same length and level.
    auto base = pathFrom (folder);
    if (std::filesystem::exists (base / "tone44k.wav")) {
        std::string err;
        auto a = Media::decodeAudio (base / "tone44k.wav", &err);
        double rms = 0;
        bool same = a.has_value();
        if (a) {
            size_t from = (size_t) (0.5 * Media::sampleRate), to = (size_t) (1.5 * Media::sampleRate);
            for (size_t i = from; i < to; ++i) { rms += (double) a->left[i] * a->left[i]; same = same && a->left[i] == a->right[i]; }
            rms = std::sqrt (rms / (double) (to - from));
        }
        double want = std::pow (10.0, -12.0 / 20) / std::sqrt (2.0);
        check ("decodes any rate to 48 kHz stereo", a && std::abs (a->duration() - 2.0) < 0.002 && same && std::abs (20 * std::log10 (rms / want)) < 0.1,
               a ? fmt ("%.4f s, %s, level %.2f dB from the source", a->duration(), same ? "both sides alike" : "sides differ", 20 * std::log10 (rms / want)) : err);
    } else {
        check ("decodes any rate to 48 kHz stereo", false, "tone44k.wav missing: run tools/make-testdata.ps1");
    }

    // Video: frames land on the time asked for, and the film's own sound decodes.
    if (std::filesystem::exists (base / "film.mp4")) {
        Media::VideoReader v (base / "film.mp4");
        auto info = v.info();
        auto f1 = v.frameAt (1.0), f2 = v.frameAt (1.04), back = v.frameAt (0.52, 160, 160);
        auto sound = Media::decodeAudio (base / "film.mp4");
        bool ok = v.ok() && std::abs (info.fps - 25) < 0.01 && info.width == 320 && std::abs (f1.time - 1.0) < 0.001 && std::abs (f2.time - 1.04) < 0.001
                  && f1.rgba != f2.rgba && std::abs (back.time - 0.52) < 0.001 && back.width == 160 && back.height == 90 && sound && std::abs (sound->duration() - 3) < 0.05;
        check ("reads video frames exactly", ok, fmt ("%.2f fps %dx%d, frame at 1.00 s is %.3f, at 1.04 s is %.3f, back to %.3f at %dx%d, sound %.2f s",
                                                       info.fps, info.width, info.height, f1.time, f2.time, back.time, back.width, back.height, sound ? sound->duration() : 0.0));
    } else {
        check ("reads video frames exactly", false, "film.mp4 missing: run tools/make-testdata.ps1");
    }

    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (std::to_string (failures) + " FAILED").c_str());
    (void) folder;
    return failures == 0 ? 0 : 1;
}

} // namespace mt::SelfTest
