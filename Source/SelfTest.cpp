#include "SelfTest.h"
#include "Model/Model.h"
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

    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (std::to_string (failures) + " FAILED").c_str());
    (void) folder;
    return failures == 0 ? 0 : 1;
}

} // namespace mt::SelfTest
