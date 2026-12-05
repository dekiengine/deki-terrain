#pragma once

// What a terrain bakes besides its mesh: the shape map a shader lights the
// ground by, the horizon map it shadows the ground by, and each corner's
// paint.
//
// A terrain has layers, each painted where it lies. A corner of the mesh
// carries how much of each layer lies there (VertexLayout::dataOffset, the
// shader's f.data0 and f.data1, a byte a layer) and the colour its layers
// mix to (the vertex colour, for drawing without a shader). Each layer's
// photo goes to the Mesh's shader as it is, in one array (the layer
// textures); how it draws them is the shader's.
//
// The shape map is the ground's shape finer than a piece of the mesh drawn
// far off has it: which way the ground faces and how much of the sky's light
// its hollows keep from it. Read by a shader for its light, it lights the
// ground the same whatever level of detail draws it.

#include "DekiTerrainAPI.h"
#include "TerrainGenerator.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstdint>

namespace DekiTerrain
{

/// The most layers a terrain has: a byte each in a corner's eight
/// (Deki3D::VertexPNTCD::data).
constexpr int kMaxTerrainLayers = 8;

/// The most a corner of the ground's coat (TerrainComponent::CoatCorner) is
/// told to be over the ground, in the terrain's units: what its byte's 255
/// stands for. As terrain.shader's kCoatAbove.
constexpr float kCoatAbove = 2.0f;

/// terrain.shader's uVariant: 0 to 2 are a Terrain's Detail, and each one
/// over 2 is Detail High with its relief drawn to kReliefStep metres more
/// from the eye and no further.
constexpr float kReliefStep = 3.0f;
constexpr int kMostReliefSteps = 13;

/// terrain.shader's uVariant for a terrain whose Detail is `detail` (0 Low,
/// 1 Medium, 2 High), less what a build leaves out (TerrainProjectSettings):
/// without `photos` it is Low, without `relief` Medium at most, and a
/// `reliefDistance` over 0 draws the relief no further from the eye than
/// that, in metres, to the nearest step.
DEKI_TERRAIN_API uint8_t GroundVariant(int detail, bool photos, bool relief, float reliefDistance);

/// The most masks a terrain has, and the longest a mask's name is, its end
/// counted.
constexpr int kMaxTerrainMasks = 16;
constexpr int kMaskNameChars = 32;
/// The shape map, this many texels a side. Texel i of a side is at
/// i / (kShapeMapSide - 1) of the ground, as a corner's u is.
constexpr int kShapeMapSide = 1024;
/// The shade in the shape map and the corners' colours goes up to this; the
/// map holds it divided by it.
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

/// `photo`'s average colour, 0 to 1 a channel: a layer's colour, which the
/// corners it lies on mix to. False, and mid grey, when it is missing.
DEKI_TERRAIN_API bool AverageColour(const GroundImage& photo, float rgb[3]);

/// Each layer's photo in the layer textures, this many texels a side.
constexpr int kLayerTextureSide = 512;

/// The layers' photos for a shader to draw each layer by: `count` images of
/// kLayerTextureSide a side, RGBA8888, one below the other, which a shader
/// reads as an array, a layer by its number. Each is its photo against the
/// photo's own average colour, halved: 128 where it is its average, 255
/// where it is twice as light. The corners' colour already has each layer's
/// average, with the ground's patches and shade, so twice this times it is
/// the photo again, patches and shade and all. The alpha is the layer's
/// height, 0 its lowest and 255 its highest, which the relief is lit from:
/// the photo's own alpha when it changes across the photo, or else how
/// bright the photo is there, which is right only for a photo with no light
/// of its own in it. A missing photo is 128 all over: its corners' colour,
/// and flat. False, with a log line, when there is no memory for them.
DEKI_TERRAIN_API bool BuildLayerTextures(const GroundImage* photos, int count, Deki::Buffer<uint8_t>& out);

/// What a terrain's paint and shape map are made from.
struct GroundSpec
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
    // Each layer's colour (AverageColour), 0 to 1 a channel; layerCount of
    // them.
    const float (*colours)[3] = nullptr;
    // The ground's size in metres, its heights in metres, one a corner,
    // `surfaceResolution` to a side as the surface is: with them steep ground
    // gets the crags and ledges of rock in the shape map, which a mesh of the
    // ground is too coarse to have. Null for none.
    float size = 0.0f;
    const float* heights = nullptr;
    // How strong the ground's patches of lighter and darker, drier and
    // lusher are (in the corners' colours), and how far steep ground's crags
    // stand out (in the shape map): 1 as a field and a rock face have them,
    // 0 for none, up to 2.
    float patches = 1.0f;
    float crags = 1.0f;
    // How worn the slopes are by water, in the shape map: the heights worn
    // again by droplets at the map's finer spacing, its gullies and the
    // ridges between them turning its normal, its hollows darker and its
    // crests lighter. The mesh keeps its own heights. 0 for none, up to 2.
    // Needs `heights`.
    float gullies = 0.0f;
};

