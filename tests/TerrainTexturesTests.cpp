// What a baked terrain promises: a layer's colour, its photo's average, from
// any texel format; each corner carrying its layers, a byte each, and the
// colour they mix to; a shape map facing as the ground does; the rules that
// lay the weights; holes cut from the mesh; and the files the editor keeps
// and the game loads.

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

// The shader's variant is the Terrain's Detail, less what a build leaves
// out; a relief drawn only near is a variant of its own for each step.
TEST(TerrainTextures, TheGroundsVariantIsItsDetailLessWhatABuildLeavesOut)
{
    EXPECT_EQ(GroundVariant(0, true, true, 0.0f), 0);
    EXPECT_EQ(GroundVariant(1, true, true, 0.0f), 1);
    EXPECT_EQ(GroundVariant(2, true, true, 0.0f), 2);
    EXPECT_EQ(GroundVariant(2, true, false, 0.0f), 1) << "no relief: High is drawn as Medium";
    EXPECT_EQ(GroundVariant(2, false, true, 0.0f), 0) << "no photos: everything is drawn as Low";
    EXPECT_EQ(GroundVariant(1, true, true, 12.0f), 1) << "a distance for the relief adds none";
    EXPECT_EQ(GroundVariant(2, true, false, 12.0f), 1);
    EXPECT_EQ(GroundVariant(2, true, true, 12.0f), 2 + 4);
    EXPECT_EQ(GroundVariant(2, true, true, 13.0f), 2 + 4) << "to the nearest step";
    EXPECT_EQ(GroundVariant(2, true, true, 0.5f), 2 + 1) << "one step at least";
    EXPECT_EQ(GroundVariant(2, true, true, 500.0f), 2 + kMostReliefSteps);
    EXPECT_LE(2 + kMostReliefSteps, 15) << "a shader has 16 variants";
}

