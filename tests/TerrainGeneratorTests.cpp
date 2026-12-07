// What the terrain generator promises: the same numbers make the same ground,
// its heights span the height asked for, erosion wears it, and its mesh is
// well formed, inside its bounds, and lit from above.

#include "TerrainGenerator.h"

#include "deki-3d/Math3D.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace
{

using DekiTerrain::BuildTerrainMesh;
using DekiTerrain::GenerateHeights;
using DekiTerrain::kMaxResolution;
using DekiTerrain::TerrainChunk;
using DekiTerrain::TerrainHeights;
using DekiTerrain::TerrainMesh;
using DekiTerrain::TerrainSpec;

TerrainSpec Small()
{
    TerrainSpec spec;
    spec.resolution = 65;
    spec.size = 128.0f;
    spec.height = 40.0f;
    return spec;
}

TEST(TerrainGenerator, SameNumbersMakeTheSameGround)
{
    TerrainHeights a;
    TerrainHeights b;
    ASSERT_TRUE(GenerateHeights(Small(), a));
    ASSERT_TRUE(GenerateHeights(Small(), b));
    ASSERT_EQ(a.heights.Count(), b.heights.Count());
    EXPECT_EQ(std::memcmp(a.heights.Data(), b.heights.Data(), a.heights.Bytes()), 0);

    TerrainSpec other = Small();
    other.seed = 8;
    TerrainHeights c;
    ASSERT_TRUE(GenerateHeights(other, c));
    EXPECT_NE(std::memcmp(a.heights.Data(), c.heights.Data(), a.heights.Bytes()), 0);
}

TEST(TerrainGenerator, HeightsSpanTheHeightAskedFor)
{
    TerrainSpec spec = Small();
    spec.erosion = 0.0f;
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    float low = 1e30f;
    float high = -1e30f;
    for (float h : heights.heights)
    {
        ASSERT_TRUE(std::isfinite(h));
        low = std::min(low, h);
        high = std::max(high, h);
    }
    EXPECT_NEAR(low, 0.0f, 1e-3f);
    EXPECT_NEAR(high, spec.height, 1e-3f);
}

TEST(TerrainGenerator, ErosionWearsTheGround)
{
    TerrainSpec spec = Small();
    spec.erosion = 0.0f;
    TerrainHeights raw;
    ASSERT_TRUE(GenerateHeights(spec, raw));
    spec.erosion = 1.0f;
    TerrainHeights worn;
    ASSERT_TRUE(GenerateHeights(spec, worn));
    float moved = 0.0f;
    for (size_t i = 0; i < raw.heights.Count(); ++i)
    {
        ASSERT_TRUE(std::isfinite(worn.heights[i]));
        moved += std::fabs(raw.heights[i] - worn.heights[i]);
    }
    EXPECT_GT(moved / static_cast<float>(raw.heights.Count()), 0.01f);
}

TEST(TerrainGenerator, ErosionLeavesTheOutermostCellsAsTheyWere)
{
    TerrainSpec spec = Small();
    spec.erosion = 0.0f;
    TerrainHeights raw;
    ASSERT_TRUE(GenerateHeights(spec, raw));
    const int n = raw.resolution;
    std::vector<float> worn(raw.heights.Data(), raw.heights.Data() + raw.heights.Count());
    ASSERT_TRUE(DekiTerrain::ErodeHeights(worn.data(), n, spec.size, n * n, 64, 3));
    // Droplets that run off the edge would dig along it: the edge, and the
    // cells inside it a droplet stopping there wears, are as they were, and
    // the ground further in is worn.
    float moved = 0.0f;
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const size_t i = static_cast<size_t>(z) * n + x;
            if (std::min(std::min(x, n - 1 - x), std::min(z, n - 1 - z)) < 3)
            {
                ASSERT_NEAR(worn[i], raw.heights[i], 1e-4f) << x << ", " << z;
            }
            else
            {
                moved += std::fabs(worn[i] - raw.heights[i]);
            }
        }
    }
    EXPECT_GT(moved / static_cast<float>(n * n), 0.01f);
}

