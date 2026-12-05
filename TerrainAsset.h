#pragma once

// A terrain as a game loads it: everything the editor baked from a .terrain
// file (editor/TerrainSource.h), so nothing is made when a scene starts.
//
//   the mesh       its corners, its pieces at every level of detail, their
//                  bounds and how far each level strays (TerrainMesh), holes
//                  left out; each corner with its layers, a byte each, and
//                  the colour they mix to (TerrainTextures.h's
//                  PaintTerrainMesh)
//   the heights    for HeightAt, 0 to 65535 for 0 to the terrain's height
//   the corners    each corner's paint again, row by row (TerrainCorner), for
//                  LayersAt and ColourAt: the mesh's are piece by piece
//   the shape map  which way the ground faces and its shade, finer than the
//                  mesh far off has them (TerrainTextures.h's BuildShapeMap)
//   the horizons   how high the ground round each place rises, four ways,
//                  for its mountains' shadows (BuildHorizonMap)
//   the layer textures  each layer's photo against its average, an array a
//                  shader reads a layer by its number (BuildLayerTextures)
//   the holes      where the ground is open, as coverage (ALPHA8: 0 open),
//                  when it has any; pieces holding part of a hole say so
//                  (TerrainChunk::holeEdge), to draw them alpha tested
//   the masks      what was painted for others to read, a byte a texel each
//                  under a name: where grass grows, where nothing is to
//                  stand. The terrain keeps them and does not read them
//
// What stands or grows on the ground asks it what lies at a place: NormalAt,
// ColourAt, LayersAt and MaskAt here, HeightAt through Heights(). They read
// what is baked for drawing, so they cost a game no more memory.
//
// What a shader makes of them is the shader's: the terrain hands them over
// (TerrainComponent), terrain.shader is one way to draw them. The shape map
// is RGBA8888, or ETC2 with its mipmaps where the target's GPU reads it, as
// the editor's export chose.

#include "DekiTerrainAPI.h"
#include "TerrainGenerator.h"
#include "TerrainTextures.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstddef>
#include <cstdint>

namespace DekiTerrain
{

// 12: a layer's height in its texture's alpha; 11: the horizon map; 10: the layer textures; 9: layers on the corners,
// a shape map, no grain; 8: masks; 7: patches in the ground
// map; 6: grain against the brightness round it; 5: no skirts; 4: pieces own their corners; 3: past four layers;
// 2: the hole mask, pieces' holeEdge
constexpr uint32_t kTerrainAssetVersion = 12;

/// One image of a baked terrain, as it is stored.
struct TerrainImageHeader
{
    int32_t width = 0;
    int32_t height = 0;
    uint8_t format = 0;  // Deki3D::TexelFormat: RGBA8888 or ETC2_RGBA8
    uint8_t levels = 1;  // mipmap levels stored, ETC2 only; RGBA8888 has the GPU make them
    uint8_t padding[2] = {};
    uint32_t bytes = 0;  // of all its levels
};

/// The start of a baked terrain file; its parts follow in the order of the
/// counts here, each starting at a multiple of 4 bytes.
struct TerrainAssetHeader
{
    char magic[4] = { 'D', 'T', 'R', 'B' };
    uint32_t version = kTerrainAssetVersion;
    int32_t resolution = 0;
    float size = 0.0f;
    float height = 0.0f;
    int32_t layerCount = 0;
    int32_t chunksAcross = 0;
    int32_t chunkCells = 0;
    int32_t levels = 0;
    float boundsMin[3] = {};
    float boundsMax[3] = {};
    uint32_t vertexCount = 0;
    uint32_t indexCount = 0;
    uint32_t chunkCount = 0;
    TerrainImageHeader shape;  // the shape map
    TerrainImageHeader holes;  // empty when the ground has none
    // The layer textures: layerCount images of `width` a side, one below
    // the other; empty when there are none.
    TerrainImageHeader layers;
    TerrainImageHeader horizons;  // the horizon map; empty when it was not made
    // The masks: their names, kMaskNameChars each, then maskSide x maskSide
    // bytes each.
    int32_t maskCount = 0;
    int32_t maskSide = 0;
};

class DEKI_TERRAIN_API TerrainAsset
{
public:
    static constexpr const char* kAssetTypeName = "Terrain";

    TerrainAsset() = default;
    TerrainAsset(const TerrainAsset&) = delete;
    TerrainAsset& operator=(const TerrainAsset&) = delete;

    bool LoadFromMemory(const uint8_t* data, size_t size);
    bool LoadFromFile(const char* path);