TEST(TerrainTextures, APhotosColourIsItsAverageInAnyFormat)
{
    const uint8_t rgb[3] = { 200, 10, 10 };
    const uint8_t rgba[4] = { 10, 200, 10, 255 };
    const uint8_t rgb565[2] = { 0x1F, 0x00 };  // pure blue, little-endian
    const uint8_t alpha[1] = { 90 };
    const GroundImage images[4] = {
        GroundImage{ rgb, 1, 1, Deki3D::TexelFormat::RGB888 },
        GroundImage{ rgba, 1, 1, Deki3D::TexelFormat::RGBA8888 },
        GroundImage{ rgb565, 1, 1, Deki3D::TexelFormat::RGB565 },
        GroundImage{ alpha, 1, 1, Deki3D::TexelFormat::ALPHA8 },
    };
    const float averages[4][3] = { { 200, 10, 10 }, { 10, 200, 10 }, { 0, 0, 255 }, { 255, 255, 255 } };
    for (int i = 0; i < 4; ++i)
    {
        float colour[3] = {};
        ASSERT_TRUE(AverageColour(images[i], colour));
        for (int ch = 0; ch < 3; ++ch)
        {
            EXPECT_NEAR(colour[ch], averages[i][ch] / 255.0f, 0.002f);
        }
    }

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

// A flat surface (facing up, shade 1) n to a side.
std::vector<uint8_t> FlatSurface(int n)
{
    std::vector<uint8_t> surface(static_cast<size_t>(n) * n * 4);
    for (size_t i = 0; i < static_cast<size_t>(n) * n; ++i)
    {
        surface[i * 4 + 0] = 128;
        surface[i * 4 + 1] = 128;
        surface[i * 4 + 2] = static_cast<uint8_t>(255.0f / DekiTerrain::kGroundShadeRange + 0.5f);
        surface[i * 4 + 3] = 255;
    }
    return surface;
}

// Weights `side` a side, `layers` a texel: `right` on the right half, `left`
// on the left.
std::vector<uint8_t> Weights(int side, int layers, int right, int left)
{
    std::vector<uint8_t> w(static_cast<size_t>(side) * side * layers, 0);
    for (int y = 0; y < side; ++y)
    {
        for (int x = 0; x < side; ++x)
        {
            w[(static_cast<size_t>(y) * side + x) * layers + (x < side / 2 ? left : right)] = 255;
        }
    }
    return w;
}

// A grid of `n` corners a side, flat, as BuildTerrainMesh leaves it before
// it is painted.
TerrainMesh FlatGrid(int n)
{
    TerrainMesh mesh;
    mesh.resolution = n;
    EXPECT_TRUE(mesh.vertices.Allocate(static_cast<size_t>(n) * n, Deki::Memory::External));
    EXPECT_TRUE(mesh.surface.Allocate(static_cast<size_t>(n) * n * 4, Deki::Memory::External));
    const std::vector<uint8_t> surface = FlatSurface(n);
    std::memcpy(mesh.surface.Data(), surface.data(), surface.size());
    for (size_t i = 0; i < mesh.vertices.Count(); ++i)
    {
        mesh.vertices[i] = Deki3D::VertexPNTCD{};
    }
    return mesh;
}

TEST(TerrainTextures, EachCornerCarriesItsLayersAndTheirColour)
{
    constexpr int kCorners = 33;
    TerrainMesh mesh = FlatGrid(kCorners);
    // Layer 7, the last a corner carries, on the left; layer 2 on the right.
    const std::vector<uint8_t> weights = Weights(64, 8, 2, 7);
    float colours[8][3] = {};
    colours[2][0] = 1.0f;  // red
    colours[7][2] = 1.0f;  // blue
    GroundSpec spec;
    spec.surface = mesh.surface.Data();
    spec.surfaceResolution = kCorners;
    spec.weights = weights.data();
    spec.weightSide = 64;
    spec.layerCount = 8;
    spec.colours = colours;
    spec.patches = 0.0f;
    Deki::Buffer<TerrainCorner> corners;
    ASSERT_TRUE(PaintTerrainMesh(spec, mesh, &corners));
    ASSERT_EQ(corners.Count(), static_cast<size_t>(kCorners) * kCorners);
    const Deki3D::VertexPNTCD& left = mesh.vertices[static_cast<size_t>(16) * kCorners + 2];
    const Deki3D::VertexPNTCD& right = mesh.vertices[static_cast<size_t>(16) * kCorners + kCorners - 3];
    EXPECT_EQ(left.data[7], 255) << "the eighth layer, in the second four bytes";
    EXPECT_EQ(left.data[2], 0);
    EXPECT_EQ(right.data[2], 255);
    EXPECT_EQ(left.color, 0xFFFF0000u) << "blue, at shade 1";
    EXPECT_EQ(right.color, 0xFF0000FFu) << "red";
    const TerrainCorner& paint = corners[static_cast<size_t>(16) * kCorners + 2];
    EXPECT_EQ(paint.colour, left.color);
    EXPECT_EQ(std::memcmp(paint.layers, left.data, sizeof(left.data)), 0) << "the same paint, row by row";

    // Where the two meet, a corner's bytes still add up to 255.
    for (int x = 0; x < kCorners; ++x)
    {
        const uint8_t* data = mesh.vertices[static_cast<size_t>(5) * kCorners + x].data;
        int sum = 0;
        for (int layer = 0; layer < 8; ++layer)
        {
            sum += data[layer];
        }
        EXPECT_EQ(sum, 255) << "corner " << x;
    }
}

TEST(TerrainTextures, NoWeightsIsTheFirstLayer)
{
    TerrainMesh mesh = FlatGrid(17);
    std::vector<uint8_t> weights(static_cast<size_t>(16) * 16 * 2, 0);
    float colours[2][3] = { { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } };
    GroundSpec spec;
    spec.surface = mesh.surface.Data();
    spec.surfaceResolution = 17;
    spec.weights = weights.data();
    spec.weightSide = 16;
    spec.layerCount = 2;
    spec.colours = colours;
    spec.patches = 0.0f;
    ASSERT_TRUE(PaintTerrainMesh(spec, mesh));
    EXPECT_EQ(mesh.vertices[100].data[0], 255);
    EXPECT_EQ(mesh.vertices[100].color, 0xFF00FF00u);
}

TEST(TerrainTextures, TheShapeMapFacesAsTheGroundDoes)
{
    const std::vector<uint8_t> surface = FlatSurface(33);
    GroundSpec spec;
    spec.surface = surface.data();
    spec.surfaceResolution = 33;
    Deki::Buffer<uint8_t> shape;
    ASSERT_TRUE(BuildShapeMap(spec, shape));
    ASSERT_EQ(shape.Count(), static_cast<size_t>(kShapeMapSide) * kShapeMapSide * 4);
    uint8_t* texel = shape.Data() + (static_cast<size_t>(500) * kShapeMapSide + 300) * 4;
    EXPECT_NEAR(texel[0], 128, 1) << "flat ground faces up";
    EXPECT_NEAR(texel[1], 128, 1);
    EXPECT_NEAR(texel[2], 204, 1) << "no crags: 1 over 1.25";

    // Ground rising a metre a metre toward +x and falling half that toward
    // +z faces down both: its normal is (-1, 1, 0.5) over 1.5.
    TerrainHeights slope;
    slope.resolution = 33;
    slope.size = 32.0f;
    ASSERT_TRUE(slope.heights.Allocate(static_cast<size_t>(33) * 33, Deki::Memory::External));
    for (int z = 0; z < 33; ++z)
    {
        for (int x = 0; x < 33; ++x)
        {
            slope.heights[static_cast<size_t>(z) * 33 + x] =
                20.0f + static_cast<float>(x) - 0.5f * static_cast<float>(z);
        }
    }
    TerrainMesh ground;
    ASSERT_TRUE(BuildTerrainMesh(slope, ground));
    spec.surface = ground.surface.Data();
    ASSERT_TRUE(BuildShapeMap(spec, shape));
    texel = shape.Data() + (static_cast<size_t>(500) * kShapeMapSide + 300) * 4;
    EXPECT_NEAR(texel[0], 43, 2) << "facing -x: (1 - 2 / 3) / 2 of 255";
    EXPECT_NEAR(texel[1], 170, 2) << "facing +z: (1 + 1 / 3) / 2 of 255";
}

TEST(TerrainTextures, NoSurfaceOrWeightsMakesNothing)
{
    Deki::Buffer<uint8_t> shape;
    EXPECT_FALSE(BuildShapeMap(GroundSpec{}, shape));
    TerrainMesh mesh = FlatGrid(9);
    GroundSpec spec;
    spec.surface = mesh.surface.Data();
    spec.surfaceResolution = 9;
    EXPECT_FALSE(PaintTerrainMesh(spec, mesh)) << "no weights";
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

TEST(TerrainFiles, TheSourceReadsBackAsItWasWritten)
{
    TerrainSource s = Ground(65, 0.3f, true, 6);
    s.layers[2].texture = "0123abcd-0000-1111-2222-333344445555";
    s.generator.seed = 42;
    s.rules.sand = 5;
    s.weights[17] = 99;
    s.holes[300] = 255;
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodeTerrainSource(s, bytes));
    TerrainSource back;
    std::string error;
    ASSERT_TRUE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error)) << error;
    EXPECT_EQ(back.resolution, s.resolution);
    EXPECT_EQ(back.LayerCount(), 6);
    EXPECT_TRUE(back.layers[2] == s.layers[2]);
    EXPECT_EQ(back.generator.seed, 42);
    EXPECT_EQ(back.rules.sand, 5);
    EXPECT_TRUE(back.heights == s.heights);
    EXPECT_TRUE(back.holes == s.holes);
    EXPECT_TRUE(back.weights == s.weights);

    bytes.resize(bytes.size() - 1);
    EXPECT_FALSE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error));
    EXPECT_FALSE(error.empty());
}

