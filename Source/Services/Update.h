// Updates from GitHub Releases. Every push to the repository's windows branch builds momolay on GitHub (see
// .github/workflows/momolay.yml) and publishes a release tagged "momolay-v<version>" with two files: the app as
// momolay-win64.zip and its SHA-256 as momolay-win64.zip.sha256.
//
// At launch the app asks GitHub for the newest such release. When it is newer than this build, a bar offers it;
// taking it downloads the zip, checks its SHA-256, unpacks it beside the app and swaps the files in after the app
// has closed, then starts the new version. Nothing is sent but the one anonymous request to api.github.com.
// Builds made by hand (version ending in "-dev") never check.
#pragma once
#include "Base/Base.h"

namespace mt::Update {

/// This build's version: what CMake was given as MOMOLAY_VERSION ("0.1.0-dev" for a build by hand).
std::string version();
/// "owner/name" of the repository the releases come from (MOMOLAY_REPO).
std::string repository();

struct Release {
    std::string version;      // "0.1.12"
    std::string zipUrl, shaUrl, page;
};

/// True when `a` is a later version than `b`: dotted numbers compared in turn; anything after a '-' is ignored.
bool newer (const std::string& a, const std::string& b);
/// The newest published, non-draft, non-prerelease "momolay-v…" release with both files, from the JSON list
/// GitHub returns for /repos/{repo}/releases.
std::optional<Release> pick (const Json& releases);
/// Asks GitHub (blocking: call off the main thread). Empty when there is nothing newer, the build is a "-dev" one,
/// or GitHub could not be reached.
std::optional<Release> check();

/// Downloads and checks the release and unpacks it into a fresh folder under %TEMP%. Blocking. On failure, the
/// error says why and nothing is left behind.
struct Staged { Path folder; std::string error; };
Staged download (const Release&);
/// The SHA-256 of some bytes, as lower-case hex.
std::string sha256 (std::string_view bytes);
/// The lines of the script that waits for process `pid` to end, copies `from` over `to`, starts `to`\momolay.exe
/// and removes `from` and itself. Kept separate so the offline checks can read it.
std::string swapScript (unsigned long pid, const Path& from, const Path& to);
/// Writes and starts that script for this process and this app's folder. The caller then saves and quits.
/// False (with `error`) when the app's folder cannot be written, e.g. under Program Files.
bool startSwap (const Path& staged, std::string& error);
/// Adds a line to %APPDATA%\momolay\update.log (the last checks and choices, for explaining a missing or odd update).
void note (const std::string& line);
/// The folder this executable is in.
Path appFolder();

} // namespace mt::Update
