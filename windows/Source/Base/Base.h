// The few general things every part of momolay uses, in plain C++20 with no framework under it:
// UTF-8 strings, files, JSON, ids, base64 and number formatting. Everything here builds on Windows and the Mac.
#pragma once

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mt {

using Json = nlohmann::json;
using Path = std::filesystem::path;

constexpr double pi = 3.14159265358979323846;

/// A new id, written the way Swift writes a UUID: upper-case and hyphenated.
std::string newId();

/// Closed range, as Swift's ClosedRange<Double>.
struct Range {
    double lo = 0, hi = 1;
    double length() const { return hi - lo; }
    bool contains (double v) const { return v >= lo && v <= hi; }
};

template <typename T> constexpr T clamp (T v, T lo, T hi) { return std::min (hi, std::max (lo, v)); }

// MARK: Strings

std::string lower (std::string_view);
std::string upper (std::string_view);
std::string trim (std::string_view);
/// A name that is safe as one Windows file or folder name: no \ / : * ? " < > | or control characters, no trailing dots
/// or spaces, not a reserved device name (CON, NUL, COM1...), at most 80 characters (whole UTF-8 characters), else "Untitled".
std::string safeFileName (std::string_view);
bool equalsIgnoringCase (std::string_view, std::string_view);
bool startsWith (std::string_view s, std::string_view prefix);
bool endsWith (std::string_view s, std::string_view suffix);
std::string removeChars (std::string_view s, std::string_view chars);
std::vector<std::string> split (std::string_view s, char sep);

/// printf-style formatting, for the format strings ported from Swift's String(format:).
std::string fmt (const char* format, ...);

// MARK: Files

/// A path from UTF-8 text, and back, so non-ASCII names survive on Windows.
Path pathFrom (std::string_view utf8);
std::string utf8 (const Path&);
bool isAbsolute (std::string_view utf8Path);
std::optional<std::string> readText (const Path&);
/// Writes through a temporary file and a rename, so a crash never leaves half a file.
bool writeTextAtomic (const Path&, std::string_view);
bool readBytes (const Path&, std::vector<uint8_t>& out);

/// Where momolay keeps its settings, library index and caches (%APPDATA%\momolay on Windows,
/// ~/Library/Application Support/momolay on the Mac).
Path appDataFolder();
/// An environment variable as UTF-8, empty when unset.
std::string envVar (const char* name);
Path documentsFolder();

// MARK: Base64 (plug-in states travel as base64 in project.json, as Swift encodes Data)

std::string base64Encode (const uint8_t* data, size_t size);
std::optional<std::vector<uint8_t>> base64Decode (std::string_view);

// MARK: Time

double nowSeconds();    // monotonic

} // namespace mt