namespace
{

std::vector<uint8_t> s_Grey(32 * 32 * 4, 120);

std::vector<GroundImage> GreyPhotos(int count)
{
    std::vector<GroundImage> photos(static_cast<size_t>(count));
    for (GroundImage& p : photos)
    {
        p.pixels = s_Grey.data();
        p.width = 32;
        p.height = 32;
    }
    return photos;
}

}  // namespace

TEST(TerrainFiles, ABakedTerrainLoadsAsItWasBaked)
{
    TerrainSource s = Ground(65, 0.2f, true, 6);
    ASSERT_TRUE(PaintTerrainByRules(s));
    const std::vector<GroundImage> photos = GreyPhotos(6);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, photos.data(), baked));
    ASSERT_TRUE(baked.Valid());
    ASSERT_TRUE(baked.ShapeMap().Valid());
    EXPECT_EQ(baked.ShapeMap().width, kShapeMapSide);
    EXPECT_EQ(baked.LayerCount(), 6);

    Deki::Buffer<uint8_t> file;
    ASSERT_TRUE(baked.Encode(file));
    TerrainAsset loaded;
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));
    EXPECT_EQ(loaded.Mesh().VertexCount(), baked.Mesh().VertexCount());
    EXPECT_EQ(loaded.Mesh().IndexCount(), baked.Mesh().IndexCount());
    EXPECT_EQ(loaded.Mesh().ChunkCount(), baked.Mesh().ChunkCount());
    EXPECT_EQ(loaded.LayerCount(), 6);
    EXPECT_NEAR(loaded.Heights().Sample(20.0f, 0.0f), baked.Heights().Sample(20.0f, 0.0f), 0.01f);
    EXPECT_EQ(std::memcmp(loaded.ShapeMap().pixels, baked.ShapeMap().pixels,
                          static_cast<size_t>(kShapeMapSide) * kShapeMapSide * 4),
              0);
    EXPECT_EQ(loaded.Mesh().vertices[100].color, baked.Mesh().vertices[100].color);
    EXPECT_EQ(std::memcmp(loaded.Mesh().vertices[100].data, baked.Mesh().vertices[100].data, 8), 0);
    float before[6] = {};
    float after[6] = {};
    baked.LayersAt(10.0f, -3.0f, before, 6);
    loaded.LayersAt(10.0f, -3.0f, after, 6);
    for (int layer = 0; layer < 6; ++layer)
    {
        EXPECT_FLOAT_EQ(after[layer], before[layer]);
    }

    ASSERT_TRUE(baked.Horizons().Valid());
    ASSERT_TRUE(loaded.Horizons().Valid());
    EXPECT_EQ(std::memcmp(loaded.Horizons().pixels, baked.Horizons().pixels,
                          static_cast<size_t>(kHorizonMapSide) * kHorizonMapSide * 4),
              0);

    file.Data()[0] = 'X';
    EXPECT_FALSE(loaded.LoadFromMemory(file.Data(), file.Count()));
    file.Data()[0] = 'D';
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));
    // Nor one cut short, nor one of another version.
    EXPECT_FALSE(loaded.LoadFromMemory(file.Data(), file.Count() - 1));
    const uint32_t newer = kTerrainAssetVersion + 1;
    std::memcpy(file.Data() + offsetof(TerrainAssetHeader, version), &newer, sizeof(newer));
    EXPECT_FALSE(loaded.LoadFromMemory(file.Data(), file.Count()));
}

