// What the terrain shader's images promise: a photo's grain, its brightness
// against its average, from any texel format; the base layers' grain a
// channel each; a ground map coloured by every layer's weight and photo, with
// the base layers' shares in its spare channels; the rules that lay the
// weights; holes cut from the mesh; and the files the editor keeps and the
// game loads.

#include "TerrainAsset.h"
#include "TerrainTextures.h"
#include "editor/TerrainHeightmap.h"
#include "editor/TerrainSource.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{

using namespace DekiTerrain;

uint8_t GrainAt(const GroundPhoto& photo, int x, int y)
{
    return photo.grain.Data()[static_cast<size_t>(y) * kGroundPhotoSide + x];
}

const uint8_t* MapTexel(const Deki::Buffer<uint8_t>& map, int x, int y)
{
    return map.Data() + (static_cast<size_t>(y) * kGroundMapWidth + x) * 4;
}

TEST(TerrainTextures, FlatPhotoIsItsAverageInAnyFormat)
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
        GroundPhoto photo;
        ASSERT_TRUE(BuildGroundPhoto(images[i], photo));
        ASSERT_EQ(photo.grain.Count(), static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide);
        for (int ch = 0; ch < 3; ++ch)
        {
            EXPECT_NEAR(photo.average[ch], averages[i][ch] / 255.0f, 0.002f);
        }
        // Its own average everywhere: half way.
        EXPECT_EQ(GrainAt(photo, 300, 100), 128);
    }
}

TEST(TerrainTextures, PhotoIsItsDetailAgainstWhatIsRoundIt)
{
    // Fine stripes, dark and light: the average between, the dark below half
    // way and the light above, as far either side.
    constexpr int kSide = 64;
    const auto photoOf = [&](int stripe)
    {
        std::vector<uint8_t> pixels(static_cast<size_t>(kSide) * kSide * 3);
        for (int y = 0; y < kSide; ++y)
        {
            for (int x = 0; x < kSide; ++x)
            {
                uint8_t* p = pixels.data() + (static_cast<size_t>(y) * kSide + x) * 3;
                p[0] = p[1] = p[2] = (x / stripe) % 2 == 0 ? 40 : 120;
            }
        }
        return pixels;
    };
    const std::vector<uint8_t> fine = photoOf(4);
    GroundPhoto photo;
    ASSERT_TRUE(BuildGroundPhoto(GroundImage{ fine.data(), kSide, kSide, Deki3D::TexelFormat::RGB888 }, photo));
    EXPECT_NEAR(photo.average[0] * 255.0f, 80.0f, 0.5f);
    const int step = kGroundPhotoSide / kSide;
    EXPECT_NEAR(GrainAt(photo, 2 * step, 200), 64, 6);   // 40 / 80, halved
    EXPECT_NEAR(GrainAt(photo, 6 * step, 200), 191, 6);  // 120 / 80, halved

    // Dark on the left half, light on the right: patches that size are what
    // shows a photo repeat, so they are evened out.
    const std::vector<uint8_t> halves = photoOf(kSide / 2);
    ASSERT_TRUE(BuildGroundPhoto(GroundImage{ halves.data(), kSide, kSide, Deki3D::TexelFormat::RGB888 }, photo));
    const int dark = GrainAt(photo, kGroundPhotoSide / 4, 200);
    const int light = GrainAt(photo, kGroundPhotoSide * 3 / 4, 200);
    EXPECT_LE(dark, 128);
    EXPECT_GE(light, 128);
    EXPECT_LT(light - dark, 64);  // 127 apart against the whole photo's average
}

TEST(TerrainTextures, MissingPhotoMakesNothing)
{
    GroundPhoto photo;
    EXPECT_FALSE(BuildGroundPhoto(GroundImage{}, photo));
}

