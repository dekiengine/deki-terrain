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

float Frac(float v)
{
    return v - std::floor(v);
}

float SmoothStep(float edge0, float edge1, float v)
{
    const float t = std::clamp((v - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float Hash(float x, float y)
{
    x = Frac(x * 123.34f);
    y = Frac(y * 456.21f);
    const float d = x * (x + 45.32f) + y * (y + 45.32f);
    x += d;
    y += d;
    return Frac(x * y);
}

/// Value noise, 0 to 1.
float Value(float x, float y)
{
    const float ix = std::floor(x);
    const float iy = std::floor(y);
    const float fx = x - ix;
    const float fy = y - iy;
    const float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    const float uy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
    const float a = Hash(ix, iy);
    const float b = Hash(ix + 1.0f, iy);
    const float c = Hash(ix, iy + 1.0f);
    const float d = Hash(ix + 1.0f, iy + 1.0f);
    const float top = a + (b - a) * ux;
    const float bottom = c + (d - c) * ux;
    return top + (bottom - top) * uy;
}

/// Two octaves of it, the second turned, so no square of its grid shows.
float Noise(float x, float y)
{
    const float tx = 0.8f * x - 0.6f * y;
    const float ty = 0.6f * x + 0.8f * y;
    return Value(x, y) * 0.65f + Value(tx * 2.03f + 17.1f, ty * 2.03f + 17.1f) * 0.35f;
}

uint8_t Byte(float v)
{
    return static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
}

}  // namespace

bool BuildGroundPhoto(const GroundImage& photo, GroundPhoto& out)
{
    if (!photo.Valid())
    {
        return false;
    }
    constexpr int kSide = kGroundPhotoSide;
    constexpr size_t kTexels = static_cast<size_t>(kSide) * kSide;
    if (!out.grain.Allocate(kTexels, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for a ground photo's grain, %d x %d", kSide, kSide);
        return false;
    }
    // A photo smaller than its place is read between its texels; a larger one
    // is averaged a few texels at a time, so it does not sparkle. Its
    // brightness, as the eye weighs red, green and blue, kept whole until
    // the average is known.
    Deki::Buffer<float> bright;
    if (!bright.Allocate(kTexels, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for a ground photo's grain, %d x %d", kSide, kSide);
        return false;
    }
    const int taps = std::clamp(std::max(photo.width, photo.height) / kSide, 1, 4);
    const float share = 1.0f / static_cast<float>(taps * taps);
    double sum[3] = { 0.0, 0.0, 0.0 };
    double brightness = 0.0;
    uint8_t* grain = out.grain.Data();
    for (int y = 0; y < kSide; ++y)
    {
        for (int x = 0; x < kSide; ++x)
        {
            Rgba c;
            for (int ty = 0; ty < taps; ++ty)
            {
                for (int tx = 0; tx < taps; ++tx)
                {
                    const float u = (static_cast<float>(x * taps + tx) + 0.5f) / static_cast<float>(kSide * taps);
                    const float v = (static_cast<float>(y * taps + ty) + 0.5f) / static_cast<float>(kSide * taps);
                    const Rgba t = Sample(photo, u, v);
                    c.r += t.r;
                    c.g += t.g;
                    c.b += t.b;
                }
            }
            c.r *= share;
            c.g *= share;
            c.b *= share;
            sum[0] += c.r;
            sum[1] += c.g;
            sum[2] += c.b;
            const float here = c.r * 0.299f + c.g * 0.587f + c.b * 0.114f;
            brightness += here;
            bright[static_cast<size_t>(y) * kSide + x] = here;
        }
    }
    for (int ch = 0; ch < 3; ++ch)
    {
        out.average[ch] = static_cast<float>(sum[ch] / kTexels) / 255.0f;
    }
    // Each texel against the average, halved: 128 is the average, and twice
    // the average is as light as a texel can be. A black photo has no grain.
    const float average = static_cast<float>(brightness / kTexels);
    const float scale = average > 0.5f ? 0.5f / average : 0.0f;
    for (size_t i = 0; i < kTexels; ++i)
    {
        grain[i] = scale > 0.0f ? Byte(bright[i] * scale) : 128;
    }
    return true;
}

bool BuildGroundGrain(const GroundPhoto (&photos)[kGroundLayers], Deki::Buffer<uint8_t>& out)
{
    constexpr size_t kTexels = static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide;
    for (const GroundPhoto& photo : photos)
    {
        if (photo.grain.Count() != kTexels)
        {
            return false;
        }
    }
    if (!out.Allocate(kTexels * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's grain, %d x %d", kGroundPhotoSide, kGroundPhotoSide);
        return false;
    }
    uint8_t* texels = out.Data();
    for (size_t i = 0; i < kTexels; ++i)
    {
        for (int layer = 0; layer < kGroundLayers; ++layer)
        {
            texels[i * 4 + layer] = photos[layer].grain[i];
        }
    }
    return true;
}

bool BuildGroundMap(const GroundMapSpec& spec, Deki::Buffer<uint8_t>& out)
{
    if (!spec.surface || spec.surfaceResolution < 2)
    {
        return false;
    }
    if (!out.Allocate(static_cast<size_t>(kGroundMapWidth) * kGroundMapHeight * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d map", kGroundMapWidth, kGroundMapHeight);
        return false;
    }
    const int n = spec.surfaceResolution;
    const float scale = static_cast<float>(n - 1) / static_cast<float>(kGroundMapSide - 1);
    const float* grassAverage = spec.average[static_cast<int>(GroundLayer::Grass)];
    const float* dirtAverage = spec.average[static_cast<int>(GroundLayer::Dirt)];
    const float* rockAverage = spec.average[static_cast<int>(GroundLayer::Rock)];
    const float* snowAverage = spec.average[static_cast<int>(GroundLayer::Snow)];
    uint8_t* map = out.Data();
    for (int y = 0; y < kGroundMapSide; ++y)
    {
        // The surface between its corners.
        const float sy = static_cast<float>(y) * scale;
        const int y0 = std::min(static_cast<int>(sy), n - 2);
        const float fy = sy - static_cast<float>(y0);
        const float wz = (static_cast<float>(y) / static_cast<float>(kGroundMapSide - 1) - 0.5f) * spec.size;
        for (int x = 0; x < kGroundMapSide; ++x)
        {
            const float sx = static_cast<float>(x) * scale;
            const int x0 = std::min(static_cast<int>(sx), n - 2);
            const float fx = sx - static_cast<float>(x0);
            const uint8_t* a = spec.surface + (static_cast<size_t>(y0) * n + x0) * 4;
            const uint8_t* b = a + 4;
            const uint8_t* c = a + static_cast<size_t>(n) * 4;
            const uint8_t* d = c + 4;
            float surface[4];
            for (int ch = 0; ch < 4; ++ch)
            {
                const float top = a[ch] + (b[ch] - a[ch]) * fx;
                const float bottom = c[ch] + (d[ch] - c[ch]) * fx;
                surface[ch] = (top + (bottom - top) * fy) / 255.0f;
            }
            const float nx = surface[0] * 2.0f - 1.0f;
            const float nz = surface[1] * 2.0f - 1.0f;
            const float ny = std::sqrt(std::max(1.0f - nx * nx - nz * nz, 0.0f));
            const float shade = surface[2] * kGroundShadeRange;
            const float snowLessSand = surface[3] * 2.0f - 1.0f;

            // What the ground is here: rock where it is steep, with a ragged
            // edge; patches of earth; snow up high and sand at the shore.
            const float wx = (static_cast<float>(x) / static_cast<float>(kGroundMapSide - 1) - 0.5f) * spec.size;
            const float broad = Noise(wx / 31.0f, wz / 31.0f);
            const float fine = Noise(wx / 7.0f, wz / 7.0f);
            const float rock = SmoothStep(0.22f, 0.38f, (1.0f - ny) + (fine - 0.5f) * 0.12f);
            const float snow = std::clamp(snowLessSand, 0.0f, 1.0f);
            const float sand = std::clamp(-snowLessSand, 0.0f, 1.0f);
            const float earth =
                SmoothStep(0.62f, 0.8f, broad * 0.65f + fine * 0.35f + spec.bareEarth * 0.3f) * (1.0f - rock);
            const float bare = std::clamp(earth + sand, 0.0f, 1.0f);
            // Each layer's share: earth over grass, rock over both, snow over all.
            const float grassShare = (1.0f - bare) * (1.0f - rock) * (1.0f - snow);
            const float dirtShare = bare * (1.0f - rock) * (1.0f - snow);
            const float rockShare = rock * (1.0f - snow);
            const float snowShare = snow;

            // Grass lighter and yellower in patches; earth paler as sand; snow
            // a little grey, so lit snow is not white paper.
            const float grassTint[3] = { 0.9f + 0.22f * broad, 0.95f + 0.13f * broad, 1.0f - 0.14f * broad };
            const float sandTint[3] = { 1.0f + 0.35f * sand, 1.0f + 0.22f * sand, 1.0f - 0.05f * sand };
            uint8_t* colour = map + (static_cast<size_t>(y) * kGroundMapWidth + x) * 4;
            for (int ch = 0; ch < 3; ++ch)
            {
                const float albedo = grassShare * grassAverage[ch] * grassTint[ch] +
                                     dirtShare * dirtAverage[ch] * sandTint[ch] + rockShare * rockAverage[ch] +
                                     snowShare * snowAverage[ch] * 0.82f;
                colour[ch] = Byte(albedo * shade / kGroundShadeRange);
            }
            colour[3] = Byte(dirtShare);
            uint8_t* lies = colour + kGroundMapSide * 4;
            lies[0] = Byte(surface[0]);
            lies[1] = Byte(surface[1]);
            lies[2] = Byte(rockShare);
            lies[3] = Byte(snowShare);
        }
    }
    return true;
}

}  // namespace DekiTerrain