TEST(TerrainTextures, AWallStandsAboveTheHorizonOnItsOwnSideOnly)
{
    // Flat ground 100 across, with a wall 10 high and 8 corners thick along
    // its +x edge: the search steps further apart the further it looks, so
    // a far wall has to be thick to be seen, as a mountain is.
    TerrainHeights ground;
    ground.resolution = 65;
    ground.size = 100.0f;
    ASSERT_TRUE(ground.heights.Allocate(65 * 65, Deki::Memory::External));
    for (int z = 0; z < 65; ++z)
    {
        for (int x = 0; x < 65; ++x)
        {
            ground.heights[static_cast<size_t>(z) * 65 + x] = x >= 56 ? 10.0f : 0.0f;
        }
    }
    Deki::Buffer<uint8_t> map;
    ASSERT_TRUE(BuildHorizonMap(ground, map));
    ASSERT_EQ(map.Count(), static_cast<size_t>(kHorizonMapSide) * kHorizonMapSide * 4);
    const auto sine = [&](int x, int y, int way)
    {
        const float stored = map[(static_cast<size_t>(y) * kHorizonMapSide + x) * 4 + way] / 255.0f;
        return stored * stored;
    };
    // In the middle, 37.5 from the wall's top 10 up: looking along +x it
    // stands at about 15 degrees; the other ways see flat ground.
    const int middle = kHorizonMapSide / 2;
    EXPECT_NEAR(sine(middle, middle, 0), 10.0f / std::sqrt(10.0f * 10.0f + 37.5f * 37.5f), 0.02f);
    EXPECT_EQ(sine(middle, middle, 1), 0.0f);
    EXPECT_EQ(sine(middle, middle, 2), 0.0f);
    EXPECT_EQ(sine(middle, middle, 3), 0.0f);
    // Nearer the wall it stands higher.
    EXPECT_GT(sine(kHorizonMapSide * 3 / 4, middle, 0), sine(middle, middle, 0));
}

