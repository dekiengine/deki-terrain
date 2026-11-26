#pragma once

// Makes ground: a height field of mountains and valleys, worn by water, and
// the mesh that draws it.
//
// The heights are the methods terrain tools use: gradient noise (Perlin's)
// whose octaves are each turned, so nothing lines up with the axes; ranges
// from Musgrave's ridged multifractal, bent by a warp of the ground itself
// (Quilez's domain warping); then hydraulic erosion, droplets that run
// downhill carrying soil away and laying it down where they slow (Hans
// Theobald Beyer's method), which carves gullies and lays valley floors.
//
// The mesh is one grid of corners, coloured by what the ground is at each:
// grass, rock where it is steep, snow where it is high, sand at the shore.
// Hollows are darker and ridges lighter, as terrain tools bake it. Colour is
// in the vertices, so the mesh needs no texture. For the terrain shader,
// which lays photos of grass, dirt, rock and snow over it instead, a corner's
// u is how much snow lies there less how much sand, and its v its shade, 0 to
// 1 for 0 to 1.25.

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstdint>

namespace DekiTerrain
{

struct TerrainColor
{
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    bool operator==(const TerrainColor&) const = default;
};

/// The numbers ground is made from. Lengths are in the object's own units.
struct TerrainSpec
{
    int32_t seed = 7;
    float size = 512.0f;       // across, on each side
    float height = 80.0f;      // from the lowest ground to the highest
    int32_t resolution = 257;  // heights to a side, made one more than a power of two; the mesh's corners
    float mountains = 0.7f;    // how much of the ground is ridged ranges, 0 to 1; the rest is rolling hills
    float features = 2.0f;     // how many ranges across the ground
    float warp = 0.55f;        // how far the ranges are bent
    float erosion = 1.0f;      // how much water wears it: droplets, as a share of its heights
    int32_t erodeSteps = 64;   // how far a droplet runs

    float snowLine = 0.62f;  // of the height, where snow lies
    float shoreLine = 0.0f;  // of the height, where sand lies below; 0: none

    TerrainColor grass{ 92, 150, 62 };
    TerrainColor rock{ 120, 108, 96 };
    TerrainColor snow{ 236, 240, 244 };
    TerrainColor sand{ 196, 178, 132 };

    bool operator==(const TerrainSpec&) const = default;
};

/// A square of heights, `resolution` to a side, across `size` units centred on
/// the origin.
struct TerrainHeights
{
    Deki::Buffer<float> heights;
    int32_t resolution = 0;
    float size = 1.0f;

    /// The height at a corner of the grid.
    float At(int32_t x, int32_t z) const;
    /// The height at a place in the object's own space, between the corners.
    float Sample(float x, float z) const;
};

/// The most a terrain is cut into on a side, and the most levels of detail a
/// piece of it has.
constexpr int32_t kMaxChunksAcross = 8;
constexpr int32_t kMaxLevels = 8;

/// One piece of the ground, square, drawn at its own level of detail. Level 0
/// is every corner; each level after it every other corner of the one before.
struct TerrainChunk
{
    Deki::Vector3 boundsMin;  // skirts included
    Deki::Vector3 boundsMax;
    uint32_t firstIndex[kMaxLevels] = {};
    uint32_t indexCount[kMaxLevels] = {};   // the ground's triangles, then its skirts'
    uint32_t groundCount[kMaxLevels] = {};  // of indexCount, the ground's
    // How far, at most, the level's ground is above or below the finest, in
    // the object's units.
    float error[kMaxLevels] = {};
};

/// A made piece of ground. Owns its buffers.
///
/// Corners are shared by every level: a coarser level uses fewer of them.
/// Where two pieces meet at different levels the finer one has corners the
/// coarser does not, which could open a crack; each piece hangs a skirt down
/// from its edges, deeper than any level strays, so none shows.
struct TerrainMesh
{
    // The grid's corners, row by row, `resolution` to a side; then the skirts'.
    Deki::Buffer<Deki3D::VertexPNTC> vertices;
    // Every piece at every level, where its TerrainChunk says.
    Deki::Buffer<uint32_t> indices;
    // `chunksAcross` to a side, row by row.
    Deki::Buffer<TerrainChunk> chunks;
    // Four bytes a corner, row by row, for the terrain shader: the normal's x
    // and z (-1 to 1 as 0 to 255), the shade (0 to 1.25 as 0 to 255), and the
    // snow less the sand (-1 to 1 as 0 to 255). The vertex colours hold the
    // same, coloured, for a build without the shader.
    Deki::Buffer<uint8_t> surface;
    int32_t resolution = 0;
    int32_t chunksAcross = 0;
    int32_t chunkCells = 0;  // cells to a piece's side at level 0
    int32_t levels = 0;
    Deki::Vector3 boundsMin;
    Deki::Vector3 boundsMax;

    uint32_t VertexCount() const { return static_cast<uint32_t>(vertices.Count()); }
    uint32_t IndexCount() const { return static_cast<uint32_t>(indices.Count()); }
    uint32_t ChunkCount() const { return static_cast<uint32_t>(chunks.Count()); }
};

/// The largest resolution: 513 corners to a side, 263,169 corners.
constexpr int32_t kMaxResolution = 513;

/// `resolution` as the ground is made at: one more than a power of two, so
/// its pieces and their levels divide it evenly; 33 to kMaxResolution.
DEKI_TERRAIN_API int32_t ChunkedResolution(int32_t resolution);

/// Makes the heights of `spec` into `out`. Returns false, with a log line,
/// when there is no memory for them.
DEKI_TERRAIN_API bool GenerateHeights(const TerrainSpec& spec, TerrainHeights& out);

/// The mesh that draws `heights`, coloured as `spec` says.
DEKI_TERRAIN_API bool BuildTerrainMesh(const TerrainSpec& spec, const TerrainHeights& heights, TerrainMesh& out);

/// The level each piece of `mesh` is drawn at, seen from `eye` (the object's
/// own space) through `toClip` (its own space to clip space): the coarsest
/// whose ground strays from the finest by no more than `pixelError` pixels
/// on the screen, `pixelsAtOne` the pixels a length of 1 covers at a
/// distance of 1. -1 for a piece all outside the view, left out. `outLevels`
/// holds ChunkCount() of them.
DEKI_TERRAIN_API void ChooseLevels(const TerrainMesh& mesh, const Deki::Mat4& toClip, const Deki::Vector3& eye,
                                   float pixelsAtOne, float pixelError, int8_t* outLevels);

}  // namespace DekiTerrain