    /// Takes the parts the editor baked: the mesh with its paint, the
    /// heights, each corner's paint row by row and the shape map, as
    /// PaintTerrainMesh and BuildShapeMap make them.
    void Adopt(TerrainMesh&& mesh, TerrainHeights&& heights, float height, int32_t layerCount,
               Deki::Buffer<TerrainCorner>&& corners, Deki::Buffer<uint8_t>&& shape);
    /// Takes the ground's coverage, `side` a side, a byte a texel, 0 where
    /// it is open (ALPHA8).
    void AdoptHoles(Deki::Buffer<uint8_t>&& coverage, int32_t side);
    /// Takes the horizon map, kHorizonMapSide a side, as BuildHorizonMap
    /// makes it.
    void AdoptHorizons(Deki::Buffer<uint8_t>&& horizons);
    /// Takes the layer textures: `count` RGBA8888 images of
    /// kLayerTextureSide a side, one below the other, as BuildLayerTextures
    /// makes them.
    void AdoptLayerTextures(Deki::Buffer<uint8_t>&& pixels, int32_t count);
    /// Takes the masks: `count` names, and each one's `side` x `side` bytes
    /// one after the other in `values`. Texel i of a side is at
    /// i / (side - 1) of the ground.
    void AdoptMasks(const char* const* names, int32_t count, Deki::Buffer<uint8_t>&& values, int32_t side);

    /// The file LoadFromMemory reads. `encode`, when given, turns an RGBA8888
    /// image into another format for the target (ETC2 with its mipmaps); it
    /// returns false to keep it as it is.
    using ImageEncoder = bool (*)(const uint8_t* rgba, int32_t width, int32_t height, Deki::Buffer<uint8_t>& out,
                                  uint8_t& format, uint8_t& levels, void* user);
    bool Encode(Deki::Buffer<uint8_t>& out, ImageEncoder encode = nullptr, void* user = nullptr) const;

    bool Valid() const { return m_Mesh.VertexCount() > 0; }
    const TerrainMesh& Mesh() const { return m_Mesh; }
    const TerrainHeights& Heights() const { return m_Heights; }
    float Height() const { return m_Height; }
    int32_t LayerCount() const { return m_LayerCount; }

    /// The images as the GPU takes them; Valid() is false for a missing one.
    const Deki3D::Texture3D& ShapeMap() const { return m_ShapeTexture; }
    const Deki3D::Texture3D& Holes() const { return m_HolesTexture; }
    const Deki3D::Texture3D& Horizons() const { return m_HorizonsTexture; }
    /// Each layer's photo, an image a layer (Texture3D::layers), for a
    /// shader's uTextureArray.
    const Deki3D::Texture3D& LayerTextures() const { return m_LayersTexture; }

    // What lies at (x, z) of the ground, in its own space: the middle of
    // the ground is (0, 0). A place off the ground is read at its edge.

    /// Which way the ground faces, a unit long: straight up on the level.
    Deki::Vector3 NormalAt(float x, float z) const;
    /// The ground's colour as its corners have it, before the scene's light:
    /// its layers mixed, with its patches and its own shade; 0 to 1 a
    /// channel, read between the corners. False, and mid grey, for a terrain
    /// without its corners' paint.
    bool ColourAt(float x, float z, float rgb[3]) const;
    /// How much of each layer lies there, as its corners have it, read
    /// between them: `count` shares adding up to 1, layer 0 first; those
    /// past the terrain's layers are 0.
    void LayersAt(float x, float z, float* shares, int32_t count) const;

    int32_t MaskCount() const { return m_MaskCount; }
    const char* MaskName(int32_t mask) const;
    /// The mask of that name, or -1. A mask nothing was painted on is not
    /// baked: it is not found, and MaskAt(-1) is 0, as it would read.
    int32_t FindMask(const char* name) const;
    /// How much of `mask` was painted there, 0 to 1, read between its texels.
    float MaskAt(int32_t mask, float x, float z) const;

    /// Changes whenever the terrain is loaded or adopted again.
    uint32_t Revision() const { return m_Revision; }

private:
    struct Image
    {
        TerrainImageHeader header;
        Deki::Buffer<uint8_t> pixels;
    };

    bool Fail(const char* why);
    void Clear();
    void MakeTextures();
    /// The four corners round (x, z) of the ground, nearest first along x then
    /// z, and how far between them it is. False without the corners' paint.
    bool CornersAt(float x, float z, const TerrainCorner* around[4], float& fx, float& fz) const;

    TerrainMesh m_Mesh;
    TerrainHeights m_Heights;
    float m_Height = 0.0f;
    int32_t m_LayerCount = 0;
    Deki::Buffer<TerrainCorner> m_Corners;  // resolution x resolution, row by row
    Image m_Shape;
    Image m_Holes;
    Image m_Layers;
    Image m_Horizons;
    Deki3D::Texture3D m_ShapeTexture;
    Deki3D::Texture3D m_HolesTexture;
    Deki3D::Texture3D m_HorizonsTexture;
    Deki3D::Texture3D m_LayersTexture;
    char m_MaskNames[kMaxTerrainMasks][kMaskNameChars] = {};
    Deki::Buffer<uint8_t> m_Masks;  // m_MaskCount of m_MaskSide a side
    int32_t m_MaskCount = 0;
    int32_t m_MaskSide = 0;
    uint32_t m_Revision = 0;
};

}  // namespace DekiTerrain
