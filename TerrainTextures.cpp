#include "TerrainTextures.h"

#include <deki/LogSystem.h>
#include <deki/providers/Memory.h>

#include <algorithm>
#include <vector>
#include <cmath>
#include <cstring>

namespace DekiTerrain
{

uint8_t GroundVariant(int detail, bool photos, bool relief, float reliefDistance)
{
    if (!photos || detail <= 0)
    {
        return 0;
    }
    if (!relief || detail == 1)
    {
        return 1;
    }
    if (reliefDistance <= 0.0f)
    {
        return 2;
    }
    const int steps = static_cast<int>(std::lround(reliefDistance / kReliefStep));
    return static_cast<uint8_t>(2 + std::clamp(steps, 1, kMostReliefSteps));
}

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

bool AverageColour(const GroundImage& photo, float rgb[3])
{
    rgb[0] = rgb[1] = rgb[2] = 0.5f;
    if (!photo.Valid())
    {
        return false;
    }
    // A sample every few texels is plenty for an average, read between
    // texels so a small photo counts as a large one does.
    constexpr int kTaps = 64;
    double sum[3] = { 0.0, 0.0, 0.0 };
    for (int y = 0; y < kTaps; ++y)
    {
        for (int x = 0; x < kTaps; ++x)
        {
            const Rgba c =
                Sample(photo, (static_cast<float>(x) + 0.5f) / kTaps, (static_cast<float>(y) + 0.5f) / kTaps);
            sum[0] += c.r;
            sum[1] += c.g;
            sum[2] += c.b;
        }
    }
    for (int ch = 0; ch < 3; ++ch)
    {
        rgb[ch] = static_cast<float>(sum[ch] / (kTaps * kTaps) / 255.0);
    }
    return true;
}

bool BuildLayerTextures(const GroundImage* photos, int count, Deki::Buffer<uint8_t>& out)
{
    constexpr int kSide = kLayerTextureSide;
    constexpr size_t kTexels = static_cast<size_t>(kSide) * kSide;
    count = std::clamp(count, 1, kMaxTerrainLayers);
    Deki::Buffer<float> rgb;
    if (!rgb.Allocate(kTexels * 3, Deki::Memory::External) ||
        !out.Allocate(kTexels * 4 * static_cast<size_t>(count), Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for %d layer textures, %d x %d", count, kSide, kSide);
        return false;
    }
    for (int layer = 0; layer < count; ++layer)
    {
        uint8_t* image = out.Data() + kTexels * 4 * static_cast<size_t>(layer);
        const GroundImage* photo = photos && photos[layer].Valid() ? &photos[layer] : nullptr;
        if (!photo)
        {
            std::memset(image, 128, kTexels * 4);
            continue;
        }
        // A photo smaller than its place is read between its texels; a
        // larger one is averaged a few texels at a time, so it does not
        // sparkle.
        const int taps = std::clamp(std::max(photo->width, photo->height) / kSide, 1, 4);
        const float share = 1.0f / static_cast<float>(taps * taps);
        double sum[3] = { 0.0, 0.0, 0.0 };
        float lowest = 255.0f;
        float highest = 0.0f;
        for (int y = 0; y < kSide; ++y)
        {
            for (int x = 0; x < kSide; ++x)
            {
                float c[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                for (int ty = 0; ty < taps; ++ty)
                {
                    for (int tx = 0; tx < taps; ++tx)
                    {
                        const float u = (static_cast<float>(x * taps + tx) + 0.5f) / static_cast<float>(kSide * taps);
                        const float v = (static_cast<float>(y * taps + ty) + 0.5f) / static_cast<float>(kSide * taps);
                        const Rgba t = Sample(*photo, u, v);
                        c[0] += t.r;
                        c[1] += t.g;
                        c[2] += t.b;
                        c[3] += t.a;
                    }
                }
                const size_t i = static_cast<size_t>(y) * kSide + x;
                float* to = &rgb[i * 3];
                for (int ch = 0; ch < 3; ++ch)
                {
                    to[ch] = c[ch] * share;
                    sum[ch] += to[ch];
                }
                // Its alpha is kept in the image meanwhile.
                const float alpha = c[3] * share;
                image[i * 4 + 3] = static_cast<uint8_t>(std::clamp(alpha + 0.5f, 0.0f, 255.0f));
                lowest = std::min(lowest, alpha);
                highest = std::max(highest, alpha);
            }
        }
        // An alpha that changes across the photo is its height. One that
        // does not says nothing, and the photo's brightness stands in.
        const bool ownHeight = highest - lowest > 1.0f;
        // Against its own average, halved; a channel the photo has none of
        // is its average all over.
        float scale[3];
        for (int ch = 0; ch < 3; ++ch)
        {
            const double average = sum[ch] / static_cast<double>(kTexels);
            scale[ch] = average > 0.5 ? static_cast<float>(128.0 / average) : 0.0f;
        }
        for (size_t i = 0; i < kTexels; ++i)
        {
            for (int ch = 0; ch < 3; ++ch)
            {
                const float v = scale[ch] > 0.0f ? rgb[i * 3 + ch] * scale[ch] : 128.0f;
                image[i * 4 + ch] = static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f));
            }
            if (!ownHeight)
            {
                const float brightness = 0.299f * image[i * 4] + 0.587f * image[i * 4 + 1] + 0.114f * image[i * 4 + 2];
                image[i * 4 + 3] = static_cast<uint8_t>(std::clamp(brightness + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    return true;
}

namespace
{

/// The surface between its corners at (u, v), 0 to 1 across the ground:
/// normal x and z (-1 to 1) and shade (0 to kGroundShadeRange).
void SurfaceAt(const uint8_t* surface, int n, float u, float v, float& nx, float& nz, float& shade)
{
    const float sx = u * static_cast<float>(n - 1);
    const float sy = v * static_cast<float>(n - 1);
    const int x0 = std::clamp(static_cast<int>(sx), 0, n - 2);
    const int y0 = std::clamp(static_cast<int>(sy), 0, n - 2);
    const float fx = sx - static_cast<float>(x0);
    const float fy = sy - static_cast<float>(y0);
    const uint8_t* a = surface + (static_cast<size_t>(y0) * n + x0) * 4;
    const uint8_t* b = a + 4;
    const uint8_t* c = a + static_cast<size_t>(n) * 4;
    const uint8_t* d = c + 4;
    float s[3];
    for (int ch = 0; ch < 3; ++ch)
    {
        const float top = a[ch] + (b[ch] - a[ch]) * fx;
        const float bottom = c[ch] + (d[ch] - c[ch]) * fx;
        s[ch] = (top + (bottom - top) * fy) / 255.0f;
    }
    nx = s[0] * 2.0f - 1.0f;
    nz = s[1] * 2.0f - 1.0f;
    shade = s[2] * kGroundShadeRange;
}

/// Every layer's share at (u, v), between the weights' texels, adding up to
/// 1 (the first layer's alone where none has any).
void SharesAt(const GroundSpec& spec, float u, float v, float* share)
{
    const int side = spec.weightSide;
    const int layers = spec.layerCount;
    const float sx = u * static_cast<float>(side - 1);
    const float sy = v * static_cast<float>(side - 1);
    const int x0 = std::clamp(static_cast<int>(sx), 0, side - 2);
    const int y0 = std::clamp(static_cast<int>(sy), 0, side - 2);
    const float fx = sx - static_cast<float>(x0);
    const float fy = sy - static_cast<float>(y0);
    const uint8_t* a = spec.weights + (static_cast<size_t>(y0) * side + x0) * layers;
    const uint8_t* b = a + layers;
    const uint8_t* c = a + static_cast<size_t>(side) * layers;
    const uint8_t* d = c + layers;
    float sum = 0.0f;
    for (int layer = 0; layer < layers; ++layer)
    {
        const float top = a[layer] + (b[layer] - a[layer]) * fx;
        const float bottom = c[layer] + (d[layer] - c[layer]) * fx;
        share[layer] = top + (bottom - top) * fy;
        sum += share[layer];
    }
    if (sum <= 0.0f)
    {
        share[0] = 1.0f;
        return;
    }
    for (int layer = 0; layer < layers; ++layer)
    {
        share[layer] /= sum;
    }
}

}  // namespace

// The ground's patches (PaintTerrainMesh): how far across the widest are, in
// metres, how much lighter and darker they go, and how much drier and
// lusher.
constexpr float kPatchMetres = 85.0f;
constexpr float kPatchLight = 0.27f;
constexpr float kPatchDry = 0.12f;
// Steep ground's crags: how thick a bed of the rock is and how far the rock
// stands out, in metres, and how much its slope turns the map's normal.
constexpr float kBedMetres = 26.0f;
constexpr float kCragMetres = 2.2f;
constexpr float kCragTurn = 0.75f;
// The layer pick's noise: how far across its blobs are, in metres.
constexpr float kPickMetres = 3.0f;
// Worn slopes (GroundSpec::gullies): how many texels a side they are worn
// at, half the shape map's, so a gully is a few of its texels wide and
// reads from far off as one bold stroke, not fine combing; how rough the
// heights are made first, in metres, so the water finds ways of its own
// down them; how many droplets wear them, a texel each at gullies 1, and
// how far each runs; how much darker a gully is and how much lighter a
// crest; and how far round a texel they are looked for, in texels.
constexpr int kWornSide = kShapeMapSide / 2;
constexpr float kRoughMetres = 2.5f;
constexpr float kWornDroplets = 0.6f;
constexpr int kWornSteps = 48;
constexpr float kGullyDark = 0.22f;
constexpr float kCrestLight = 0.1f;
constexpr int kNearTexels = 2;
constexpr int kFarTexels = 5;

namespace
{

/// For GroundSpec::gullies: the heights between the corners, kWornSide a
/// side, roughened and worn again by water at that spacing. In
/// `turn` how far each texel's normal turns from the unworn ground's (x and
/// z, a pair a texel), in `shade` how much lighter or darker its crests and
/// gullies are (1 for neither). False, with nothing made, without heights,
/// gullies or room.
bool WornSlopes(const GroundSpec& spec, Deki::Buffer<float>& turn, Deki::Buffer<float>& shade)
{
    const int n = spec.surfaceResolution;
    constexpr int m = kWornSide;
    constexpr size_t kTexels = static_cast<size_t>(m) * m;
    Deki::Buffer<float> base;
    Deki::Buffer<float> worn;
    if (!spec.heights || spec.size <= 0.0f || spec.gullies <= 0.0f || n < 4 ||
        !base.Allocate(kTexels, Deki::Memory::External) || !worn.Allocate(kTexels, Deki::Memory::External) ||
        !turn.Allocate(kTexels * 2, Deki::Memory::External) || !shade.Allocate(kTexels, Deki::Memory::External))
    {
        return false;
    }
    // Between the corners on a smooth curve (Catmull-Rom), so the unworn
    // ground has no creases along the mesh's cells.
    const auto corner = [&](int x, int z)
    { return spec.heights[static_cast<size_t>(std::clamp(z, 0, n - 1)) * n + std::clamp(x, 0, n - 1)]; };
    const auto curve = [](float a, float b, float c, float d, float t)
    { return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a))); };
    const float toCorner = static_cast<float>(n - 1) / static_cast<float>(m - 1);
    const float metresATexel = spec.size / static_cast<float>(m - 1);
    for (int y = 0; y < m; ++y)
    {
        const float sz = static_cast<float>(y) * toCorner;
        const int iz = static_cast<int>(sz);
        const float fz = sz - static_cast<float>(iz);
        for (int x = 0; x < m; ++x)
        {
            const float sx = static_cast<float>(x) * toCorner;
            const int ix = static_cast<int>(sx);
            const float fx = sx - static_cast<float>(ix);
            float rows[4];
            for (int j = 0; j < 4; ++j)
            {
                const int z = iz - 1 + j;
                rows[j] = curve(corner(ix - 1, z), corner(ix, z), corner(ix + 1, z), corner(ix + 2, z), fx);
            }
            const size_t i = static_cast<size_t>(y) * m + x;
            base[i] = curve(rows[0], rows[1], rows[2], rows[3], fz);
            const float mx = static_cast<float>(x) * metresATexel;
            const float mz = static_cast<float>(y) * metresATexel;
            const float rough = (Noise(mx / 28.0f + 7.7f, mz / 28.0f + 3.1f) - 0.5f) +
                                (Noise(mx / 10.0f + 1.3f, mz / 10.0f + 9.9f) - 0.5f) * 0.4f;
            worn[i] = base[i] + rough * kRoughMetres;
        }
    }
    const int droplets = static_cast<int>(std::min(spec.gullies, 2.0f) * kWornDroplets * static_cast<float>(kTexels));
    if (!ErodeHeights(worn.Data(), m, spec.size, droplets, kWornSteps, 7))
    {
        return false;
    }

    const auto at = [&](const Deki::Buffer<float>& h, int x, int y)
    { return h[static_cast<size_t>(std::clamp(y, 0, m - 1)) * m + std::clamp(x, 0, m - 1)]; };
    // A texel's normal's x and z from heights round it.
    const auto facing = [&](const Deki::Buffer<float>& h, int x, int y, float& nx, float& nz)
    {
        const float gx = (at(h, x + 1, y) - at(h, x - 1, y)) / (2.0f * metresATexel);
        const float gz = (at(h, x, y + 1) - at(h, x, y - 1)) / (2.0f * metresATexel);
        const float length = std::sqrt(gx * gx + gz * gz + 1.0f);
        nx = -gx / length;
        nz = -gz / length;
    };
    // What the water changed, its hollows against the ground round them.
    const auto change = [&](int x, int y) { return at(worn, x, y) - at(base, x, y); };
    const auto around = [&](int x, int y, int r)
    { return (change(x + r, y) + change(x - r, y) + change(x, y + r) + change(x, y - r)) * 0.25f; };
    const float strength = std::min(spec.gullies, 2.0f);
    for (int y = 0; y < m; ++y)
    {
        for (int x = 0; x < m; ++x)
        {
            const size_t i = static_cast<size_t>(y) * m + x;
            float wx = 0.0f, wz = 0.0f, bx = 0.0f, bz = 0.0f;
            facing(worn, x, y, wx, wz);
            facing(base, x, y, bx, bz);
            turn[i * 2] = (wx - bx) * std::min(strength, 1.0f);
            turn[i * 2 + 1] = (wz - bz) * std::min(strength, 1.0f);
            // Above 0 in a hollow, below on a crest; in metres.
            const float here = change(x, y);
            const float hollow = (around(x, y, kNearTexels) - here) * 0.9f + (around(x, y, kFarTexels) - here) * 0.3f;
            const float dark = std::clamp(hollow / 1.2f, 0.0f, 1.0f);
            const float light = std::clamp(-hollow, 0.0f, 1.0f);
            shade[i] = 1.0f - kGullyDark * strength * dark * dark * (3.0f - 2.0f * dark) +
                       kCrestLight * strength * light * light * (3.0f - 2.0f * light);
        }
    }
    return true;
}

}  // namespace

bool BuildHorizonMap(const TerrainHeights& heights, Deki::Buffer<uint8_t>& out)
{
    const int32_t n = heights.resolution;
    if (n < 2 || heights.size <= 0.0f || heights.heights.Count() != static_cast<size_t>(n) * n)
    {
        DEKI_LOG_ERROR("deki-terrain: no heights for the horizon map");
        return false;
    }
    if (!out.Allocate(static_cast<size_t>(kHorizonMapSide) * kHorizonMapSide * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d horizon map", kHorizonMapSide,
                       kHorizonMapSide);
        return false;
    }
    const float last = static_cast<float>(n - 1);
    const float cell = heights.size / last;  // between corners
    const float toGrid = last / static_cast<float>(kHorizonMapSide - 1);
    const float* h = heights.heights.Data();
    // The height between the corners, at a place on the grid.
    const auto heightAt = [&](float gx, float gz)
    {
        const int32_t ix = std::min(static_cast<int32_t>(gx), n - 2);
        const int32_t iz = std::min(static_cast<int32_t>(gz), n - 2);
        const float fx = gx - static_cast<float>(ix);
        const float fz = gz - static_cast<float>(iz);
        const float* row = h + static_cast<size_t>(iz) * n + ix;
        const float top = row[0] + (row[1] - row[0]) * fx;
        const float bottom = row[n] + (row[n + 1] - row[n]) * fx;
        return top + (bottom - top) * fz;
    };
    // Half a corner apart near the place, then further apart the further
    // out: what is far off has to be large to stand above the horizon.
    constexpr float kFirstStep = 0.5f;
    constexpr float kGrowth = 0.05f;
    static const float kWays[4][2] = { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f } };
    uint8_t* map = out.Data();
    for (int y = 0; y < kHorizonMapSide; ++y)
    {
        const float gz = static_cast<float>(y) * toGrid;
        for (int x = 0; x < kHorizonMapSide; ++x)
        {
            const float gx = static_cast<float>(x) * toGrid;
            const float here = heightAt(gx, gz);
            uint8_t* texel = map + (static_cast<size_t>(y) * kHorizonMapSide + x) * 4;
            for (int way = 0; way < 4; ++way)
            {
                float steepest = 0.0f;
                for (float d = kFirstStep;; d += std::max(kFirstStep, d * kGrowth))
                {
                    const float sx = gx + kWays[way][0] * d;
                    const float sz = gz + kWays[way][1] * d;
                    if (sx < 0.0f || sz < 0.0f || sx > last || sz > last)
                    {
                        break;
                    }
                    steepest = std::max(steepest, (heightAt(sx, sz) - here) / (d * cell));
                }
                const float sine = steepest / std::sqrt(1.0f + steepest * steepest);
                texel[way] = static_cast<uint8_t>(std::lround(std::sqrt(sine) * 255.0f));
            }
        }
    }
    return true;
}

bool BuildShapeMap(const GroundSpec& spec, Deki::Buffer<uint8_t>& out)
{
    if (!spec.surface || spec.surfaceResolution < 2)
    {
        return false;
    }
    if (!out.Allocate(static_cast<size_t>(kShapeMapSide) * kShapeMapSide * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d shape map", kShapeMapSide, kShapeMapSide);
        return false;
    }
    const float last = static_cast<float>(kShapeMapSide - 1);
    uint8_t* map = out.Data();
    // The slopes worn by water, when they are.
    Deki::Buffer<float> wornTurn;
    Deki::Buffer<float> wornShade;
    const bool worn = WornSlopes(spec, wornTurn, wornShade);
    // Steep ground's relief, a texel of the map each: ledges that follow
    // the ground's height, as rock lies in beds, bent and broken by noise,
    // and lumps between them. 0 on ground a walker would call level. How
    // high the rock stands there, in metres, above the mesh's smooth face.
    Deki::Buffer<float> relief;
    const bool craggy = spec.heights && spec.size > 0.0f && spec.crags > 0.0f &&
                        relief.Allocate(static_cast<size_t>(kShapeMapSide) * kShapeMapSide, Deki::Memory::External);
    const float metresATexel = spec.size / last;
    for (int y = 0; craggy && y < kShapeMapSide; ++y)
    {
        const float v = static_cast<float>(y) / last;
        for (int x = 0; x < kShapeMapSide; ++x)
        {
            const float u = static_cast<float>(x) / last;
            float nx = 0.0f, nz = 0.0f, shade = 1.0f;
            SurfaceAt(spec.surface, spec.surfaceResolution, u, v, nx, nz, shade);
            const float up = std::sqrt(std::max(1.0f - nx * nx - nz * nz, 0.0f));
            // From about 30 degrees of slope, in full from 50.
            const float steep = std::clamp((0.87f - up) / 0.23f, 0.0f, 1.0f);
            float stands = 0.0f;
            if (steep > 0.0f)
            {
                const float n = static_cast<float>(spec.surfaceResolution - 1);
                const float sx = u * n, sy = v * n;
                const int x0 = std::clamp(static_cast<int>(sx), 0, spec.surfaceResolution - 2);
                const int y0 = std::clamp(static_cast<int>(sy), 0, spec.surfaceResolution - 2);
                const float fx = sx - static_cast<float>(x0), fy = sy - static_cast<float>(y0);
                const float* h = spec.heights + static_cast<size_t>(y0) * spec.surfaceResolution + x0;
                const float top = h[0] + (h[1] - h[0]) * fx;
                const float bottom =
                    h[spec.surfaceResolution] + (h[spec.surfaceResolution + 1] - h[spec.surfaceResolution]) * fx;
                const float height = top + (bottom - top) * fy;
                const float mx = u * spec.size, mz = v * spec.size;
                // The beds: bent over tens of metres and broken up over a
                // few, so no two ledges run alike, and no thicker one place
                // than another by chance.
                const float bed = height / kBedMetres + Noise(mx / 70.0f, mz / 70.0f) * 5.0f +
                                  Noise(mx / 17.0f + 5.3f, mz / 17.0f + 9.1f) * 1.4f;
                const float across = bed - std::floor(bed);
                // A ledge: its face rises in the bed's first fifth, and it
                // slopes back over the rest.
                const float ledge = across < 0.2f ? across * 5.0f : 1.0f - (across - 0.2f) * 0.6f;
                // Lumps and gullies down the face, of two sizes.
                const float lump = Noise(mx / 11.0f + 13.1f, mz / 11.0f + 71.3f) * 0.65f +
                                   Noise(mx / 4.5f + 3.7f, mz / 4.5f + 41.9f) * 0.35f;
                stands = steep * kCragMetres * spec.crags * (ledge * 0.35f + lump * 0.65f);
            }
            relief[static_cast<size_t>(y) * kShapeMapSide + x] = stands;
        }
    }
    // The layer pick (alpha): smooth noise over the ground, every value from
    // 0 to 1 as common as any other, so a layer with 30% of the ground at a
    // place takes 30% of it, in blobs, with a wavy edge.
    constexpr size_t kTexels = static_cast<size_t>(kShapeMapSide) * kShapeMapSide;
    Deki::Buffer<float> noise;
    Deki::Buffer<uint32_t> order;
    if (!noise.Allocate(kTexels, Deki::Memory::External) || !order.Allocate(kTexels, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d shape map", kShapeMapSide, kShapeMapSide);
        return false;
    }
    const float pickStep = (spec.size > 0.0f ? spec.size / last : 1.0f) / kPickMetres;
    for (size_t i = 0; i < kTexels; ++i)
    {
        const float x = static_cast<float>(i % kShapeMapSide) * pickStep;
        const float y = static_cast<float>(i / kShapeMapSide) * pickStep;
        noise[i] = Noise(x + 31.7f, y + 57.3f);
        order[i] = static_cast<uint32_t>(i);
    }
    std::sort(order.Data(), order.Data() + kTexels, [&](uint32_t a, uint32_t b) { return noise[a] < noise[b]; });
    for (size_t rank = 0; rank < kTexels; ++rank)
    {
        map[static_cast<size_t>(order[rank]) * 4 + 3] = Byte((static_cast<float>(rank) + 0.5f) / kTexels);
    }

    const auto stands = [&](int x, int y)
    {
        return relief[static_cast<size_t>(std::clamp(y, 0, kShapeMapSide - 1)) * kShapeMapSide +
                      std::clamp(x, 0, kShapeMapSide - 1)];
    };
    for (int y = 0; y < kShapeMapSide; ++y)
    {
        const float v = static_cast<float>(y) / last;
        for (int x = 0; x < kShapeMapSide; ++x)
        {
            const float u = static_cast<float>(x) / last;
            float nx = 0.0f, nz = 0.0f, shade = 1.0f;
            SurfaceAt(spec.surface, spec.surfaceResolution, u, v, nx, nz, shade);
            float hollow = 1.0f;
            if (worn)
            {
                // Between the worn texels.
                const float sx = u * static_cast<float>(kWornSide - 1);
                const float sy = v * static_cast<float>(kWornSide - 1);
                const int x0 = std::min(static_cast<int>(sx), kWornSide - 2);
                const int y0 = std::min(static_cast<int>(sy), kWornSide - 2);
                const float fx = sx - static_cast<float>(x0);
                const float fy = sy - static_cast<float>(y0);
                const auto between = [&](const Deki::Buffer<float>& values, int stride, int part)
                {
                    const auto at = [&](int tx, int ty)
                    { return values[(static_cast<size_t>(ty) * kWornSide + tx) * stride + part]; };
                    const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx;
                    const float bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx;
                    return top + (bottom - top) * fy;
                };
                nx = std::clamp(nx + between(wornTurn, 2, 0), -0.98f, 0.98f);
                nz = std::clamp(nz + between(wornTurn, 2, 1), -0.98f, 0.98f);
                hollow = between(wornShade, 1, 0);
            }
            if (craggy)
            {
                // The relief's slope turns the normal the light is worked
                // out from, and its hollows are darker, its lips lighter.
                const float here = stands(x, y);
                const float gx = (stands(x + 1, y) - stands(x - 1, y)) / (2.0f * metresATexel);
                const float gz = (stands(x, y + 1) - stands(x, y - 1)) / (2.0f * metresATexel);
                nx = std::clamp(nx - gx * kCragTurn, -0.98f, 0.98f);
                nz = std::clamp(nz - gz * kCragTurn, -0.98f, 0.98f);
                const float round = (stands(x + 2, y) + stands(x - 2, y) + stands(x, y + 2) + stands(x, y - 2)) * 0.25f;
                hollow *= 1.0f + (here - round) / kCragMetres * 0.9f;
            }
            uint8_t* texel = map + (static_cast<size_t>(y) * kShapeMapSide + x) * 4;
            texel[0] = Byte(nx * 0.5f + 0.5f);
            texel[1] = Byte(nz * 0.5f + 0.5f);
            texel[2] = Byte(std::clamp(hollow, 0.6f, 1.25f) / kGroundShadeRange);
        }
    }
    return true;
}

bool PaintTerrainMesh(const GroundSpec& spec, TerrainMesh& mesh, Deki::Buffer<TerrainCorner>* corners)
{
    const int n = mesh.resolution;
    if (!spec.weights || spec.weightSide < 2 || spec.layerCount < 1 || spec.layerCount > kMaxTerrainLayers || n < 2 ||
        mesh.vertices.Count() < static_cast<size_t>(n) * n || mesh.surface.Count() < static_cast<size_t>(n) * n * 4)
    {
        return false;
    }
    if (corners && !corners->Allocate(static_cast<size_t>(n) * n, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d corners' paint", n, n);
        return false;
    }
    const float last = static_cast<float>(n - 1);
    float share[kMaxTerrainLayers] = {};
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const size_t i = static_cast<size_t>(z) * n + x;
            const float u = static_cast<float>(x) / last;
            const float v = static_cast<float>(z) / last;
            SharesAt(spec, u, v, share);
            TerrainCorner corner;
            // A byte a layer, adding up to 255: what rounding leaves over or
            // short goes to the strongest.
            int strongest = 0;
            int given = 0;
            for (int layer = 0; layer < spec.layerCount; ++layer)
            {
                corner.layers[layer] = Byte(share[layer]);
                given += corner.layers[layer];
                strongest = share[layer] > share[strongest] ? layer : strongest;
            }
            corner.layers[strongest] =
                static_cast<uint8_t>(std::clamp(static_cast<int>(corner.layers[strongest]) + 255 - given, 0, 255));

            // No field is one colour from end to end: lighter and darker in
            // patches tens of metres across, and here drier and yellower,
            // there lusher and bluer, in wider ones. It takes the ground's
            // size, to lay the patches out in metres.
            float tint[3] = { 1.0f, 1.0f, 1.0f };
            if (spec.size > 0.0f && spec.patches > 0.0f)
            {
                const float mx = u * spec.size;
                const float mz = v * spec.size;
                const float patch =
                    Noise(mx / kPatchMetres, mz / kPatchMetres) * 0.65f +
                    Noise(mx / (kPatchMetres * 0.27f) + 31.7f, mz / (kPatchMetres * 0.27f) + 11.3f) * 0.35f;
                const float light = 1.0f + kPatchLight * spec.patches * (patch * 2.0f - 1.0f);
                const float dry =
                    kPatchDry * spec.patches *
                    (Noise(mx / (kPatchMetres * 1.6f) + 57.1f, mz / (kPatchMetres * 1.6f) + 83.9f) * 2.0f - 1.0f);
                tint[0] = light * (1.0f + dry);
                tint[1] = light * (1.0f + dry * 0.3f);
                tint[2] = light * (1.0f - dry * 1.4f);
            }
            const float shade = static_cast<float>(mesh.surface[i * 4 + 2]) / 255.0f * kGroundShadeRange;
            uint32_t channel[3];
            for (int ch = 0; ch < 3; ++ch)
            {
                float albedo = 0.0f;
                for (int layer = 0; layer < spec.layerCount; ++layer)
                {
                    albedo += share[layer] * (spec.colours ? spec.colours[layer][ch] : 0.5f);
                }
                channel[ch] = Byte(albedo * tint[ch] * shade);
            }
            corner.colour = 0xFF000000u | (channel[2] << 16) | (channel[1] << 8) | channel[0];

            Deki3D::VertexPNTCD& vertex = mesh.vertices[i];
            vertex.color = corner.colour;
            std::memcpy(vertex.data, corner.layers, sizeof(vertex.data));
            if (corners)
            {
                (*corners)[i] = corner;
            }
        }
    }
    return true;
}

bool PaintByRules(const PaintRules& rules, const TerrainHeights& heights, float height, const TerrainMesh& mesh,
                  int32_t layerCount, int32_t side, Deki::Buffer<uint8_t>& out)
{
    if (side < 2 || layerCount < 1 || layerCount > kMaxTerrainLayers || heights.resolution < 2 || mesh.resolution < 2 ||
        mesh.surface.Count() == 0)
    {
        return false;
    }
    if (!out.Allocate(static_cast<size_t>(side) * side * layerCount, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's weights, %d x %d", side, side);
        return false;
    }
    std::memset(out.Data(), 0, out.Count());
    const float last = static_cast<float>(side - 1);
    const float size = heights.size;
    const float level = std::max(height, 1e-3f);
    const float offset = static_cast<float>(rules.seed % 1000) * 7.31f;
    for (int y = 0; y < side; ++y)
    {
        const float v = static_cast<float>(y) / last;
        for (int x = 0; x < side; ++x)
        {
            const float u = static_cast<float>(x) / last;
            float nx = 0.0f, nz = 0.0f, shade = 1.0f;
            SurfaceAt(mesh.surface.Data(), mesh.resolution, u, v, nx, nz, shade);
            const float ny = std::sqrt(std::max(1.0f - nx * nx - nz * nz, 0.0f));
            const float wx = (u - 0.5f) * size;
            const float wz = (v - 0.5f) * size;
            const float here = heights.Sample(wx, wz) / level;
            const float slope = 1.0f - ny;
            const float broad = Noise(wx / 31.0f + offset, wz / 31.0f);
            const float fine = Noise(wx / 7.0f + offset, wz / 7.0f);

            const float rock = SmoothStep(0.22f, 0.38f, slope + (fine - 0.5f) * 0.12f);
            const float snow = rules.snowLine > 0.0f
                                   ? SmoothStep(rules.snowLine, rules.snowLine + 0.06f, here + (broad - 0.5f) * 0.1f) *
                                         (1.0f - SmoothStep(0.42f, 0.62f, slope))
                                   : 0.0f;
            const float sand =
                rules.shoreLine > 0.0f
                    ? 1.0f - SmoothStep(rules.shoreLine, rules.shoreLine + std::max(rules.shoreWidth, 0.001f),
                                        here + (fine - 0.5f) * 0.01f)
                    : 0.0f;
            const float earth = SmoothStep(0.62f, 0.8f, broad * 0.65f + fine * 0.35f + rules.bareEarth * 0.3f);
            // Each one's share: earth and sand over the ground, rock over
            // them, snow over all.
            const float open = (1.0f - rock) * (1.0f - snow);
            float share[kMaxTerrainLayers] = {};
            // A rule with no layer, or one past the count, lays its share
            // where `instead` says, and that failing, on the first layer.
            const auto lay = [&](int8_t layer, float amount, int8_t instead)
            {
                const auto valid = [&](int8_t l) { return l >= 0 && l < layerCount; };
                const int8_t to = valid(layer) ? layer : (valid(instead) ? instead : 0);
                share[to] += amount;
            };
            lay(rules.ground, (1.0f - earth) * (1.0f - sand) * open, 0);
            lay(rules.earth, earth * (1.0f - sand) * open, rules.ground);
            lay(rules.sand, sand * open, rules.earth >= 0 ? rules.earth : rules.ground);
            lay(rules.rock, rock * (1.0f - snow), rules.ground);
            lay(rules.snow, snow, rules.ground);
            uint8_t* texel = out.Data() + (static_cast<size_t>(y) * side + x) * layerCount;
            for (int layer = 0; layer < layerCount; ++layer)
            {
                texel[layer] = Byte(share[layer]);
            }
        }
    }
    return true;
}

}  // namespace DekiTerrain