TEST(TerrainGenerator, ResolutionIsOneMoreThanAPowerOfTwo)
{
    EXPECT_EQ(DekiTerrain::ChunkedResolution(3), 33);
    EXPECT_EQ(DekiTerrain::ChunkedResolution(65), 65);
    EXPECT_EQ(DekiTerrain::ChunkedResolution(129), 129);
    EXPECT_EQ(DekiTerrain::ChunkedResolution(140), 129);
    EXPECT_EQ(DekiTerrain::ChunkedResolution(250), 257);
    EXPECT_EQ(DekiTerrain::ChunkedResolution(100000), kMaxResolution);
}

TEST(TerrainGenerator, PackedPiecesOwnTheirCorners)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    TerrainMesh grid;
    TerrainMesh packed;
    ASSERT_TRUE(BuildTerrainMesh(heights, grid));
    ASSERT_TRUE(BuildTerrainMesh(heights, packed));
    ASSERT_TRUE(DekiTerrain::PackTerrainMesh(packed));
    ASSERT_EQ(packed.IndexCount(), grid.IndexCount());
    // The same triangles, corner for corner.
    for (uint32_t i = 0; i < grid.IndexCount(); ++i)
    {
        ASSERT_LT(packed.indices[i], packed.VertexCount());
        const Deki3D::VertexPNTCD& was = grid.vertices[grid.indices[i]];
        const Deki3D::VertexPNTCD& is = packed.vertices[packed.indices[i]];
        ASSERT_EQ(was.position.x, is.position.x);
        ASSERT_EQ(was.position.y, is.position.y);
        ASSERT_EQ(was.position.z, is.position.z);
        ASSERT_EQ(was.color, is.color);
    }
    // A piece's corners are its own, one run after the last piece's, and a
    // coarser level names no corner past a finer one's.
    uint32_t next = 0;
    for (uint32_t c = 0; c < packed.ChunkCount(); ++c)
    {
        const DekiTerrain::TerrainChunk& chunk = packed.chunks[c];
        uint32_t highestBefore = 0;
        for (int level = packed.levels - 1; level >= 0; --level)
        {
            uint32_t lowest = 0xFFFFFFFFu;
            uint32_t highest = 0;
            for (uint32_t i = 0; i < chunk.indexCount[level]; ++i)
            {
                const uint32_t index = packed.indices[chunk.firstIndex[level] + i];
                lowest = std::min(lowest, index);
                highest = std::max(highest, index);
            }
            ASSERT_GE(lowest, next);
            ASSERT_GE(highest, highestBefore);
            highestBefore = highest;
        }
        // The coarsest level: the corners round the piece and its middle.
        uint32_t coarsest = 0;
        for (uint32_t i = 0; i < chunk.indexCount[packed.levels - 1]; ++i)
        {
            coarsest = std::max(coarsest, packed.indices[chunk.firstIndex[packed.levels - 1] + i] - next);
        }
        EXPECT_LE(coarsest, static_cast<uint32_t>(4 * packed.chunkCells));
        next = highestBefore + 1;
    }
    EXPECT_EQ(next, packed.VertexCount());
}

