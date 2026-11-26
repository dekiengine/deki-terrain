#pragma once

// What the terrain shader (assets/shaders/terrain.shader) reads, in one image: on
// the left the ground's photos, grass, dirt, rock and snow, each in a quarter
// of that half; on the right the ground's surface, from its finest heights.
//
// A photo's quarter holds it tiled once in the middle, with a border of the
// same photo wrapped round: the shader tiles the middle across the ground,
// and the border keeps a blurred, smaller copy of the image (its mipmaps)
// from taking colour from the photo next to it.
//
// The surface (TerrainMesh::surface) is which way the ground faces, its
// shade and its snow and sand, stretched over the right half. The shader
// lights and lays the ground from it, not from the mesh's corners, so the
// ground looks the same whatever level of detail draws it.

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstdint>

namespace DekiTerrain
{

/// The ground's layers, in their places in the image.
enum class GroundLayer : uint8_t
{
    Grass = 0,  // top left
    Dirt = 1,   // top right
    Rock = 2,   // bottom left
    Snow = 3,   // bottom right
};

constexpr int kGroundLayers = 4;
/// The image, in texels: the photos' half, then the surface's, each square.
constexpr int kGroundAtlasHeight = 1024;
constexpr int kGroundAtlasWidth = kGroundAtlasHeight * 2;
/// Each photo has a quarter of its half, kGroundSlot a side.
constexpr int kGroundSlot = kGroundAtlasHeight / 2;
/// The surface's side, in texels.
constexpr int kGroundSurface = kGroundAtlasHeight;
/// The border round each photo: as wide as a texel of the image's sixth
/// mipmap, the smallest the shader reads.
constexpr int kGroundPad = 32;
/// The photo itself, tiled once inside the border.
constexpr int kGroundCore = kGroundSlot - 2 * kGroundPad;

/// A photo as it is stored: any size, any texel format but a palette.
struct GroundImage
{
    const uint8_t* pixels = nullptr;
    int32_t width = 0;
    int32_t height = 0;
    Deki3D::TexelFormat format = Deki3D::TexelFormat::RGBA8888;

    bool Valid() const { return pixels != nullptr && width > 0 && height > 0; }
};

/// The four photos, in GroundLayer order, and the ground's surface (four
/// bytes a corner, `surfaceResolution` corners to a side), made into one
/// RGBA8888 image kGroundAtlasWidth by kGroundAtlasHeight. False, with a log
/// line, when there is no memory for it, or a photo or the surface is missing.
DEKI_TERRAIN_API bool BuildGroundAtlas(const GroundImage (&layers)[kGroundLayers], const uint8_t* surface,
                                       int32_t surfaceResolution, Deki::Buffer<uint8_t>& out);

}  // namespace DekiTerrain
