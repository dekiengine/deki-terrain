// A water sheet's grid lines (WaterGrid.h): fine over the ground, doubling
// off it to the sheet's edges, in order, and few for a sheet far wider than
// the ground.

#include "WaterGrid.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace
{

using namespace DekiTerrain;

TEST(WaterGrid, FineOverTheGroundAndDoublingOffIt)
{
    float lines[kMostWaterLines];
    // A 2000 m sheet over a 240 m ground in its middle, 128 cells over it.
    const int count = WaterGridLines(-1000.0f, 1000.0f, -120.0f, 120.0f, 128, lines, kMostWaterLines);
    ASSERT_GT(count, 129);
    EXPECT_FLOAT_EQ(lines[0], -1000.0f);
    EXPECT_FLOAT_EQ(lines[count - 1], 1000.0f);
    const float step = 240.0f / 128.0f;
    int fine = 0;
    float widest = 0.0f;
    for (int i = 1; i < count; ++i)
    {
        const float width = lines[i] - lines[i - 1];
        ASSERT_GT(width, 0.0f) << "in order, none twice";
        if (lines[i - 1] >= -120.001f && lines[i] <= 120.001f)
        {
            EXPECT_NEAR(width, step, 1e-3f) << "even over the ground";
            ++fine;
        }
        widest = std::max(widest, width);
    }
    EXPECT_EQ(fine, 128);
    // 880 m each side from 1.9 m cells, doubling: about nine more a side.
    EXPECT_LE(count, 129 + 2 * 10);
    EXPECT_GT(widest, 200.0f);
}

TEST(WaterGrid, OnlyAsMuchOfTheGroundAsIsOnTheSheet)
{
    float lines[kMostWaterLines];
    // The sheet covers the ground's right half and past it.
    const int count = WaterGridLines(0.0f, 300.0f, -100.0f, 100.0f, 100, lines, kMostWaterLines);
    EXPECT_FLOAT_EQ(lines[0], 0.0f);
    EXPECT_FLOAT_EQ(lines[count - 1], 300.0f);
    EXPECT_FLOAT_EQ(lines[1], 2.0f);
    EXPECT_FLOAT_EQ(lines[50], 100.0f);
    for (int i = 1; i < count; ++i)
    {
        EXPECT_GT(lines[i], lines[i - 1]);
    }
}

TEST(WaterGrid, NoGroundOnTheSheetIsEvenCells)
{
    float lines[kMostWaterLines];
    ASSERT_EQ(WaterGridLines(0.0f, 10.0f, 50.0f, 60.0f, 8, lines, kMostWaterLines), 9);
    EXPECT_FLOAT_EQ(lines[1], 1.25f);
    EXPECT_FLOAT_EQ(lines[8], 10.0f);
    EXPECT_EQ(WaterGridLines(0.0f, 10.0f, 0.0f, 10.0f, 0, lines, kMostWaterLines), 2);
    EXPECT_EQ(WaterGridLines(10.0f, 0.0f, 0.0f, 10.0f, 8, lines, kMostWaterLines), 0);
}

TEST(WaterGrid, NeverMoreThanAsked)
{
    float lines[16];
    const int count = WaterGridLines(-1000.0f, 1000.0f, -120.0f, 120.0f, 128, lines, 16);
    EXPECT_LE(count, 16);
}

}  // namespace