TEST(TerrainGenerator, WearPeaksTakesANeedleAndLeavesAHill)
{
    // A broad hill with a needle on it, 2 m a cell.
    const int n = 129;
    const float size = 256.0f;
    std::vector<float> made(static_cast<size_t>(n) * n);
    const auto hill = [&](int x, int z)
    {
        const float dx = static_cast<float>(x - 64) * 2.0f;
        const float dz = static_cast<float>(z - 64) * 2.0f;
        return 60.0f - (dx * dx + dz * dz) / (2.0f * 400.0f);  // a dome of 400 m
    };
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            made[static_cast<size_t>(z) * n + x] = hill(x, z);
        }
    }
    const size_t needle = static_cast<size_t>(40) * n + 90;
    made[needle] += 30.0f;
    std::vector<float> rounded = made;
    ASSERT_TRUE(DekiTerrain::WearPeaks(rounded.data(), n, size, 0.0f, 50.0f));
    // The needle is gone, to within what a dome of 50 m allows over a cell.
    EXPECT_LT(rounded[needle], hill(90, 40) + 0.5f);
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const size_t i = static_cast<size_t>(z) * n + x;
            // Nothing is raised, and the hill, broader than the dome, is as it was.
            EXPECT_LE(rounded[i], made[i] + 1e-3f);
            if (i != needle)
            {
                ASSERT_NEAR(rounded[i], made[i], 0.05f) << x << ", " << z;
            }
        }
    }
    // Neither a slope nor a radius: as it was.
    std::vector<float> same = made;
    ASSERT_TRUE(DekiTerrain::WearPeaks(same.data(), n, size, 0.0f, 0.0f));
    EXPECT_EQ(same, made);
}

TEST(TerrainGenerator, WearPeaksLeavesNoSummitSteeper)
{
    // Two peaks, 2 m a cell: one of 70 degrees and one of 30.
    const int n = 129;
    const float size = 256.0f;
    const float cell = 2.0f;
    std::vector<float> made(static_cast<size_t>(n) * n);
    const auto cone = [&](int x, int z, int cx, int cz, float top, float degrees)
    {
        const float d = std::sqrt(static_cast<float>((x - cx) * (x - cx) + (z - cz) * (z - cz))) * cell;
        return std::max(0.0f, top - d * std::tan(degrees * 3.14159265f / 180.0f));
    };
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            made[static_cast<size_t>(z) * n + x] =
                std::max(cone(x, z, 40, 64, 80.0f, 70.0f), cone(x, z, 96, 64, 30.0f, 30.0f));
        }
    }
    std::vector<float> worn = made;
    ASSERT_TRUE(DekiTerrain::WearPeaks(worn.data(), n, size, 45.0f, 0.0f));
    const float most = std::tan(45.0f * 3.14159265f / 180.0f) * cell;
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const size_t i = static_cast<size_t>(z) * n + x;
            EXPECT_LE(worn[i], made[i] + 1e-3f);
            if (x + 1 < n)
            {
                ASSERT_LE(std::fabs(worn[i] - worn[i + 1]), most + 1e-3f) << x << ", " << z;
            }
            if (z + 1 < n)
            {
                ASSERT_LE(std::fabs(worn[i] - worn[i + n]), most + 1e-3f) << x << ", " << z;
            }
            // The gentle peak, and the ground away from the steep one, as they were.
            if (x > 70)
            {
                ASSERT_NEAR(worn[i], made[i], 1e-3f) << x << ", " << z;
            }
        }
    }
    // The steep one is lower, and still comes to a point: its top stands
    // above the corner beside it by the slope it was worn to.
    const size_t top = static_cast<size_t>(64) * n + 40;
    EXPECT_LT(worn[top], 40.0f);
    EXPECT_GT(worn[top], 5.0f);
    EXPECT_NEAR(worn[top] - worn[top + 1], most, 0.05f);
}

