#include "TerrainGenerator.h"

#include "deki-3d/Math3D.h"

#include <deki/LogSystem.h>
#include <deki/providers/Memory.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace DekiTerrain
{

namespace
{

using Deki::Vector3;
using Deki3D::VertexPNTC;

constexpr float kTwoPi = 6.2831853f;
// A corner's shade, ridges lighter and hollows darker, runs up to about this:
// it is stored in v divided by it.
constexpr float kShadeRange = 1.25f;
// The slope of a cell, in erosion's units, on the ground its constants were
// found on (1024 cells across 2048 units, 340 high, scaled by 4/340): water
// wears ground of this steepness as Beyer's numbers expect.
constexpr float kErosionSlope = 4.0f / 340.0f * 2.0f;

float Smooth(float from, float to, float x)
{
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// A number from 0 up to 1 for three whole numbers, the same every time.
float Roll(int a, int b, int c)
{
    uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u +
                 static_cast<uint32_t>(c) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFF) / 16777216.0f;
}

/// Gradient noise (Perlin's), about -1 to 1.
float Perlin(float x, float y, int seed)
{
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const auto fade = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const auto corner = [seed](int cx, int cy, float dx, float dy)
    {
        const float angle = Roll(cx, cy, seed + 7777) * kTwoPi;
        return std::cos(angle) * dx + std::sin(angle) * dy;
    };
    const float ux = fade(fx);
    const float uy = fade(fy);
    const float a = corner(ix, iy, fx, fy);
    const float b = corner(ix + 1, iy, fx - 1.0f, fy);
    const float c = corner(ix, iy + 1, fx, fy - 1.0f);
    const float d = corner(ix + 1, iy + 1, fx - 1.0f, fy - 1.0f);
    const float low = a + (b - a) * ux;
    const float high = c + (d - c) * ux;
    return (low + (high - low) * uy) * 1.4142f;
}

/// Octaves of gradient noise, each turned and moved, so none lines up with
/// another or with the axes.
float Fractal(float x, float y, int octaves, int seed)
{
    float sum = 0.0f;
    float amplitude = 0.5f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amplitude * Perlin(x, y, seed + i * 31);
        const float nx = x * 1.6f - y * 1.2f + 19.1f;
        const float ny = x * 1.2f + y * 1.6f + 7.3f;
        x = nx;
        y = ny;
        amplitude *= 0.5f;
    }
    return sum;
}

/// Musgrave's ridged multifractal: sharp crests, each octave weighted by the
/// one before, so detail gathers on the ridges and the valleys stay smooth.
float Ridged(float x, float y, int octaves, int seed)
{
    float sum = 0.0f;
    float amplitude = 0.5f;
    float weight = 1.0f;
    for (int i = 0; i < octaves; ++i)
    {
        float n = 1.0f - std::fabs(Perlin(x, y, seed + i * 17));
        n *= n * weight;
        weight = std::clamp(n * 1.8f, 0.0f, 1.0f);
        sum += amplitude * n;
        const float nx = x * 1.68f - y * 1.26f + 11.7f;
        const float ny = x * 1.26f + y * 1.68f + 3.9f;
        x = nx;
        y = ny;
        amplitude *= 0.5f;
    }
    return sum;
}

/// The ground's own run of chance, for the droplets.
class Chance
{
public:
    explicit Chance(int32_t seed)
        : m_State(static_cast<uint32_t>(seed) * 2654435761u + 0x9E3779B9u)
    {
    }

    float Next()
    {
        m_State ^= m_State << 13;
        m_State ^= m_State >> 17;
        m_State ^= m_State << 5;
        return static_cast<float>(m_State & 0xFFFFFF) / 16777216.0f;
    }

private:
    uint32_t m_State;
};

/// Hydraulic erosion by droplets (after Hans Theobald Beyer). `heights` are
/// in units where 4 is the ground's whole height, the scale its constants
/// were found at.
void Erode(float* heights, int n, int droplets, int steps, int32_t seed)
{
    constexpr int kRadius = 3;
    struct Brush
    {
        int dx;
        int dy;
        float weight;
    };
    Brush brush[(2 * kRadius + 1) * (2 * kRadius + 1)];
    int brushCount = 0;
    float sum = 0.0f;
    for (int y = -kRadius; y <= kRadius; ++y)
    {
        for (int x = -kRadius; x <= kRadius; ++x)
        {
            const float d = std::sqrt(static_cast<float>(x * x + y * y));
            if (d < kRadius)
            {
                brush[brushCount++] = Brush{ x, y, 1.0f - d / kRadius };
                sum += 1.0f - d / kRadius;
            }
        }
    }
    for (int i = 0; i < brushCount; ++i)
    {
        brush[i].weight /= sum;
    }

    // The height at (x, y) between the corners, and its slope there.
    const auto sample = [&](float x, float y, float& gx, float& gy)
    {
        const int ix = static_cast<int>(x);
        const int iy = static_cast<int>(y);
        const float fx = x - static_cast<float>(ix);
        const float fy = y - static_cast<float>(iy);
        const size_t i = static_cast<size_t>(iy) * n + ix;
        const float nw = heights[i];
        const float ne = heights[i + 1];
        const float sw = heights[i + n];
        const float se = heights[i + n + 1];
        gx = (ne - nw) * (1.0f - fy) + (se - sw) * fy;
        gy = (sw - nw) * (1.0f - fx) + (se - ne) * fx;
        return nw * (1.0f - fx) * (1.0f - fy) + ne * fx * (1.0f - fy) + sw * (1.0f - fx) * fy + se * fx * fy;
    };

    Chance chance(seed + 4049);
    const float span = static_cast<float>(n - 2 * kRadius - 2);
    for (int d = 0; d < droplets; ++d)
    {
        float x = chance.Next() * span + kRadius;
        float y = chance.Next() * span + kRadius;
        float dx = 0.0f;
        float dy = 0.0f;
        float speed = 1.0f;
        float water = 1.0f;
        float sediment = 0.0f;
        for (int step = 0; step < steps; ++step)
        {
            const int ix = static_cast<int>(x);
            const int iy = static_cast<int>(y);
            const float fx = x - static_cast<float>(ix);
            const float fy = y - static_cast<float>(iy);
            float gx = 0.0f;
            float gy = 0.0f;
            const float h = sample(x, y, gx, gy);
            dx = dx * 0.05f - gx * 0.95f;
            dy = dy * 0.05f - gy * 0.95f;
            const float length = std::sqrt(dx * dx + dy * dy);
            if (length < 1e-6f)
            {
                break;
            }
            dx /= length;
            dy /= length;
            x += dx;
            y += dy;
            if (x < kRadius || y < kRadius || x >= static_cast<float>(n - kRadius - 1) ||
                y >= static_cast<float>(n - kRadius - 1))
            {
                break;
            }
            float ngx = 0.0f;
            float ngy = 0.0f;
            const float dh = sample(x, y, ngx, ngy) - h;
            const float capacity = std::max(-dh * speed * water * 4.0f, 0.01f);
            const size_t i = static_cast<size_t>(iy) * n + ix;
            if (sediment > capacity || dh > 0.0f)
            {
                // Uphill, or carrying more than it can: it lays some down.
                const float laid = dh > 0.0f ? std::min(dh, sediment) : (sediment - capacity) * 0.3f;
                sediment -= laid;
                heights[i] += laid * (1.0f - fx) * (1.0f - fy);
                heights[i + 1] += laid * fx * (1.0f - fy);
                heights[i + n] += laid * (1.0f - fx) * fy;
                heights[i + n + 1] += laid * fx * fy;
            }
            else
            {
                // Downhill with room to carry: it takes soil from round it.
                const float taken = std::min((capacity - sediment) * 0.3f, -dh);
                for (int b = 0; b < brushCount; ++b)
                {
                    const size_t c = static_cast<size_t>(iy + brush[b].dy) * n + (ix + brush[b].dx);
                    const float amount = std::min(heights[c], taken * brush[b].weight);
                    heights[c] -= amount;
                    sediment += amount;
                }
            }
            speed = std::sqrt(std::max(0.0f, speed * speed - dh * 4.0f));
            water *= 0.99f;
        }
    }
}

/// The share of the sky a corner sees, 0 to 1: the horizon's height looked
/// for in 8 directions, out to a third of the ground.
float SkySeen(const TerrainHeights& heights, int x, int z, float step)
{
    const float h0 = heights.At(x, z);
    const float reach = static_cast<float>(heights.resolution) / 3.0f;
    float sky = 0.0f;
    for (int dir = 0; dir < 8; ++dir)
    {
        const float angle = static_cast<float>(dir) * 0.7853982f;
        const float cx = std::cos(angle);
        const float cz = std::sin(angle);
        float steepest = 0.0f;
        for (int k = 1; k <= 12; ++k)
        {
            const float cells = 1.0f + reach * static_cast<float>(k * k) / 144.0f;
            const float h = heights.At(x + static_cast<int>(cx * cells), z + static_cast<int>(cz * cells));
            steepest = std::max(steepest, (h - h0) / (cells * step));
        }
        sky += 1.0f - steepest / std::sqrt(1.0f + steepest * steepest);
    }
    return sky / 8.0f;
}

uint32_t Packed(float r, float g, float b)
{
    const auto channel = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 255.0f)); };
    return 0xFF000000u | (channel(b) << 16) | (channel(g) << 8) | channel(r);
}

}  // namespace

