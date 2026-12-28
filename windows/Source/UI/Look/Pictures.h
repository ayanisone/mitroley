// Pictures for the interface: the theme backdrops (shipped inside the exe, or one chosen on this machine) decoded
// through FFmpeg, and frames handed to Visage as uncompressed TGA, which it reads without resampling or decoding work.
#pragma once
#include "Base/Base.h"

namespace mt::Pictures {

/// 8-bit RGBA, top row first.
struct Rgba {
    int width = 0, height = 0;
    std::vector<uint8_t> px;
    bool empty() const { return px.empty(); }
};

/// Decodes a JPEG, PNG or WebP held in memory. Empty when it cannot.
Rgba decode (const uint8_t* data, size_t size);
Rgba decodeFile (const Path&);

/// Bytes Visage can draw with canvas.image(): an uncompressed 32-bit TGA. Shared, so the bytes stay put while drawn.
using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

/// Crops the part of the picture between (x0, y0) and (x1, y1), as fractions of its size, and scales it to w by h.
Bytes tga (const Rgba&, double x0, double y0, double x1, double y1, int w, int h, bool smooth = false);
/// The same crop scaled to w by h, as RGBA (for a copy to be scaled again).
Rgba scaled (const Rgba&, double x0, double y0, double x1, double y1, int w, int h);
/// An RGBA frame as it is.
Bytes tga (const uint8_t* rgba, int w, int h);

} // namespace mt::Pictures

namespace mt::Backdrops {

/// The themes that ship with a picture.
bool hasShipped (const std::string& theme);
/// True when the picture showing is one chosen on this machine, not the one the theme came with.
bool isOwn (const std::string& theme);
/// The picture for a theme, encoded (JPEG, PNG or WebP): the one chosen here, else the one the theme came with.
/// Empty when the theme has none (or it was taken down).
std::shared_ptr<const std::vector<uint8_t>> picture (const std::string& theme);
/// Copies a picture in as this theme's backdrop. An empty path takes the picture down.
void set (const Path& file, const std::string& theme);
/// Puts back the picture the theme came with.
void restore (const std::string& theme);
/// Changes every time a picture is set, taken down or restored, so views know to read it again.
int stamp();

} // namespace mt::Backdrops