TEST(TerrainGenerator, MeshIsWellFormed)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh));
    const uint32_t n = static_cast<uint32_t>(heights.resolution);
    ASSERT_EQ(mesh.resolution, static_cast<int32_t>(n));
    EXPECT_EQ(mesh.VertexCount(), n * n);
    EXPECT_EQ(mesh.ChunkCount(), static_cast<uint32_t>(mesh.chunksAcross * mesh.chunksAcross));
    EXPECT_EQ(mesh.surface.Count(), static_cast<size_t>(n) * n * 4);
    // Level 0 of every piece is every cell of the grid, but for the strips
    // along the lines between pieces, which are fewer triangles.
    uint32_t ground = 0;
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        ground += mesh.chunks[c].indexCount[0];
    }
    EXPECT_LE(ground, (n - 1) * (n - 1) * 6);
    EXPECT_GT(ground, (n - 1) * (n - 3) * 6);
    for (uint32_t i = 0; i < mesh.IndexCount(); ++i)
    {
        ASSERT_LT(mesh.indices[i], mesh.VertexCount());
    }
    for (uint32_t i = 0; i < mesh.VertexCount(); ++i)
    {
        const Deki3D::VertexPNTCD& vertex = mesh.vertices[i];
        const float length = std::sqrt(vertex.normal.x * vertex.normal.x + vertex.normal.y * vertex.normal.y +
                                       vertex.normal.z * vertex.normal.z);
        ASSERT_NEAR(length, 1.0f, 0.01f);
        ASSERT_GT(vertex.normal.y, 0.0f);
        ASSERT_EQ(vertex.color >> 24, 0xFFu);
    }
    // A piece is culled by its bounds: they hold every corner it draws, at
    // every level.
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = mesh.chunks[c];
        for (int level = 0; level < mesh.levels; ++level)
        {
            for (uint32_t i = 0; i < chunk.indexCount[level]; ++i)
            {
                const Deki::Vector3& at = mesh.vertices[mesh.indices[chunk.firstIndex[level] + i]].position;
                ASSERT_GE(at.x, chunk.boundsMin.x - 1e-3f) << "piece " << c;
                ASSERT_LE(at.x, chunk.boundsMax.x + 1e-3f) << "piece " << c;
                ASSERT_GE(at.y, chunk.boundsMin.y - 1e-3f) << "piece " << c;
                ASSERT_LE(at.y, chunk.boundsMax.y + 1e-3f) << "piece " << c;
                ASSERT_GE(at.z, chunk.boundsMin.z - 1e-3f) << "piece " << c;
                ASSERT_LE(at.z, chunk.boundsMax.z + 1e-3f) << "piece " << c;
            }
        }
    }
    EXPECT_NEAR(mesh.boundsMin.x, -spec.size * 0.5f, 1e-3f);
    EXPECT_NEAR(mesh.boundsMax.z, spec.size * 0.5f, 1e-3f);
}

TEST(TerrainGenerator, GroundFacesUp)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh));
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = mesh.chunks[c];
        for (int level = 0; level < mesh.levels; ++level)
        {
            for (uint32_t i = 0; i < chunk.indexCount[level]; i += 3)
            {
                const uint32_t at = chunk.firstIndex[level] + i;
                const Deki::Vector3& a = mesh.vertices[mesh.indices[at]].position;
                const Deki::Vector3& b = mesh.vertices[mesh.indices[at + 1]].position;
                const Deki::Vector3& d = mesh.vertices[mesh.indices[at + 2]].position;
                const Deki::Vector3 u = b - a;
                const Deki::Vector3 v = d - a;
                const Deki::Vector3 facing(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
                ASSERT_GT(facing.y, 0.0f);
            }
        }
    }
}