float TerrainHeights::At(int32_t x, int32_t z) const
{
    x = std::clamp(x, 0, resolution - 1);
    z = std::clamp(z, 0, resolution - 1);
    return heights[static_cast<size_t>(z) * resolution + x];
}

float TerrainHeights::Sample(float x, float z) const
{
    if (resolution < 2)
    {
        return 0.0f;
    }
    const float step = size / static_cast<float>(resolution - 1);
    const float gx = (x + size * 0.5f) / step;
    const float gz = (z + size * 0.5f) / step;
    const int ix = static_cast<int>(std::floor(gx));
    const int iz = static_cast<int>(std::floor(gz));
    const float fx = gx - static_cast<float>(ix);
    const float fz = gz - static_cast<float>(iz);
    const float a = At(ix, iz);
    const float b = At(ix + 1, iz);
    const float c = At(ix, iz + 1);
    const float d = At(ix + 1, iz + 1);
    return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}

bool GenerateHeights(const TerrainSpec& spec, TerrainHeights& out)
{
    const int n = ChunkedResolution(spec.resolution);
    if (!out.heights.Allocate(static_cast<size_t>(n) * n, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for %d x %d heights", n, n);
        return false;
    }
    out.resolution = n;
    out.size = std::max(spec.size, 0.01f);
    float* h = out.heights.Data();
    const float features = std::max(spec.features, 0.1f);
    const float mountains = std::clamp(spec.mountains, 0.0f, 1.0f);
    const int s = spec.seed;

    // Only the octaves the grid can show: each is half the size of the one
    // before, and one finer than about three cells would be spikes.
    const float cellsPerFeature = static_cast<float>(n - 1) / features;
    const int octaves = std::clamp(static_cast<int>(std::log2(std::max(cellsPerFeature / 3.0f, 1.0f))) + 1, 1, 8);

    // The ranges, bent by a warp of the ground itself, over rolling hills.
    float lowest = 1e30f;
    float highest = -1e30f;
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(n - 1) * features;
            const float v = static_cast<float>(z) / static_cast<float>(n - 1) * features;
            const float wx = Fractal(u * 0.7f + 1.7f, v * 0.7f + 9.2f, 4, s + 300) * spec.warp;
            const float wz = Fractal(u * 0.7f + 8.3f, v * 0.7f + 2.8f, 4, s + 400) * spec.warp;
            const float ridge = Ridged(u + wx, v + wz, octaves, s);
            const float hills =
                Fractal(u * 2.0f + 3.1f + wx * 0.5f, v * 2.0f + wz * 0.5f, std::max(octaves - 1, 1), s + 100) * 0.5f +
                0.5f;
            const float value = ridge * mountains + hills * (0.35f + 0.25f * (1.0f - mountains));
            h[static_cast<size_t>(z) * n + x] = value;
            lowest = std::min(lowest, value);
            highest = std::max(highest, value);
        }
    }
    // From 0 to 1, then curved so low ground spreads into wide valleys and
    // only the high ground rises steeply.
    const float spread = std::max(highest - lowest, 1e-6f);
    for (int i = 0; i < n * n; ++i)
    {
        h[i] = std::pow((h[i] - lowest) / spread, 1.6f);
    }

    const int droplets = static_cast<int>(std::max(spec.erosion, 0.0f) * static_cast<float>(n * n));
    Deki::Buffer<float> uneroded;
    if (droplets > 0 && n > 16 && uneroded.Allocate(static_cast<size_t>(n) * n, Deki::Memory::External))
    {
        // Erosion's constants were found on ground where a cell's slope is
        // this much: scaled to it, it wears the same at any resolution, size
        // and height.
        const float scale = kErosionSlope * spec.height * static_cast<float>(n - 1) / out.size;
        for (int i = 0; i < n * n; ++i)
        {
            h[i] *= scale;
            uneroded[i] = h[i];
        }
        Erode(h, n, droplets, std::clamp(spec.erodeSteps, 1, 256), s);
        // The outermost band as it was: droplets that run off the edge dig holes along it.
        for (int z = 0; z < n; ++z)
        {
            for (int x = 0; x < n; ++x)
            {
                const int fromEdge = std::min(std::min(x, n - 1 - x), std::min(z, n - 1 - z));
                const float keep = std::clamp(static_cast<float>(fromEdge - 2) / 6.0f, 0.0f, 1.0f);
                const size_t i = static_cast<size_t>(z) * n + x;
                h[i] = uneroded[i] + (h[i] - uneroded[i]) * keep;
            }
        }
        for (int i = 0; i < n * n; ++i)
        {
            h[i] /= scale;
        }
    }

    // Back from 0 to 1, the water having moved it a little.
    lowest = 1e30f;
    highest = -1e30f;
    for (int i = 0; i < n * n; ++i)
    {
        lowest = std::min(lowest, h[i]);
        highest = std::max(highest, h[i]);
    }
    const float worn = std::max(highest - lowest, 1e-6f);
    for (int i = 0; i < n * n; ++i)
    {
        h[i] = (h[i] - lowest) / worn * spec.height;
    }
    return true;
}

