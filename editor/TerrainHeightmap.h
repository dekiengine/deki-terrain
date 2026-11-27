#pragma once

// Editor-only translation unit (a firmware build compiles nothing from it).
#ifdef DEKI_EDITOR

// Heights from a heightmap: a greyscale image, black the lowest ground and
// white the highest. A 16-bit PNG keeps its 65,536 levels, so slopes stay
// smooth; an 8-bit one (any PNG, JPG, TGA or BMP) has 256, read as 16 bits.
// The image's top edge is the ground's -Z edge and its left edge -X, as the
// ground map lies; any size, read between its pixels to the terrain's
// resolution.

#include <cstdint>
#include <string>
#include <vector>

namespace DekiTerrain
{

/// `width` x `height` 16-bit samples, row by row, read between them into
/// `resolution` x `resolution`.
std::vector<uint16_t> ResampleHeights(const uint16_t* samples, int32_t width, int32_t height, int32_t resolution);

/// The heightmap at `path`, as ResampleHeights reads it. False, with why,
/// when the file is not an image this reads.
bool HeightsFromImage(const std::string& path, int32_t resolution, std::vector<uint16_t>& out, std::string& error);

}  // namespace DekiTerrain

#endif  // DEKI_EDITOR