// The corners each level of each piece is drawn from along each line it
// shares with another piece: all the same set, so no pair of levels leaves a
// gap. And fewer than every corner, away from a hole.
void ExpectPiecesMeet(const TerrainMesh& mesh, bool everyCornerSomewhere)
{
    ASSERT_GT(mesh.chunksAcross, 1);
    const int n = mesh.resolution;
    const int cells = mesh.chunkCells;
    std::vector<uint8_t> used(static_cast<size_t>(n) * n);
    // What the first piece and level to draw a corner of a line made of it: 1 used, 2 not.
    std::vector<uint8_t> agreed(static_cast<size_t>(n) * n, 0);
    size_t kept = 0;
    size_t onLines = 0;
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = mesh.chunks[c];
        const int x0 = static_cast<int>(c % mesh.chunksAcross) * cells;
        const int z0 = static_cast<int>(c / mesh.chunksAcross) * cells;
        for (int level = 0; level < mesh.levels; ++level)
        {
            std::fill(used.begin(), used.end(), 0);
            for (uint32_t i = 0; i < chunk.indexCount[level]; ++i)
            {
                used[mesh.indices[chunk.firstIndex[level] + i]] = 1;
            }
            const auto check = [&](int x, int z)
            {
                const size_t at = static_cast<size_t>(z) * n + x;
                const uint8_t is = used[at] ? 1 : 2;
                if (agreed[at] == 0)
                {
                    agreed[at] = is;
                    ++onLines;
                    kept += is == 1 ? 1 : 0;
                }
                ASSERT_EQ(agreed[at], is) << "piece " << c << " level " << level << " at (" << x << ", " << z << ")";
            };
            for (int t = 0; t <= cells; ++t)
            {
                if (x0 > 0)
                {
                    check(x0, z0 + t);
                }
                if (x0 + cells < n - 1)
                {
                    check(x0 + cells, z0 + t);
                }
                if (z0 > 0)
                {
                    check(x0 + t, z0);
                }
                if (z0 + cells < n - 1)
                {
                    check(x0 + t, z0 + cells);
                }
            }
        }
    }
    EXPECT_GT(kept, onLines / static_cast<size_t>(DekiTerrain::kEdgeStep) - 1);
    if (everyCornerSomewhere)
    {
        EXPECT_GT(kept, onLines / 2);
    }
    else
    {
        EXPECT_LT(kept, onLines / 2);
    }
}

TEST(TerrainGenerator, PiecesMeetCornerForCorner)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh));
    ExpectPiecesMeet(mesh, false);
}

TEST(TerrainGenerator, PiecesMeetCornerForCornerRoundHoles)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    const int cells = heights.resolution - 1;
    // Holes on a line between pieces, at a corner where four meet, and beside a line.
    std::vector<uint8_t> holes(static_cast<size_t>(cells) * cells, 0);
    const auto cut = [&](int x, int z, int w, int h)
    {
        for (int cz = z; cz < z + h; ++cz)
        {
            for (int cx = x; cx < x + w; ++cx)
            {
                holes[static_cast<size_t>(cz) * cells + cx] = 1;
            }
        }
    };
    cut(30, 9, 5, 3);
    cut(31, 31, 3, 2);
    cut(45, 34, 1, 1);
    cut(33, 50, 2, 7);
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh, holes.data()));
    ExpectPiecesMeet(mesh, true);
}

