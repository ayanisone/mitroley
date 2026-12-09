// The Store side of Subtitles.swift: making the subtitles, romanising and translating them, and the voice isolator on
// a clip or on the film's own sound. The blocking ones are for a worker thread and touch the store only through
// cmd::onUi, as the rest of Commands/Session does.
#pragma once

#include "Session.h"
#include "Services/Subtitles.h"

namespace mt::ops {

// Interface thread
/// Subtitles drawn over the picture (Store.subtitlesOn), remembered between launches ("subtitlesOn").
bool subtitlesOn (Store&);
void setSubtitlesOn (Store&, bool);
/// Which service turns the lines into Latin letters and English: the one chosen in Settings ("subtitleBy", "claude"
/// or "sarvam"), falling back to the other when only its key is saved.
bool useSarvam (Store&);

// Worker thread
/// Listens to the film and writes its subtitles, then adds the romanised and English lines if a Claude or Sarvam key
/// is saved. Says how it went (or what went wrong) in the toast, as the Mac does.
void makeSubtitles (Store&);
/// Adds the romanised and English version of every subtitle line.
void translateSubtitles (Store&);
/// Keeps only the voice in a clip's sound, as a new take. The sound as it was stays as the take before it.
void isolateVoice (Store&, const Uuid& clip);
/// The film's own sound with everything but the voice taken out, on a voice track of its own.
Uuid isolateFilmVoice (Store&);

} // namespace mt::ops