TEST(TerrainTextures, NoHeightsMakeNoHorizonMap)
{
    TerrainHeights none;
    Deki::Buffer<uint8_t> map;
    EXPECT_FALSE(BuildHorizonMap(none, map));
}

TEST(TerrainTextures, ALayerTextureIsItsPhotoAgainstItsAverage)
{
    // Half the texels dark, half light: an average of 100, 50, 25.
    std::vector<uint8_t> photo(8 * 8 * 3);
    for (size_t i = 0; i < 64; ++i)
    {
        const bool light = (i / 8) < 4;
        photo[i * 3] = light ? 150 : 50;
        photo[i * 3 + 1] = light ? 75 : 25;
        photo[i * 3 + 2] = light ? 50 : 0;
    }
    const GroundImage photos[2] = { GroundImage{ photo.data(), 8, 8, Deki3D::TexelFormat::RGB888 }, GroundImage{} };
    Deki::Buffer<uint8_t> layers;
    ASSERT_TRUE(BuildLayerTextures(photos, 2, layers));
    constexpr size_t kImage = static_cast<size_t>(kLayerTextureSide) * kLayerTextureSide * 4;
    ASSERT_EQ(layers.Count(), kImage * 2);
    // The first layer's average, 128 a channel, as it is far from the edges
    // of its light half (1.5 times its average) and its dark half (half).
    double sum[3] = {};
    for (size_t i = 0; i < kImage / 4; ++i)
    {
        for (int ch = 0; ch < 3; ++ch)
        {
            sum[ch] += layers[i * 4 + ch];
        }
    }
    for (int ch = 0; ch < 3; ++ch)
    {
        EXPECT_NEAR(sum[ch] / (kImage / 4), 128.0, 1.0);
    }
    const size_t light = (static_cast<size_t>(kLayerTextureSide) / 8 * kLayerTextureSide + kLayerTextureSide / 2) * 4;
    const size_t dark = (static_cast<size_t>(kLayerTextureSide) * 7 / 8 * kLayerTextureSide + kLayerTextureSide / 2) * 4;
    EXPECT_NEAR(layers[light], 192, 1);
    EXPECT_NEAR(layers[light + 1], 192, 1);
    EXPECT_EQ(layers[light + 2], 255);  // twice its average, past the most a texel holds
    EXPECT_NEAR(layers[dark], 64, 1);
    EXPECT_NEAR(layers[dark + 2], 0, 1);
    // The photo has no height of its own, so how bright it is stands in.
    EXPECT_NEAR(layers[light + 3], 199, 1);
    EXPECT_NEAR(layers[dark + 3], 57, 1);
    // A layer without a photo is its average all over.
    for (size_t i = kImage; i < kImage * 2; ++i)
    {
        ASSERT_EQ(layers[i], 128);
    }
}