// No edge inside a piece belongs to one triangle alone, at any level, but
// along a hole: anything else is a crack. And every triangle faces up.
void ExpectNoCrackInAPiece(const TerrainHeights& heights, const std::vector<uint8_t>& holes)
{
    const int n = heights.resolution;
    const int cells = n - 1;
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh, holes.empty() ? nullptr : holes.data()));
    const auto hole = [&](int x, int z)
    {
        return !holes.empty() && x >= 0 && z >= 0 && x < cells && z < cells &&
               holes[static_cast<size_t>(z) * cells + x] != 0;
    };
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = mesh.chunks[c];
        const int x0 = static_cast<int>(c % mesh.chunksAcross) * mesh.chunkCells;
        const int z0 = static_cast<int>(c / mesh.chunksAcross) * mesh.chunkCells;
        for (int level = 0; level < mesh.levels; ++level)
        {
            // Each ground edge with how many triangles share it.
            std::vector<std::pair<uint64_t, int>> edges;
            for (uint32_t i = 0; i < chunk.indexCount[level]; i += 3)
            {
                const uint32_t* t = &mesh.indices[chunk.firstIndex[level] + i];
                for (int e = 0; e < 3; ++e)
                {
                    const uint32_t a = std::min(t[e], t[(e + 1) % 3]);
                    const uint32_t b = std::max(t[e], t[(e + 1) % 3]);
                    edges.emplace_back((static_cast<uint64_t>(a) << 32) | b, 1);
                }
            }
            std::sort(edges.begin(), edges.end());
            for (size_t i = 0; i < edges.size(); ++i)
            {
                if ((i > 0 && edges[i - 1].first == edges[i].first) ||
                    (i + 1 < edges.size() && edges[i + 1].first == edges[i].first))
                {
                    continue;
                }
                // An edge of one triangle: on the piece's border, or along
                // the hole, open all the way down one side. Anything else is
                // a crack.
                const int a = static_cast<int>(edges[i].first >> 32);
                const int b = static_cast<int>(edges[i].first & 0xFFFFFFFFu);
                const int ax = a % n, az = a / n, bx = b % n, bz = b / n;
                const bool border = (ax == bx && (ax == x0 || ax == x0 + mesh.chunkCells)) ||
                                    (az == bz && (az == z0 || az == z0 + mesh.chunkCells));
                bool before = ax == bx || az == bz;
                bool after = before;
                for (int t = std::min(az, bz); ax == bx && t < std::max(az, bz); ++t)
                {
                    before = before && hole(ax - 1, t);
                    after = after && hole(ax, t);
                }
                for (int t = std::min(ax, bx); az == bz && t < std::max(ax, bx); ++t)
                {
                    before = before && hole(t, az - 1);
                    after = after && hole(t, az);
                }
                const bool besideHole = before || after;
                ASSERT_TRUE(border || besideHole) << "a crack at level " << level << " from (" << ax << ", " << az
                                                  << ") to (" << bx << ", " << bz << ")";
            }
            for (uint32_t i = 0; i < chunk.indexCount[level]; i += 3)
            {
                const uint32_t at = chunk.firstIndex[level] + i;
                const Deki::Vector3& a = mesh.vertices[mesh.indices[at]].position;
                const Deki::Vector3 u = mesh.vertices[mesh.indices[at + 1]].position - a;
                const Deki::Vector3 v = mesh.vertices[mesh.indices[at + 2]].position - a;
                ASSERT_GT(u.z * v.x - u.x * v.z, 0.0f) << "faces up";
            }
        }
    }
}

TEST(TerrainGenerator, NoCrackOpensRoundAHole)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    const int n = heights.resolution;
    const int cells = n - 1;
    // A round hole, its edge through coarse cells of every level.
    std::vector<uint8_t> holes(static_cast<size_t>(cells) * cells, 0);
    for (int z = 0; z < cells; ++z)
    {
        for (int x = 0; x < cells; ++x)
        {
            const float dx = static_cast<float>(x) - 21.3f;
            const float dz = static_cast<float>(z) - 37.6f;
            holes[static_cast<size_t>(z) * cells + x] = dx * dx + dz * dz < 9.7f * 9.7f ? 1 : 0;
        }
    }
    ExpectNoCrackInAPiece(heights, holes);
}

TEST(TerrainGenerator, NoCrackOpensInAPiece)
{
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(Small(), heights));
    ExpectNoCrackInAPiece(heights, {});
}

TEST(TerrainGenerator, PiecesMeetCornerForCornerWhereAHoledPieceMeetsAWholeOne)
{
    // Sixteen pieces, a hole in one of them away from its sides. The lines
    // round that piece keep every corner, the rest one in kEdgeStep: the
    // whole pieces beside it draw one side fine and the others coarse, and
    // a fine stretch of a line runs on into a coarse one at its corners.
    TerrainSpec spec = Small();
    spec.resolution = 129;
    spec.size = 256.0f;
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    const int cells = heights.resolution - 1;
    std::vector<uint8_t> holes(static_cast<size_t>(cells) * cells, 0);
    for (int z = 44; z < 50; ++z)
    {
        for (int x = 40; x < 47; ++x)
        {
            holes[static_cast<size_t>(z) * cells + x] = 1;
        }
    }
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh, holes.data()));
    ASSERT_EQ(mesh.chunksAcross, 4);
    ExpectPiecesMeet(mesh, false);
    ExpectNoCrackInAPiece(heights, holes);
}

