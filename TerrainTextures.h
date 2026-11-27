#pragma once

// What the terrain shader (assets/shaders/terrain.shader) reads: the ground
// map, made once from the ground, and the photos' grain, an image of its own
// that the GPU tiles by itself (Material3D::shaderTextures).
//
// The ground map holds everything about the ground that does not change as
// it is looked at, worked out here once rather than for every pixel of every
// frame: its colour, where the grass, earth, rock and snow lie, its shade and
// which way it faces. Far off that is the whole of the ground; close by the
// shader adds the photos' grain over it.
//
// The grain is each photo's brightness against its own average, a channel
// each in one image: half way (128) is the photo's average, and the ground
// map's colour already holds that average. One read gives every layer's
// grain, which on a small GPU costs far less than a photo each, and far
// off, where the mipmaps blur it to half way, it adds nothing, so the far
// ground shows neither a seam nor the photos' repeats.

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstdint>

namespace DekiTerrain
{

/// The ground's layers, in the order of the grain's channels: red, green,
/// blue and alpha.
enum class GroundLayer : uint8_t
{
    Grass = 0,
    Dirt = 1,
    Rock = 2,
    Snow = 3,
};

constexpr int kGroundLayers = 4;
/// The ground map's two squares, side by side, this many texels a side: on
/// the left the colour and the earth, on the right the normal, the rock and
/// the snow. Texel i of a side is at i / (kGroundMapSide - 1) of the ground,
/// as a corner's u is.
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

/// The four photos' grain in one RGBA8888 image, kGroundPhotoSide a side, a
/// channel each in GroundLayer order. False, with a log line, when a photo
/// has no grain yet or there is no memory for it.
DEKI_TERRAIN_API bool BuildGroundGrain(const GroundPhoto (&photos)[kGroundLayers], Deki::Buffer<uint8_t>& out);

/// What the ground map is made from.
struct GroundMapSpec
{
    // TerrainMesh::surface: four bytes a corner, `surfaceResolution` to a side.
    const uint8_t* surface = nullptr;
    int32_t surfaceResolution = 0;
    // TerrainSpec::size: the ground's side, in the object's units, which the
    // patches of earth and the rock's ragged edge are sized against.
    float size = 512.0f;
    // More or less bare earth, -1 to 1 (0: a few patches).
    float bareEarth = 0.0f;
    // Each layer's photo's average (GroundPhoto::average), its colour far off.
    float average[kGroundLayers][3] = {};
};

/// The ground map, RGBA8888, kGroundMapWidth by kGroundMapHeight. On the left
/// the ground's colour times its shade (over kGroundShadeRange) and how much
/// of it is earth; on the right its normal's x and z (-1 to 1 as 0 to 255),
/// and how much of it is rock and snow. Grass is what is left. False, with a
/// log line, when there is no surface or no memory for it.
DEKI_TERRAIN_API bool BuildGroundMap(const GroundMapSpec& spec, Deki::Buffer<uint8_t>& out);

}  // namespace DekiTerrain
