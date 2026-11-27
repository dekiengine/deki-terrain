// What the terrain shader's images promise: a photo's grain, its brightness
// against its average, from any texel format; the four photos' grain a
// channel each; and a ground map that lays the grass, earth, rock and snow
// where the ground says, coloured by the photos' averages.

#include "TerrainTextures.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace
{

using DekiTerrain::BuildGroundGrain;
using DekiTerrain::BuildGroundMap;
using DekiTerrain::BuildGroundPhoto;
using DekiTerrain::GroundImage;
using DekiTerrain::GroundMapSpec;
using DekiTerrain::GroundPhoto;
using DekiTerrain::kGroundLayers;
using DekiTerrain::kGroundMapHeight;
using DekiTerrain::kGroundMapSide;
using DekiTerrain::kGroundMapWidth;
using DekiTerrain::kGroundPhotoSide;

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

TEST(TerrainTextures, PhotoIsItsColoursAgainstItsAverage)
{
    // Dark on the left half, light on the right: the average between, the
    // dark below half way and the light above, as far either side.
    constexpr int kSide = 64;
    std::vector<uint8_t> pixels(static_cast<size_t>(kSide) * kSide * 3);
    for (int y = 0; y < kSide; ++y)
    {
        for (int x = 0; x < kSide; ++x)
        {
            uint8_t* p = pixels.data() + (static_cast<size_t>(y) * kSide + x) * 3;
            p[0] = p[1] = p[2] = x < kSide / 2 ? 40 : 120;
        }
    }
    GroundPhoto photo;
    ASSERT_TRUE(BuildGroundPhoto(GroundImage{ pixels.data(), kSide, kSide, Deki3D::TexelFormat::RGB888 }, photo));
    EXPECT_NEAR(photo.average[0] * 255.0f, 80.0f, 0.5f);
    const uint8_t dark = GrainAt(photo, 10, 200);
    const uint8_t light = GrainAt(photo, kGroundPhotoSide - 10, 200);
    EXPECT_NEAR(dark, 64, 1);    // 40 / 80, halved
    EXPECT_NEAR(light, 191, 1);  // 120 / 80, halved
}

TEST(TerrainTextures, MissingPhotoMakesNothing)
{
    GroundPhoto photo;
    EXPECT_FALSE(BuildGroundPhoto(GroundImage{}, photo));
}

TEST(TerrainTextures, EachPhotosGrainInItsOwnChannel)
{
    // Four grey photos, dark on the left and light on the right, each at its
    // own place: the grain of photo i shows in channel i alone.
    constexpr int kSide = 64;
    GroundPhoto photos[kGroundLayers];
    std::vector<uint8_t> pixels[kGroundLayers];
    for (int layer = 0; layer < kGroundLayers; ++layer)
    {
        pixels[layer].assign(static_cast<size_t>(kSide) * kSide * 3, 100);
        for (int y = 0; y < kSide; ++y)
        {
            for (int x = 0; x < kSide; ++x)
            {
                const bool marked = (x / 16) == layer;
                uint8_t* p = pixels[layer].data() + (static_cast<size_t>(y) * kSide + x) * 3;
                p[0] = p[1] = p[2] = marked ? 200 : 100;
            }
        }
        ASSERT_TRUE(BuildGroundPhoto(GroundImage{ pixels[layer].data(), kSide, kSide, Deki3D::TexelFormat::RGB888 },
                                     photos[layer]));
    }
    Deki::Buffer<uint8_t> grain;
    ASSERT_TRUE(BuildGroundGrain(photos, grain));
    ASSERT_EQ(grain.Count(), static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide * 4);
    for (int layer = 0; layer < kGroundLayers; ++layer)
    {
        // The middle of the stripe photo `layer` marks.
        const int x = (layer * 16 + 8) * kGroundPhotoSide / kSide;
        const uint8_t* texel = grain.Data() + (static_cast<size_t>(200) * kGroundPhotoSide + x) * 4;
        for (int ch = 0; ch < kGroundLayers; ++ch)
        {
            if (ch == layer)
            {
                EXPECT_GT(texel[ch], 180);
            }
            else
            {
                EXPECT_LT(texel[ch], 128);
            }
        }
    }
}

TEST(TerrainTextures, NoGrainWithoutEveryPhoto)
{
    GroundPhoto photos[kGroundLayers];
    Deki::Buffer<uint8_t> grain;
    EXPECT_FALSE(BuildGroundGrain(photos, grain));
}

// A surface of two corners to a side, all four the same.
std::vector<uint8_t> EvenSurface(uint8_t nx, uint8_t nz, uint8_t shade, uint8_t snowLessSand)
{
    std::vector<uint8_t> surface;
    for (int i = 0; i < 4; ++i)
    {
        surface.insert(surface.end(), { nx, nz, shade, snowLessSand });
    }
    return surface;
}

GroundMapSpec SpecOf(const std::vector<uint8_t>& surface)
{
    GroundMapSpec spec;
    spec.surface = surface.data();
    spec.surfaceResolution = 2;
    spec.size = 240.0f;
    spec.bareEarth = -1.0f;  // no patches of earth, for the tests that want none
    const float averages[kGroundLayers][3] = {
        { 0.3f, 0.5f, 0.2f }, { 0.5f, 0.4f, 0.3f }, { 0.45f, 0.45f, 0.45f }, { 0.9f, 0.9f, 0.95f }
    };
    for (int i = 0; i < kGroundLayers; ++i)
    {
        for (int ch = 0; ch < 3; ++ch)
        {
            spec.average[i][ch] = averages[i][ch];
        }
    }
    return spec;
}

TEST(TerrainTextures, FlatGroundIsGrass)
{
    // Facing up, shade 1 (204 of 255 is 1 of 1.25), no snow or sand.
    const std::vector<uint8_t> surface = EvenSurface(128, 128, 204, 128);
    Deki::Buffer<uint8_t> map;
    ASSERT_TRUE(BuildGroundMap(SpecOf(surface), map));
    ASSERT_EQ(map.Count(), static_cast<size_t>(kGroundMapWidth) * kGroundMapHeight * 4);
    for (int at : { 0, 300, kGroundMapSide - 1 })
    {
        const uint8_t* colour = MapTexel(map, at, at);
        const uint8_t* lies = MapTexel(map, kGroundMapSide + at, at);
        EXPECT_EQ(colour[3], 0);  // no earth
        EXPECT_EQ(lies[2], 0);    // no rock
        EXPECT_LE(lies[3], 1);    // no snow: 128 is a step above none, as the generator stores none
        EXPECT_NEAR(lies[0], 128, 1);
        EXPECT_NEAR(lies[1], 128, 1);
        // The grass photo's average, its green lead kept, through its patches'
        // tint, at shade 1 (stored over 1.25).
        EXPECT_GT(colour[1], colour[0]);
        EXPECT_GT(colour[1], colour[2]);
        EXPECT_NEAR(colour[1], 0.5f * 255.0f / 1.25f, 12.0f);
    }
}

TEST(TerrainTextures, SteepGroundIsRockAndHighGroundSnow)
{
    // Facing sideways: all rock, the rock photo's grey.
    const std::vector<uint8_t> cliff = EvenSurface(255, 128, 204, 128);
    Deki::Buffer<uint8_t> map;
    ASSERT_TRUE(BuildGroundMap(SpecOf(cliff), map));
    EXPECT_GE(MapTexel(map, kGroundMapSide + 500, 500)[2], 253);
    EXPECT_NEAR(MapTexel(map, 500, 500)[0], 0.45f * 255.0f / 1.25f, 1.0f);

    // Snow all over, a little grey.
    const std::vector<uint8_t> peak = EvenSurface(128, 128, 204, 255);
    ASSERT_TRUE(BuildGroundMap(SpecOf(peak), map));
    EXPECT_EQ(MapTexel(map, kGroundMapSide + 500, 500)[3], 255);
    EXPECT_EQ(MapTexel(map, kGroundMapSide + 500, 500)[2], 0);
    EXPECT_NEAR(MapTexel(map, 500, 500)[2], 0.95f * 0.82f * 255.0f / 1.25f, 1.0f);
}

TEST(TerrainTextures, MoreBareEarthLaysMoreEarth)
{
    const std::vector<uint8_t> surface = EvenSurface(128, 128, 204, 128);
    GroundMapSpec spec = SpecOf(surface);
    const auto earthIn = [&](float bareEarth)
    {
        spec.bareEarth = bareEarth;
        Deki::Buffer<uint8_t> map;
        double earth = BuildGroundMap(spec, map) ? 0.0 : -1.0;
        for (int y = 0; y < kGroundMapSide; y += 8)
        {
            for (int x = 0; x < kGroundMapSide; x += 8)
            {
                earth += MapTexel(map, x, y)[3];
            }
        }
        return earth;
    };
    const double none = earthIn(-1.0f);
    const double some = earthIn(0.0f);
    const double most = earthIn(1.0f);
    EXPECT_EQ(none, 0.0);
    EXPECT_GT(some, 0.0);
    EXPECT_GT(most, some * 2.0);
}

TEST(TerrainTextures, SurfaceStretchedOverTheMap)
{
    // Two corners to a side: 0 at the near left, 200 at the far right.
    const uint8_t surface[16] = { 0, 0, 0, 0, 100, 100, 100, 100, 100, 100, 100, 100, 200, 200, 200, 200 };
    GroundMapSpec spec;
    spec.surface = surface;
    spec.surfaceResolution = 2;
    Deki::Buffer<uint8_t> map;
    ASSERT_TRUE(BuildGroundMap(spec, map));
    EXPECT_EQ(MapTexel(map, kGroundMapSide, 0)[0], 0);
    EXPECT_EQ(MapTexel(map, kGroundMapWidth - 1, kGroundMapHeight - 1)[1], 200);
    EXPECT_NEAR(MapTexel(map, kGroundMapSide + kGroundMapSide / 2, kGroundMapHeight / 2)[0], 100, 1);
}

TEST(TerrainTextures, NoSurfaceMakesNothing)
{
    Deki::Buffer<uint8_t> map;
    EXPECT_FALSE(BuildGroundMap(GroundMapSpec{}, map));
}

}  // namespace
