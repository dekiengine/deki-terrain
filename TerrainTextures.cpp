#include "TerrainTextures.h"

#include <deki/LogSystem.h>
#include <deki/providers/Memory.h>

#include <algorithm>
#include <vector>
#include <cmath>
#include <cstring>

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
    // Each texel against the brightness round it, halved: 128 is that, and
    // twice it is as light as a texel can be. Round it and not the whole
    // photo's, so its lighter and darker patches are left out: laid side by
    // side over a field, those are what shows the photo repeat, and its
    // fine detail is what a grain is for. The average round a texel is over
    // a box an eighth of the photo to each side, taken twice so it has no
    // corners, and round the photo's edges as it repeats. A black photo has
    // no grain.
    const float average = static_cast<float>(brightness / kTexels);
    if (average <= 0.5f)
    {
        std::memset(grain, 128, kTexels);
        return true;
    }
    Deki::Buffer<float> round;
    Deki::Buffer<float> line;
    if (!round.Allocate(kTexels, Deki::Memory::External) || !line.Allocate(kSide, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for a ground photo's grain, %d x %d", kSide, kSide);
        return false;
    }
    std::memcpy(round.Data(), bright.Data(), kTexels * sizeof(float));
    constexpr int kReach = kSide / 8;
    const float part = 1.0f / static_cast<float>(kReach * 2 + 1);
    for (int pass = 0; pass < 4; ++pass)
    {
        // Along the rows, then down the columns; twice.
        const bool down = (pass & 1) != 0;
        for (int a = 0; a < kSide; ++a)
        {
            const auto at = [&](int b) -> float&
            {
                const int wrapped = b & (kSide - 1);
                return round[down ? static_cast<size_t>(wrapped) * kSide + a
                                  : static_cast<size_t>(a) * kSide + wrapped];
            };
            float sum = 0.0f;
            for (int b = -kReach; b <= kReach; ++b)
            {
                sum += at(b);
            }
            for (int b = 0; b < kSide; ++b)
            {
                line[b] = sum * part;
                sum += at(b + kReach + 1) - at(b - kReach);
            }
            for (int b = 0; b < kSide; ++b)
            {
                at(b) = line[b];
            }
        }
    }
    for (size_t i = 0; i < kTexels; ++i)
    {
        // Against the photo's own average where it is nearly black round a texel.
        // (The sums drift by a hair: a flat photo is to come out at half way exactly.)
        grain[i] = Byte(bright[i] * 0.5f / std::max(round[i], average * 0.25f) + 0.0005f);
    }
    return true;
}