TEST(TerrainGenerator, LevelsGetCoarser)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh));
    ASSERT_GT(mesh.levels, 3);
    for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = mesh.chunks[c];
        for (int level = 1; level < mesh.levels; ++level)
        {
            EXPECT_LT(chunk.indexCount[level], chunk.indexCount[level - 1]);
        }
        // The coarsest is one cell, fanned out to the corners along the
        // lines it shares with other pieces.
        EXPECT_LE(chunk.indexCount[mesh.levels - 1], static_cast<uint32_t>(4 * mesh.chunkCells * 3));
    }
}

TEST(TerrainGenerator, NearPiecesFinerThanFarOnes)
{
    // Ground wide enough that its far side is a long way off.
    TerrainSpec spec = Small();
    spec.resolution = 257;
    spec.size = 2000.0f;
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    TerrainMesh mesh;
    ASSERT_TRUE(BuildTerrainMesh(heights, mesh));
    // Looking along -z from just inside the near edge, above the ground.
    const Deki::Vector3 eye(0.0f, spec.height + 2.0f, spec.size * 0.5f - 1.0f);
    const Deki::Mat4 toClip =
        Deki3D::Mul(Deki3D::Perspective(1.0f, 1.5f, 0.1f, 2000.0f),
                    Deki3D::LookAt(eye, eye + Deki::Vector3(0.0f, -0.3f, -1.0f), Deki::Vector3(0.0f, 1.0f, 0.0f)));
    std::vector<int8_t> levels(mesh.ChunkCount());
    DekiTerrain::ChooseLevels(mesh, toClip, eye, 600.0f, 2.0f, levels.data());
    const int across = mesh.chunksAcross;
    const int middle = across / 2;
    const int8_t near = levels[static_cast<size_t>(across - 1) * across + middle];
    const int8_t far = levels[static_cast<size_t>(0) * across + middle];
    ASSERT_GE(near, 0);
    ASSERT_GE(far, 0);
    EXPECT_LT(near, far);

    // Turned round, the ground is behind the eye and nothing is drawn but the
    // pieces it stands over.
    const Deki::Mat4 away =
        Deki3D::Mul(Deki3D::Perspective(1.0f, 1.5f, 0.1f, 2000.0f),
                    Deki3D::LookAt(eye, eye + Deki::Vector3(0.0f, 0.0f, 1.0f), Deki::Vector3(0.0f, 1.0f, 0.0f)));
    DekiTerrain::ChooseLevels(mesh, away, eye, 600.0f, 2.0f, levels.data());
    int drawn = 0;
    for (int8_t level : levels)
    {
        drawn += level >= 0 ? 1 : 0;
    }
    EXPECT_LE(drawn, across);
    EXPECT_EQ(levels[0], -1);
}

TEST(TerrainGenerator, SampleMatchesTheCornersAndBlendsBetweenThem)
{
    const TerrainSpec spec = Small();
    TerrainHeights heights;
    ASSERT_TRUE(GenerateHeights(spec, heights));
    const float step = heights.size / static_cast<float>(heights.resolution - 1);
    const float half = heights.size * 0.5f;
    for (int z = 0; z < heights.resolution; z += 7)
    {
        for (int x = 0; x < heights.resolution; x += 5)
        {
            EXPECT_NEAR(heights.Sample(x * step - half, z * step - half), heights.At(x, z), 1e-3f);
        }
    }
    // Between them, the four round it, each by how near it is: a quarter of
    // a cell along x and most of one along z.
    const float fx = 0.25f;
    const float fz = 0.6f;
    for (int z = 0; z + 1 < heights.resolution; z += 7)
    {
        for (int x = 0; x + 1 < heights.resolution; x += 5)
        {
            const float left = heights.At(x, z) * (1.0f - fz) + heights.At(x, z + 1) * fz;
            const float right = heights.At(x + 1, z) * (1.0f - fz) + heights.At(x + 1, z + 1) * fz;
            EXPECT_NEAR(heights.Sample((x + fx) * step - half, (z + fz) * step - half), left + (right - left) * fx,
                        1e-3f)
                << x << ", " << z;
        }
    }
}

}  // namespace