int32_t ChunkedResolution(int32_t resolution)
{
    int32_t n = 33;
    while (n < kMaxResolution && n < resolution)
    {
        n = (n - 1) * 2 + 1;
    }
    // The nearer of the two round it.
    if (n > 33 && resolution - ((n - 1) / 2 + 1) < n - resolution)
    {
        n = (n - 1) / 2 + 1;
    }
    return n;
}

bool HeightsFromSamples(const uint16_t* samples, int32_t resolution, float size, float height, TerrainHeights& out)
{
    if (!samples || resolution < 2 ||
        !out.heights.Allocate(static_cast<size_t>(resolution) * resolution, Deki::Memory::External))
    {
        return false;
    }
    out.resolution = resolution;
    out.size = size;
    const float scale = height / 65535.0f;
    for (size_t i = 0; i < out.heights.Count(); ++i)
    {
        out.heights[i] = static_cast<float>(samples[i]) * scale;
    }
    return true;
}

bool BuildTerrainMesh(const TerrainHeights& heights, TerrainMesh& out, const uint8_t* holes)
{
    const int n = heights.resolution;
    if (n < 33 || ((n - 1) & (n - 2)) != 0)
    {
        DEKI_LOG_ERROR("deki-terrain: a mesh needs heights one more than a power of two to a side, not %d", n);
        return false;
    }
    // At most kMaxChunksAcross pieces to a side, each at least 32 cells.
    const int chunkCells = std::max(32, (n - 1) / kMaxChunksAcross);
    const int across = (n - 1) / chunkCells;
    int levels = 1;
    while ((1 << levels) <= chunkCells && levels < kMaxLevels)
    {
        ++levels;
    }
    // A corner on a line between pieces, or on the edge, has a skirt corner below it.
    const int borderLines = across + 1;
    const size_t gridCorners = static_cast<size_t>(n) * n;
    const size_t skirtCorners =
        static_cast<size_t>(borderLines) * n * 2 - static_cast<size_t>(borderLines) * borderLines;
    // The holes summed, so the holes in any square of cells are four reads.
    const int cellsAcross = n - 1;
    Deki::Buffer<int32_t> holeSum;
    if (holes)
    {
        if (!holeSum.Allocate(static_cast<size_t>(n) * n, Deki::Memory::External))
        {
            DEKI_LOG_ERROR("deki-terrain: no room for a mesh of %d x %d corners", n, n);
            return false;
        }
        for (int z = 0; z <= cellsAcross; ++z)
        {
            for (int x = 0; x <= cellsAcross; ++x)
            {
                int32_t sum = 0;
                if (x > 0 && z > 0)
                {
                    sum = (holes[static_cast<size_t>(z - 1) * cellsAcross + (x - 1)] ? 1 : 0) +
                          holeSum[static_cast<size_t>(z - 1) * n + x] + holeSum[static_cast<size_t>(z) * n + x - 1] -
                          holeSum[static_cast<size_t>(z - 1) * n + x - 1];
                }
                holeSum[static_cast<size_t>(z) * n + x] = sum;
            }
        }
    }
    // The holes in the cells from (x, z), `w` across and `h` down.
    const auto holesInRect = [&](int x, int z, int w, int h)
    {
        if (!holes)
        {
            return 0;
        }
        const auto at = [&](int cx, int cz) { return holeSum[static_cast<size_t>(cz) * n + cx]; };
        return at(x + w, z + h) - at(x, z + h) - at(x + w, z) + at(x, z);
    };
    const auto holesIn = [&](int x, int z, int s) { return holesInRect(x, z, s, s); };
    // Whether a piece's edge, the stretch from t to t + s along it, has
    // ground inside it to hang a skirt from: not where its cells are all
    // holes, or the skirt would stand in the way into the cave. Edges: 0 the
    // near (z0), 1 the far (z1), 2 the left (x0), 3 the right (x1).
    const auto skirted = [&](int edge, int x0, int z0, int t, int s)
    {
        const int x1 = x0 + chunkCells;
        const int z1 = z0 + chunkCells;
        switch (edge)
        {
            case 0: return holesInRect(x0 + t, z0, s, 1) < s;
            case 1: return holesInRect(x0 + t, z1 - 1, s, 1) < s;
            case 2: return holesInRect(x0, z0 + t, 1, s) < s;
            default: return holesInRect(x1 - 1, z0 + t, 1, s) < s;
        }
    };
    // Whether a coarse cell of `s` holds part of a hole, so is drawn as its
    // finest cells.
    const auto split = [&](int x, int z, int s)
    {
        const int in = holesIn(x, z, s);
        return in > 0 && in < s * s;
    };
    // Which sides of a whole cell meet a split one in the same piece: 1 the
    // left (-x), 2 the far (+z), 4 the right (+x), 8 the near (-z). Those
    // sides take the split cell's corners too, or a crack opens along them.
    const auto splitSides = [&](int x, int z, int s)
    {
        if (!holes || s < 2)
        {
            return 0;
        }
        const int px = x / chunkCells * chunkCells;
        const int pz = z / chunkCells * chunkCells;
        int sides = 0;
        sides |= x - s >= px && split(x - s, z, s) ? 1 : 0;
        sides |= z + s < pz + chunkCells && split(x, z + s, s) ? 2 : 0;
        sides |= x + s < px + chunkCells && split(x + s, z, s) ? 4 : 0;
        sides |= z - s >= pz && split(x, z - s, s) ? 8 : 0;
        return sides;
    };
    // The cells a coarse cell of `s` is drawn as: itself (as a fan from its
    // middle when a side meets a split cell), none, or the finest cells round
    // a hole.
    const auto cellsOf = [&](int x, int z, int s, auto&& quad, auto&& fan)
    {
        const int in = holesIn(x, z, s);
        if (in == 0)
        {
            const int sides = splitSides(x, z, s);
            if (sides != 0)
            {
                fan(x, z, s, sides);
            }
            else
            {
                quad(x, z, s);
            }
        }
        else if (in < s * s)
        {
            for (int fz = z; fz < z + s; ++fz)
            {
                for (int fx = x; fx < x + s; ++fx)
                {
                    if (!holes[static_cast<size_t>(fz) * cellsAcross + fx])
                    {
                        quad(fx, fz, 1);
                    }
                }
            }
        }
    };
    // The stretches of skirt along a piece's edge from t to t + s: one, or
    // where the cell inside it is split, one a finest cell, so the skirt
    // follows the ground's edge.
    const auto skirtSpans = [&](int edge, int x0, int z0, int t, int s, auto&& span)
    {
        int cx = x0 + t;
        int cz = z0 + t;
        switch (edge)
        {
            case 0: cz = z0; break;
            case 1: cz = z0 + chunkCells - s; break;
            case 2: cx = x0; break;
            default: cx = x0 + chunkCells - s; break;
        }
        if (holes && s > 1 && split(cx, cz, s))
        {
            for (int f = t; f < t + s; ++f)
            {
                if (skirted(edge, x0, z0, f, 1))
                {
                    span(f, 1);
                }
            }
        }
        else if (skirted(edge, x0, z0, t, s))
        {
            span(t, s);
        }
    };
    const auto fanCorners = [](int s, int sides)
    {
        int count = 4;
        for (int side = 1; side <= 8; side <<= 1)
        {
            count += (sides & side) ? s - 1 : 0;
        }
        return count;
    };
    size_t indexTotal = 0;
    for (int level = 0; level < levels; ++level)
    {
        const int s = 1 << level;
        for (int cz = 0; cz < across; ++cz)
        {
            for (int cx = 0; cx < across; ++cx)
            {
                for (int t = 0; t < chunkCells; t += s)
                {
                    for (int edge = 0; edge < 4; ++edge)
                    {
                        skirtSpans(edge, cx * chunkCells, cz * chunkCells, t, s, [&](int, int) { indexTotal += 6; });
                    }
                }
            }
        }
        for (int z = 0; z < cellsAcross; z += s)
        {
            for (int x = 0; x < cellsAcross; x += s)
            {
                cellsOf(
                    x, z, s, [&](int, int, int) { indexTotal += 6; },
                    [&](int, int, int q, int sides) { indexTotal += 3 * static_cast<size_t>(fanCorners(q, sides)); });
            }
        }
    }
    Deki::Buffer<int32_t> skirtOf;
    if (!out.vertices.Allocate(gridCorners + skirtCorners, Deki::Memory::External) ||
        !out.indices.Allocate(indexTotal, Deki::Memory::External) ||
        !out.chunks.Allocate(static_cast<size_t>(across) * across, Deki::Memory::External) ||
        !out.surface.Allocate(gridCorners * 4, Deki::Memory::External) ||
        !skirtOf.Allocate(gridCorners, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for a mesh of %d x %d corners", n, n);
        return false;
    }
    out.resolution = n;
    out.chunksAcross = across;
    out.chunkCells = chunkCells;
    out.levels = levels;

    const float step = heights.size / static_cast<float>(n - 1);
    const float half = heights.size * 0.5f;
    Vector3 low(1e30f, 1e30f, 1e30f);
    Vector3 high(-1e30f, -1e30f, -1e30f);

    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const float y = heights.At(x, z);
            const float hx = heights.At(x + 1, z) - heights.At(x - 1, z);
            const float hz = heights.At(x, z + 1) - heights.At(x, z - 1);
            Vector3 normal(-hx, 2.0f * step, -hz);
            normal.Normalize();

            const float wx = static_cast<float>(x) * step;
            const float wz = static_cast<float>(z) * step;

            // Hollows darker, ridges lighter: the heights round it against its own.
            const float near4 =
                (heights.At(x - 2, z) + heights.At(x + 2, z) + heights.At(x, z - 2) + heights.At(x, z + 2)) * 0.25f;
            const float curvature = std::clamp((near4 - y) / step * 0.6f, -1.0f, 1.0f);
            float shade = 1.0f - 0.25f * Smooth(0.0f, 1.0f, curvature) + 0.12f * Smooth(0.0f, 1.0f, -curvature);
            // How much of the sky it sees: deep valleys and the feet of slopes
            // get less light from it, as a terrain tool's ambient occlusion bakes it.
            shade *= 0.55f + 0.45f * SkySeen(heights, x, z, step);

            const size_t i = static_cast<size_t>(z) * n + x;
            VertexPNTC& vertex = out.vertices[i];
            vertex.position = Vector3(wx - half, y, wz - half);
            vertex.normal = normal;
            // Where it is on the ground, 0 to 1 each way: where the terrain
            // shader reads the surface.
            vertex.u = static_cast<float>(x) / static_cast<float>(n - 1);
            vertex.v = static_cast<float>(z) / static_cast<float>(n - 1);
            vertex.color = Packed(255.0f * shade, 255.0f * shade, 255.0f * shade);

            const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f)); };
            uint8_t* surface = out.surface.Data() + i * 4;
            surface[0] = byte(normal.x * 0.5f + 0.5f);
            surface[1] = byte(normal.z * 0.5f + 0.5f);
            surface[2] = byte(shade / kShadeRange);
            surface[3] = 255;

            low = Vector3(std::min(low.x, vertex.position.x), std::min(low.y, y), std::min(low.z, vertex.position.z));
            high =
                Vector3(std::max(high.x, vertex.position.x), std::max(high.y, y), std::max(high.z, vertex.position.z));
        }
    }

    // How far each piece's levels stray from the finest: at each corner, its
    // height against the coarser cell's, between that cell's corners.
    float deepest = 0.0f;
    for (int cz = 0; cz < across; ++cz)
    {
        for (int cx = 0; cx < across; ++cx)
        {
            TerrainChunk& chunk = out.chunks[static_cast<size_t>(cz) * across + cx];
            chunk = TerrainChunk{};
            const int x0 = cx * chunkCells;
            const int z0 = cz * chunkCells;
            for (int level = 1; level < levels; ++level)
            {
                const int s = 1 << level;
                float worst = chunk.error[level - 1];
                for (int z = z0; z <= z0 + chunkCells; ++z)
                {
                    for (int x = x0; x <= x0 + chunkCells; ++x)
                    {
                        const int ax = x0 + std::min((x - x0) / s * s, chunkCells - s);
                        const int az = z0 + std::min((z - z0) / s * s, chunkCells - s);
                        const float fx = static_cast<float>(x - ax) / static_cast<float>(s);
                        const float fz = static_cast<float>(z - az) / static_cast<float>(s);
                        const float between =
                            (heights.At(ax, az) * (1.0f - fx) + heights.At(ax + s, az) * fx) * (1.0f - fz) +
                            (heights.At(ax, az + s) * (1.0f - fx) + heights.At(ax + s, az + s) * fx) * fz;
                        worst = std::max(worst, std::fabs(heights.At(x, z) - between));
                    }
                }
                chunk.error[level] = worst;
            }
            deepest = std::max(deepest, chunk.error[levels - 1]);
        }
    }

    // The skirts: a corner below each one on a line between pieces, as deep
    // as the pieces it hangs between stray at their coarsest, so no crack
    // shows; and no deeper, for through a hole into a cave the ground's
    // underside shows, and a skirt there would stand in it.
    const float skirtDepth = 2.0f * deepest + step;
    // Two pieces side by side can stray opposite ways, so the gap between
    // them is up to both their strays: the two largest round the corner.
    const auto depthAt = [&](int x, int z)
    {
        float most = 0.0f;
        float next = 0.0f;
        for (int cz = std::max(0, (z - 1) / chunkCells); cz <= std::min(across - 1, z / chunkCells); ++cz)
        {
            for (int cx = std::max(0, (x - 1) / chunkCells); cx <= std::min(across - 1, x / chunkCells); ++cx)
            {
                const float error = out.chunks[static_cast<size_t>(cz) * across + cx].error[levels - 1];
                next = std::max(next, std::min(most, error));
                most = std::max(most, error);
            }
        }
        return most + next + step * 0.25f;
    };
    size_t nextSkirt = gridCorners;
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const size_t i = static_cast<size_t>(z) * n + x;
            const bool onLine = x % chunkCells == 0 || z % chunkCells == 0;
            skirtOf[i] = onLine ? static_cast<int32_t>(nextSkirt) : -1;
            if (onLine)
            {
                VertexPNTC skirt = out.vertices[i];
                skirt.position.y -= depthAt(x, z);
                out.vertices[nextSkirt++] = skirt;
            }
        }
    }

    // Each piece at each level: two triangles a cell, split along the
    // diagonal that follows the ground best, so ridges and gullies are not
    // cut across; then its skirts, each facing out of the piece.
    uint32_t* indices = out.indices.Data();
    size_t k = 0;
    const auto corner = [n](int x, int z) { return static_cast<uint32_t>(z * n + x); };
    const auto skirt = [&](int x, int z) { return static_cast<uint32_t>(skirtOf[static_cast<size_t>(z) * n + x]); };
    const auto triangle = [&](uint32_t a, uint32_t b, uint32_t c)
    {
        indices[k++] = a;
        indices[k++] = b;
        indices[k++] = c;
    };
    for (int level = 0; level < levels; ++level)
    {
        const int s = 1 << level;
        for (int cz = 0; cz < across; ++cz)
        {
            for (int cx = 0; cx < across; ++cx)
            {
                TerrainChunk& chunk = out.chunks[static_cast<size_t>(cz) * across + cx];
                const int x0 = cx * chunkCells;
                const int z0 = cz * chunkCells;
                const int x1 = x0 + chunkCells;
                const int z1 = z0 + chunkCells;
                chunk.firstIndex[level] = static_cast<uint32_t>(k);
                const auto quad = [&](int x, int z, int q)
                {
                    const uint32_t a = corner(x, z);
                    const uint32_t b = corner(x + q, z);
                    const uint32_t c = corner(x, z + q);
                    const uint32_t d = corner(x + q, z + q);
                    const float acDiagonal = std::fabs(heights.At(x, z) - heights.At(x + q, z + q));
                    const float bdDiagonal = std::fabs(heights.At(x + q, z) - heights.At(x, z + q));
                    if (acDiagonal < bdDiagonal)
                    {
                        triangle(a, c, d);
                        triangle(a, d, b);
                    }
                    else
                    {
                        triangle(a, c, b);
                        triangle(b, c, d);
                    }
                };
                // A whole cell with the corners of the split cells beside
                // it: a fan from its middle round all of them, in the same
                // turn as quad's triangles.
                const auto fan = [&](int x, int z, int q, int sides)
                {
                    const uint32_t middle = corner(x + q / 2, z + q / 2);
                    uint32_t first = 0;
                    uint32_t last = 0;
                    bool started = false;
                    const auto to = [&](int px, int pz)
                    {
                        const uint32_t p = corner(px, pz);
                        if (started)
                        {
                            triangle(middle, last, p);
                        }
                        else
                        {
                            first = p;
                            started = true;
                        }
                        last = p;
                    };
                    for (int i = 0; i < q; ++i)
                    {
                        if (i == 0 || (sides & 1))
                        {
                            to(x, z + i);
                        }
                    }
                    for (int i = 0; i < q; ++i)
                    {
                        if (i == 0 || (sides & 2))
                        {
                            to(x + i, z + q);
                        }
                    }
                    for (int i = 0; i < q; ++i)
                    {
                        if (i == 0 || (sides & 4))
                        {
                            to(x + q, z + q - i);
                        }
                    }
                    for (int i = 0; i < q; ++i)
                    {
                        if (i == 0 || (sides & 8))
                        {
                            to(x + q - i, z);
                        }
                    }
                    triangle(middle, last, first);
                };
                for (int z = z0; z < z1; z += s)
                {
                    for (int x = x0; x < x1; x += s)
                    {
                        cellsOf(x, z, s, quad, fan);
                    }
                }
                chunk.groundCount[level] = static_cast<uint32_t>(k) - chunk.firstIndex[level];
                // Along the near edge (z0), facing -z; the far edge (z1), +z;
                // the left (x0), -x; the right (x1), +x.
                const auto hang = [&](int edge, int t, int q)
                {
                    switch (edge)
                    {
                        case 0:
                            triangle(corner(x0 + t, z0), corner(x0 + t + q, z0), skirt(x0 + t, z0));
                            triangle(corner(x0 + t + q, z0), skirt(x0 + t + q, z0), skirt(x0 + t, z0));
                            break;
                        case 1:
                            triangle(corner(x0 + t, z1), skirt(x0 + t, z1), corner(x0 + t + q, z1));
                            triangle(corner(x0 + t + q, z1), skirt(x0 + t, z1), skirt(x0 + t + q, z1));
                            break;
                        case 2:
                            triangle(corner(x0, z0 + t), skirt(x0, z0 + t), corner(x0, z0 + t + q));
                            triangle(corner(x0, z0 + t + q), skirt(x0, z0 + t), skirt(x0, z0 + t + q));
                            break;
                        default:
                            triangle(corner(x1, z0 + t), corner(x1, z0 + t + q), skirt(x1, z0 + t));
                            triangle(corner(x1, z0 + t + q), skirt(x1, z0 + t + q), skirt(x1, z0 + t));
                            break;
                    }
                };
                for (int t = 0; t < chunkCells; t += s)
                {
                    for (int edge = 0; edge < 4; ++edge)
                    {
                        skirtSpans(edge, x0, z0, t, s, [&](int f, int q) { hang(edge, f, q); });
                    }
                }
                chunk.indexCount[level] = static_cast<uint32_t>(k) - chunk.firstIndex[level];
            }
        }
    }

    // Each piece's bounds, its skirts' depth included.
    for (int cz = 0; cz < across; ++cz)
    {
        for (int cx = 0; cx < across; ++cx)
        {
            TerrainChunk& chunk = out.chunks[static_cast<size_t>(cz) * across + cx];
            float lowest = 1e30f;
            float highest = -1e30f;
            for (int z = cz * chunkCells; z <= (cz + 1) * chunkCells; ++z)
            {
                for (int x = cx * chunkCells; x <= (cx + 1) * chunkCells; ++x)
                {
                    lowest = std::min(lowest, heights.At(x, z));
                    highest = std::max(highest, heights.At(x, z));
                }
            }
            chunk.boundsMin = Vector3(static_cast<float>(cx * chunkCells) * step - half, lowest - skirtDepth,
                                      static_cast<float>(cz * chunkCells) * step - half);
            chunk.boundsMax = Vector3(static_cast<float>((cx + 1) * chunkCells) * step - half, highest,
                                      static_cast<float>((cz + 1) * chunkCells) * step - half);
        }
    }
    out.boundsMin = Vector3(low.x, low.y - skirtDepth, low.z);
    out.boundsMax = high;
    return true;
}