TEST(TerrainTextures, EachBaseLayersGrainInItsOwnChannel)
{
    // Grey photos, each with one light stripe of its own.
    constexpr int kLayers = 3;
    GroundPhoto photos[kLayers];
    std::vector<uint8_t> pixels[kLayers];
    for (int layer = 0; layer < kLayers; ++layer)
    {
        pixels[layer].assign(64 * 64 * 4, 100);
        for (int y = 0; y < 64; ++y)
        {
            uint8_t* stripe = &pixels[layer][(static_cast<size_t>(y) * 64 + layer * 8) * 4];
            stripe[0] = stripe[1] = stripe[2] = 200;
        }
        GroundImage image;
        image.pixels = pixels[layer].data();
        image.width = 64;
        image.height = 64;
        ASSERT_TRUE(BuildGroundPhoto(image, photos[layer]));
    }
    Deki::Buffer<uint8_t> grain;
    ASSERT_TRUE(BuildGroundGrain(photos, kLayers, grain));
    ASSERT_EQ(grain.Count(), static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide * 4);
    const int across = kGroundPhotoSide / 64;  // grain texels a photo texel
    for (int layer = 0; layer < kBaseLayers; ++layer)
    {
        const uint8_t onStripe =
            grain[(static_cast<size_t>(10) * kGroundPhotoSide + layer * 8 * across + across / 2) * 4 + layer];
        const uint8_t offStripe = grain[(static_cast<size_t>(10) * kGroundPhotoSide + 60 * across) * 4 + layer];
        if (layer < kLayers)
        {
            EXPECT_GT(onStripe, offStripe + 40) << "layer " << layer << " has its own grain";
        }
        else
        {
            EXPECT_EQ(onStripe, 128) << "a layer past the count has none";
        }
    }
}

namespace
{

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

}  // namespace

TEST(TerrainTextures, TheMapIsTheColourEveryLayerMixes)
{
    const std::vector<uint8_t> surface = FlatSurface(33);
    // Layer 7 (past the base) on the left, layer 2 on the right.
    const std::vector<uint8_t> weights = Weights(64, 8, 2, 7);
    float averages[8][3] = {};
    averages[2][0] = 1.0f;  // red
    averages[7][2] = 1.0f;  // blue
    GroundMapSpec spec;
    spec.surface = surface.data();
    spec.surfaceResolution = 33;
    spec.weights = weights.data();
    spec.weightSide = 64;
    spec.layerCount = 8;
    spec.average = averages;
    Deki::Buffer<uint8_t> map;
    ASSERT_TRUE(BuildGroundMap(spec, map));
    ASSERT_EQ(map.Count(), static_cast<size_t>(kGroundMapWidth) * kGroundMapHeight * 4);
    const uint8_t* left = MapTexel(map, 100, 500);
    const uint8_t* right = MapTexel(map, kGroundMapSide - 100, 500);
    // Shade 1 is 255 / kGroundShadeRange.
    EXPECT_NEAR(left[2], 204, 2) << "a layer past the base still colours the map";
    EXPECT_LE(left[0], 2);
    EXPECT_NEAR(right[0], 204, 2);
    const uint8_t* rightLies = MapTexel(map, kGroundMapSide + kGroundMapSide - 100, 500);
    EXPECT_NEAR(rightLies[0], 128, 1) << "flat ground faces up";
    EXPECT_NEAR(rightLies[1], 128, 1);
    EXPECT_EQ(rightLies[2], 255) << "layer 2's share, in the right half's blue";
    EXPECT_EQ(right[3], 0) << "no layer 1 there";
    EXPECT_EQ(MapTexel(map, kGroundMapSide + 100, 500)[2], 0) << "nor layer 2 on the left";
}

TEST(TerrainTextures, NoWeightsIsTheFirstLayer)
{
    const std::vector<uint8_t> surface = FlatSurface(33);
    std::vector<uint8_t> weights(static_cast<size_t>(16) * 16 * 2, 0);
    float averages[2][3] = { { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } };
    GroundMapSpec spec;
    spec.surface = surface.data();
    spec.surfaceResolution = 33;
    spec.weights = weights.data();
    spec.weightSide = 16;
    spec.layerCount = 2;
    spec.average = averages;
    Deki::Buffer<uint8_t> map;
    ASSERT_TRUE(BuildGroundMap(spec, map));
    EXPECT_NEAR(MapTexel(map, 300, 300)[1], 204, 2);
}

