// What a terrain promises whatever its textures and files are made of: a
// layer's colour is its photo's average, and grey without one; its rules lay
// the ground, rock and snow where the lie of the ground says; a hole keeps
// its shape at every level; and what stands on the ground can ask it what
// lies where. The equations these follow are TerrainEquationsTests'.

#include "TerrainAsset.h"
#include "TerrainTextures.h"
#include "editor/TerrainHeightmap.h"
#include "editor/TerrainSource.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{

using namespace DekiTerrain;

TEST(TerrainTextures, APhotosColourIsItsAverage)
{
    // Stripes, dark and light: the colour between.
    std::vector<uint8_t> stripes(static_cast<size_t>(64) * 64 * 3);
    for (size_t i = 0; i < static_cast<size_t>(64) * 64; ++i)
    {
        stripes[i * 3] = stripes[i * 3 + 1] = stripes[i * 3 + 2] = (i % 64) / 4 % 2 == 0 ? 40 : 120;
    }
    float colour[3] = {};
    ASSERT_TRUE(AverageColour(GroundImage{ stripes.data(), 64, 64, Deki3D::TexelFormat::RGB888 }, colour));
    EXPECT_NEAR(colour[0] * 255.0f, 80.0f, 1.0f);
}

TEST(TerrainTextures, AMissingPhotoIsGrey)
{
    float colour[3] = {};
    EXPECT_FALSE(AverageColour(GroundImage{}, colour));
    EXPECT_FLOAT_EQ(colour[1], 0.5f);
}

namespace
{

// Ground of `n` corners: flat at `level` (0 to 1 of 40), with a cliff (a
// steep ramp) on the right.
TerrainSource Ground(int n, float level, bool cliff, int layers = 4)
{
    TerrainSource s;
    s.resolution = n;
    s.size = 64.0f;
    s.height = 40.0f;
    s.weightSide = 64;
    s.layers.assign(static_cast<size_t>(layers), TerrainLayer{});
    s.Reset(level);
    if (cliff)
    {
        for (int z = 0; z < n; ++z)
        {
            for (int x = n / 2; x < n; ++x)
            {
                const float ramp = std::min(1.0f, level + static_cast<float>(x - n / 2) * 0.08f);
                s.heights[static_cast<size_t>(z) * n + x] = static_cast<uint16_t>(ramp * 65535.0f);
            }
        }
    }
    return s;
}

// The share of `layer` at weight texel (x, y), 0 to 1 of the texel's sum.
float ShareAt(const TerrainSource& s, int layer, int x, int y)
{
    const size_t n = s.layers.size();
    const uint8_t* texel = &s.weights[(static_cast<size_t>(y) * s.weightSide + x) * n];
    float sum = 0.0f;
    for (size_t l = 0; l < n; ++l)
    {
        sum += texel[l];
    }
    return sum > 0.0f ? texel[layer] / sum : 0.0f;
}

}  // namespace

TEST(TerrainTextures, RulesLayTheGroundRockAndSnow)
{
    TerrainSource low = Ground(65, 0.1f, true);
    low.rules.bareEarth = -1.0f;  // the least earth: none on this ground
    low.rules.snowLine = 0.9f;
    ASSERT_TRUE(PaintTerrainByRules(low));
    // The flat half, short of where the cliff's slope reaches.
    for (int y = 0; y < low.weightSide; ++y)
    {
        for (int x = 0; x < 29; ++x)
        {
            ASSERT_GT(ShareAt(low, low.rules.ground, x, y), 0.95f)
                << "flat low ground is the ground layer, at " << x << ", " << y;
        }
    }
    EXPECT_GT(ShareAt(low, low.rules.rock, 40, 32), 0.6f) << "the cliff is rock";

    TerrainSource high = Ground(65, 0.95f, false);
    high.rules.snowLine = 0.6f;
    ASSERT_TRUE(PaintTerrainByRules(high));
    EXPECT_GT(ShareAt(high, high.rules.snow, 32, 32), 0.95f) << "flat high ground is snow";
}

TEST(TerrainTextures, MoreBareEarthLaysMoreEarth)
{
    double earth[2] = {};
    for (int i = 0; i < 2; ++i)
    {
        TerrainSource s = Ground(65, 0.1f, false);
        s.rules.bareEarth = i == 0 ? -0.5f : 0.5f;
        ASSERT_TRUE(PaintTerrainByRules(s));
        for (int y = 0; y < s.weightSide; ++y)
        {
            for (int x = 0; x < s.weightSide; ++x)
            {
                earth[i] += ShareAt(s, s.rules.earth, x, y);
            }
        }
    }
    EXPECT_GT(earth[1], earth[0] * 1.5 + 1.0);
}

TEST(TerrainTextures, ARuleLayerPastTheCountLaysNothing)
{
    TerrainSource s = Ground(65, 0.95f, false, 2);  // layers 0 and 1 only
    s.rules.snowLine = 0.6f;                        // snow is layer 3: none here
    ASSERT_TRUE(PaintTerrainByRules(s));
    EXPECT_GT(ShareAt(s, 0, 32, 32), 0.95f) << "it falls to the ground layer";
}

