#pragma once

// The equations of the ground, each as the method it comes from gives it, so
// the generator, the bake and their tests share one statement of them: the
// noise its heights are made of (Perlin's gradient noise, Musgrave's ridged
// multifractal, Quilez's domain warping) and how they are shaped; the
// droplets that wear it (Hans Theobald Beyer's hydraulic erosion); the cone
// and dome its peaks are worn to; which way it faces and how much light its
// hollows and the sky leave it; how far a coarser level strays and when it
// is fine enough; and how its layers are laid, mixed and coloured. How the
// ground is cut into pieces, packed and stored is the package's.
//
// Lengths are in the object's units (metres for the bake's), slopes as rise
// over run, `u` and `v` 0 to 1 across the ground, and a share 0 to 1.

#include <deki/Vector.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace DekiTerrain::Equations
{

constexpr float kTwoPi = 6.2831853f;

/// Hermite's smoothstep: 0 below `edge0`, 1 above `edge1`, and between them
/// 3t^2 - 2t^3 of the way t from one to the other.
inline float SmoothStep(float edge0, float edge1, float v)
{
    const float t = std::clamp((v - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// What is left of `v` past the whole number below it.
inline float Frac(float v)
{
    return v - std::floor(v);
}

/// 0 to 1 as a byte, to the nearest.
inline uint8_t Byte(float v)
{
    return static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
}

/// Rise over run as the sine of its angle: s / sqrt(1 + s^2).
inline float SineOfSlope(float slope)
{
    return slope / std::sqrt(1.0f + slope * slope);
}

// ---------------------------------------------------------------------------
// The heights: noise, and how it is shaped.
// ---------------------------------------------------------------------------

/// A number from 0 up to 1 for three whole numbers, the same every time: the
/// lattice's own chance, a multiplicative hash of the three.
inline float Roll(int a, int b, int c)
{
    uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u +
                 static_cast<uint32_t>(c) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFF) / 16777216.0f;
}

/// Perlin's improved fade: 6t^5 - 15t^4 + 10t^3, flat at both ends.
inline float Fade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

/// Gradient noise (Perlin's), about -1 to 1: at each lattice corner a
/// gradient at an angle Roll * 2pi, dotted with the way to (x, y), the four
/// faded together, and scaled by sqrt 2 (1.4142).
inline float Perlin(float x, float y, int seed)
{
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const auto corner = [seed](int cx, int cy, float dx, float dy)
    {
        const float angle = Roll(cx, cy, seed + 7777) * kTwoPi;
        return std::cos(angle) * dx + std::sin(angle) * dy;
    };
    const float ux = Fade(fx);
    const float uy = Fade(fy);
    const float a = corner(ix, iy, fx, fy);
    const float b = corner(ix + 1, iy, fx - 1.0f, fy);
    const float c = corner(ix, iy + 1, fx, fy - 1.0f);
    const float d = corner(ix + 1, iy + 1, fx - 1.0f, fy - 1.0f);
    const float low = a + (b - a) * ux;
    const float high = c + (d - c) * ux;
    return (low + (high - low) * uy) * 1.4142f;
}

/// Octaves of gradient noise, each half the one before, and each at twice
/// the frequency, turned (1.6, -1.2; 1.2, 1.6, about 37 degrees) and moved,
/// so none lines up with another or with the axes.
inline float Fractal(float x, float y, int octaves, int seed)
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

/// Musgrave's ridged multifractal: each octave (1 - |noise|)^2, weighted by
/// the one before it times 1.8, held to 0 to 1, so detail gathers on the
/// ridges and the valleys stay smooth. Each octave half the one before, at
/// twice the frequency, turned (1.68, -1.26; 1.26, 1.68) and moved.
inline float Ridged(float x, float y, int octaves, int seed)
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

/// Only the octaves a grid of `corners` to a side can show, `features`
/// across it: each is half the size of the one before, and none finer than
/// about three cells. 1 + log2(cells a feature / 3), 1 to 8.
inline int OctavesShown(int corners, float features)
{
    const float cellsPerFeature = static_cast<float>(corners - 1) / features;
    return std::clamp(static_cast<int>(std::log2(std::max(cellsPerFeature / 3.0f, 1.0f))) + 1, 1, 8);
}

/// Ridged ranges over rolling hills: `mountains` of the ranges, and the
/// hills at 0.35 of their height, up to 0.6 with no mountains.
inline float RangesOverHills(float ridge, float hills, float mountains)
{
    return ridge * mountains + hills * (0.35f + 0.25f * (1.0f - mountains));
}

/// The ground before it is shaped, at (u, v) (features across it): the
/// ranges at a place moved by a warp of the ground itself (Quilez), `warp`
/// of four octaves of noise at 0.7 of the frequency, over hills of half as
/// many octaves as the ranges less one, at twice it, warped half as far.
inline float UnshapedHeight(float u, float v, float mountains, float warp, int octaves, int seed)
{
    const float wx = Fractal(u * 0.7f + 1.7f, v * 0.7f + 9.2f, 4, seed + 300) * warp;
    const float wz = Fractal(u * 0.7f + 8.3f, v * 0.7f + 2.8f, 4, seed + 400) * warp;
    const float ridge = Ridged(u + wx, v + wz, octaves, seed);
    const float hills =
        Fractal(u * 2.0f + 3.1f + wx * 0.5f, v * 2.0f + wz * 0.5f, std::max(octaves - 1, 1), seed + 100) * 0.5f + 0.5f;
    return RangesOverHills(ridge, hills, mountains);
}

/// The ground from 0 to 1 over its `spread` from its `lowest`, then to the
/// power 1.6, so low ground spreads into wide valleys and only the high
/// ground rises steeply.
inline float Valleys(float value, float lowest, float spread)
{
    return std::pow((value - lowest) / spread, 1.6f);
}

/// The ground from 0 to `height` again, over its `spread` from its `lowest`.
inline float Rescaled(float value, float lowest, float spread, float height)
{
    return (value - lowest) / spread * height;
}

/// The heights between the corners, a cell's corners a b (along x) over c d,
/// `fx` and `fz` of the way across it: along x, then along z.
inline float HeightBetween(float a, float b, float c, float d, float fx, float fz)
{
    return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}

// ---------------------------------------------------------------------------
// Hydraulic erosion (Beyer): droplets that run downhill.
// ---------------------------------------------------------------------------

/// The slope of a cell, in erosion's units, on the ground its constants were
/// found on (1024 cells across 2048 units, 340 high, scaled by 4/340): water
/// wears ground of this steepness as Beyer's numbers expect.
constexpr float kErosionSlope = 4.0f / 340.0f * 2.0f;

/// How many droplets wear a ground of `corners` to a side: `erosion` of its
/// heights, none below 0.
inline int Droplets(float erosion, int corners)
{
    return static_cast<int>(std::max(erosion, 0.0f) * static_cast<float>(corners * corners));
}

/// What a ground of `corners` to a side across `size` is scaled by for its
/// cells to slope as erosion's constants expect, so it wears the same at any
/// resolution, size and height: kErosionSlope * (corners - 1) / size.
inline float ErosionScale(int corners, float size)
{
    return kErosionSlope * static_cast<float>(corners - 1) / size;
}

/// How much of its wear a corner `fromEdge` corners from the ground's edge
/// keeps: none within 2, all from 8, and between them a straight line;
/// droplets that run off the edge would dig holes along it.
inline float EdgeKeep(int fromEdge)
{
    return std::clamp(static_cast<float>(fromEdge - 2) / 6.0f, 0.0f, 1.0f);
}

/// A droplet takes soil from the corners within `radius` of it, each by
/// 1 - d / radius at a distance d (before they are made to add up to 1).
inline float BrushWeight(float distance, int radius)
{
    return 1.0f - distance / radius;
}

/// The height `fx` and `fy` of the way across a cell of corners nw ne (along
/// x) over sw se, and its slope there, `gx` and `gy`: between the corners.
inline float HeightAndSlope(float nw, float ne, float sw, float se, float fx, float fy, float& gx, float& gy)
{
    gx = (ne - nw) * (1.0f - fy) + (se - sw) * fy;
    gy = (sw - nw) * (1.0f - fx) + (se - ne) * fx;
    return nw * (1.0f - fx) * (1.0f - fy) + ne * fx * (1.0f - fy) + sw * (1.0f - fx) * fy + se * fx * fy;
}

/// A droplet's way on, one axis of it: 0.05 of the way it went (its
/// inertia) and 0.95 of the way down the slope.
inline float DropletHeading(float heading, float slope)
{
    return heading * 0.05f - slope * 0.95f;
}

/// How much soil a droplet can carry: -dh * speed * water * 4, its drop
/// `dh` (negative going down) times its speed and water, but never less
/// than 0.01, so it lays down on flat ground.
inline float Capacity(float dh, float speed, float water)
{
    return std::max(-dh * speed * water * 4.0f, 0.01f);
}

/// Whether a droplet lays soil down: going uphill, or carrying more than it
/// can.
inline bool Deposits(float sediment, float capacity, float dh)
{
    return sediment > capacity || dh > 0.0f;
}

/// How much it lays down: uphill, enough to fill what it climbed (or all it
/// has); else 0.3 of what it carries past its capacity.
inline float Laid(float dh, float sediment, float capacity)
{
    return dh > 0.0f ? std::min(dh, sediment) : (sediment - capacity) * 0.3f;
}

/// How much it takes, going down with room to carry: 0.3 of its room, but
/// no more than it dropped, so it digs no pit.
inline float Taken(float dh, float sediment, float capacity)
{
    return std::min((capacity - sediment) * 0.3f, -dh);
}

/// How much it takes from a corner its brush gives `weight` of `taken`:
/// never more than is there.
inline float TakenFrom(float height, float taken, float weight)
{
    return std::min(height, taken * weight);
}

/// Its speed after a drop of `dh`: v' = sqrt(v^2 - 4 dh), as a body
/// falling gains it, and never below 0.
inline float DropletSpeed(float speed, float dh)
{
    return std::sqrt(std::max(0.0f, speed * speed - dh * 4.0f));
}

/// Its water after a step: 1% of it dries.
inline float Evaporated(float water)
{
    return water * 0.99f;
}

// ---------------------------------------------------------------------------
// Peaks worn to a cone and a dome.
// ---------------------------------------------------------------------------

/// How far a cone of `steepest` degrees drops over a cell of `cell` along
/// an axis: tan(steepest) * cell.
inline float ConeStep(float steepest, float cell)
{
    return std::tan(steepest * 3.14159265f / 180.0f) * cell;
}

/// And to the corner diagonally across: sqrt 2 as far.
inline float ConeDiagonal(float side)
{
    return side * 1.41421356f;
}

/// A height lowered by the cone held point down on a neighbour `step` away:
/// no higher than it plus the drop.
inline float Lowered(float height, float neighbour, float step)
{
    return std::min(height, neighbour + step);
}

/// A height raised by the cone held point up on a neighbour: no lower than
/// it less the drop.
inline float Raised(float height, float neighbour, float step)
{
    return std::max(height, neighbour - step);
}

/// A dome of `radius` drops d^2 / (2 radius) at a distance d from its top:
/// this, the drop at one cell of `cell`.
inline float DomeFall(float cell, float radius)
{
    return cell * cell / (2.0f * radius);
}

/// The dome's drop `cells` cells from its top: the drop at one, by cells^2.
inline float DomeDrop(float fall, int cells)
{
    return fall * static_cast<float>(cells * cells);
}

/// How many cells out the dome can reach anything on ground `range` from
/// lowest to highest: past where it drops the whole range, nothing; one
/// more than sqrt(range / fall), no more than the ground's `corners` less one.
inline int DomeReach(float range, float fall, int corners)
{
    return std::min(corners - 1, static_cast<int>(std::sqrt(std::max(range, 0.0f) / fall)) + 1);
}

// ---------------------------------------------------------------------------
// Which way the ground faces, and its light.
// ---------------------------------------------------------------------------

/// A corner's normal from the heights either side of it, `hx` the rise from
/// x - 1 to x + 1 and `hz` from z - 1 to z + 1, corners `step` apart:
/// (-hx, 2 step, -hz), made of length 1.
inline Deki::Vector3 CornerNormal(float hx, float hz, float step)
{
    Deki::Vector3 normal(-hx, 2.0f * step, -hz);
    normal.Normalize();
    return normal;
}

/// How far a corner at `here` sits below the mean of the heights `around`
/// it, in cells of `step`, times 0.6: above 0 in a hollow, below on a
/// ridge, held to -1 to 1.
inline float Curvature(float around, float here, float step)
{
    return std::clamp((around - here) / step * 0.6f, -1.0f, 1.0f);
}

/// Hollows darker and ridges lighter: 1, less 0.25 in a hollow and more
/// 0.12 on a ridge, each smoothstepped by its curvature.
inline float CurvatureShade(float curvature)
{
    return 1.0f - 0.25f * SmoothStep(0.0f, 1.0f, curvature) + 0.12f * SmoothStep(0.0f, 1.0f, -curvature);
}

/// How far from a corner the sky is looked for, at the `k`th of its 12
/// steps, in cells: 1 + reach * k^2 / 144, closer together near it.
inline float SkyStep(float reach, int k)
{
    return 1.0f + reach * static_cast<float>(k * k) / 144.0f;
}

/// The sky a corner sees looking one way, 0 to 1, by the steepest rise of
/// the ground that way: 1 - sin of its angle.
inline float SkyOneWay(float steepest)
{
    return 1.0f - SineOfSlope(steepest);
}

/// The sky's light on a corner that sees `sky` of it: 0.55 + 0.45 sky, as a
/// terrain tool's ambient occlusion bakes it.
inline float SkyLight(float sky)
{
    return 0.55f + 0.45f * sky;
}

/// How far the horizon map looks on from `d` corners out: half a corner, or
/// a twentieth further, whichever is more; what is far off has to be large
/// to stand above the horizon.
inline float HorizonStep(float d)
{
    return std::max(0.5f, d * 0.05f);
}

// ---------------------------------------------------------------------------
// Levels of detail.
// ---------------------------------------------------------------------------

/// The height a coarser cell, corners a b (along x) over c d, draws `fx`
/// and `fz` of the way across it, which a corner it leaves out strays from.
inline float CoarseHeight(float a, float b, float c, float d, float fx, float fz)
{
    return (a * (1.0f - fx) + b * fx) * (1.0f - fz) + (c * (1.0f - fx) + d * fx) * fz;
}

/// The error, in pixels, a level may have on the screen: as asked, but not
/// below 0.01.
inline float AllowedError(float pixelError)
{
    return std::max(pixelError, 0.01f);
}

/// Whether a level whose ground strays `error` from the finest is fine
/// enough `distance` from the eye: error * pixelsAtOne / distance, the
/// pixels it strays on the screen, no more than `allowed`. Distance is
/// never taken below 1e-4.
inline bool CoarseEnough(float error, float pixelsAtOne, float allowed, float distance)
{
    return error * pixelsAtOne <= allowed * std::max(distance, 1e-4f);
}

// ---------------------------------------------------------------------------
// The bake's noise: value noise, for patches, crags and the layer pick.
// ---------------------------------------------------------------------------

/// A number from 0 up to 1 for a place, the same every time.
inline float Hash(float x, float y)
{
    x = Frac(x * 123.34f);
    y = Frac(y * 456.21f);
    const float d = x * (x + 45.32f) + y * (y + 45.32f);
    x += d;
    y += d;
    return Frac(x * y);
}

/// Value noise, 0 to 1: Hash at the lattice's corners, faded between them
/// as Perlin's is.
inline float Value(float x, float y)
{
    const float ix = std::floor(x);
    const float iy = std::floor(y);
    const float fx = x - ix;
    const float fy = y - iy;
    const float ux = Fade(fx);
    const float uy = Fade(fy);
    const float a = Hash(ix, iy);
    const float b = Hash(ix + 1.0f, iy);
    const float c = Hash(ix, iy + 1.0f);
    const float d = Hash(ix + 1.0f, iy + 1.0f);
    const float top = a + (b - a) * ux;
    const float bottom = c + (d - c) * ux;
    return top + (bottom - top) * uy;
}

/// Two octaves of it, 0.65 and 0.35, the second at 2.03 times the
/// frequency, turned (0.8, -0.6; 0.6, 0.8) and moved, so no square of its
/// grid shows.
inline float Noise(float x, float y)
{
    const float tx = 0.8f * x - 0.6f * y;
    const float ty = 0.6f * x + 0.8f * y;
    return Value(x, y) * 0.65f + Value(tx * 2.03f + 17.1f, ty * 2.03f + 17.1f) * 0.35f;
}

// ---------------------------------------------------------------------------
// Layers: their photos, their shares, their colour.
// ---------------------------------------------------------------------------

/// What a photo's channel is scaled by to lie against its `average` (0 to
/// 255), halved: 128 / average, so its average is 128 and twice that is
/// twice as light. 0 for a channel the photo has (next to) none of.
inline float DetailScale(double average)
{
    return average > 0.5 ? static_cast<float>(128.0 / average) : 0.0f;
}

/// A texel of the layer's texture: `value` by its channel's scale, or 128,
/// its average, where the photo has none of the channel.
inline float Detail(float value, float scale)
{
    return scale > 0.0f ? value * scale : 128.0f;
}

/// How bright a colour is (Rec. 601's luma): 0.299 r + 0.587 g + 0.114 b.
inline float Brightness(float r, float g, float b)
{
    return 0.299f * r + 0.587f * g + 0.114f * b;
}

/// Whether a photo's alpha is its height: it changes across the photo, by
/// more than one step from `lowest` to `highest`. Otherwise its brightness
/// stands in.
inline bool AlphaIsHeight(float lowest, float highest)
{
    return highest - lowest > 1.0f;
}

/// `layers` weights made each one's share of their sum, adding up to 1; with
/// none, all the first layer's.
inline void ToShares(float* share, int layers)
{
    float sum = 0.0f;
    for (int layer = 0; layer < layers; ++layer)
    {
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

/// `layers` shares as a byte each, adding up to 255: each to the nearest,
/// and what rounding leaves over or short to the strongest (the first of
/// them, where two are as strong).
inline void ShareBytes(const float* share, int layers, uint8_t* bytes)
{
    int strongest = 0;
    int given = 0;
    for (int layer = 0; layer < layers; ++layer)
    {
        bytes[layer] = Byte(share[layer]);
        given += bytes[layer];
        strongest = share[layer] > share[strongest] ? layer : strongest;
    }
    bytes[strongest] = static_cast<uint8_t>(std::clamp(static_cast<int>(bytes[strongest]) + 255 - given, 0, 255));
}

/// A colour channel of the layers mixed: each layer's colour by its share;
/// a layer with no colour is mid grey.
inline float Albedo(const float* share, const float (*colours)[3], int layers, int channel)
{
    float albedo = 0.0f;
    for (int layer = 0; layer < layers; ++layer)
    {
        albedo += share[layer] * (colours ? colours[layer][channel] : 0.5f);
    }
    return albedo;
}

/// The ground's patches: how far across the widest are, in metres, how much
/// lighter and darker they go, and how much drier and lusher.
constexpr float kPatchMetres = 85.0f;
constexpr float kPatchLight = 0.27f;
constexpr float kPatchDry = 0.12f;

/// The patches of lighter and darker at (mx, mz) metres, 0 to 1: noise
/// kPatchMetres across, 0.65 of it, and 0.27 of that across, 0.35.
inline float Patch(float mx, float mz)
{
    return Noise(mx / kPatchMetres, mz / kPatchMetres) * 0.65f +
           Noise(mx / (kPatchMetres * 0.27f) + 31.7f, mz / (kPatchMetres * 0.27f) + 11.3f) * 0.35f;
}

/// The patches of drier and lusher at (mx, mz) metres, 0 to 1: noise 1.6
/// times kPatchMetres across.
inline float Dryness(float mx, float mz)
{
    return Noise(mx / (kPatchMetres * 1.6f) + 57.1f, mz / (kPatchMetres * 1.6f) + 83.9f);
}

/// How much lighter a patch makes the ground: 1 + kPatchLight * strength *
/// (2 patch - 1), lighter or darker about 1.
inline float PatchLight(float patch, float strength)
{
    return 1.0f + kPatchLight * strength * (patch * 2.0f - 1.0f);
}

/// How much drier: kPatchDry * strength * (2 dryness - 1), lusher below 0.
inline float PatchDry(float dryness, float strength)
{
    return kPatchDry * strength * (dryness * 2.0f - 1.0f);
}

/// The tint of a patch, red green blue: its light, the red up by its
/// dryness, the green by 0.3 of it and the blue down by 1.4 of it, so dry is
/// yellower and lush bluer.
inline void PatchTint(float light, float dry, float tint[3])
{
    tint[0] = light * (1.0f + dry);
    tint[1] = light * (1.0f + dry * 0.3f);
    tint[2] = light * (1.0f - dry * 1.4f);
}

// ---------------------------------------------------------------------------
// The shape map: crags on steep ground, slopes worn by water.
// ---------------------------------------------------------------------------

/// Steep ground's crags: how thick a bed of the rock is and how far the rock
/// stands out, in metres, and how much its slope turns the map's normal.
constexpr float kBedMetres = 26.0f;
constexpr float kCragMetres = 2.2f;
constexpr float kCragTurn = 0.75f;

/// A normal's y from its x and z, for one of length 1: sqrt(1 - x^2 - z^2).
inline float NormalUp(float nx, float nz)
{
    return std::sqrt(std::max(1.0f - nx * nx - nz * nz, 0.0f));
}

/// How steep ground is for crags, 0 to 1, by its normal's `up`: from about
/// 30 degrees of slope (up 0.87), in full from 50 (up 0.64).
inline float Steepness(float up)
{
    return std::clamp((0.87f - up) / 0.23f, 0.0f, 1.0f);
}

/// Which bed of the rock a place `height` metres up at (mx, mz) is in, and
/// how far through it: its height in beds of kBedMetres, bent over tens of
/// metres (5 beds of noise 70 across) and broken up over a few (1.4 of noise
/// 17 across).
inline float Bed(float height, float mx, float mz)
{
    return height / kBedMetres + Noise(mx / 70.0f, mz / 70.0f) * 5.0f +
           Noise(mx / 17.0f + 5.3f, mz / 17.0f + 9.1f) * 1.4f;
}

/// A ledge, 0 to 1, `across` (0 to 1) a bed: its face rises in the bed's
/// first fifth, and it slopes back by 0.6 over the rest.
inline float Ledge(float across)
{
    return across < 0.2f ? across * 5.0f : 1.0f - (across - 0.2f) * 0.6f;
}

/// Lumps and gullies down a face at (mx, mz) metres, 0 to 1: noise 11
/// across, 0.65 of it, and 4.5 across, 0.35.
inline float Lump(float mx, float mz)
{
    return Noise(mx / 11.0f + 13.1f, mz / 11.0f + 71.3f) * 0.65f +
           Noise(mx / 4.5f + 3.7f, mz / 4.5f + 41.9f) * 0.35f;
}

/// How high the rock stands above the ground's smooth face, in metres:
/// kCragMetres by how steep it is and by `crags`, of 0.35 ledge and 0.65
/// lump.
inline float CragHeight(float steep, float crags, float ledge, float lump)
{
    return steep * kCragMetres * crags * (ledge * 0.35f + lump * 0.65f);
}

/// A normal's x or z turned by the crags' slope `g` (rise over run) there:
/// less kCragTurn of it, held to -0.98 to 0.98.
inline float CragTurned(float n, float g)
{
    return std::clamp(n - g * kCragTurn, -0.98f, 0.98f);
}

/// The crags' light: lighter where the rock stands above what is `round`
/// it, darker below, 0.9 per kCragMetres.
inline float CragShade(float here, float round)
{
    return 1.0f + (here - round) / kCragMetres * 0.9f;
}

/// Worn slopes: how rough the heights are made first, in metres, so the
/// water finds ways of its own down them; how many droplets wear them, a
/// texel each at gullies 1; how much darker a gully is and how much lighter
/// a crest.
constexpr float kRoughMetres = 2.5f;
constexpr float kWornDroplets = 0.6f;
constexpr float kGullyDark = 0.22f;
constexpr float kCrestLight = 0.1f;

/// Catmull-Rom's spline through b and c, `t` of the way from b, by a and d
/// either side: b + t/2 (c - a + t (2a - 5b + 4c - d + t (3 (b - c) + d - a))).
inline float CatmullRom(float a, float b, float c, float d, float t)
{
    return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
}

/// How rough the heights are made at (mx, mz) metres, -0.7 to 0.7 or so:
/// noise 28 across less a half, and 0.4 of noise 10 across less a half.
inline float Roughness(float mx, float mz)
{
    return (Noise(mx / 28.0f + 7.7f, mz / 28.0f + 3.1f) - 0.5f) +
           (Noise(mx / 10.0f + 1.3f, mz / 10.0f + 9.9f) - 0.5f) * 0.4f;
}

/// How many droplets wear `texels` texels: kWornDroplets a texel at
/// gullies 1, no more than at 2.
inline int WornDroplets(float gullies, size_t texels)
{
    return static_cast<int>(std::min(gullies, 2.0f) * kWornDroplets * static_cast<float>(texels));
}

/// A place's normal's x and z from heights `spacing` apart either side of
/// it (`behind` and `ahead` along z): the slope g = (right - left) / 2
/// spacing each way, and n = -g /
/// sqrt(gx^2 + gz^2 + 1).
inline void SlopeNormal(float left, float right, float behind, float ahead, float spacing, float& nx, float& nz)
{
    const float gx = (right - left) / (2.0f * spacing);
    const float gz = (ahead - behind) / (2.0f * spacing);
    const float length = std::sqrt(gx * gx + gz * gz + 1.0f);
    nx = -gx / length;
    nz = -gz / length;
}

/// How much of a hollow the water left at a place, in metres: what it took
/// there against what it took round it, 0.9 of it 2 texels round (`close`)
/// and 0.3 of it 5 round (`wide`). Above 0 in a gully, below on a crest.
inline float Hollow(float here, float close, float wide)
{
    return (close - here) * 0.9f + (wide - here) * 0.3f;
}

/// A worn slope's light: 1, less kGullyDark in a gully 1.2 metres deep and
/// more kCrestLight on a crest a metre proud, smoothstepped, by `strength`.
inline float GullyShade(float hollow, float strength)
{
    const float dark = std::clamp(hollow / 1.2f, 0.0f, 1.0f);
    const float light = std::clamp(-hollow, 0.0f, 1.0f);
    return 1.0f - kGullyDark * strength * dark * dark * (3.0f - 2.0f * dark) +
           kCrestLight * strength * light * light * (3.0f - 2.0f * light);
}

/// The layer pick of the texel `rank`th from the lowest of `count`: its
/// rank, as a share, so every value is as common as any other.
inline float PickValue(size_t rank, size_t count)
{
    return (static_cast<float>(rank) + 0.5f) / static_cast<float>(count);
}

// ---------------------------------------------------------------------------
// Where the rules lay the layers.
// ---------------------------------------------------------------------------

/// Rock where it is steep: from a slope (1 - the normal's up) of 0.22 to
/// 0.38, smoothstepped, its edge made ragged by 0.12 of `fine` noise.
inline float RockShare(float slope, float fine)
{
    return SmoothStep(0.22f, 0.38f, slope + (fine - 0.5f) * 0.12f);
}

/// Snow above the snow line (of the height), over 0.06 of it, its edge
/// waved by 0.1 of `broad` noise; none on a slope from 0.42 to 0.62, where
/// it would slide. None with no snow line.
inline float SnowShare(float snowLine, float here, float broad, float slope)
{
    return snowLine > 0.0f
               ? SmoothStep(snowLine, snowLine + 0.06f, here + (broad - 0.5f) * 0.1f) *
                     (1.0f - SmoothStep(0.42f, 0.62f, slope))
               : 0.0f;
}

/// Sand below the shore line (of the height), fading out over `width` above
/// it (never less than 0.001), its edge waved by 0.01 of `fine` noise. None
/// with no shore line.
inline float SandShare(float shoreLine, float width, float here, float fine)
{
    return shoreLine > 0.0f
               ? 1.0f - SmoothStep(shoreLine, shoreLine + std::max(width, 0.001f), here + (fine - 0.5f) * 0.01f)
               : 0.0f;
}

/// Patches of earth through the ground: where 0.65 of `broad` noise and
/// 0.35 of `fine`, more by 0.3 of `bareEarth`, are from 0.62 to 0.8.
inline float EarthShare(float broad, float fine, float bareEarth)
{
    return SmoothStep(0.62f, 0.8f, broad * 0.65f + fine * 0.35f + bareEarth * 0.3f);
}

/// Each rule's share of a place, adding up to 1: earth and sand over the
/// ground, rock over them, snow over all.
struct RuleShares
{
    float ground;
    float earth;
    float sand;
    float rock;
    float snow;
};

inline RuleShares LayRules(float rock, float snow, float sand, float earth)
{
    const float open = (1.0f - rock) * (1.0f - snow);
    return RuleShares{ (1.0f - earth) * (1.0f - sand) * open, earth * (1.0f - sand) * open, sand * open,
                       rock * (1.0f - snow), snow };
}

/// The layer a rule's share goes to, of `layerCount`: its own, or, with
/// none or one past the count, `instead`, and that failing, the first.
inline int8_t RuleLayer(int8_t layer, int8_t instead, int32_t layerCount)
{
    const auto valid = [&](int8_t l) { return l >= 0 && l < layerCount; };
    return valid(layer) ? layer : (valid(instead) ? instead : 0);
}

}  // namespace DekiTerrain::Equations