TEST(TerrainTextures, NoSurfaceOrWeightsMakesNothing)
{
    Deki::Buffer<uint8_t> map;
    EXPECT_FALSE(BuildGroundMap(GroundMapSpec{}, map));
    const std::vector<uint8_t> surface = FlatSurface(33);
    GroundMapSpec spec;
    spec.surface = surface.data();
    spec.surfaceResolution = 33;
    EXPECT_FALSE(BuildGroundMap(spec, map)) << "no weights";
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
    low.rules.bareEarth = -1.0f;  // no earth patches
    low.rules.snowLine = 0.9f;
    ASSERT_TRUE(PaintTerrainByRules(low));
    EXPECT_GT(ShareAt(low, low.rules.ground, 8, 32), 0.95f) << "flat low ground is the ground layer";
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
    s.bakeGrain = false;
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
    EXPECT_FALSE(back.bakeGrain);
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
    EXPECT_TRUE(baked.Map().Valid());
    EXPECT_EQ(baked.LayerCount(), 6);
    // Past four layers the grain is an index and an array, a layer an image.
    EXPECT_FALSE(baked.Grain().Valid());
    ASSERT_TRUE(baked.LayerIndex().Valid());
    ASSERT_TRUE(baked.GrainArray().Valid());
    EXPECT_EQ(baked.GrainArray().layers, 6);
    EXPECT_EQ(baked.GrainArray().height, kGroundPhotoSide);
    EXPECT_EQ(baked.LayerIndex().filter, Deki::TextureFilter::Point);

    Deki::Buffer<uint8_t> file;
    ASSERT_TRUE(baked.Encode(file));
    TerrainAsset loaded;
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));
    EXPECT_EQ(loaded.Mesh().VertexCount(), baked.Mesh().VertexCount());
    EXPECT_EQ(loaded.Mesh().IndexCount(), baked.Mesh().IndexCount());
    EXPECT_EQ(loaded.Mesh().ChunkCount(), baked.Mesh().ChunkCount());
    EXPECT_EQ(loaded.LayerCount(), 6);
    EXPECT_NEAR(loaded.Heights().Sample(20.0f, 0.0f), baked.Heights().Sample(20.0f, 0.0f), 0.01f);
    EXPECT_EQ(std::memcmp(loaded.Map().pixels, baked.Map().pixels,
                          static_cast<size_t>(kGroundMapWidth) * kGroundMapHeight * 4),
              0);
    EXPECT_EQ(loaded.Mesh().vertices[100].color, baked.Mesh().vertices[100].color);
    ASSERT_TRUE(loaded.GrainArray().Valid());
    EXPECT_EQ(loaded.GrainArray().layers, 6);
    EXPECT_EQ(std::memcmp(loaded.LayerIndex().pixels, baked.LayerIndex().pixels, 64 * 64 * 4), 0);

    file.Data()[0] = 'X';
    EXPECT_FALSE(loaded.LoadFromMemory(file.Data(), file.Count()));
}

TEST(TerrainFiles, UpToFourLayersTheGrainIsOneImage)
{
    TerrainSource s = Ground(65, 0.2f, true, 4);
    ASSERT_TRUE(PaintTerrainByRules(s));
    const std::vector<GroundImage> photos = GreyPhotos(4);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, photos.data(), baked));
    EXPECT_TRUE(baked.Grain().Valid());
    EXPECT_FALSE(baked.LayerIndex().Valid());
    EXPECT_FALSE(baked.GrainArray().Valid());
}