TEST(TerrainBake, AHoleIsCutFromTheGround)
{
    TerrainSource holed = Ground(65, 0.2f, false);
    // A hole over a quarter of the ground, in the middle.
    for (int y = 16; y < 48; ++y)
    {
        for (int x = 16; x < 48; ++x)
        {
            holed.holes[static_cast<size_t>(y) * holed.weightSide + x] = 255;
        }
    }
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(holed, nullptr, baked));
    // At the coarsest level the hole keeps its shape, its edge drawn fine:
    // the ground it covers, seen from above, is the finest level's, no more
    // over the hole and no less round it.
    const TerrainMesh& mesh = baked.Mesh();
    const auto covered = [&](int level)
    {
        double area = 0.0;
        for (uint32_t c = 0; c < mesh.ChunkCount(); ++c)
        {
            const TerrainChunk& chunk = mesh.chunks[c];
            for (uint32_t i = 0; i < chunk.indexCount[level]; i += 3)
            {
                const uint32_t* t = &mesh.indices[chunk.firstIndex[level] + i];
                const Deki::Vector3& p = mesh.vertices[t[0]].position;
                const Deki::Vector3 u = mesh.vertices[t[1]].position - p;
                const Deki::Vector3 v = mesh.vertices[t[2]].position - p;
                area += std::fabs(static_cast<double>(u.z) * v.x - static_cast<double>(u.x) * v.z) * 0.5;
            }
        }
        return area;
    };
    const double fine = covered(0);
    EXPECT_NEAR(fine, 64.0 * 64.0 * 0.75, 64.0 * 64.0 * 0.1) << "a quarter of the ground, 64 across, is gone";
    EXPECT_NEAR(covered(mesh.levels - 1), fine, fine * 1e-4);
}

TEST(TerrainBake, AHeightmapIsReadBetweenItsPixels)
{
    // A 3 x 2 ramp, dark on the left and light on the right.
    const uint16_t ramp[6] = { 0, 30000, 60000, 0, 30000, 60000 };
    const std::vector<uint16_t> heights = ResampleHeights(ramp, 3, 2, 5);
    ASSERT_EQ(heights.size(), 25u);
    EXPECT_EQ(heights[0], 0);
    EXPECT_EQ(heights[2], 30000) << "the middle column is the middle pixel";
    EXPECT_EQ(heights[1], 15000) << "between two pixels, between their heights";
    EXPECT_EQ(heights[4], 60000);
    EXPECT_EQ(heights[24], 60000);
}

// What stands or grows on the ground asks it: masks, layers, which way it faces.

// Paints `mask` whole on the texels from column `from` on.
void PaintRight(TerrainSource& s, int mask, int from)
{
    for (int z = 0; z < s.weightSide; ++z)
    {
        for (int x = from; x < s.weightSide; ++x)
        {
            s.masks[static_cast<size_t>(mask)].values[static_cast<size_t>(z) * s.weightSide + x] = 255;
        }
    }
}

// Lays `layer` alone on the texels from column `from` on.
void LayRight(TerrainSource& s, int layer, int from)
{
    const size_t n = s.layers.size();
    for (int z = 0; z < s.weightSide; ++z)
    {
        for (int x = from; x < s.weightSide; ++x)
        {
            uint8_t* texel = &s.weights[(static_cast<size_t>(z) * s.weightSide + x) * n];
            std::fill(texel, texel + n, uint8_t{ 0 });
            texel[layer] = 255;
        }
    }
}

TEST(TerrainBake, APaintedMaskIsReadWhereItWasPainted)
{
    TerrainSource s = Ground(65, 0.3f, false);
    ASSERT_EQ(s.AddMask("grass"), 0);
    PaintRight(s, 0, s.weightSide / 2);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    const int32_t grass = baked.FindMask("grass");
    ASSERT_GE(grass, 0);
    // The ground is 64 across, its middle at 0.
    EXPECT_NEAR(baked.MaskAt(grass, 20.0f, 0.0f), 1.0f, 0.01f);
    EXPECT_NEAR(baked.MaskAt(grass, -20.0f, 5.0f), 0.0f, 0.01f);
    EXPECT_NEAR(baked.MaskAt(grass, 500.0f, 0.0f), 1.0f, 0.01f) << "off the ground it is read at its edge";
    EXPECT_FLOAT_EQ(baked.MaskAt(-1, 20.0f, 0.0f), 0.0f);
}

TEST(TerrainBake, TheGroundTellsItsLayersAndWhichWayItFaces)
{
    TerrainSource s = Ground(65, 0.1f, true);
    LayRight(s, 2, s.weightSide / 2);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    float shares[6] = {};
    baked.LayersAt(-20.0f, 0.0f, shares, 4);
    EXPECT_NEAR(shares[0], 1.0f, 0.02f);
    baked.LayersAt(20.0f, 0.0f, shares, 6);
    EXPECT_NEAR(shares[2], 1.0f, 0.02f);
    EXPECT_NEAR(shares[0] + shares[1] + shares[2] + shares[3], 1.0f, 0.001f);
    EXPECT_FLOAT_EQ(shares[4] + shares[5], 0.0f) << "past the terrain's layers there is none";

    const Deki::Vector3 level = baked.NormalAt(-20.0f, 0.0f);
    EXPECT_NEAR(level.y, 1.0f, 0.001f);
    const Deki::Vector3 ramp = baked.NormalAt(8.0f, 0.0f);
    EXPECT_LT(ramp.x, -0.5f) << "the ramp rises to the right: it faces left";
    EXPECT_NEAR(ramp.x * ramp.x + ramp.y * ramp.y + ramp.z * ramp.z, 1.0f, 0.001f);

    float rgb[3] = {};
    EXPECT_TRUE(baked.ColourAt(-20.0f, 0.0f, rgb));
    EXPECT_GT(rgb[1], 0.2f);
    EXPECT_LT(rgb[1], 0.9f);
}

}  // namespace