TEST(TerrainTextures, ALayerTexturesAlphaIsItsPhotosHeight)
{
    // One colour all over, and a height in the alpha: low in the upper
    // half, high in the lower, which is dark where it stands high.
    std::vector<uint8_t> photo(8 * 8 * 4);
    for (size_t i = 0; i < 64; ++i)
    {
        const bool high = (i / 8) >= 4;
        photo[i * 4] = high ? 40 : 200;
        photo[i * 4 + 1] = high ? 40 : 200;
        photo[i * 4 + 2] = high ? 40 : 200;
        photo[i * 4 + 3] = high ? 230 : 20;
    }
    const GroundImage photos[1] = { GroundImage{ photo.data(), 8, 8, Deki3D::TexelFormat::RGBA8888 } };
    Deki::Buffer<uint8_t> layers;
    ASSERT_TRUE(BuildLayerTextures(photos, 1, layers));
    const size_t low = (static_cast<size_t>(kLayerTextureSide) / 8 * kLayerTextureSide + kLayerTextureSide / 2) * 4;
    const size_t high =
        (static_cast<size_t>(kLayerTextureSide) * 7 / 8 * kLayerTextureSide + kLayerTextureSide / 2) * 4;
    // The height as the photo gives it, not the brightness, which would
    // have the dark half the lower.
    EXPECT_NEAR(layers[low + 3], 20, 1);
    EXPECT_NEAR(layers[high + 3], 230, 1);
}

TEST(TerrainTextures, TheLayerPickTakesEveryValueAsOftenAsAnother)
{
    TerrainSource s = Ground(65, 0.2f, false);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    const uint8_t* map = baked.ShapeMap().pixels;
    ASSERT_NE(map, nullptr);
    // A quarter of the texels in each quarter of 0 to 255.
    size_t quarters[4] = {};
    constexpr size_t kTexels = static_cast<size_t>(kShapeMapSide) * kShapeMapSide;
    for (size_t i = 0; i < kTexels; ++i)
    {
        ++quarters[map[i * 4 + 3] / 64];
    }
    for (size_t count : quarters)
    {
        EXPECT_NEAR(static_cast<double>(count) / kTexels, 0.25, 0.01);
    }
    // Smooth: texels side by side are close, as noise in blobs is.
    double step = 0.0;
    for (size_t i = 0; i + 1 < kTexels; i += 7)
    {
        step += std::abs(static_cast<int>(map[i * 4 + 3]) - static_cast<int>(map[(i + 1) * 4 + 3]));
    }
    EXPECT_LT(step / (kTexels / 7), 40.0);
}

TEST(TerrainFiles, TheLayersPhotosAreBakedAndLoaded)
{
    TerrainSource s = Ground(65, 0.2f, false);
    const std::vector<GroundImage> photos = GreyPhotos(s.LayerCount());
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, photos.data(), baked));
    const Deki3D::Texture3D& layers = baked.LayerTextures();
    ASSERT_TRUE(layers.Valid());
    EXPECT_EQ(layers.width, kLayerTextureSide);
    EXPECT_EQ(layers.height, kLayerTextureSide);
    EXPECT_EQ(layers.layers, s.LayerCount());
    EXPECT_NE(layers.revision, 0u);

    Deki::Buffer<uint8_t> file;
    ASSERT_TRUE(baked.Encode(file));
    TerrainAsset loaded;
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));
    ASSERT_TRUE(loaded.LayerTextures().Valid());
    EXPECT_EQ(loaded.LayerTextures().layers, s.LayerCount());
    EXPECT_EQ(std::memcmp(loaded.LayerTextures().pixels, layers.pixels,
                          static_cast<size_t>(kLayerTextureSide) * kLayerTextureSide * 4 * s.LayerCount()),
              0);

    // No photos, no layer textures.
    TerrainAsset bare;
    ASSERT_TRUE(BakeTerrain(s, nullptr, bare));
    EXPECT_FALSE(bare.LayerTextures().Valid());
}

TEST(TerrainFiles, WithoutPhotosTheLayersAreGrey)
{
    TerrainSource s = Ground(65, 0.2f, false);
    s.patches = 0.0f;  // no drier and lusher patches to tint it
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    float rgb[3] = {};
    ASSERT_TRUE(baked.ColourAt(0.0f, 0.0f, rgb));
    EXPECT_NEAR(rgb[0], rgb[1], 0.01f);
    EXPECT_NEAR(rgb[1], rgb[2], 0.01f);
}

