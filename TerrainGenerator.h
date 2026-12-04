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
// The mesh is one grid of corners, cut into pieces, each with coarser levels
// of detail. Hollows are darker and ridges lighter, and valleys see less of
// the sky, as terrain tools bake it: that shade is in the vertices' colour,
// grey until the ground's layers colour them (PaintTerrainMesh), and in the
// surface the shape map is made from.
//
// The heights are made in the editor (the generator here, a heightmap, the
// brushes) and baked with the rest; a game only loads them.

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"

#include <deki/providers/Buffer.h>

#include <cstdint>

namespace DekiTerrain
{

/// The numbers the generator makes heights from. Lengths are in the object's
/// own units.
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

/// Along a line between two pieces the ground keeps one corner in this many,
/// at every level; between them the line is straight.
constexpr int32_t kEdgeStep = 4;

/// One piece of the ground, square, drawn at its own level of detail. Level 0
/// is every corner; each level after it every other corner of the one before.
struct TerrainChunk
{
    Deki::Vector3 boundsMin;
    Deki::Vector3 boundsMax;
    uint32_t firstIndex[kMaxLevels] = {};
    uint32_t indexCount[kMaxLevels] = {};
    // How far, at most, the level's ground is above or below the finest, in
    // the object's units.
    float error[kMaxLevels] = {};
    // Whether part of a hole lies in it: drawn alpha tested, after the rest.
    uint8_t holeEdge = 0;
    uint8_t padding[3] = {};
};

/// A made piece of ground. Owns its buffers.
///
/// Corners are shared by every level: a coarser level uses fewer of them.
/// A line between two pieces is drawn from the same corners at every level,
/// one in kEdgeStep (every one beside a piece with a hole), so the pieces meet corner for
/// corner whatever level each is drawn at and no crack opens. A coarser
/// level's cells there fan out to them; a finer level's are drawn in strips.
struct TerrainMesh
{
    // The grid's corners, row by row, `resolution` to a side.
    // After PackTerrainMesh, piece by piece instead.
    // Each with a byte a layer (VertexPNTCD::data), PaintTerrainMesh's.
    Deki::Buffer<Deki3D::VertexPNTCD> vertices;
    // Every piece at every level, where its TerrainChunk says.
    Deki::Buffer<uint32_t> indices;
    // `chunksAcross` to a side, row by row.
    Deki::Buffer<TerrainChunk> chunks;
    // Four bytes a corner, row by row, that the ground map is made from: the
    // normal's x and z (-1 to 1 as 0 to 255), the shade (0 to 1.25 as 0 to
    // 255), and 255.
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

/// Wears down the summits of `resolution` x `resolution` heights across
/// `size`: the needle peaks and knife ridges that noise makes and mountains
/// do not have. None stays steeper than `steepest` degrees, as a cone of
/// that slope fits under it, nor sharper at its very top than a dome of
/// `radius` (a paraboloid dropping d * d / (2 * radius) at a distance d).
/// A peak keeps its point and its ridges; ground no steeper and no sharper
/// is left as it is, and nothing is raised. 0 leaves either out. False when
/// there is no memory for it.
DEKI_TERRAIN_API bool WearPeaks(float* heights, int32_t resolution, float size, float steepest, float radius);

/// Wears `heights`, `resolution` x `resolution` across `size`, as water
/// does: `droplets` droplets, each running `steps` cells downhill, carrying
/// soil away and laying it down where they slow (GenerateHeights' erosion).
/// It wears the same at any resolution, size and height; the outermost cells
/// keep their heights, as droplets running off the edge would dig along it.
/// False when there is no memory for it.
DEKI_TERRAIN_API bool ErodeHeights(float* heights, int32_t resolution, float size, int32_t droplets, int32_t steps,
                                   int32_t seed);

/// The mesh that draws `heights`, its colours grey shade until
/// PaintTerrainMesh. `holes`, when given, is a byte a cell
/// ((resolution - 1) to a side, row by row), non-zero for a cell left out: a
/// way into a cave. A coarser level keeps a hole's shape: where one of its
/// cells holds part of a hole, it is drawn with the finest cells there.
DEKI_TERRAIN_API bool BuildTerrainMesh(const TerrainHeights& heights, TerrainMesh& out, const uint8_t* holes = nullptr);

/// Gives each piece of `mesh` corners of its own, side by side in the
/// vertices, a coarser level's before a finer one's: a GPU works on every
/// vertex between the lowest and the highest a draw names, so a piece drawn
/// from the grid row by row costs rows of the whole ground, and a far piece
/// as much as a near one. Corners on a line between pieces are stored once a
/// piece. The vertices are no longer the grid row by row after it: for a
/// ground that is only drawn, as a baked one is. False when there is no
/// memory for it; the mesh is then as it was.
DEKI_TERRAIN_API bool PackTerrainMesh(TerrainMesh& mesh);

/// `heights` from samples, `resolution` to a side, 0 to 65535 for 0 to
/// `height`, across `size`. False when there is no memory for them.
DEKI_TERRAIN_API bool HeightsFromSamples(const uint16_t* samples, int32_t resolution, float size, float height,
                                         TerrainHeights& out);

/// The level each piece of `mesh` is drawn at, seen from `eye` (the object's
/// own space) through `toClip` (its own space to clip space): the coarsest
/// whose ground strays from the finest by no more than `pixelError` pixels
/// on the screen, `pixelsAtOne` the pixels a length of 1 covers at a
/// distance of 1. -1 for a piece all outside the view, left out. `outLevels`
/// holds ChunkCount() of them.
DEKI_TERRAIN_API void ChooseLevels(const TerrainMesh& mesh, const Deki::Mat4& toClip, const Deki::Vector3& eye,
                                   float pixelsAtOne, float pixelError, int8_t* outLevels);

}  // namespace DekiTerrain
