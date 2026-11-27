// Editor-only translation unit (a firmware build compiles nothing from it).
#ifdef DEKI_EDITOR

#include "TerrainHeightmap.h"

#include <algorithm>
#include <cmath>

// The package's own copy of stb_image: the editor's is not exported, and only
// stbi_load_16 keeps a 16-bit PNG's levels.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#include "stb_image.h"

namespace DekiTerrain
{

std::vector<uint16_t> ResampleHeights(const uint16_t* samples, int32_t width, int32_t height, int32_t resolution)
{
    std::vector<uint16_t> out(static_cast<size_t>(resolution) * resolution);
    if (!samples || width < 1 || height < 1 || resolution < 2)
    {
        return out;
    }
    const float sx = static_cast<float>(width - 1) / static_cast<float>(resolution - 1);
    const float sy = static_cast<float>(height - 1) / static_cast<float>(resolution - 1);
    const auto at = [&](int x, int y)
    {
        return static_cast<float>(
            samples[static_cast<size_t>(std::clamp(y, 0, height - 1)) * width + std::clamp(x, 0, width - 1)]);
    };
    for (int z = 0; z < resolution; ++z)
    {
        const float fy = static_cast<float>(z) * sy;
        const int y0 = static_cast<int>(fy);
        const float ty = fy - static_cast<float>(y0);
        for (int x = 0; x < resolution; ++x)
        {
            const float fx = static_cast<float>(x) * sx;
            const int x0 = static_cast<int>(fx);
            const float tx = fx - static_cast<float>(x0);
            const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
            const float bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
            out[static_cast<size_t>(z) * resolution + x] =
                static_cast<uint16_t>(std::clamp(top + (bottom - top) * ty + 0.5f, 0.0f, 65535.0f));
        }
    }
    return out;
}

bool HeightsFromImage(const std::string& path, int32_t resolution, std::vector<uint16_t>& out, std::string& error)
{
    int width = 0, height = 0, channels = 0;
    // One channel: the grey of a greyscale image, the brightness of a colour one.
    stbi_us* samples = stbi_load_16(path.c_str(), &width, &height, &channels, 1);
    if (!samples)
    {
        const char* why = stbi_failure_reason();
        error = std::string("not a heightmap this reads (") + (why ? why : "unknown") + ")";
        return false;
    }
    out = ResampleHeights(samples, width, height, resolution);
    stbi_image_free(samples);
    return true;
}

}  // namespace DekiTerrain

#endif  // DEKI_EDITOR