bool BuildGroundGrain(const GroundPhoto* photos, int count, Deki::Buffer<uint8_t>& out)
{
    constexpr size_t kTexels = static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide;
    if (!out.Allocate(kTexels * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's grain, %d x %d", kGroundPhotoSide, kGroundPhotoSide);
        return false;
    }
    std::memset(out.Data(), 128, out.Count());
    for (int layer = 0; layer < std::min(count, kBaseLayers); ++layer)
    {
        if (!photos || photos[layer].grain.Count() != kTexels)
        {
            continue;
        }
        for (size_t i = 0; i < kTexels; ++i)
        {
            out[i * 4 + layer] = photos[layer].grain[i];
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
void SharesAt(const GroundMapSpec& spec, float u, float v, float* share)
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

bool MapReady(const GroundMapSpec& spec)
{
    return spec.surface && spec.surfaceResolution >= 2 && spec.weights && spec.weightSide >= 2 &&
           spec.layerCount >= 1 && spec.layerCount <= kMaxTerrainLayers && spec.average;
}

}  // namespace

HeightBlend::HeightBlend(const GroundMapSpec& spec)
{
    const float blend = std::clamp(spec.heightBlend, 0.0f, 1.0f);
    if (blend <= 0.0f || !spec.photos || spec.size <= 0.0f || spec.photoSpan <= 0.0f || spec.layerCount < 2)
    {
        return;
    }
    // The grain averaged down to about a ground map texel, so the edge it
    // draws is as fine as the map can hold and no finer: finer would be
    // noise. Each layer's stretched to the whole range, so every photo has
    // its say, however flat.
    const float mapTexel = spec.size / static_cast<float>(kGroundMapSide - 1);
    const float grainTexel = spec.photoSpan / static_cast<float>(kGroundPhotoSide);
    int factor = 1;
    while (factor < 64 && grainTexel * static_cast<float>(factor * 2) <= mapTexel * 1.5f)
    {
        factor *= 2;
    }
    const int side = kGroundPhotoSide / factor;
    if (!m_Heights.Allocate(static_cast<size_t>(side) * side * spec.layerCount, Deki::Memory::External))
    {
        return;
    }
    for (int layer = 0; layer < spec.layerCount; ++layer)
    {
        uint8_t* out = m_Heights.Data() + static_cast<size_t>(layer) * side * side;
        const GroundPhoto& photo = spec.photos[layer];
        if (photo.grain.Empty())
        {
            std::fill(out, out + static_cast<size_t>(side) * side, uint8_t{ 128 });
            continue;
        }
        float lowest = 255.0f, highest = 0.0f;
        std::vector<float> mean(static_cast<size_t>(side) * side);
        for (int y = 0; y < side; ++y)
        {
            for (int x = 0; x < side; ++x)
            {
                float sum = 0.0f;
                for (int by = 0; by < factor; ++by)
                {
                    const uint8_t* row = photo.grain.Data() + static_cast<size_t>(y * factor + by) * kGroundPhotoSide;
                    for (int bx = 0; bx < factor; ++bx)
                    {
                        sum += row[x * factor + bx];
                    }
                }
                const float m = sum / static_cast<float>(factor * factor);
                mean[static_cast<size_t>(y) * side + x] = m;
                lowest = std::min(lowest, m);
                highest = std::max(highest, m);
            }
        }
        const float range = highest - lowest;
        for (size_t i = 0; i < mean.size(); ++i)
        {
            out[i] = range > 0.5f ? Byte((mean[i] - lowest) / range) : uint8_t{ 128 };
        }
    }
    m_Layers = spec.layerCount;
    m_Side = side;
    m_Repeats = spec.size / spec.photoSpan;
    m_Depth = blend;
}

float HeightBlend::HeightAt(int layer, float u, float v) const
{
    // Between the texels, repeating as the photo does on the ground.
    const float x = u * m_Repeats * static_cast<float>(m_Side) - 0.5f;
    const float y = v * m_Repeats * static_cast<float>(m_Side) - 0.5f;
    const float fx = std::floor(x), fy = std::floor(y);
    const float tx = x - fx, ty = y - fy;
    const uint8_t* image = m_Heights.Data() + static_cast<size_t>(layer) * m_Side * m_Side;
    const auto at = [&](int ix, int iy)
    {
        ix = ((ix % m_Side) + m_Side) % m_Side;
        iy = ((iy % m_Side) + m_Side) % m_Side;
        return static_cast<float>(image[static_cast<size_t>(iy) * m_Side + ix]) / 255.0f;
    };
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    const float top = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
    const float bottom = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
    return top + (bottom - top) * ty;
}

void HeightBlend::Apply(float u, float v, float* share) const
{
    if (!Blends())
    {
        return;
    }
    // Each layer that lies here stands as high as its share, plus its
    // photo's own height; the ones within a band of the highest keep a
    // share, by how far into it they reach. The band narrows as the blend
    // grows, and a layer alone stays alone.
    constexpr float kLies = 0.02f;
    const float lift = 0.7f * m_Depth;
    const float band = 0.5f - 0.44f * m_Depth;
    float stands[kMaxTerrainLayers];
    float highest = -1.0f;
    int lying = 0;
    for (int layer = 0; layer < m_Layers; ++layer)
    {
        if (share[layer] > kLies)
        {
            stands[layer] = share[layer] + lift * (HeightAt(layer, u, v) - 0.5f);
            highest = std::max(highest, stands[layer]);
            ++lying;
        }
    }
    if (lying < 2)
    {
        return;
    }
    float sum = 0.0f;
    for (int layer = 0; layer < m_Layers; ++layer)
    {
        share[layer] = share[layer] > kLies ? std::max(stands[layer] - (highest - band), 0.0f) : 0.0f;
        sum += share[layer];
    }
    for (int layer = 0; layer < m_Layers; ++layer)
    {
        share[layer] /= sum;
    }
}

// The ground's patches (BuildGroundMap): how far across the widest are, in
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

bool BuildGroundMap(const GroundMapSpec& spec, Deki::Buffer<uint8_t>& out)
{
    if (!MapReady(spec))
    {
        return false;
    }
    if (!out.Allocate(static_cast<size_t>(kGroundMapWidth) * kGroundMapHeight * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the ground's %d x %d map", kGroundMapWidth, kGroundMapHeight);
        return false;
    }
    const float last = static_cast<float>(kGroundMapSide - 1);
    uint8_t* map = out.Data();
    float share[kMaxTerrainLayers] = {};
    const HeightBlend blend(spec);
    // Steep ground's relief, a texel of the map each: ledges that follow
    // the ground's height, as rock lies in beds, bent and broken by noise,
    // and lumps between them. 0 on ground a walker would call level. How
    // high the rock stands there, in metres, above the mesh's smooth face.
    Deki::Buffer<float> relief;
    const bool craggy = spec.heights && spec.size > 0.0f && spec.crags > 0.0f &&
                        relief.Allocate(static_cast<size_t>(kGroundMapSide) * kGroundMapSide, Deki::Memory::External);
    const float metresATexel = spec.size / last;
    for (int y = 0; craggy && y < kGroundMapSide; ++y)
    {
        const float v = static_cast<float>(y) / last;
        for (int x = 0; x < kGroundMapSide; ++x)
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
            relief[static_cast<size_t>(y) * kGroundMapSide + x] = stands;
        }
    }
    const auto stands = [&](int x, int y)
    {
        return relief[static_cast<size_t>(std::clamp(y, 0, kGroundMapSide - 1)) * kGroundMapSide +
                      std::clamp(x, 0, kGroundMapSide - 1)];
    };
    for (int y = 0; y < kGroundMapSide; ++y)
    {
        const float v = static_cast<float>(y) / last;
        for (int x = 0; x < kGroundMapSide; ++x)
        {
            const float u = static_cast<float>(x) / last;
            float nx = 0.0f, nz = 0.0f, shade = 1.0f;
            SurfaceAt(spec.surface, spec.surfaceResolution, u, v, nx, nz, shade);
            float hollow = 1.0f;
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
                hollow = std::clamp(1.0f + (here - round) / kCragMetres * 0.9f, 0.6f, 1.25f);
            }
            SharesAt(spec, u, v, share);
            blend.Apply(u, v, share);
            // No field is one colour from end to end: lighter and darker in
            // patches tens of metres across, and here drier and yellower,
            // there lusher and bluer, in wider ones. In the map, so drawing
            // it costs nothing. It takes the ground's size, to lay the
            // patches out in metres.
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
            uint8_t* colour = map + (static_cast<size_t>(y) * kGroundMapWidth + x) * 4;
            for (int ch = 0; ch < 3; ++ch)
            {
                float albedo = 0.0f;
                for (int layer = 0; layer < spec.layerCount; ++layer)
                {
                    albedo += share[layer] * spec.average[layer][ch];
                }
                colour[ch] = Byte(albedo * tint[ch] * shade * hollow / kGroundShadeRange);
            }
            const auto base = [&](int layer) { return layer < spec.layerCount ? Byte(share[layer]) : uint8_t{ 0 }; };
            colour[3] = base(1);
            uint8_t* lies = colour + kGroundMapSide * 4;
            lies[0] = Byte(nx * 0.5f + 0.5f);
            lies[1] = Byte(nz * 0.5f + 0.5f);
            lies[2] = base(2);
            lies[3] = base(3);
        }
    }
    return true;
}

void ColourTerrainMesh(const GroundMapSpec& spec, TerrainMesh& mesh)
{
    if (!MapReady(spec) || mesh.resolution < 2)
    {
        return;
    }
    const int n = mesh.resolution;
    const float last = static_cast<float>(n - 1);
    float share[kMaxTerrainLayers] = {};
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const size_t i = static_cast<size_t>(z) * n + x;
            const float shade = static_cast<float>(mesh.surface[i * 4 + 2]) / 255.0f * kGroundShadeRange;
            SharesAt(spec, static_cast<float>(x) / last, static_cast<float>(z) / last, share);
            uint32_t channel[3];
            for (int ch = 0; ch < 3; ++ch)
            {
                float albedo = 0.0f;
                for (int layer = 0; layer < spec.layerCount; ++layer)
                {
                    albedo += share[layer] * spec.average[layer][ch];
                }
                channel[ch] = Byte(albedo * shade);
            }
            mesh.vertices[i].color = 0xFF000000u | (channel[2] << 16) | (channel[1] << 8) | channel[0];
        }
    }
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
            const float sand = rules.shoreLine > 0.0f ? 1.0f - SmoothStep(rules.shoreLine, rules.shoreLine + 0.02f,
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

bool BuildLayerIndex(const GroundMapSpec& spec, Deki::Buffer<uint8_t>& out)
{
    const int side = spec.weightSide;
    const int layers = spec.layerCount;
    if (!spec.weights || side < 2 || layers < 1 || layers > kMaxTerrainLayers)
    {
        return false;
    }
    const size_t texels = static_cast<size_t>(side) * side;
    if (!out.Allocate(texels * 4, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the layers' index, %d x %d", side, side);
        return false;
    }
    // Weight texel i lies at i / (side - 1) of the ground; index texel i is
    // read from i / side to (i + 1) / side.
    const auto nearest = [side](size_t i)
    {
        const float at = (static_cast<float>(i) + 0.5f) * static_cast<float>(side - 1) / static_cast<float>(side);
        return std::min(static_cast<size_t>(side - 1), static_cast<size_t>(at + 0.5f));
    };
    const HeightBlend blend(spec);
    float share[kMaxTerrainLayers] = {};
    for (size_t t = 0; t < texels; ++t)
    {
        const size_t from = nearest(t / side) * side + nearest(t % side);
        const uint8_t* stored = spec.weights + from * layers;
        // As the ground map mixes them: by height, where it does.
        float w[kMaxTerrainLayers];
        for (int l = 0; l < layers; ++l)
        {
            w[l] = stored[l];
        }
        if (blend.Blends())
        {
            float sum = 0.0f;
            for (int l = 0; l < layers; ++l)
            {
                sum += w[l];
            }
            if (sum > 0.0f)
            {
                for (int l = 0; l < layers; ++l)
                {
                    share[l] = w[l] / sum;
                }
                blend.Apply((static_cast<float>(t % side) + 0.5f) / static_cast<float>(side),
                            (static_cast<float>(t / side) + 0.5f) / static_cast<float>(side), share);
                for (int l = 0; l < layers; ++l)
                {
                    w[l] = share[l] * 255.0f;
                }
            }
        }
        int first = 0, second = -1;
        for (int l = 1; l < layers; ++l)
        {
            if (w[l] > w[first])
            {
                second = first;
                first = l;
            }
            else if (second < 0 || w[l] > w[second])
            {
                second = l;
            }
        }
        const float a = w[first];
        const float b = second >= 0 ? w[second] : 0.0f;
        uint8_t* texel = out.Data() + t * 4;
        texel[0] = static_cast<uint8_t>(first);
        texel[1] = static_cast<uint8_t>(b > 0.0f ? second : first);
        texel[2] = a + b > 0.0f ? Byte(b / (a + b)) : 0;
        // The one layer a shader that reads a single grain takes here: the
        // strongest or the next, each as often as its share, by an ordered
        // dither across the texels (a 4 x 4 Bayer pattern).
        static constexpr uint8_t kBayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
        const float share = a + b > 0.0f ? b / (a + b) : 0.0f;
        const float threshold = (static_cast<float>(kBayer[(t / side % 4) * 4 + t % side % 4]) + 0.5f) / 16.0f;
        texel[3] = static_cast<uint8_t>(share > threshold && b > 0.0f ? second : first);
    }
    return true;
}

bool BuildGrainArray(const GroundPhoto* photos, int count, Deki::Buffer<uint8_t>& out)
{
    constexpr size_t kTexels = static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide;
    if (count < 1 || count > kMaxTerrainLayers || !out.Allocate(kTexels * count, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for the layers' grain, %d images", count);
        return false;
    }
    for (int layer = 0; layer < count; ++layer)
    {
        uint8_t* image = out.Data() + kTexels * layer;
        if (photos && photos[layer].grain.Count() == kTexels)
        {
            std::memcpy(image, photos[layer].grain.Data(), kTexels);
        }
        else
        {
            std::memset(image, 128, kTexels);
        }
    }
    return true;
}

}  // namespace DekiTerrain
