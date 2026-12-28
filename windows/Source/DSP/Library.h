// Your own sounds, indexed so they can be found by what they are like: shape, tone, length, pitch.
// The non-interface half of Library.swift: SoundItem, the measuring, the search and the library.json index
// (the same JSON the Mac writes: one array of items, keys in Swift's order, slashes escaped).
#pragma once

#include "Common.h"
#include <functional>
#include <limits>
#include <optional>

namespace mt {

struct SoundItem {
    enum class Shape { click, hit, rise, swell, steady, pulsing, mixed };
    enum class Tone { low, mid, bright };

    std::string path;
    std::string folder;             // the folder it sits in, as its category
    std::string name;
    double duration = 0;
    double peakDB = -120;
    std::vector<float> envelope;    // 48 points of loudness over its length, 0…1
    Shape shape = Shape::mixed;
    Tone tone = Tone::mid;
    double centroid = 1000;         // Hz: where the weight of the sound sits
    std::optional<std::string> note;    // its pitch, when it has a clear one
    double modified = 0;            // seconds since 1970
    int64_t size = 0;

    const std::string& id() const { return path; }
    Path file() const { return pathFrom (path); }
    bool operator== (const SoundItem&) const = default;

    static std::string toString (Shape);
    static std::optional<Shape> shapeFrom (const std::string&);
    static std::string title (Shape);
    static std::string about (Shape);
    static const std::vector<Shape>& allShapes();
    static std::string toString (Tone);
    static std::optional<Tone> toneFrom (const std::string&);
    static std::string title (Tone);

    /// One item as Swift's JSONEncoder writes it.
    std::string toJSONText() const;
    static std::optional<SoundItem> fromJSON (const Json&);
};

class Library {
public:
    std::vector<SoundItem> items;
    std::vector<Path> folders;

    static const std::vector<std::string>& kinds();
    /// Every sound file under the folders, with when it last changed (seconds since 1970) and its size.
    struct Found { Path file; double modified; int64_t size; };
    static std::vector<Found> files (const std::vector<Path>& roots);
    /// Where the index is kept: %APPDATA%\momolay\library.json.
    static Path indexFile();
    /// Where sounds go when nothing else is chosen: Music\momolay Sounds.
    static Path home();

    /// Reads the saved index into `items`.
    void load();
    bool save() const;
    /// The whole index as the Mac writes it.
    static std::string indexText (const std::vector<SoundItem>&);
    /// Looks through the folders. Sounds measured before, and unchanged since, are not measured again.
    /// Runs on the calling thread; `progress` is called with "Measuring 8 of 120" now and then. Returns false if cancelled.
    bool scan (std::function<void (const std::string&)> progress = {}, std::function<bool()> cancelled = {});

    /// Decodes up to a minute of a file to mono and measures it.
    static std::optional<SoundItem> measure (const Path&, double modified, int64_t size);
    static SoundItem measure (const std::vector<float>& mono, double rate, double duration, const Path& file, double modified = 0, int64_t size = 0);
    static SoundItem::Shape shape (const std::vector<float>& e, double duration);
    static double centroid (const std::vector<float>& x, double rate, const std::vector<float>& env);
    static std::optional<std::string> pitch (const std::vector<float>& x, double rate, const std::vector<float>& env);
    /// How alike two sounds are in the way their loudness moves, 0…1.
    static float likeness (const std::vector<float>& a, const std::vector<float>& b);
    /// Finder-style order: case ignored, runs of digits compared as numbers ("take 2" before "take 10").
    static bool naturalLess (const std::string& a, const std::string& b);

    /// Search used by the window and by Claude.
    std::vector<SoundItem> find (const std::string& text = {}, std::optional<SoundItem::Shape> shape = {}, std::optional<SoundItem::Tone> tone = {},
                                 double minLength = 0, double maxLength = std::numeric_limits<double>::infinity(),
                                 std::optional<std::string> folder = {}, const SoundItem* like = nullptr) const;
};

} // namespace mt