bool PackTerrainMesh(TerrainMesh& mesh)
{
    // A corner's place in the piece being packed, or kNone.
    constexpr uint32_t kNone = 0xFFFFFFFFu;
    Deki::Buffer<uint32_t> placeOf;
    Deki::Buffer<uint32_t> seenIn;
    if (!placeOf.Allocate(mesh.VertexCount(), Deki::Memory::External) ||
        !seenIn.Allocate(mesh.VertexCount(), Deki::Memory::External))
    {
        DEKI_LOG_ERROR("Terrain: no memory to pack a ground of %u corners", mesh.VertexCount());
        return false;
    }
    for (uint32_t i = 0; i < mesh.VertexCount(); ++i)
    {
        seenIn[i] = kNone;
    }
    // Two passes over the same walk: the first counts, the second copies.
    Deki::Buffer<Deki3D::VertexPNTC> packed;
    for (int pass = 0; pass < 2; ++pass)
    {
        uint32_t next = 0;
        for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
        {
            const TerrainChunk& chunk = mesh.chunks[c];
            // The piece's own number in each pass, so a corner seen in the
            // first is new again in the second.
            const uint32_t mark = c * 2 + static_cast<uint32_t>(pass);
            for (int level = mesh.levels - 1; level >= 0; --level)
            {
                uint32_t* index = mesh.indices.Data() + chunk.firstIndex[level];
                for (uint32_t i = 0; i < chunk.indexCount[level]; ++i)
                {
                    // Each index is read once and then written: no two
                    // pieces or levels share a run of them.
                    const uint32_t corner = index[i];
                    if (seenIn[corner] != mark)
                    {
                        seenIn[corner] = mark;
                        placeOf[corner] = next++;
                        if (pass == 1)
                        {
                            packed[placeOf[corner]] = mesh.vertices[corner];
                        }
                    }
                    if (pass == 1)
                    {
                        index[i] = placeOf[corner];
                    }
                }
            }
        }
        if (pass == 0 && !packed.Allocate(next, Deki::Memory::External))
        {
            DEKI_LOG_ERROR("Terrain: no memory to pack a ground of %u corners", next);
            return false;
        }
    }
    mesh.vertices = std::move(packed);
    return true;
}

