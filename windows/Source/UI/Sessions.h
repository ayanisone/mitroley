// Sessions and what comes into them (Sessions.swift, the session and import parts of Store.swift and Store+More.swift,
// and FoleyApp.swift's Panels): new, open, recent, save, save as, rename; import video with its shots found from the
// cuts (VideoAnalysis.swift); import audio onto a track; the film's own sound on a track of its own.
// Everything that asks the user goes through the system's file dialogs (Platform.h); the code behind each dialog is
// a function of its own, so it can be driven without one.
#pragma once
#include "Store.h"

namespace mt::Sessions {

/// Where new sessions are made: the folder chosen in Settings ("sessionsFolder"), else Documents\momolay.
Path folder (Store&);
/// A name fit for a folder: no slashes or colons, never empty (Places.tidy).
std::string tidy (const std::string&);

/// Makes an empty session in `at` and makes it the open one (Store.create(at:)). The session open before is saved.
/// A folder that is there already is replaced only when it is a session or empty.
bool create (Store&, const Path& at, bool saveFirst = true);
/// A new session called `name` in the sessions folder, numbered if the name is taken (Store.create(named:)).
void createNamed (Store&, const std::string& name);
/// Opens a session folder, saving the one open before, and puts it at the top of the recent list.
bool open (Store&, const Path&);
/// Sessions opened lately, newest first, only those still on disk.
std::vector<Path> recent (Store&);
void clearRecent (Store&);
/// Shows another tab's session; the one being left is saved first. A tab whose session is gone leaves the row.
void showTab (Store&, const Path& tab);
/// Closes a tab; the session stays on disk. The last tab cannot be closed: there is always a session open.
void closeTab (Store&, const Path& tab);
/// Copies the whole session (project, sounds, video, exports) to a new place and carries on there (Store.saveAs).
bool saveAs (Store&, const Path& to);
/// Renames the session and its folder (Store.rename(to:)).
bool rename (Store&, const std::string& name);

// The File menu, each with its dialog.
void newSessionAsking (Store&);
void openAsking (Store&);
void saveNow (Store&);
void saveAsAsking (Store&);
/// File > Rename Session: asks for the new name in a small box.
void renameAsking (Store&);
/// File > Share Session: one .zip of everything the session needs (not Exports or Frames), via Windows' tar.exe.
/// Returns an error, or empty. Runs where it is called.
std::string share (Store&, const Path& dest);
/// Asks where to put the zip (the Desktop to start with) and packs it on a worker thread.
void shareAsking (Store&);
void importVideoAsking (Store&);
/// Audio files onto a track, one after the other from the playhead (Panels.importAudio).
void importAudioAsking (Store&, const Uuid& track);
void showSession (Store&);

// Video (VideoAnalysis.swift and Store.importVideo)
/// Mean absolute colour difference between each frame and the one before it, 0..1, decoded at 64 x 36.
std::vector<std::pair<double, double>> frameDifferences (const Path& video);
/// Where the hard cuts are: a big jump against recent motion, or a smaller jump that stands alone.
std::vector<double> cuts (const std::vector<std::pair<double, double>>& samples);
/// One scene per shot, named Shot 1, Shot 2...
std::vector<SceneRegion> scenesFromCuts (const std::vector<double>& cuts, double duration);
/// Copies the video into the session's Video folder, reads it and finds its shots, on a worker thread; then sets
/// the project's video, length, frame rate and (when it has none) scenes in one undo step. `done` gets an error or "".
void importVideo (Store&, const Path& source, std::function<void (std::string)> done = {});

// The film's own sound (Store+More.swift)
/// Puts the film's soundtrack on a muted, dry track of its own, on a worker thread.
void addOriginalSound (Store&, std::function<void (std::string)> done = {});

/// Puts a sound on the timeline: on the given track, else the selected one, else an FX track, at the playhead
/// unless a time is given (Store.place). Returns the new clip.
std::optional<Uuid> place (Store&, const Path& file, const std::string& name, std::optional<Uuid> track = {}, std::optional<double> at = {});

} // namespace mt::Sessions
