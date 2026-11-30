#pragma once

// What the terrain shader (assets/shaders/terrain.shader) reads, made when
// the terrain is baked: the ground map and the layers' grain
// (Material3D::shaderTextures).
//
// A terrain has layers, each a photo laid where it is painted. The ground
// map holds everything about the ground that does not change as it is
// looked at, worked out once rather than for every pixel of every frame: the
// colour all its layers mix to, its shade and which way it faces. Far off
// that is the whole of the ground; close by the shader adds each layer's
// grain over it, by how much of that layer lies there.
//
// The first four layers are the base: their weights ride in the ground
// map's spare channels and their grain is one image, a layer a channel, so
// four layers cost what one does. The grain is each photo's brightness
// against its own average: half way (128) is the photo's average, which the
// ground map's colour already holds, and far off, where the mipmaps blur it
// to half way, it adds nothing, so the far ground shows neither a seam nor
// the photos' repeats.

#include "DekiTerrainAPI.h"
#include "TerrainGenerator.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstdint>

namespace DekiTerrain
{

/// The layers whose weights and grain the ground map and one grain image
/// carry, a channel each.
constexpr int kBaseLayers = 4;
/// The most layers a terrain has: their colours all reach the ground map.
constexpr int kMaxTerrainLayers = 64;
/// The most masks a terrain has, and the longest a mask's name is, its end
/// counted.
constexpr int kMaxTerrainMasks = 16;
constexpr int kMaskNameChars = 32;
/// The ground map's two squares, side by side, this many texels a side: on
/// the left the colour, on the right which way the ground faces. Texel i of
/// a side is at i / (kGroundMapSide - 1) of the ground, as a corner's u is.
constexpr int kGroundMapSide = 1024;
constexpr int kGroundMapWidth = kGroundMapSide * 2;
constexpr int kGroundMapHeight = kGroundMapSide;
/// The grain, this many texels a side, whatever the photos' own sizes.
constexpr int kGroundPhotoSide = 512;
/// The colours in the ground map are its colour times its shade, which goes
/// up to this, divided by it.
constexpr float kGroundShadeRange = 1.25f;

/// A photo as it is stored: any size, any texel format but a palette.
struct GroundImage
{
    const uint8_t* pixels = nullptr;
    int32_t width = 0;
    int32_t height = 0;
    Deki3D::TexelFormat format = Deki3D::TexelFormat::RGBA8888;

    bool Valid() const { return pixels != nullptr && width > 0 && height > 0; }
};

/// A photo made ready for the shader: its grain, kGroundPhotoSide a side and
/// one byte a texel, each its brightness over the photo's average
/// brightness, halved; and the photo's average colour (0 to 1 a channel),
/// which the ground map lays far off.
struct GroundPhoto
{
    Deki::Buffer<uint8_t> grain;
    float average[3] = { 0.5f, 0.5f, 0.5f };
};

/// `photo` as GroundPhoto says. False, with a log line, when it is missing or
/// there is no memory for it.
DEKI_TERRAIN_API bool BuildGroundPhoto(const GroundImage& photo, GroundPhoto& out);

/// The first kBaseLayers photos' grain in one RGBA8888 image,
/// kGroundPhotoSide a side, a layer a channel. A layer past `count`, or a
/// photo without grain, is half way: no grain. False, with a log line, when
/// there is no memory for it.
DEKI_TERRAIN_API bool BuildGroundGrain(const GroundPhoto* photos, int count, Deki::Buffer<uint8_t>& out);

/// What the ground map is made from.
struct GroundMapSpec
{
    // TerrainMesh::surface: four bytes a corner, `surfaceResolution` to a side.
    const uint8_t* surface = nullptr;
    int32_t surfaceResolution = 0;
    // How much of each layer lies where: `layerCount` bytes a texel, texel
    // after texel, `weightSide` a side. Texel i of a side is at
    // i / (weightSide - 1) of the ground. A texel's layers are read as their
    // shares of its sum; one with none is the first layer.
    const uint8_t* weights = nullptr;
    int32_t weightSide = 0;
    int32_t layerCount = 1;
    // Each layer's photo's average (GroundPhoto::average), its colour far
    // off; layerCount of them.
    const float (*average)[3] = nullptr;
    // Height blending. 0 mixes layers smoothly where they meet. Up to 1,
    // the layer whose photo stands higher there wins (its grain read as
    // height: light is high), so grass creeps into the cracks of rock and
    // layers meet along a ragged edge rather than a fade. It needs each
    // layer's photo (layerCount of them; one without grain is level), the
    // ground's size and how much of it a photo spans, both in metres.
    float heightBlend = 0.0f;
    const GroundPhoto* photos = nullptr;
    float size = 0.0f;
    float photoSpan = 6.0f;
    // The ground's heights in metres, one a corner, `surfaceResolution` to
    // a side as the surface is: with them and the size, steep ground gets
    // the crags and ledges of rock (the map's finer normal and its colour),
    // which a mesh of the ground is too coarse to have. Null for none.
    const float* heights = nullptr;
    // How strong the ground's patches of lighter and darker, drier and
    // lusher are, and how far steep ground's crags stand out: 1 as a field
    // and a rock face have them, 0 for none, up to 2.
    float patches = 1.0f;
    float crags = 1.0f;
};

/// `share` (spec.layerCount of them, adding up to 1) blended by height at
/// (u, v) of the ground, as GroundMapSpec::heightBlend says; as it was
/// where the spec blends smoothly. Exposed for its test.
class DEKI_TERRAIN_API HeightBlend
{
public:
    /// Reads the photos' grain down to the ground map's texel, once.
    explicit HeightBlend(const GroundMapSpec& spec);
    bool Blends() const { return m_Depth > 0.0f; }
    void Apply(float u, float v, float* share) const;

private:
    float HeightAt(int layer, float u, float v) const;

