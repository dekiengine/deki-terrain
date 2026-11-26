#include "TerrainTextures.h"

#include <deki/LogSystem.h>
#include <deki/providers/Memory.h>

#include <algorithm>
#include <cmath>

namespace DekiTerrain
{

namespace
{

struct Rgba
{
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;
};

/// The texel at (x, y), as 0 to 255 a channel.
Rgba Texel(const GroundImage& image, int x, int y)
{
    const size_t i = static_cast<size_t>(y) * image.width + x;
    const uint8_t* p = image.pixels;
    const auto from565 = [](uint16_t c)
    {
        return Rgba{ static_cast<float>(((c >> 11) & 0x1F) * 255 / 31),
                     static_cast<float>(((c >> 5) & 0x3F) * 255 / 63), static_cast<float>((c & 0x1F) * 255 / 31),
                     255.0f };
    };
    switch (image.format)
    {
        case Deki3D::TexelFormat::RGB888:
            return Rgba{ static_cast<float>(p[i * 3]), static_cast<float>(p[i * 3 + 1]),
                         static_cast<float>(p[i * 3 + 2]), 255.0f };
        case Deki3D::TexelFormat::RGBA8888:
            return Rgba{ static_cast<float>(p[i * 4]), static_cast<float>(p[i * 4 + 1]),
                         static_cast<float>(p[i * 4 + 2]), static_cast<float>(p[i * 4 + 3]) };
        case Deki3D::TexelFormat::RGB565: return from565(static_cast<uint16_t>(p[i * 2] | (p[i * 2 + 1] << 8)));
        case Deki3D::TexelFormat::RGB565A8:
        {
            Rgba c = from565(static_cast<uint16_t>(p[i * 3] | (p[i * 3 + 1] << 8)));
            c.a = static_cast<float>(p[i * 3 + 2]);
            return c;
        }
        case Deki3D::TexelFormat::ALPHA8: return Rgba{ 255.0f, 255.0f, 255.0f, static_cast<float>(p[i]) };
    }
    return Rgba{};
}

/// The photo at (u, v), 0 to 1 across it, between its texels, wrapped.
Rgba Sample(const GroundImage& image, float u, float v)
{
    const float x = u * static_cast<float>(image.width) - 0.5f;
    const float y = v * static_cast<float>(image.height) - 0.5f;
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    const auto wrap = [](int c, int n) { return ((c % n) + n) % n; };
    const int xa = wrap(x0, image.width);
    const int xb = wrap(x0 + 1, image.width);
    const int ya = wrap(y0, image.height);
    const int yb = wrap(y0 + 1, image.height);
    const Rgba a = Texel(image, xa, ya);
    const Rgba b = Texel(image, xb, ya);
    const Rgba c = Texel(image, xa, yb);
    const Rgba d = Texel(image, xb, yb);
    const auto mix = [&](float Rgba::* channel)
    {
        const float top = a.*channel + (b.*channel - a.*channel) * fx;
        const float bottom = c.*channel + (d.*channel - c.*channel) * fx;
        return top + (bottom - top) * fy;
    };
    return Rgba{ mix(&Rgba::r), mix(&Rgba::g), mix(&Rgba::b), mix(&Rgba::a) };
}

}  // namespace

bool BuildGroundAtlas(const GroundImage (&layers)[kGroundLayers], const uint8_t* surface, int32_t surfaceResolution,
                      Deki::Buffer<uint8_t>& out)
{
    for (const GroundImage& layer : layers)
    {
        if (!layer.Valid())
        {
            return false;
        }
    }
    if (!surface || surfaceResolution < 2)
    {
        return false;
    }
    if (!out.Allocate(static_cast<size_t>(kGroundAtlasWidth) * kGroundAtlasHeight * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d image", kGroundAtlasWidth, kGroundAtlasHeight);
        return false;
    }
    uint8_t* atlas = out.Data();
    for (int layer = 0; layer < kGroundLayers; ++layer)
    {
        const GroundImage& image = layers[layer];
        // A photo smaller than its place is read between its texels; a larger
        // one is averaged a few texels at a time, so it does not sparkle.
        const int taps = std::clamp(image.width / kGroundCore, 1, 4);
        const int left = (layer % 2) * kGroundSlot;
        const int top = (layer / 2) * kGroundSlot;
        for (int y = 0; y < kGroundSlot; ++y)
        {
            for (int x = 0; x < kGroundSlot; ++x)
            {
                // The border is the photo carried on round, so its middle tiles.
                const float u0 = static_cast<float>(x - kGroundPad) / static_cast<float>(kGroundCore);
                const float v0 = static_cast<float>(y - kGroundPad) / static_cast<float>(kGroundCore);
                Rgba sum;
                for (int ty = 0; ty < taps; ++ty)
                {
                    for (int tx = 0; tx < taps; ++tx)
                    {
                        const float u = u0 + (static_cast<float>(tx) + 0.5f) / static_cast<float>(taps * kGroundCore);
                        const float v = v0 + (static_cast<float>(ty) + 0.5f) / static_cast<float>(taps * kGroundCore);
                        const Rgba c = Sample(image, u - std::floor(u), v - std::floor(v));
                        sum.r += c.r;
                        sum.g += c.g;
                        sum.b += c.b;
                        sum.a += c.a;
                    }
                }
                const float share = 1.0f / static_cast<float>(taps * taps);
                uint8_t* texel = atlas + (static_cast<size_t>(top + y) * kGroundAtlasWidth + (left + x)) * 4;
                texel[0] = static_cast<uint8_t>(std::clamp(sum.r * share + 0.5f, 0.0f, 255.0f));
                texel[1] = static_cast<uint8_t>(std::clamp(sum.g * share + 0.5f, 0.0f, 255.0f));
                texel[2] = static_cast<uint8_t>(std::clamp(sum.b * share + 0.5f, 0.0f, 255.0f));
                texel[3] = 255;
            }
        }
    }

    // The surface over the right half, between its corners: texel i of a
    // side is at i / (kGroundSurface - 1) of the ground, as a corner's u is.
    const float scale = static_cast<float>(surfaceResolution - 1) / static_cast<float>(kGroundSurface - 1);
    for (int y = 0; y < kGroundSurface; ++y)
    {
        const float sy = static_cast<float>(y) * scale;
        const int y0 = std::min(static_cast<int>(sy), surfaceResolution - 2);
        const float fy = sy - static_cast<float>(y0);
        for (int x = 0; x < kGroundSurface; ++x)
        {
            const float sx = static_cast<float>(x) * scale;
            const int x0 = std::min(static_cast<int>(sx), surfaceResolution - 2);
            const float fx = sx - static_cast<float>(x0);
            const uint8_t* a = surface + (static_cast<size_t>(y0) * surfaceResolution + x0) * 4;
            const uint8_t* b = a + 4;
            const uint8_t* c = a + static_cast<size_t>(surfaceResolution) * 4;
            const uint8_t* d = c + 4;
            uint8_t* texel = atlas + (static_cast<size_t>(y) * kGroundAtlasWidth + kGroundSlot * 2 + x) * 4;
            for (int ch = 0; ch < 4; ++ch)
            {
                const float top = a[ch] + (b[ch] - a[ch]) * fx;
                const float bottom = c[ch] + (d[ch] - c[ch]) * fx;
                texel[ch] = static_cast<uint8_t>(std::clamp(top + (bottom - top) * fy + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    return true;
}

}  // namespace DekiTerrain
