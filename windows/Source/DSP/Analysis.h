// Offline analysis that carries over from the Mac unchanged: EQ ducking (EQDuck.swift), voice activity and ducking
// keys (Ducking.swift) and the cut check (CutCheck.swift).
#pragma once

#include "Common.h"
#include "Model/Model.h"

namespace mt {

/// Makes room for a voice inside the music instead of turning the whole of the music down: at each moment, only
/// the frequencies the voice is using are lowered, and only by as much as the voice is there.
namespace EQDuck {
    constexpr int size = 2048, hop = 512;
    struct Result { Channels out; double deepest = 0; };
    /// `music`: one array per channel. `voice`: mono, same length and rate. `maxCut`: the most any frequency drops, in dB.
    Result process (const Channels& music, const std::vector<float>& voice, double rate, double maxCut = 9);
}

namespace VoiceActivity {
    struct Range { double lower = 0, upper = 0; };
    /// Stretches of a recording where someone is speaking, in seconds.
    std::vector<Range> regions (const std::vector<float>& left, const std::vector<float>& right, double sampleRate = kRate, bool speech = true);
    /// Joins stretches that are closer together than `gap` seconds.
    std::vector<Range> merge (std::vector<Range> r, double gap);
    /// Volume keyframes that take the music down by `depth` dB under each stretch.
    std::vector<Keyframe> keys (const std::vector<Range>& regions, double depth, double duration);
}

struct CutFinding {
    enum class Kind { jump, silence, peak, chopped };
    Kind kind;
    double time = 0;
    std::string title, detail;
    static std::string name (Kind);
};

namespace CutCheck {
    /// The level of 50 ms windows across the mix, in dBFS.
    std::vector<float> levels (const std::vector<float>& l, const std::vector<float>& r, double rate);
    std::vector<CutFinding> run (const std::vector<float>& l, const std::vector<float>& r, double rate, const std::vector<double>& cuts,
                                 double duration, double fps, bool limited = false);
}

} // namespace mt