    Deki::Buffer<uint8_t> m_Heights;  // m_Layers images of m_Side a side
    int m_Layers = 0;
    int m_Side = 0;
    float m_Repeats = 1.0f;  // photos across the ground
    float m_Depth = 0.0f;
};

/// Past the base, each texel's two strongest layers, for the grain: RGBA8888,
/// `spec.weightSide` a side, red the strongest's number, green the next's
/// (the strongest again where it is alone), blue how much of the two is the
/// next (0 to 255), alpha the one of the two a shader reading a single grain
/// takes, each as often as its share (an ordered dither across the texels;
/// a terrain baked before this has 255 there).
/// Read texel by texel, not between: numbers do not blend. Texel i holds the weights nearest (i + 0.5) / side of the
/// ground, so a shader reads it at the ground's u and v as they are. False
/// when there are no weights or no memory for it.
DEKI_TERRAIN_API bool BuildLayerIndex(const GroundMapSpec& spec, Deki::Buffer<uint8_t>& out);

/// Every layer's grain, a layer an image, `count` images of
/// kGroundPhotoSide a side one below the other, a byte a texel (ALPHA8): a
/// shader reads it as an array, a layer by its number. A photo without
/// grain is half way. False when there is no memory for it.
DEKI_TERRAIN_API bool BuildGrainArray(const GroundPhoto* photos, int count, Deki::Buffer<uint8_t>& out);

/// The ground map, RGBA8888, kGroundMapWidth by kGroundMapHeight. On the left
/// the colour every layer mixes to times the ground's shade (over
/// kGroundShadeRange), and layer 1's share; on the right the ground's
/// normal's x and z (-1 to 1 as 0 to 255), and layers 2 and 3's shares.
/// Layer 0 is the rest. False, with a log line, when there is no surface, no
/// weights or no memory for it.
DEKI_TERRAIN_API bool BuildGroundMap(const GroundMapSpec& spec, Deki::Buffer<uint8_t>& out);

/// `mesh`'s corners coloured as the ground map's left half, for drawing
/// without the terrain shader.
DEKI_TERRAIN_API void ColourTerrainMesh(const GroundMapSpec& spec, TerrainMesh& mesh);

/// Where layers lie by the lie of the ground, as the generator's ground was
/// coloured: a ground layer everywhere, patches of earth through it, rock
/// where it is steep, with a ragged edge, snow up high and sand at the shore.
/// Each says the layer it lays; -1 for none.
struct PaintRules
{
    int32_t seed = 7;
    float snowLine = 0.62f;  // of the height, where snow lies above; 0: none
    float shoreLine = 0.0f;  // of the height, where sand lies below; 0: none
    float bareEarth = 0.0f;  // more or less earth, -1 to 1
    int8_t ground = 0;
    int8_t earth = 1;
    int8_t rock = 2;
    int8_t snow = 3;
    int8_t sand = -1;  // none: sand is earth

    bool operator==(const PaintRules&) const = default;
};

/// Weights as GroundMapSpec has them, `layerCount` a texel and `side` a
/// side, laid by `rules` over `heights` (0 to `height`) and `mesh`'s surface.
/// A rule whose layer is missing or past the count lays its share on the
/// ground layer. False when there is no memory for them.
DEKI_TERRAIN_API bool PaintByRules(const PaintRules& rules, const TerrainHeights& heights, float height,
                                   const TerrainMesh& mesh, int32_t layerCount, int32_t side,
                                   Deki::Buffer<uint8_t>& out);

}  // namespace DekiTerrain