TEST(TerrainFiles, AHoleIsCutFromTheGround)
{
    TerrainSource whole = Ground(65, 0.2f, false);
    TerrainSource holed = whole;
    // A hole over a quarter of the ground, in the middle.
    for (int y = 16; y < 48; ++y)
    {
        for (int x = 16; x < 48; ++x)
        {
            holed.holes[static_cast<size_t>(y) * holed.weightSide + x] = 255;
        }
    }
    TerrainAsset a;
    TerrainAsset b;
    ASSERT_TRUE(BakeTerrain(whole, nullptr, a));
    ASSERT_TRUE(BakeTerrain(holed, nullptr, b));
    uint32_t groundA = 0, groundB = 0;
    for (uint32_t c = 0; c < a.Mesh().ChunkCount(); ++c)
    {
        groundA += a.Mesh().chunks[c].indexCount[0];
        groundB += b.Mesh().chunks[c].indexCount[0];
    }
    EXPECT_LT(groundB, groundA * 85 / 100) << "about a quarter of the cells are gone";
    EXPECT_GT(groundB, groundA * 65 / 100);
    // At the coarsest level the hole keeps its shape, its edge drawn fine:
    // the ground it covers, seen from above, is the finest level's, no more
    // over the hole and no less round it.
    const TerrainMesh& mesh = b.Mesh();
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
    for (uint32_t i = 0; i < b.Mesh().IndexCount(); ++i)
    {
        ASSERT_LT(b.Mesh().indices[i], b.Mesh().VertexCount());
    }
}

TEST(TerrainFiles, AHolesEdgeIsCutByItsMask)
{
    TerrainSource s = Ground(65, 0.2f, false);
    // A hole in the first piece's corner only.
    for (int y = 2; y < 10; ++y)
    {
        for (int x = 2; x < 10; ++x)
        {
            s.holes[static_cast<size_t>(y) * s.weightSide + x] = 255;
        }
    }
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    ASSERT_TRUE(baked.Holes().Valid()) << "the mask, for the alpha test";
    EXPECT_EQ(baked.Holes().format, Deki3D::TexelFormat::ALPHA8);
    EXPECT_EQ(baked.Holes().pixels[static_cast<size_t>(5) * s.weightSide + 5], 0) << "open in the hole";
    EXPECT_EQ(baked.Holes().pixels[static_cast<size_t>(40) * s.weightSide + 40], 255) << "ground elsewhere";
    const TerrainMesh& mesh = baked.Mesh();
    EXPECT_EQ(mesh.chunks[0].holeEdge, 1) << "the piece with the hole";
    EXPECT_EQ(mesh.chunks[mesh.ChunkCount() - 1].holeEdge, 0) << "a piece far from it";

    Deki::Buffer<uint8_t> file;
    ASSERT_TRUE(baked.Encode(file));
    TerrainAsset loaded;
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));
    EXPECT_TRUE(loaded.Holes().Valid());
    EXPECT_EQ(loaded.Mesh().chunks[0].holeEdge, 1);

    TerrainAsset whole;
    ASSERT_TRUE(BakeTerrain(Ground(65, 0.2f, false), nullptr, whole));
    EXPECT_FALSE(whole.Holes().Valid()) << "no holes, no mask";
}

TEST(TerrainFiles, AHeightmapIsReadBetweenItsPixels)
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
    std::string error;
    std::vector<uint16_t> none;
    EXPECT_FALSE(HeightsFromImage("no/such/file.png", 65, none, error));
    EXPECT_FALSE(error.empty());
}

}  // namespace

TEST(TerrainFiles, PatchesAndCragsAreKeptInTheFile)
{
    TerrainSource source;
    source.Reset(0.2f);
    source.patches = 0.5f;
    source.crags = 1.5f;
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodeTerrainSource(source, bytes));
    TerrainSource back;
    std::string error;
    ASSERT_TRUE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error)) << error;
    EXPECT_NEAR(back.patches, 0.5f, 0.01f);
    EXPECT_NEAR(back.crags, 1.5f, 0.01f);
}

TEST(TerrainFiles, MoreLayersThanACornerCarriesIsNotRead)
{
    TerrainSource source = Ground(17, 0.2f, false, kMaxTerrainLayers);
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodeTerrainSource(source, bytes));
    // The layer count is the header's sixth number.
    int32_t more = kMaxTerrainLayers + 1;
    std::memcpy(bytes.data() + 20, &more, sizeof(more));
    TerrainSource back;
    std::string error;
    EXPECT_FALSE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error));
    EXPECT_NE(error.find("more layers"), std::string::npos) << error;
}

