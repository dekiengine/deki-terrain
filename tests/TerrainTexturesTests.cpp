// What the ground's image promises: each photo in its own quarter, in any
// texel format, and the border round it the photo carried on, so a texel
// just outside its middle is the one at the far side of the photo.

#include "TerrainTextures.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace
{

using DekiTerrain::BuildGroundAtlas;
using DekiTerrain::GroundImage;
using DekiTerrain::kGroundAtlasHeight;
using DekiTerrain::kGroundAtlasWidth;
using DekiTerrain::kGroundCore;
using DekiTerrain::kGroundLayers;
using DekiTerrain::kGroundPad;
using DekiTerrain::kGroundSlot;

// A surface of two corners to a side, for the tests about the photos.
const uint8_t kSurface[16] = {};

const uint8_t* AtlasTexel(const Deki::Buffer<uint8_t>& atlas, int x, int y)
{
    return atlas.Data() + (static_cast<size_t>(y) * kGroundAtlasWidth + x) * 4;
}

TEST(TerrainTextures, EachPhotoInItsQuarter)
{
    // Four flat colours, in four formats.
    const uint8_t rgb[3] = { 200, 10, 10 };
    const uint8_t rgba[4] = { 10, 200, 10, 255 };
    const uint8_t rgb565[2] = { 0x1F, 0x00 };  // pure blue, little-endian
    const uint8_t alpha[1] = { 90 };
    GroundImage layers[kGroundLayers];
    layers[0] = GroundImage{ rgb, 1, 1, Deki3D::TexelFormat::RGB888 };
    layers[1] = GroundImage{ rgba, 1, 1, Deki3D::TexelFormat::RGBA8888 };
    layers[2] = GroundImage{ rgb565, 1, 1, Deki3D::TexelFormat::RGB565 };
    layers[3] = GroundImage{ alpha, 1, 1, Deki3D::TexelFormat::ALPHA8 };
    Deki::Buffer<uint8_t> atlas;
    ASSERT_TRUE(BuildGroundAtlas(layers, kSurface, 2, atlas));
    ASSERT_EQ(atlas.Count(), static_cast<size_t>(kGroundAtlasWidth) * kGroundAtlasHeight * 4);

    const uint8_t* grass = AtlasTexel(atlas, 100, 100);
    EXPECT_EQ(grass[0], 200);
    EXPECT_EQ(grass[1], 10);
    const uint8_t* dirt = AtlasTexel(atlas, kGroundSlot + 100, 100);
    EXPECT_EQ(dirt[1], 200);
    const uint8_t* rock = AtlasTexel(atlas, 100, kGroundSlot + 100);
    EXPECT_EQ(rock[2], 255);
    EXPECT_EQ(rock[0], 0);
    const uint8_t* snow = AtlasTexel(atlas, kGroundSlot + 100, kGroundSlot + 100);
    EXPECT_EQ(snow[0], 255);
    EXPECT_EQ(snow[3], 255);
}

TEST(TerrainTextures, BorderWrapsThePhoto)
{
    // A photo dark in its left column and light elsewhere: the border just
    // right of the middle is its left edge again, the one left of it the right.
    constexpr int kSide = kGroundCore;
    std::vector<uint8_t> pixels(static_cast<size_t>(kSide) * kSide * 3, 220);
    for (int y = 0; y < kSide; ++y)
    {
        uint8_t* left = pixels.data() + static_cast<size_t>(y) * kSide * 3;
        left[0] = left[1] = left[2] = 20;
    }
    GroundImage photo{ pixels.data(), kSide, kSide, Deki3D::TexelFormat::RGB888 };
    GroundImage layers[kGroundLayers] = { photo, photo, photo, photo };
    Deki::Buffer<uint8_t> atlas;
    ASSERT_TRUE(BuildGroundAtlas(layers, kSurface, 2, atlas));
    // The middle's first column, and the first column after it: both the dark edge.
    EXPECT_LT(AtlasTexel(atlas, kGroundPad, 200)[0], 40);
    EXPECT_LT(AtlasTexel(atlas, kGroundPad + kGroundCore, 200)[0], 40);
    // The column before the middle is the photo's last, light.
    EXPECT_GT(AtlasTexel(atlas, kGroundPad - 1, 200)[0], 200);
}

TEST(TerrainTextures, MissingPhotoMakesNothing)
{
    const uint8_t rgb[3] = { 1, 2, 3 };
    GroundImage layers[kGroundLayers];
    layers[0] = GroundImage{ rgb, 1, 1, Deki3D::TexelFormat::RGB888 };
    Deki::Buffer<uint8_t> atlas;
    EXPECT_FALSE(BuildGroundAtlas(layers, kSurface, 2, atlas));
}

TEST(TerrainTextures, SurfaceStretchedOverTheRightHalf)
{
    const uint8_t rgb[3] = { 1, 2, 3 };
    const GroundImage photo{ rgb, 1, 1, Deki3D::TexelFormat::RGB888 };
    GroundImage layers[kGroundLayers] = { photo, photo, photo, photo };
    // Two corners to a side: 0 at the near left, 200 at the far right.
    const uint8_t surface[16] = { 0, 0, 0, 0, 100, 100, 100, 100, 100, 100, 100, 100, 200, 200, 200, 200 };
    Deki::Buffer<uint8_t> atlas;
    ASSERT_TRUE(BuildGroundAtlas(layers, surface, 2, atlas));
    const int left = kGroundAtlasWidth - DekiTerrain::kGroundSurface;
    EXPECT_EQ(AtlasTexel(atlas, left, 0)[0], 0);
    EXPECT_EQ(AtlasTexel(atlas, kGroundAtlasWidth - 1, kGroundAtlasHeight - 1)[3], 200);
    EXPECT_NEAR(AtlasTexel(atlas, left + DekiTerrain::kGroundSurface / 2, kGroundAtlasHeight / 2)[1], 100, 1);
}

}  // namespace