TEST(TerrainTextures, TheIndexHoldsEachTexelsTwoStrongestLayers)
{
    constexpr int kLayers = 6;
    uint8_t weights[2 * 2 * kLayers] = {};
    weights[0 * kLayers + 4] = 255;  // layer 4 alone
    weights[1 * kLayers + 1] = 60;   // layer 5 the most, then 1
    weights[1 * kLayers + 5] = 180;
    weights[1 * kLayers + 2] = 15;
    weights[2 * kLayers + 0] = 100;  // 0 and 3 even
    weights[2 * kLayers + 3] = 100;
    GroundMapSpec spec;
    spec.weights = weights;
    spec.weightSide = 2;
    spec.layerCount = kLayers;
    Deki::Buffer<uint8_t> index;
    ASSERT_TRUE(BuildLayerIndex(spec, index));
    ASSERT_EQ(index.Count(), 16u);
    EXPECT_EQ(index[0], 4);
    EXPECT_EQ(index[1], 4) << "alone: the next is itself";
    EXPECT_EQ(index[2], 0);
    EXPECT_EQ(index[4], 5);
    EXPECT_EQ(index[5], 1);
    EXPECT_NEAR(index[6], 255 * 60 / 240, 1);
    EXPECT_EQ(index[10], 128) << "half of each";
    EXPECT_NE(index[8], index[9]);
    EXPECT_EQ(index[3], 4) << "alone: the one a single read takes";

    const std::vector<GroundImage> images = GreyPhotos(1);
    GroundPhoto photos[3];
    ASSERT_TRUE(BuildGroundPhoto(images[0], photos[1]));
    Deki::Buffer<uint8_t> array;
    ASSERT_TRUE(BuildGrainArray(photos, 3, array));
    EXPECT_EQ(array.Count(), static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide * 3);
    EXPECT_EQ(array[static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide + 7], 128);
    EXPECT_EQ(array[5], 128) << "no photo: half way";
}

TEST(TerrainTextures, OneReadTakesEachLayerAsOftenAsItsShare)
{
    // Layer 1 three parts, layer 3 one: a shader reading one grain takes
    // layer 3 in a quarter of the texels, spread evenly.
    constexpr int kLayers = 5;
    constexpr int kSide = 16;
    uint8_t weights[kSide * kSide * kLayers] = {};
    for (int t = 0; t < kSide * kSide; ++t)
    {
        weights[t * kLayers + 1] = 192;
        weights[t * kLayers + 3] = 64;
    }
    GroundMapSpec spec;
    spec.weights = weights;
    spec.weightSide = kSide;
    spec.layerCount = kLayers;
    Deki::Buffer<uint8_t> index;
    ASSERT_TRUE(BuildLayerIndex(spec, index));
    int third = 0;
    int firstQuarter = 0;
    for (int t = 0; t < kSide * kSide; ++t)
    {
        const uint8_t picked = index[static_cast<size_t>(t) * 4 + 3];
        EXPECT_TRUE(picked == 1 || picked == 3);
        third += picked == 3 ? 1 : 0;
        firstQuarter += picked == 3 && t / kSide < 4 && t % kSide < 4 ? 1 : 0;
    }
    EXPECT_EQ(third, kSide * kSide / 4);
    EXPECT_EQ(firstQuarter, 4) << "each 4 x 4 block alike";
}