// What stands or grows on the ground asks it: masks, layers, which way it faces.

namespace
{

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

}  // namespace

TEST(TerrainFiles, MasksAreKeptInTheFile)
{
    TerrainSource s = Ground(65, 0.3f, false);
    ASSERT_EQ(s.AddMask("grass"), 0);
    ASSERT_EQ(s.AddMask("keep clear"), 1);
    EXPECT_EQ(s.AddMask("grass"), 0) << "a name is one mask";
    EXPECT_EQ(s.AddMask(""), -1);
    EXPECT_EQ(s.AddMask(std::string(kMaskNameChars, 'x')), -1) << "a name too long for the file";
    s.masks[1].values[77] = 200;
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodeTerrainSource(s, bytes));
    TerrainSource back;
    std::string error;
    ASSERT_TRUE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error)) << error;
    ASSERT_EQ(back.masks.size(), 2u);
    EXPECT_EQ(back.masks[0].name, "grass");
    EXPECT_EQ(back.masks[1].name, "keep clear");
    EXPECT_TRUE(back.masks[1].values == s.masks[1].values);
    EXPECT_TRUE(back.weights == s.weights);

    // A file from before masks has none.
    TerrainSource plain = Ground(65, 0.3f, false);
    ASSERT_TRUE(EncodeTerrainSource(plain, bytes));
    ASSERT_TRUE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error)) << error;
    EXPECT_TRUE(back.masks.empty());
}

TEST(TerrainFiles, APaintedMaskIsReadWhereItWasPainted)
{
    TerrainSource s = Ground(65, 0.3f, false);
    ASSERT_EQ(s.AddMask("empty"), 0);
    ASSERT_EQ(s.AddMask("grass"), 1);
    PaintRight(s, 1, s.weightSide / 2);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    Deki::Buffer<uint8_t> file;
    ASSERT_TRUE(baked.Encode(file));
    TerrainAsset loaded;
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));

    EXPECT_EQ(loaded.MaskCount(), 1) << "a mask with nothing painted on it is not baked";
    EXPECT_EQ(loaded.FindMask("empty"), -1);
    const int32_t grass = loaded.FindMask("grass");
    ASSERT_EQ(grass, 0);
    EXPECT_STREQ(loaded.MaskName(grass), "grass");
    // The ground is 64 across, its middle at 0.
    EXPECT_NEAR(loaded.MaskAt(grass, 20.0f, 0.0f), 1.0f, 0.01f);
    EXPECT_NEAR(loaded.MaskAt(grass, -20.0f, 5.0f), 0.0f, 0.01f);
    EXPECT_NEAR(loaded.MaskAt(grass, 500.0f, 0.0f), 1.0f, 0.01f) << "off the ground it is read at its edge";
    EXPECT_FLOAT_EQ(loaded.MaskAt(-1, 20.0f, 0.0f), 0.0f);

    // Baked again without it, the terrain has none.
    s.masks.clear();
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    EXPECT_EQ(baked.MaskCount(), 0);
}

TEST(TerrainFiles, TheGroundTellsItsLayersAndWhichWayItFaces)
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

TEST(TerrainFiles, EightLayersAreToldApart)
{
    TerrainSource s = Ground(65, 0.2f, false, kMaxTerrainLayers);
    LayRight(s, kMaxTerrainLayers - 1, s.weightSide / 2);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    float shares[kMaxTerrainLayers] = {};
    baked.LayersAt(20.0f, 0.0f, shares, kMaxTerrainLayers);
    EXPECT_NEAR(shares[kMaxTerrainLayers - 1], 1.0f, 0.02f);
    baked.LayersAt(-20.0f, 0.0f, shares, kMaxTerrainLayers);
    EXPECT_NEAR(shares[0], 1.0f, 0.02f);
    // A caller counting fewer gets the rest as the first.
    baked.LayersAt(20.0f, 0.0f, shares, 4);
    EXPECT_NEAR(shares[0], 1.0f, 0.02f);
}