void ChooseLevels(const TerrainMesh& mesh, const Deki::Mat4& toClip, const Deki::Vector3& eye, float pixelsAtOne,
                  float pixelError, int8_t* outLevels)
{
    const float allowed = std::max(pixelError, 0.01f);
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = mesh.chunks[c];
        // Left out when all eight of its corners are beyond one side of the view.
        uint32_t outside = 0x3F;
        for (int i = 0; i < 8; ++i)
        {
            const Vector3 p((i & 1) ? chunk.boundsMax.x : chunk.boundsMin.x,
                            (i & 2) ? chunk.boundsMax.y : chunk.boundsMin.y,
                            (i & 4) ? chunk.boundsMax.z : chunk.boundsMin.z);
            float w = 1.0f;
            const Vector3 clip = Deki3D::TransformPoint(toClip, p, w);
            const uint32_t beyond = (clip.x < -w ? 1u : 0u) | (clip.x > w ? 2u : 0u) | (clip.y < -w ? 4u : 0u) |
                                    (clip.y > w ? 8u : 0u) | (clip.z < -w ? 16u : 0u) | (clip.z > w ? 32u : 0u);
            outside &= beyond;
        }
        if (outside != 0)
        {
            outLevels[c] = -1;
            continue;
        }
        // The nearest point of the piece to the eye.
        const Vector3 nearest(std::clamp(eye.x, chunk.boundsMin.x, chunk.boundsMax.x),
                              std::clamp(eye.y, chunk.boundsMin.y, chunk.boundsMax.y),
                              std::clamp(eye.z, chunk.boundsMin.z, chunk.boundsMax.z));
        const float distance = (nearest - eye).Length();
        int level = 0;
        while (level + 1 < mesh.levels && chunk.error[level + 1] * pixelsAtOne <= allowed * std::max(distance, 1e-4f))
        {
            ++level;
        }
        outLevels[c] = static_cast<int8_t>(level);
    }
}

}  // namespace DekiTerrain