/// A corner's paint, as LayersAt and ColourAt read it: its colour
/// (0xAABBGGRR, its layers mixed, with the ground's patches and shade) and a
/// byte a layer, adding up to 255; those past the terrain's layers are 0.
struct TerrainCorner
{
    uint32_t colour = 0xFF808080u;
    uint8_t layers[kMaxTerrainLayers] = {};
};

/// The shape map, RGBA8888, kShapeMapSide a side: the ground's normal's x
/// and z (-1 to 1 as 0 to 255, rg), how much its crags' hollows darken it
/// and their lips lighten it over kGroundShadeRange (b: 1 / 1.25 where it
/// has none; the corners' colours have the rest of its shade), and the
/// layer pick (a): smooth noise in blobs a few metres across, each value as
/// common as any other, for a shader to choose one layer by, where several
/// lie, by their shares.
/// False, with a log line, when there is no surface or no memory for it.
DEKI_TERRAIN_API bool BuildShapeMap(const GroundSpec& spec, Deki::Buffer<uint8_t>& out);

/// The horizon map, this many texels a side. Texel i of a side is at
/// i / (kHorizonMapSide - 1) of the ground, as a corner's u is.
constexpr int kHorizonMapSide = 512;

/// The horizon map, RGBA8888, kHorizonMapSide a side: how high the ground
/// round each place rises, looking along +x (r), +z (g), -x (b) and -z (a),
/// as the sine of the steepest angle up to it, 0 for none, stored as its
/// square root (0 to 1 as 0 to 255) so low horizons keep their detail. A
/// shader lights a place by a light only where the light stands above it,
/// so mountains cast their shadows at any distance for one read, and the
/// light can move. False, with a log line, when there are no heights or no
/// memory for it.
DEKI_TERRAIN_API bool BuildHorizonMap(const TerrainHeights& heights, Deki::Buffer<uint8_t>& out);

/// Paints `mesh`'s corners, a grid of them as BuildTerrainMesh makes it (not
/// packed yet): each one's layers into its data (VertexPNTCD::data, a byte a
/// layer) and their colour, with the ground's patches and shade, into its
/// colour. `corners`, when given, gets the same, a TerrainCorner a corner,
/// row by row. False when there are no weights or no memory for `corners`.
DEKI_TERRAIN_API bool PaintTerrainMesh(const GroundSpec& spec, TerrainMesh& mesh,
                                       Deki::Buffer<TerrainCorner>* corners = nullptr);

/// Where layers lie by the lie of the ground, as the generator's ground was
/// coloured: a ground layer everywhere, patches of earth through it, rock
/// where it is steep, with a ragged edge, snow up high and sand at the shore.
/// Each says the layer it lays; -1 for none.
struct PaintRules
{
    int32_t seed = 7;
    float snowLine = 0.62f;  // of the height, where snow lies above; 0: none
    float shoreLine = 0.0f;  // of the height, where sand lies below; 0: none
    float shoreWidth = 0.02f;  // of the height, how far above the shore line sand fades out
    float bareEarth = 0.0f;  // more or less earth, -1 to 1
    int8_t ground = 0;
    int8_t earth = 1;
    int8_t rock = 2;
    int8_t snow = 3;
    int8_t sand = -1;  // none: sand is earth

    bool operator==(const PaintRules&) const = default;
};

/// Weights as GroundSpec has them, `layerCount` a texel and `side` a side,
/// laid by `rules` over `heights` (0 to `height`) and `mesh`'s surface. A
/// rule whose layer is missing or past the count lays its share on the
/// ground layer. False when there is no memory for them.
DEKI_TERRAIN_API bool PaintByRules(const PaintRules& rules, const TerrainHeights& heights, float height,
                                   const TerrainMesh& mesh, int32_t layerCount, int32_t side,
                                   Deki::Buffer<uint8_t>& out);

}  // namespace DekiTerrain
