#include "TerrainGenerator.h"

#include "deki-3d/Math3D.h"

#include <deki/LogSystem.h>
#include <deki/providers/Memory.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace DekiTerrain
{

namespace
{

using Deki::Vector3;
using Deki3D::VertexPNTCD;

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

bool ErodeHeights(float* heights, int32_t resolution, float size, int32_t droplets, int32_t steps, int32_t seed)
{
    const int n = resolution;
    if (!heights || droplets <= 0 || n <= 16 || size <= 0.0f)
    {
        return true;
    }
    Deki::Buffer<float> uneroded;
    if (!uneroded.Allocate(static_cast<size_t>(n) * n, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room to wear %d x %d heights", n, n);
        return false;
    }
    // Erosion's constants were found on ground where a cell's slope is
    // this much: scaled to it, it wears the same at any resolution, size
    // and height.
    const float scale = kErosionSlope * static_cast<float>(n - 1) / size;
    for (int i = 0; i < n * n; ++i)
    {
        heights[i] *= scale;
        uneroded[i] = heights[i];
    }
    Erode(heights, n, droplets, std::clamp(steps, 1, 256), seed);
    // The outermost band as it was: droplets that run off the edge dig holes along it.
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const int fromEdge = std::min(std::min(x, n - 1 - x), std::min(z, n - 1 - z));
            const float keep = std::clamp(static_cast<float>(fromEdge - 2) / 6.0f, 0.0f, 1.0f);
            const size_t i = static_cast<size_t>(z) * n + x;
            heights[i] = uneroded[i] + (heights[i] - uneroded[i]) * keep;
        }
    }
    for (int i = 0; i < n * n; ++i)
    {
        heights[i] /= scale;
    }
    return true;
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
    if (droplets > 0 && n > 16 && spec.height > 0.0f)
    {
        for (int i = 0; i < n * n; ++i)
        {
            h[i] *= spec.height;
        }
        ErodeHeights(h, n, out.size, droplets, std::clamp(spec.erodeSteps, 1, 256), s);
        for (int i = 0; i < n * n; ++i)
        {
            h[i] /= spec.height;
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

bool WearPeaks(float* heights, int32_t resolution, float size, float steepest, float radius)
{
    const int n = resolution;
    if (!heights || n < 2 || size <= 0.0f)
    {
        return true;
    }
    const size_t count = static_cast<size_t>(n) * n;
    const float cell = size / static_cast<float>(n - 1);
    const auto at = [&](int x, int z) -> float& { return heights[static_cast<size_t>(z) * n + x]; };

    if (steepest > 0.0f && steepest < 89.0f)
    {
        // A cone of that slope held point up under the ground, everywhere it
        // fits: what it cannot reach into, a spike or a blade steeper than
        // it, is worn off, and what is left there is the cone's own slope.
        // First the ground lowered by the cone held point down on it, then
        // raised again by the cone point up: each two sweeps, a height taken
        // from the ones before it, then from the ones after (a chamfer, so
        // the cone has eight sides).
        const float side = std::tan(steepest * 3.14159265f / 180.0f) * cell;
        const float diagonal = side * 1.41421356f;
        for (int raise = 0; raise < 2; ++raise)
        {
            const auto take = [&](float& into, int x, int z, float step)
            {
                if (x < 0 || z < 0 || x >= n || z >= n)
                {
                    return;
                }
                into = raise ? std::max(into, at(x, z) - step) : std::min(into, at(x, z) + step);
            };
            for (int z = 0; z < n; ++z)
            {
                for (int x = 0; x < n; ++x)
                {
                    float& h = at(x, z);
                    take(h, x - 1, z, side);
                    take(h, x, z - 1, side);
                    take(h, x - 1, z - 1, diagonal);
                    take(h, x + 1, z - 1, diagonal);
                }
            }
            for (int z = n - 1; z >= 0; --z)
            {
                for (int x = n - 1; x >= 0; --x)
                {
                    float& h = at(x, z);
                    take(h, x + 1, z, side);
                    take(h, x, z + 1, side);
                    take(h, x + 1, z + 1, diagonal);
                    take(h, x - 1, z + 1, diagonal);
                }
            }
        }
    }
    if (radius <= 0.0f)
    {
        return true;
    }

    Deki::Buffer<float> scratch;
    Deki::Buffer<float> line;
    if (!scratch.Allocate(static_cast<size_t>(n), Deki::Memory::External) ||
        !line.Allocate(static_cast<size_t>(n), Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room to wear the peaks of %d x %d heights", n, n);
        return false;
    }
    float lowest = heights[0];
    float highest = heights[0];
    for (size_t i = 1; i < count; ++i)
    {
        lowest = std::min(lowest, heights[i]);
        highest = std::max(highest, heights[i]);
    }
    // The same with a dome: one of `radius` drops d * d / (2 * radius) at a
    // distance d from its top. Past where that is the whole ground's height,
    // nothing reaches. Along x, then along z, which for a dome is the same
    // as both at once.
    const float fall = cell * cell / (2.0f * radius);
    const int reach = std::min(n - 1, static_cast<int>(std::sqrt(std::max(highest - lowest, 0.0f) / fall)) + 1);
    const auto sweep = [&](bool lower)
    {
        for (int axis = 0; axis < 2; ++axis)
        {
            const size_t stride = axis == 0 ? 1 : static_cast<size_t>(n);
            for (int row = 0; row < n; ++row)
            {
                float* start = heights + (axis == 0 ? static_cast<size_t>(row) * n : static_cast<size_t>(row));
                for (int i = 0; i < n; ++i)
                {
                    line[i] = start[static_cast<size_t>(i) * stride];
                }
                for (int i = 0; i < n; ++i)
                {
                    float best = line[i];
                    const int from = std::max(0, i - reach);
                    const int to = std::min(n - 1, i + reach);
                    for (int j = from; j <= to; ++j)
                    {
                        const float drop = fall * static_cast<float>((j - i) * (j - i));
                        best = lower ? std::min(best, line[j] + drop) : std::max(best, line[j] - drop);
                    }
                    scratch[i] = best;
                }
                for (int i = 0; i < n; ++i)
                {
                    start[static_cast<size_t>(i) * stride] = scratch[i];
                }
            }
        }
    };
    sweep(true);
    sweep(false);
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
    const size_t gridCorners = static_cast<size_t>(n) * n;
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
    // Whether a coarse cell of `s` holds part of a hole, so is drawn as its
    // finest cells.
    const auto split = [&](int x, int z, int s)
    {
        const int in = holesIn(x, z, s);
        return in > 0 && in < s * s;
    };
    // Along a line between two pieces the ground keeps one corner in
    // kEdgeStep, whatever level either piece is drawn at: both draw the line
    // from the same corners, so no crack opens, and a far piece is not a fan
    // round every corner of its edge. A piece with a hole keeps every corner
    // of its sides, as a level of it may draw any cell at its finest.
    const int edgeStep = std::min(kEdgeStep, chunkCells);
    const auto sharedLine = [&](int line) { return line > 0 && line < cellsAcross && line % chunkCells == 0; };
    // Whether the line keeps every corner where `t` is along it: one of the
    // two pieces beside it there has a hole. `upright` for a line of one x,
    // along z.
    const auto fineStretch = [&](bool upright, int line, int t)
    {
        if (!holes)
        {
            return false;
        }
        const int from = std::min(t / chunkCells, across - 1) * chunkCells;
        const int lo = std::max(0, line - chunkCells);
        const int hi = std::min(cellsAcross, line + chunkCells);
        return (upright ? holesInRect(lo, from, hi - lo, chunkCells) : holesInRect(from, lo, chunkCells, hi - lo)) > 0;
    };
    // The corners strictly between (ax, az) and (bx, bz), a side of a cell of
    // `s` or a run of them in the piece at (px, pz), that both sides of it
    // are drawn from. On a line between pieces: the ones the line keeps.
    // Inside a piece: the cells' own, and every corner where a cell beside it
    // is split.
    const auto between = [&](int ax, int az, int bx, int bz, int s, int px, int pz, auto&& emit)
    {
        const int dx = (bx > ax) - (bx < ax);
        const int dz = (bz > az) - (bz < az);
        const int length = std::abs(bx - ax) + std::abs(bz - az);
        const bool upright = dx == 0;
        const int line = upright ? ax : az;
        const int low = upright ? px : pz;
        const bool shared = sharedLine(line) && (line == low || line == low + chunkCells);
        for (int i = 1; i < length; ++i)
        {
            const int x = ax + i * dx;
            const int z = az + i * dz;
            const int t = upright ? z : x;
            bool keep = false;
            if (shared)
            {
                keep = t % edgeStep == 0 || fineStretch(upright, line, t);
            }
            else
            {
                const int along = t - (upright ? pz : px);
                keep = along % s == 0;
                if (!keep && s >= 2)
                {
                    // The two cells this stretch of the side lies between.
                    const int start = (upright ? pz : px) + along / s * s;
                    for (int side = -1; side <= 0 && !keep; ++side)
                    {
                        const int cell = line + side * s;
                        if (cell >= low && cell < low + chunkCells)
                        {
                            keep = upright ? split(cell, start, s) : split(start, cell, s);
                        }
                    }
                }
            }
            if (keep)
            {
                emit(x, z);
            }
        }
    };
    const auto corner = [n](int x, int z) { return static_cast<uint32_t>(z * n + x); };
    // Two triangles, split along the diagonal that follows the ground best,
    // so ridges and gullies are not cut across.
    const auto quad = [&](int x, int z, int q, auto&& triangle)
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
    struct Point
    {
        int x;
        int z;
    };
    // The corners round a shape whose own corners are `joints`, in the turn
    // of a cell's (x, z), (x, z + q), (x + q, z + q), (x + q, z).
    constexpr int kMostRound = 4 * ((kMaxResolution - 1) / kMaxChunksAcross) + 16;
    uint32_t round[kMostRound];
    const auto walk = [&](const Point* joints, int count, int s, int px, int pz)
    {
        int corners = 0;
        for (int j = 0; j < count; ++j)
        {
            const Point& a = joints[j];
            const Point& b = joints[(j + 1) % count];
            round[corners++] = corner(a.x, a.z);
            between(a.x, a.z, b.x, b.z, s, px, pz, [&](int x, int z) { round[corners++] = corner(x, z); });
        }
        return corners;
    };
    // A piece's side: 0 the near (z0), 1 the far, 2 the left (x0), 3 the
    // right. `u` runs along it and `v` into the piece.
    const auto sideLine = [&](int side, int px, int pz)
    {
        return side == 0 ? pz : side == 1 ? pz + chunkCells : side == 2 ? px : px + chunkCells;
    };
    const auto sidePoint = [&](int side, int px, int pz, int u, int v)
    {
        switch (side)
        {
            case 0: return Point{ px + u, pz + v };
            case 1: return Point{ px + u, pz + chunkCells - v };
            case 2: return Point{ px + v, pz + u };
            default: return Point{ px + chunkCells - v, pz + u };
        }
    };
    // Whether the stretch of a piece's side from `u` keeps no corner inside
    // it: the line is shared, and neither piece beside it has a hole.
    const auto coarseStretch = [&](int side, int px, int pz, int u)
    {
        const int line = sideLine(side, px, pz);
        return sharedLine(line) && !fineStretch(side >= 2, line, (side >= 2 ? pz : px) + u);
    };
    // Every triangle of the piece at (px, pz) at the level of cells of `s`.
    const auto piece = [&](int px, int pz, int s, auto&& triangle)
    {
        const auto fanFrom = [&](uint32_t from, int first, int corners)
        {
            for (int i = first; i + 1 < corners; ++i)
            {
                triangle(from, round[i], round[i + 1]);
            }
        };
        // Cells finer than the edge step have corners the line does not
        // keep, so along it they are drawn as strips.
        const bool strips = s < edgeStep;
        const auto inStrip = [&](int x, int z)
        {
            return strips && ((z == pz && coarseStretch(0, px, pz, x - px)) ||
                              (z + s == pz + chunkCells && coarseStretch(1, px, pz, x - px)) ||
                              (x == px && coarseStretch(2, px, pz, z - pz)) ||
                              (x + s == px + chunkCells && coarseStretch(3, px, pz, z - pz)));
        };
        for (int z = pz; z < pz + chunkCells; z += s)
        {
            for (int x = px; x < px + chunkCells; x += s)
            {
                const int in = holesIn(x, z, s);
                if (in == 0)
                {
                    if (inStrip(x, z))
                    {
                        continue;
                    }
                    const Point joints[4] = { { x, z }, { x, z + s }, { x + s, z + s }, { x + s, z } };
                    const int corners = walk(joints, 4, s, px, pz);
                    if (corners == 4)
                    {
                        quad(x, z, s, triangle);
                    }
                    else
                    {
                        // A fan from its middle round all of them.
                        const uint32_t middle = corner(x + s / 2, z + s / 2);
                        fanFrom(middle, 0, corners);
                        triangle(middle, round[corners - 1], round[0]);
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
                                quad(fx, fz, 1, triangle);
                            }
                        }
                    }
                }
            }
        }
        if (!strips)
        {
            return;
        }
        // A strip: the cells along one stretch of a line, a fan from a corner
        // the line keeps. Where two such stretches meet at the piece's
        // corner, the two strips as one, round the corner.
        const int last = chunkCells - edgeStep;
        // The piece's corners: the two sides that meet at each.
        const int cornerSides[4][2] = { { 0, 2 }, { 0, 3 }, { 1, 2 }, { 1, 3 } };
        bool rounded[4][2] = {};  // [side][its first or last stretch]: drawn round a corner
        for (int c = 0; c < 4; ++c)
        {
            const int a = cornerSides[c][0];
            const int b = cornerSides[c][1];
            const bool aLast = b == 3;
            const bool bLast = a == 1;
            if (!coarseStretch(a, px, pz, aLast ? last : 0) || !coarseStretch(b, px, pz, bLast ? last : 0))
            {
                continue;
            }
            rounded[a][aLast ? 1 : 0] = true;
            rounded[b][bLast ? 1 : 0] = true;
            // In side a's u and v, u from the corner: the corner, along b's
            // line, in, back along the cells' inner sides, out along a's.
            const int e = edgeStep;
            const int local[6][2] = { { 0, 0 }, { 0, e }, { s, e }, { s, s }, { e, s }, { e, 0 } };
            // Mirrored once (the corner at the side's far end, or the far
            // side), the shape turns the other way round: walked backwards.
            const bool mirrored = aLast != (a == 1);
            Point joints[6];
            for (int j = 0; j < 6; ++j)
            {
                const int from = j == 0 || !mirrored ? j : 6 - j;
                const int u = aLast ? chunkCells - local[from][0] : local[from][0];
                joints[j] = sidePoint(a, px, pz, u, local[from][1]);
            }
            const int corners = walk(joints, 6, s, px, pz);
            fanFrom(round[0], 1, corners);
        }
        for (int side = 0; side < 4; ++side)
        {
            for (int u = 0; u < chunkCells; u += edgeStep)
            {
                if (!coarseStretch(side, px, pz, u) || (u == 0 && rounded[side][0]) || (u == last && rounded[side][1]))
                {
                    continue;
                }
                // The near and the right side turn as x and z do; the others the other way.
                const bool mirrored = side == 1 || side == 2;
                const int local[4][2] = { { u, 0 }, { u, s }, { u + edgeStep, s }, { u + edgeStep, 0 } };
                // A fan from one end of the stretch passes by any corner
                // between on the two sides that start there: from the end
                // where there is none.
                for (int attempt = 0; attempt < 2; ++attempt)
                {
                    Point joints[4];
                    for (int j = 0; j < 4; ++j)
                    {
                        const int turn = mirrored ? (4 - j) % 4 : j;
                        const int from = attempt == 0 ? turn : (turn + 3) % 4;
                        joints[j] = sidePoint(side, px, pz, local[from][0], local[from][1]);
                    }
                    int passed = 0;
                    between(joints[0].x, joints[0].z, joints[1].x, joints[1].z, s, px, pz, [&](int, int) { ++passed; });
                    between(joints[3].x, joints[3].z, joints[0].x, joints[0].z, s, px, pz, [&](int, int) { ++passed; });
                    if (passed == 0 || attempt == 1)
                    {
                        const int corners = walk(joints, 4, s, px, pz);
                        fanFrom(round[0], 1, corners);
                        break;
                    }
                }
            }
        }
    };
    size_t indexTotal = 0;
    for (int level = 0; level < levels; ++level)
    {
        for (int cz = 0; cz < across; ++cz)
        {
            for (int cx = 0; cx < across; ++cx)
            {
                piece(cx * chunkCells, cz * chunkCells, 1 << level,
                      [&](uint32_t, uint32_t, uint32_t) { indexTotal += 3; });
            }
        }
    }
    if (!out.vertices.Allocate(gridCorners, Deki::Memory::External) ||
        !out.indices.Allocate(indexTotal, Deki::Memory::External) ||
        !out.chunks.Allocate(static_cast<size_t>(across) * across, Deki::Memory::External) ||
        !out.surface.Allocate(gridCorners * 4, Deki::Memory::External))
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
            VertexPNTCD& vertex = out.vertices[i];
            vertex.position = Vector3(wx - half, y, wz - half);
            vertex.normal = normal;
            // Where it is on the ground, 0 to 1 each way: where the terrain
            // shader reads the surface.
            vertex.u = static_cast<float>(x) / static_cast<float>(n - 1);
            vertex.v = static_cast<float>(z) / static_cast<float>(n - 1);
            vertex.color = Packed(255.0f * shade, 255.0f * shade, 255.0f * shade);
            // All of the first layer, until the ground is painted (PaintTerrainMesh).
            std::memset(vertex.data, 0, sizeof(vertex.data));
            vertex.data[0] = 255;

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
        }
    }

    // Each piece at each level.
    uint32_t* indices = out.indices.Data();
    size_t k = 0;
    for (int level = 0; level < levels; ++level)
    {
        for (int cz = 0; cz < across; ++cz)
        {
            for (int cx = 0; cx < across; ++cx)
            {
                TerrainChunk& chunk = out.chunks[static_cast<size_t>(cz) * across + cx];
                chunk.firstIndex[level] = static_cast<uint32_t>(k);
                piece(cx * chunkCells, cz * chunkCells, 1 << level,
                      [&](uint32_t a, uint32_t b, uint32_t c)
                      {
                          indices[k++] = a;
                          indices[k++] = b;
                          indices[k++] = c;
                      });
                chunk.indexCount[level] = static_cast<uint32_t>(k) - chunk.firstIndex[level];
            }
        }
    }

    // Each piece's bounds.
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
            chunk.boundsMin = Vector3(static_cast<float>(cx * chunkCells) * step - half, lowest,
                                      static_cast<float>(cz * chunkCells) * step - half);
            chunk.boundsMax = Vector3(static_cast<float>((cx + 1) * chunkCells) * step - half, highest,
                                      static_cast<float>((cz + 1) * chunkCells) * step - half);
        }
    }
    out.boundsMin = low;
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
    Deki::Buffer<Deki3D::VertexPNTCD> packed;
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