TEST(TerrainFiles, WithoutGrainTheTerrainBakesNone)
{
    TerrainSource s = Ground(65, 0.2f, false);
    s.bakeGrain = false;
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    EXPECT_TRUE(baked.Map().Valid());
    EXPECT_FALSE(baked.Grain().Valid());
    Deki::Buffer<uint8_t> file;
    ASSERT_TRUE(baked.Encode(file));
    TerrainAsset loaded;
    ASSERT_TRUE(loaded.LoadFromMemory(file.Data(), file.Count()));
    EXPECT_FALSE(loaded.Grain().Valid());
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
    // At the coarsest level the hole keeps its shape: its edge drawn fine.
    const int coarse = b.Mesh().levels - 1;
    uint32_t coarseB = 0;
    for (uint32_t c = 0; c < b.Mesh().ChunkCount(); ++c)
    {
        coarseB += b.Mesh().chunks[c].indexCount[coarse];
    }
    EXPECT_GT(coarseB, 0u);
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

TEST(TerrainTextures, LayersMeetByHeightAlongARaggedEdge)
{
    const std::vector<uint8_t> surface = FlatSurface(33);
    // Layer 0 on the left fading evenly into layer 1 on the right.
    constexpr int kSide = 64;
    std::vector<uint8_t> weights(static_cast<size_t>(kSide) * kSide * 2);
    for (int y = 0; y < kSide; ++y)
    {
        for (int x = 0; x < kSide; ++x)
        {
            const uint8_t right = static_cast<uint8_t>(x * 255 / (kSide - 1));
            weights[(static_cast<size_t>(y) * kSide + x) * 2 + 0] = static_cast<uint8_t>(255 - right);
            weights[(static_cast<size_t>(y) * kSide + x) * 2 + 1] = right;
        }
    }
    // Layer 0's photo in bumps, layer 1's level.
    GroundPhoto photos[2];
    ASSERT_TRUE(
        photos[0].grain.Allocate(static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide, Deki::Memory::External));
    for (int y = 0; y < kGroundPhotoSide; ++y)
    {
        for (int x = 0; x < kGroundPhotoSide; ++x)
        {
            photos[0].grain[static_cast<size_t>(y) * kGroundPhotoSide + x] = ((x / 128) + (y / 128)) % 2 ? 230 : 30;
        }
    }
    float averages[2][3] = { { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } };
    GroundMapSpec spec;
    spec.surface = surface.data();
    spec.surfaceResolution = 33;
    spec.weights = weights.data();
    spec.weightSide = kSide;
    spec.layerCount = 2;
    spec.average = averages;
    spec.photos = photos;
    spec.size = 240.0f;
    spec.photoSpan = 6.0f;
    const auto between = [&](float blend, int& leftShare, int& rightShare)
    {
        spec.heightBlend = blend;
        Deki::Buffer<uint8_t> map;
        EXPECT_TRUE(BuildGroundMap(spec, map));
        // How many texels across the middle hold a real mix of the two.
        int mixed = 0;
        for (int y = 100; y < 900; y += 7)
        {
            for (int x = 300; x < 724; ++x)
            {
                const int share = MapTexel(map, x, y)[3];
                mixed += share > 40 && share < 215;
            }
        }
        leftShare = MapTexel(map, 5, 500)[3];
        rightShare = MapTexel(map, kGroundMapSide - 5, 500)[3];
        return mixed;
    };
    int left = 0, right = 0;
    const int smooth = between(0.0f, left, right);
    EXPECT_LT(left, 5);
    EXPECT_GT(right, 250);
    const int ragged = between(1.0f, left, right);
    EXPECT_LT(ragged, smooth / 4) << "few texels are a mix: the layers meet along an edge";
    EXPECT_LT(left, 5) << "away from where they meet, as it was";
    EXPECT_GT(right, 250);
}

TEST(TerrainFiles, HeightBlendIsKeptInTheFile)
{
    TerrainSource source;
    source.Reset(0.2f);
    source.heightBlend = 0.6f;
    source.patches = 0.5f;
    source.crags = 1.5f;
    source.photoSpan = 4.0f;
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodeTerrainSource(source, bytes));
    TerrainSource back;
    std::string error;
    ASSERT_TRUE(DecodeTerrainSource(bytes.data(), bytes.size(), back, error)) << error;
    EXPECT_NEAR(back.heightBlend, 0.6f, 0.01f);
    EXPECT_NEAR(back.patches, 0.5f, 0.01f);
    EXPECT_NEAR(back.crags, 1.5f, 0.01f);
    EXPECT_FLOAT_EQ(back.photoSpan, 4.0f);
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

TEST(TerrainFiles, PastFourLayersTheGroundStillTellsThemApart)
{
    TerrainSource s = Ground(65, 0.2f, false, 6);
    LayRight(s, 5, s.weightSide / 2);
    TerrainAsset baked;
    ASSERT_TRUE(BakeTerrain(s, nullptr, baked));
    ASSERT_TRUE(baked.LayerIndex().Valid());
    float shares[6] = {};
    baked.LayersAt(20.0f, 0.0f, shares, 6);
    EXPECT_NEAR(shares[5], 1.0f, 0.02f);
    baked.LayersAt(-20.0f, 0.0f, shares, 6);
    EXPECT_NEAR(shares[0], 1.0f, 0.02f);
}
