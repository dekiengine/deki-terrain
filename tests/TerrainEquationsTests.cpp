// The ground's equations, checked against their own statement with numbers
// worked by hand: the noise its heights are made of and how they are shaped,
// the droplets that wear it, the cone and dome its peaks are worn to, which
// way it faces and how it is lit, when a coarser level is fine enough, and
// how its layers are laid, mixed and coloured. How the ground is cut into
// pieces, packed and stored may change from release to release; these are
// the model.

#include "TerrainEquations.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace
{

namespace E = DekiTerrain::Equations;

constexpr float kNear = 1e-5f;
// Noise goes through sines, cosines and products of a few hundred: a little
// more room for them.
constexpr float kNoisy = 1e-4f;
constexpr float kPi = 3.14159265f;

// ----- Helpers -----

// t = clamp((v - edge0) / (edge1 - edge0), 0, 1); 3t^2 - 2t^3
TEST(TerrainEquations, SmoothStepEasesFromOneEdgeToTheOther)
{
    EXPECT_NEAR(E::SmoothStep(0.0f, 1.0f, -0.5f), 0.0f, kNear);
    EXPECT_NEAR(E::SmoothStep(0.0f, 1.0f, 0.25f), 0.15625f, kNear);  // 0.0625 * 2.5
    EXPECT_NEAR(E::SmoothStep(0.0f, 1.0f, 0.5f), 0.5f, kNear);
    EXPECT_NEAR(E::SmoothStep(0.0f, 1.0f, 1.5f), 1.0f, kNear);
    EXPECT_NEAR(E::SmoothStep(2.0f, 4.0f, 2.5f), 0.15625f, kNear);
}

TEST(TerrainEquations, FracIsWhatIsLeftPastTheWholeNumberBelow)
{
    EXPECT_NEAR(E::Frac(2.75f), 0.75f, kNear);
    EXPECT_NEAR(E::Frac(-0.25f), 0.75f, kNear);
}

// round(v * 255), held to 0 to 255
TEST(TerrainEquations, AShareIsAByteToTheNearest)
{
    EXPECT_EQ(E::Byte(0.0f), 0);
    EXPECT_EQ(E::Byte(0.1f), 26);  // 25.5 rounds up
    EXPECT_EQ(E::Byte(0.5f), 128);
    EXPECT_EQ(E::Byte(1.0f), 255);
    EXPECT_EQ(E::Byte(-1.0f), 0);
    EXPECT_EQ(E::Byte(2.0f), 255);
}

// sin = s / sqrt(1 + s^2)
TEST(TerrainEquations, ASlopeIsTheSineOfItsAngle)
{
    EXPECT_NEAR(E::SineOfSlope(0.0f), 0.0f, kNear);
    EXPECT_NEAR(E::SineOfSlope(0.75f), 0.6f, kNear);  // a 3-4-5 triangle
    EXPECT_NEAR(E::SineOfSlope(1.0f), std::sqrt(0.5f), kNear);
}

// ----- Noise -----

// h = a * 374761393 + b * 668265263 + c * 2246822519 (mod 2^32);
// h = (h ^ h >> 13) * 1274126177; h ^= h >> 16; its low 24 bits / 2^24
TEST(TerrainEquations, TheLatticesChanceIsAHashOfItsThreeNumbers)
{
    EXPECT_EQ(E::Roll(0, 0, 0), 0.0f);
    EXPECT_NEAR(E::Roll(1, 0, 0), 0.0798620f, kNear);
    EXPECT_NEAR(E::Roll(0, 1, 0), 0.6782859f, kNear);
    EXPECT_NEAR(E::Roll(0, 0, 1), 0.8250481f, kNear);
    EXPECT_NEAR(E::Roll(5, -3, 7777), 0.4819576f, kNear);  // negative numbers as their 32 bits
}

// fade(t) = 6t^5 - 15t^4 + 10t^3
TEST(TerrainEquations, PerlinsFadeIsFlatAtBothEnds)
{
    EXPECT_NEAR(E::Fade(0.0f), 0.0f, kNear);
    EXPECT_NEAR(E::Fade(0.25f), 0.103515625f, kNear);  // 1/64 * 6.625
    EXPECT_NEAR(E::Fade(0.5f), 0.5f, kNear);
    EXPECT_NEAR(E::Fade(1.0f), 1.0f, kNear);
}

// Each corner's gradient at Roll * 2pi dotted with the way to the place,
// the four faded together, times 1.4142.
TEST(TerrainEquations, GradientNoiseIsNoughtOnTheLatticeAndTheGradientsBetween)
{
    EXPECT_NEAR(E::Perlin(3.0f, 5.0f, 9), 0.0f, kNear);
    EXPECT_NEAR(E::Perlin(-2.0f, 0.0f, 1), 0.0f, kNear);
    // Along the lattice's row y = 0 only the two corners on it count:
    // halfway, 1.4142 * (0.5 cos A + (-0.5 cos B - 0.5 cos A) * 0.5).
    const float a = E::Roll(0, 0, 7777) * 2.0f * kPi;
    const float b = E::Roll(1, 0, 7777) * 2.0f * kPi;
    EXPECT_NEAR(E::Perlin(0.5f, 0.0f, 0), 1.4142f * 0.25f * (std::cos(a) - std::cos(b)), kNoisy);
    // Anywhere, all four (worked out from the formula).
    EXPECT_NEAR(E::Perlin(0.3f, 0.6f, 5), -0.644210f, kNoisy);
    EXPECT_NEAR(E::Perlin(-1.25f, 2.5f, 0), 0.555085f, kNoisy);
}

// sum of 0.5^(i+1) * noise(p_i, seed + 31i), p_{i+1} = (1.6x - 1.2y + 19.1, 1.2x + 1.6y + 7.3)
TEST(TerrainEquations, EachOctaveIsHalfTheOneBeforeTurnedAndMoved)
{
    EXPECT_NEAR(E::Fractal(0.3f, 0.6f, 1, 5), 0.5f * E::Perlin(0.3f, 0.6f, 5), kNear);
    const float second = E::Perlin(0.3f * 1.6f - 0.6f * 1.2f + 19.1f, 0.3f * 1.2f + 0.6f * 1.6f + 7.3f, 5 + 31);
    EXPECT_NEAR(E::Fractal(0.3f, 0.6f, 2, 5), 0.5f * E::Perlin(0.3f, 0.6f, 5) + 0.25f * second, kNear);
    EXPECT_NEAR(E::Fractal(0.3f, 0.6f, 2, 5), -0.202897f, kNoisy);
    EXPECT_EQ(E::Fractal(0.3f, 0.6f, 0, 5), 0.0f);
}

// n_i = (1 - |noise|)^2 * w_i, w_{i+1} = clamp(1.8 n_i, 0, 1); sum of 0.5^(i+1) n_i
TEST(TerrainEquations, RidgesAreWhereTheNoiseCrossesNought)
{
    // On the lattice the noise is 0: a crest, (1 - 0)^2 = 1, half of it.
    EXPECT_NEAR(E::Ridged(3.0f, 4.0f, 1, 2), 0.5f, kNear);
    // Two octaves where the first is low: it weighs the second down by 1.8 of it.
    const float p1 = E::Perlin(0.3f, 0.6f, 5);
    const float n1 = (1.0f - std::fabs(p1)) * (1.0f - std::fabs(p1));
    ASSERT_LT(n1 * 1.8f, 1.0f);
    const float p2 = E::Perlin(0.3f * 1.68f - 0.6f * 1.26f + 11.7f, 0.3f * 1.26f + 0.6f * 1.68f + 3.9f, 5 + 17);
    const float n2 = (1.0f - std::fabs(p2)) * (1.0f - std::fabs(p2)) * n1 * 1.8f;
    EXPECT_NEAR(E::Ridged(0.3f, 0.6f, 2, 5), 0.5f * n1 + 0.25f * n2, kNear);
    EXPECT_NEAR(E::Ridged(0.3f, 0.6f, 2, 5), 0.102363f, kNoisy);
    // On a crest the weight is held to 1: the second octave in full.
    const float q2 = E::Perlin(3.0f * 1.68f - 4.0f * 1.26f + 11.7f, 3.0f * 1.26f + 4.0f * 1.68f + 3.9f, 2 + 17);
    EXPECT_NEAR(E::Ridged(3.0f, 4.0f, 2, 2), 0.5f + 0.25f * (1.0f - std::fabs(q2)) * (1.0f - std::fabs(q2)), kNear);
}

// ----- The heights -----

// octaves = 1 + floor(log2((corners - 1) / features / 3)), 1 to 8
TEST(TerrainEquations, OnlyTheOctavesTheGridCanShow)
{
    EXPECT_EQ(E::OctavesShown(257, 2.0f), 6);   // 128 cells a feature: log2 42.7 = 5.4
    EXPECT_EQ(E::OctavesShown(33, 8.0f), 1);    // 4 cells: log2 1.33 = 0.4
    EXPECT_EQ(E::OctavesShown(33, 20.0f), 1);   // under three cells: still one
    EXPECT_EQ(E::OctavesShown(513, 0.1f), 8);   // log2 1707 = 10.7: no more than 8
    EXPECT_EQ(E::OctavesShown(97, 1.0f), 6);    // 96 / 3 = 32: log2 exactly 5
    EXPECT_EQ(E::OctavesShown(73, 1.0f), 5);    // 72 / 3 = 24: log2 4.58, its whole part
}

// ridge * mountains + hills * (0.35 + 0.25 (1 - mountains))
TEST(TerrainEquations, RangesStandOverRollingHills)
{
    EXPECT_NEAR(E::RangesOverHills(1.0f, 1.0f, 1.0f), 1.35f, kNear);
    EXPECT_NEAR(E::RangesOverHills(0.4f, 0.8f, 0.0f), 0.48f, kNear);   // hills alone, at 0.6
    EXPECT_NEAR(E::RangesOverHills(0.4f, 0.8f, 0.5f), 0.58f, kNear);   // 0.2 + 0.8 * 0.475
}

// warp w = warp * fractal(0.7 p + offset, 4 octaves); ridge = ridged(p + w);
// hills = 0.5 fractal(2p + (3.1, 0) + w / 2, octaves - 1) + 0.5
TEST(TerrainEquations, TheRangesAreBentByAWarpOfTheGroundItself)
{
    const float u = 1.3f;
    const float v = 0.4f;
    // No warp: the ranges and hills where they are.
    const float ridge = E::Ridged(u, v, 5, 7);
    const float hills = E::Fractal(u * 2.0f + 3.1f, v * 2.0f, 4, 7 + 100) * 0.5f + 0.5f;
    EXPECT_NEAR(E::UnshapedHeight(u, v, 0.7f, 0.0f, 5, 7), E::RangesOverHills(ridge, hills, 0.7f), kNear);
    // Warped: the ranges are read where the warp moves the place to.
    const float wx = E::Fractal(u * 0.7f + 1.7f, v * 0.7f + 9.2f, 4, 7 + 300) * 0.55f;
    const float wz = E::Fractal(u * 0.7f + 8.3f, v * 0.7f + 2.8f, 4, 7 + 400) * 0.55f;
    const float bent = E::Ridged(u + wx, v + wz, 5, 7);
    const float bentHills = E::Fractal(u * 2.0f + 3.1f + wx * 0.5f, v * 2.0f + wz * 0.5f, 4, 7 + 100) * 0.5f + 0.5f;
    EXPECT_NEAR(E::UnshapedHeight(u, v, 0.7f, 0.55f, 5, 7), E::RangesOverHills(bent, bentHills, 0.7f), kNear);
    // One octave of ranges still has one of hills.
    const float oneHill = E::Fractal(u * 2.0f + 3.1f, v * 2.0f, 1, 7 + 100) * 0.5f + 0.5f;
    EXPECT_NEAR(E::UnshapedHeight(u, v, 0.0f, 0.0f, 1, 7), E::RangesOverHills(0.0f, oneHill, 0.0f), kNear);
}

// ((h - lowest) / spread) ^ 1.6
TEST(TerrainEquations, LowGroundSpreadsIntoWideValleys)
{
    EXPECT_NEAR(E::Valleys(1.0f, 1.0f, 4.0f), 0.0f, kNear);
    EXPECT_NEAR(E::Valleys(5.0f, 1.0f, 4.0f), 1.0f, kNear);
    EXPECT_NEAR(E::Valleys(3.0f, 1.0f, 4.0f), 0.329877f, kNear);  // 0.5^1.6
}

// (h - lowest) / spread * height
TEST(TerrainEquations, TheGroundSpansTheHeightAskedFor)
{
    EXPECT_NEAR(E::Rescaled(3.0f, 1.0f, 4.0f, 80.0f), 40.0f, kNear);
    EXPECT_NEAR(E::Rescaled(5.0f, 1.0f, 4.0f, 80.0f), 80.0f, kNear);
    EXPECT_NEAR(E::Rescaled(1.0f, 1.0f, 4.0f, 80.0f), 0.0f, kNear);
}

// (a + (b - a) fx)(1 - fz) + (c + (d - c) fx) fz
TEST(TerrainEquations, TheHeightBetweenCornersIsBilinear)
{
    EXPECT_NEAR(E::HeightBetween(1.0f, 3.0f, 5.0f, 11.0f, 0.25f, 0.6f), 4.5f, kNear);  // 1.5 * 0.4 + 6.5 * 0.6
    EXPECT_NEAR(E::HeightBetween(1.0f, 3.0f, 5.0f, 11.0f, 0.0f, 0.0f), 1.0f, kNear);
    EXPECT_NEAR(E::HeightBetween(1.0f, 3.0f, 5.0f, 11.0f, 1.0f, 1.0f), 11.0f, kNear);
}

// ----- Erosion -----

// droplets = max(erosion, 0) * corners^2
TEST(TerrainEquations, ErosionIsDropletsAsAShareOfTheHeights)
{
    EXPECT_EQ(E::Droplets(1.0f, 65), 4225);
    EXPECT_EQ(E::Droplets(0.5f, 65), 2112);
    EXPECT_EQ(E::Droplets(-1.0f, 65), 0);
}

// scale = 4/340 * 2 * (corners - 1) / size
TEST(TerrainEquations, GroundIsScaledToTheSlopeErosionsNumbersWereFoundOn)
{
    // The ground they were found on: 1024 cells across 2048, so 4/340.
    EXPECT_NEAR(E::ErosionScale(1025, 2048.0f), 4.0f / 340.0f, kNear);
    EXPECT_NEAR(E::ErosionScale(65, 128.0f), 4.0f / 340.0f, kNear);
    EXPECT_NEAR(E::ErosionScale(65, 64.0f), 8.0f / 340.0f, kNear);
}

// keep = clamp((fromEdge - 2) / 6, 0, 1)
TEST(TerrainEquations, TheEdgeKeepsItsHeightsAndWearFadesInOverSixCorners)
{
    EXPECT_NEAR(E::EdgeKeep(0), 0.0f, kNear);
    EXPECT_NEAR(E::EdgeKeep(2), 0.0f, kNear);
    EXPECT_NEAR(E::EdgeKeep(3), 1.0f / 6.0f, kNear);
    EXPECT_NEAR(E::EdgeKeep(5), 0.5f, kNear);
    EXPECT_NEAR(E::EdgeKeep(8), 1.0f, kNear);
    EXPECT_NEAR(E::EdgeKeep(20), 1.0f, kNear);
}

// 1 - d / radius
TEST(TerrainEquations, ADropletTakesLessFurtherFromIt)
{
    EXPECT_NEAR(E::BrushWeight(0.0f, 3), 1.0f, kNear);
    EXPECT_NEAR(E::BrushWeight(1.5f, 3), 0.5f, kNear);
    EXPECT_NEAR(E::BrushWeight(3.0f, 3), 0.0f, kNear);
}

// gx = (ne - nw)(1 - fy) + (se - sw) fy; gy = (sw - nw)(1 - fx) + (se - ne) fx
TEST(TerrainEquations, ADropletFeelsTheSlopeBetweenTheCorners)
{
    float gx = 0.0f;
    float gy = 0.0f;
    EXPECT_NEAR(E::HeightAndSlope(1.0f, 3.0f, 5.0f, 11.0f, 0.25f, 0.5f, gx, gy), 4.0f, kNear);
    EXPECT_NEAR(gx, 4.0f, kNear);  // 2 * 0.5 + 6 * 0.5
    EXPECT_NEAR(gy, 5.0f, kNear);  // 4 * 0.75 + 8 * 0.25
    EXPECT_NEAR(E::HeightAndSlope(1.0f, 3.0f, 5.0f, 11.0f, 1.0f, 1.0f, gx, gy), 11.0f, kNear);
    EXPECT_NEAR(gx, 6.0f, kNear);
    EXPECT_NEAR(gy, 8.0f, kNear);
}

// d' = 0.05 d - 0.95 g
TEST(TerrainEquations, ADropletKeepsALittleOfItsWayAndTurnsDownhill)
{
    EXPECT_NEAR(E::DropletHeading(1.0f, 2.0f), -1.85f, kNear);
    EXPECT_NEAR(E::DropletHeading(0.0f, -1.0f), 0.95f, kNear);
}

// capacity = max(-dh * speed * water * 4, 0.01)
TEST(TerrainEquations, ADropletCarriesMoreTheFasterAndFurtherItFalls)
{
    EXPECT_NEAR(E::Capacity(-0.5f, 2.0f, 0.5f), 2.0f, kNear);
    EXPECT_NEAR(E::Capacity(0.1f, 2.0f, 0.5f), 0.01f, kNear);  // uphill: the least
    EXPECT_NEAR(E::Capacity(0.0f, 2.0f, 0.5f), 0.01f, kNear);
}

TEST(TerrainEquations, ADropletLaysDownUphillOrWhenFull)
{
    EXPECT_TRUE(E::Deposits(1.0f, 0.5f, -0.1f));   // carrying more than it can
    EXPECT_FALSE(E::Deposits(0.2f, 0.5f, -0.1f));  // downhill with room
    EXPECT_TRUE(E::Deposits(0.0f, 0.5f, 0.1f));    // uphill
}

// uphill: min(dh, sediment); else 0.3 (sediment - capacity)
TEST(TerrainEquations, ADropletFillsWhatItClimbsOrLaysAThirdOfItsExcess)
{
    EXPECT_NEAR(E::Laid(0.3f, 1.0f, 0.5f), 0.3f, kNear);
    EXPECT_NEAR(E::Laid(0.3f, 0.1f, 0.5f), 0.1f, kNear);  // all it has
    EXPECT_NEAR(E::Laid(-0.1f, 1.0f, 0.5f), 0.15f, kNear);
}

// min(0.3 (capacity - sediment), -dh)
TEST(TerrainEquations, ADropletTakesAThirdOfItsRoomButNoMoreThanItFell)
{
    EXPECT_NEAR(E::Taken(-1.0f, 0.2f, 1.0f), 0.24f, kNear);
    EXPECT_NEAR(E::Taken(-0.1f, 0.2f, 1.0f), 0.1f, kNear);
    EXPECT_NEAR(E::TakenFrom(1.0f, 0.5f, 0.2f), 0.1f, kNear);
    EXPECT_NEAR(E::TakenFrom(0.05f, 0.5f, 0.2f), 0.05f, kNear);  // no more than is there
}

// v' = sqrt(max(0, v^2 - 4 dh)); water' = 0.99 water
TEST(TerrainEquations, ADropletSpeedsUpFallingAndDries)
{
    EXPECT_NEAR(E::DropletSpeed(1.0f, -0.75f), 2.0f, kNear);
    EXPECT_NEAR(E::DropletSpeed(2.0f, 0.75f), 1.0f, kNear);
    EXPECT_NEAR(E::DropletSpeed(1.0f, 1.0f), 0.0f, kNear);  // climbs more than it can: stops
    EXPECT_NEAR(E::Evaporated(1.0f), 0.99f, kNear);
    EXPECT_NEAR(E::Evaporated(0.5f), 0.495f, kNear);
}

// ----- Peaks -----

// step = tan(steepest) * cell; diagonal = sqrt 2 step
TEST(TerrainEquations, ACellOfTheConeDropsByItsSlope)
{
    EXPECT_NEAR(E::ConeStep(45.0f, 2.0f), 2.0f, kNear);
    EXPECT_NEAR(E::ConeStep(60.0f, 1.0f), 1.7320508f, kNear);
    EXPECT_NEAR(E::ConeStep(0.0f, 3.0f), 0.0f, kNear);
    EXPECT_NEAR(E::ConeDiagonal(1.0f), std::sqrt(2.0f), kNear);
}

// lowered: min(h, neighbour + step); raised: max(h, neighbour - step)
TEST(TerrainEquations, TheConeLowersWhatStandsAboveItAndRaisesWhatFallsBelow)
{
    EXPECT_NEAR(E::Lowered(10.0f, 3.0f, 2.0f), 5.0f, kNear);
    EXPECT_NEAR(E::Lowered(4.0f, 3.0f, 2.0f), 4.0f, kNear);
    EXPECT_NEAR(E::Raised(1.0f, 10.0f, 2.0f), 8.0f, kNear);
    EXPECT_NEAR(E::Raised(9.0f, 10.0f, 2.0f), 9.0f, kNear);
}

// a dome of radius r drops d^2 / 2r at d
TEST(TerrainEquations, ADomeDropsWithTheSquareOfTheDistance)
{
    EXPECT_NEAR(E::DomeFall(2.0f, 50.0f), 0.04f, kNear);
    EXPECT_NEAR(E::DomeDrop(0.04f, 5), 1.0f, kNear);    // 10 m from the top of a dome of 50: 100 / 100
    EXPECT_NEAR(E::DomeDrop(0.04f, -3), 0.36f, kNear);  // either way
}

// reach = min(corners - 1, floor(sqrt(range / fall)) + 1)
TEST(TerrainEquations, ADomeReachesNoFurtherThanItDropsTheWholeGround)
{
    EXPECT_EQ(E::DomeReach(4.0f, 0.04f, 129), 11);
    EXPECT_EQ(E::DomeReach(100.0f, 0.04f, 33), 32);
    EXPECT_EQ(E::DomeReach(-1.0f, 0.04f, 33), 1);
}

// ----- Facing and light -----

// n = (-hx, 2 step, -hz) / |...|
TEST(TerrainEquations, ACornerFacesAwayFromTheRiseAcrossIt)
{
    const Deki::Vector3 level = E::CornerNormal(0.0f, 0.0f, 2.0f);
    EXPECT_NEAR(level.x, 0.0f, kNear);
    EXPECT_NEAR(level.y, 1.0f, kNear);
    EXPECT_NEAR(level.z, 0.0f, kNear);
    // Rising 2 over two cells toward +x, falling 1 toward +z: (-2, 2, 1) / 3.
    const Deki::Vector3 slope = E::CornerNormal(2.0f, -1.0f, 1.0f);
    EXPECT_NEAR(slope.x, -2.0f / 3.0f, kNear);
    EXPECT_NEAR(slope.y, 2.0f / 3.0f, kNear);
    EXPECT_NEAR(slope.z, 1.0f / 3.0f, kNear);
}

// clamp((around - here) / step * 0.6, -1, 1)
TEST(TerrainEquations, AHollowIsBelowTheGroundRoundIt)
{
    EXPECT_NEAR(E::Curvature(2.0f, 1.0f, 2.0f), 0.3f, kNear);
    EXPECT_NEAR(E::Curvature(1.0f, 6.0f, 1.0f), -1.0f, kNear);
    EXPECT_NEAR(E::Curvature(10.0f, 0.0f, 1.0f), 1.0f, kNear);
}

// 1 - 0.25 smooth(c) + 0.12 smooth(-c)
TEST(TerrainEquations, HollowsAreDarkerAndRidgesLighter)
{
    EXPECT_NEAR(E::CurvatureShade(0.0f), 1.0f, kNear);
    EXPECT_NEAR(E::CurvatureShade(1.0f), 0.75f, kNear);
    EXPECT_NEAR(E::CurvatureShade(0.5f), 0.875f, kNear);
    EXPECT_NEAR(E::CurvatureShade(-1.0f), 1.12f, kNear);
    EXPECT_NEAR(E::CurvatureShade(-0.5f), 1.06f, kNear);
}

// cells = 1 + reach k^2 / 144; sky one way = 1 - sin(horizon); light = 0.55 + 0.45 sky
TEST(TerrainEquations, ACornerSeesTheSkyAboveItsHorizon)
{
    EXPECT_NEAR(E::SkyStep(30.0f, 0), 1.0f, kNear);
    EXPECT_NEAR(E::SkyStep(30.0f, 6), 8.5f, kNear);
    EXPECT_NEAR(E::SkyStep(30.0f, 12), 31.0f, kNear);
    EXPECT_NEAR(E::SkyOneWay(0.0f), 1.0f, kNear);
    EXPECT_NEAR(E::SkyOneWay(0.75f), 0.4f, kNear);
    EXPECT_NEAR(E::SkyLight(1.0f), 1.0f, kNear);
    EXPECT_NEAR(E::SkyLight(0.0f), 0.55f, kNear);
    EXPECT_NEAR(E::SkyLight(0.5f), 0.775f, kNear);
}

// step = max(0.5, d / 20)
TEST(TerrainEquations, TheHorizonIsLookedForFurtherApartFurtherOut)
{
    EXPECT_NEAR(E::HorizonStep(1.0f), 0.5f, kNear);
    EXPECT_NEAR(E::HorizonStep(10.0f), 0.5f, kNear);
    EXPECT_NEAR(E::HorizonStep(40.0f), 2.0f, kNear);
}

// ----- Levels of detail -----

TEST(TerrainEquations, ACoarseCellDrawsTheHeightBetweenItsCorners)
{
    EXPECT_NEAR(E::CoarseHeight(1.0f, 3.0f, 5.0f, 11.0f, 0.25f, 0.6f), 4.5f, kNear);
    EXPECT_NEAR(E::CoarseHeight(1.0f, 3.0f, 5.0f, 11.0f, 1.0f, 0.0f), 3.0f, kNear);
    EXPECT_NEAR(E::CoarseHeight(1.0f, 3.0f, 5.0f, 11.0f, 0.0f, 1.0f), 5.0f, kNear);
}

// fine enough when error * pixelsAtOne / distance <= allowed
TEST(TerrainEquations, ALevelIsFineEnoughWhenItStraysNoMorePixelsThanAllowed)
{
    EXPECT_NEAR(E::AllowedError(2.0f), 2.0f, kNear);
    EXPECT_NEAR(E::AllowedError(0.0f), 0.01f, kNear);
    EXPECT_NEAR(E::AllowedError(-3.0f), 0.01f, kNear);
    // Half a unit, 600 pixels a unit at 1: 2 pixels at 150, more nearer.
    EXPECT_TRUE(E::CoarseEnough(0.5f, 600.0f, 2.0f, 150.0f));
    EXPECT_FALSE(E::CoarseEnough(0.5f, 600.0f, 2.0f, 149.0f));
    // At the eye the distance is taken as 1e-4: a level next to nothing off is fine.
    EXPECT_TRUE(E::CoarseEnough(1e-7f, 600.0f, 2.0f, 0.0f));
    EXPECT_FALSE(E::CoarseEnough(1e-6f, 600.0f, 2.0f, 0.0f));
}

// ----- The bake's noise -----

// x = frac(123.34 x), y = frac(456.21 y), d = x(x + 45.32) + y(y + 45.32), frac((x + d)(y + d))
TEST(TerrainEquations, ThePlacesChanceIsAHashOfIt)
{
    EXPECT_NEAR(E::Hash(0.0f, 0.0f), 0.0f, kNear);
    EXPECT_NEAR(E::Hash(1.0f, 0.0f), 0.279953f, 1e-3f);
    EXPECT_NEAR(E::Hash(0.0f, 1.0f), 0.418694f, 1e-3f);
    EXPECT_NEAR(E::Hash(2.0f, 3.0f), 0.785889f, 1e-3f);
    EXPECT_NEAR(E::Hash(-4.0f, 7.0f), 0.215088f, 1e-3f);
}

TEST(TerrainEquations, ValueNoiseIsTheHashAtTheLatticeAndFadedBetween)
{
    EXPECT_NEAR(E::Value(2.0f, 3.0f), E::Hash(2.0f, 3.0f), kNear);
    // Halfway along a row: halfway between its two corners.
    EXPECT_NEAR(E::Value(2.5f, 3.0f), 0.5f * (E::Hash(2.0f, 3.0f) + E::Hash(3.0f, 3.0f)), kNear);
    // A quarter of the way up a column: Fade(0.25) of the way.
    EXPECT_NEAR(E::Value(2.0f, 3.25f),
                E::Hash(2.0f, 3.0f) + (E::Hash(2.0f, 4.0f) - E::Hash(2.0f, 3.0f)) * 0.103515625f, kNear);
    // In the middle of a cell: the four corners' mean.
    EXPECT_NEAR(E::Value(2.5f, 3.5f),
                0.25f * (E::Hash(2.0f, 3.0f) + E::Hash(3.0f, 3.0f) + E::Hash(2.0f, 4.0f) + E::Hash(3.0f, 4.0f)), kNear);
}

// 0.65 value(p) + 0.35 value(2.03 R p + 17.1), R = (0.8, -0.6; 0.6, 0.8)
TEST(TerrainEquations, TheBakesNoiseIsTwoOctavesTheSecondTurned)
{
    const float x = 3.7f;
    const float y = -1.2f;
    const float tx = 0.8f * x - 0.6f * y;
    const float ty = 0.6f * x + 0.8f * y;
    EXPECT_NEAR(E::Noise(x, y), 0.65f * E::Value(x, y) + 0.35f * E::Value(tx * 2.03f + 17.1f, ty * 2.03f + 17.1f),
                kNear);
}

// ----- Layers -----

// scale = 128 / average; none for a channel under half a step
TEST(TerrainEquations, ALayersPhotoIsHalvedAgainstItsAverage)
{
    EXPECT_NEAR(E::DetailScale(64.0), 2.0f, kNear);
    EXPECT_NEAR(E::DetailScale(256.0), 0.5f, kNear);
    EXPECT_NEAR(E::DetailScale(0.5), 0.0f, kNear);
    EXPECT_NEAR(E::Detail(100.0f, 1.28f), 128.0f, 1e-4f);  // its average: 128
    EXPECT_NEAR(E::Detail(200.0f, 1.28f), 256.0f, 1e-4f);  // twice as light
    EXPECT_NEAR(E::Detail(50.0f, 0.0f), 128.0f, kNear);    // a channel it has none of
}

// luma = 0.299 r + 0.587 g + 0.114 b
TEST(TerrainEquations, BrightnessIsRec601Luma)
{
    EXPECT_NEAR(E::Brightness(255.0f, 255.0f, 255.0f), 255.0f, 1e-3f);
    EXPECT_NEAR(E::Brightness(100.0f, 0.0f, 0.0f), 29.9f, 1e-4f);
    EXPECT_NEAR(E::Brightness(0.0f, 100.0f, 0.0f), 58.7f, 1e-4f);
    EXPECT_NEAR(E::Brightness(0.0f, 0.0f, 100.0f), 11.4f, 1e-4f);
}

TEST(TerrainEquations, APhotosAlphaIsItsHeightOnlyWhenItChanges)
{
    EXPECT_TRUE(E::AlphaIsHeight(20.0f, 230.0f));
    EXPECT_FALSE(E::AlphaIsHeight(200.0f, 200.0f));
    EXPECT_FALSE(E::AlphaIsHeight(200.0f, 201.0f));  // a step is rounding
    EXPECT_TRUE(E::AlphaIsHeight(200.0f, 201.5f));
}

// share_i = w_i / sum w; none: the first
TEST(TerrainEquations, EachLayersShareIsItsWeightOverTheSum)
{
    float shares[4] = { 1.0f, 3.0f, 0.0f, 4.0f };
    E::ToShares(shares, 4);
    EXPECT_NEAR(shares[0], 0.125f, kNear);
    EXPECT_NEAR(shares[1], 0.375f, kNear);
    EXPECT_NEAR(shares[2], 0.0f, kNear);
    EXPECT_NEAR(shares[3], 0.5f, kNear);
    float none[3] = {};
    E::ToShares(none, 3);
    EXPECT_EQ(none[0], 1.0f);
    EXPECT_EQ(none[1], 0.0f);
    EXPECT_EQ(none[2], 0.0f);
}

// bytes to the nearest; 255 - their sum to the strongest
TEST(TerrainEquations, ACornersLayerBytesAddUpTo255)
{
    const auto bytes = [](std::initializer_list<float> shares)
    {
        std::vector<int> out;
        uint8_t b[8] = {};
        E::ShareBytes(shares.begin(), static_cast<int>(shares.size()), b);
        for (size_t i = 0; i < shares.size(); ++i)
        {
            out.push_back(b[i]);
        }
        return out;
    };
    EXPECT_EQ(bytes({ 0.5f, 0.5f }), (std::vector<int>{ 127, 128 }));  // 256: one off the first of the strongest
    EXPECT_EQ(bytes({ 0.2f, 0.3f, 0.5f }), (std::vector<int>{ 51, 77, 127 }));
    EXPECT_EQ(bytes({ 0.25f, 0.25f, 0.25f, 0.25f }), (std::vector<int>{ 63, 64, 64, 64 }));
    EXPECT_EQ(bytes({ 0.0019f, 0.0019f, 0.9962f }), (std::vector<int>{ 0, 0, 255 }));  // 254: one on the strongest
    EXPECT_EQ(bytes({ 1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f }), (std::vector<int>{ 85, 85, 85 }));
}

// albedo = sum of share_i * colour_i; mid grey with no colours
TEST(TerrainEquations, TheGroundsColourIsItsLayersMixedByTheirShares)
{
    const float shares[2] = { 0.25f, 0.75f };
    const float colours[2][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.4f, 1.0f } };
    EXPECT_NEAR(E::Albedo(shares, colours, 2, 0), 0.25f, kNear);
    EXPECT_NEAR(E::Albedo(shares, colours, 2, 1), 0.3f, kNear);
    EXPECT_NEAR(E::Albedo(shares, colours, 2, 2), 0.75f, kNear);
    EXPECT_NEAR(E::Albedo(shares, nullptr, 2, 1), 0.5f, kNear);
}

// light = 1 + 0.27 s (2 patch - 1); dry = 0.12 s (2 dryness - 1);
// tint = light (1 + dry, 1 + 0.3 dry, 1 - 1.4 dry)
TEST(TerrainEquations, PatchesAreLighterOrDarkerAndDrierOrLusher)
{
    EXPECT_NEAR(E::PatchLight(0.5f, 1.0f), 1.0f, kNear);
    EXPECT_NEAR(E::PatchLight(1.0f, 1.0f), 1.27f, kNear);
    EXPECT_NEAR(E::PatchLight(0.0f, 2.0f), 0.46f, kNear);
    EXPECT_NEAR(E::PatchDry(1.0f, 1.0f), 0.12f, kNear);
    EXPECT_NEAR(E::PatchDry(0.25f, 2.0f), -0.12f, kNear);
    float tint[3] = {};
    E::PatchTint(1.1f, 0.1f, tint);
    EXPECT_NEAR(tint[0], 1.21f, kNear);
    EXPECT_NEAR(tint[1], 1.133f, kNear);
    EXPECT_NEAR(tint[2], 0.946f, kNear);
}

// patch = 0.65 noise(m / 85) + 0.35 noise(m / 22.95 + (31.7, 11.3)); dryness = noise(m / 136 + (57.1, 83.9))
TEST(TerrainEquations, PatchesAreTensOfMetresAcross)
{
    const float mx = 300.0f;
    const float mz = 41.0f;
    EXPECT_NEAR(E::Patch(mx, mz),
                0.65f * E::Noise(mx / 85.0f, mz / 85.0f) + 0.35f * E::Noise(mx / 22.95f + 31.7f, mz / 22.95f + 11.3f),
                kNear);
    EXPECT_NEAR(E::Dryness(mx, mz), E::Noise(mx / 136.0f + 57.1f, mz / 136.0f + 83.9f), kNear);
}

// ----- Crags and worn slopes -----

// up = sqrt(1 - x^2 - z^2); steep = clamp((0.87 - up) / 0.23, 0, 1)
TEST(TerrainEquations, CragsComeFromThirtyDegreesOfSlopeAndInFullFromFifty)
{
    EXPECT_NEAR(E::NormalUp(0.6f, 0.0f), 0.8f, kNear);
    EXPECT_NEAR(E::NormalUp(0.6f, 0.8f), 0.0f, 1e-3f);
    EXPECT_NEAR(E::NormalUp(1.0f, 1.0f), 0.0f, kNear);  // past a whole normal: none
    EXPECT_NEAR(E::Steepness(1.0f), 0.0f, kNear);
    EXPECT_NEAR(E::Steepness(0.87f), 0.0f, kNear);
    EXPECT_NEAR(E::Steepness(0.755f), 0.5f, kNear);
    EXPECT_NEAR(E::Steepness(0.64f), 1.0f, kNear);
}

// bed = height / 26 + 5 noise(m / 70) + 1.4 noise(m / 17 + (5.3, 9.1))
TEST(TerrainEquations, RockLiesInBedsBentAndBroken)
{
    const float mx = 12.0f;
    const float mz = 85.0f;
    EXPECT_NEAR(E::Bed(52.0f, mx, mz),
                2.0f + E::Noise(mx / 70.0f, mz / 70.0f) * 5.0f + E::Noise(mx / 17.0f + 5.3f, mz / 17.0f + 9.1f) * 1.4f,
                kNoisy);
}

// rises in the bed's first fifth: 5 across; then slopes back: 1 - 0.6 (across - 0.2)
TEST(TerrainEquations, ALedgeRisesSteeplyAndSlopesBack)
{
    EXPECT_NEAR(E::Ledge(0.0f), 0.0f, kNear);
    EXPECT_NEAR(E::Ledge(0.1f), 0.5f, kNear);
    EXPECT_NEAR(E::Ledge(0.2f), 1.0f, kNear);
    EXPECT_NEAR(E::Ledge(0.22f), 0.988f, kNear);  // just past the face: sloping back
    EXPECT_NEAR(E::Ledge(0.7f), 0.7f, kNear);
    EXPECT_NEAR(E::Ledge(1.0f), 0.52f, kNear);
}

// lump = 0.65 noise(m / 11 + (13.1, 71.3)) + 0.35 noise(m / 4.5 + (3.7, 41.9))
// stands = steep * 2.2 * crags * (0.35 ledge + 0.65 lump)
TEST(TerrainEquations, RockStandsUpToTwoMetresOfLedgesAndLumps)
{
    const float mx = 7.0f;
    const float mz = -3.0f;
    EXPECT_NEAR(E::Lump(mx, mz),
                0.65f * E::Noise(mx / 11.0f + 13.1f, mz / 11.0f + 71.3f) +
                    0.35f * E::Noise(mx / 4.5f + 3.7f, mz / 4.5f + 41.9f),
                kNear);
    EXPECT_NEAR(E::CragHeight(1.0f, 1.0f, 1.0f, 1.0f), 2.2f, kNear);
    EXPECT_NEAR(E::CragHeight(0.5f, 2.0f, 0.0f, 1.0f), 1.43f, kNear);
    EXPECT_NEAR(E::CragHeight(1.0f, 1.0f, 1.0f, 0.0f), 0.77f, kNear);
}

// n' = clamp(n - 0.75 g, -0.98, 0.98); shade = 1 + 0.9 (here - round) / 2.2
TEST(TerrainEquations, CragsTurnTheLightAndShadeTheirHollows)
{
    EXPECT_NEAR(E::CragTurned(0.2f, 0.4f), -0.1f, kNear);
    EXPECT_NEAR(E::CragTurned(0.9f, -1.0f), 0.98f, kNear);
    EXPECT_NEAR(E::CragTurned(-0.9f, 1.0f), -0.98f, kNear);
    EXPECT_NEAR(E::CragShade(2.2f, 0.0f), 1.9f, kNear);
    EXPECT_NEAR(E::CragShade(0.0f, 1.1f), 0.55f, kNear);
}

// b + t/2 (c - a + t (2a - 5b + 4c - d + t (3 (b - c) + d - a)))
TEST(TerrainEquations, CatmullRomRunsThroughItsMiddlePointsSmoothly)
{
    EXPECT_NEAR(E::CatmullRom(4.0f, 1.0f, 7.0f, 2.0f, 0.0f), 1.0f, kNear);
    EXPECT_NEAR(E::CatmullRom(4.0f, 1.0f, 7.0f, 2.0f, 1.0f), 7.0f, kNear);
    EXPECT_NEAR(E::CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 0.5f), 1.5f, kNear);  // a line stays one
    EXPECT_NEAR(E::CatmullRom(0.0f, 0.0f, 1.0f, 3.0f, 0.5f), 0.375f, kNear);
    // A parabola (x^2 at -1, 0, 1, 2) too.
    EXPECT_NEAR(E::CatmullRom(1.0f, 0.0f, 1.0f, 4.0f, 0.5f), 0.25f, kNear);
    EXPECT_NEAR(E::CatmullRom(1.0f, 0.0f, 1.0f, 4.0f, 0.25f), 0.0625f, kNear);
}

// rough = (noise(m / 28 + (7.7, 3.1)) - 0.5) + 0.4 (noise(m / 10 + (1.3, 9.9)) - 0.5); droplets = 0.6 min(gullies, 2) texels
TEST(TerrainEquations, SlopesAreRoughenedThenWornByAShareOfDroplets)
{
    const float mx = 100.0f;
    const float mz = 55.0f;
    EXPECT_NEAR(E::Roughness(mx, mz),
                (E::Noise(mx / 28.0f + 7.7f, mz / 28.0f + 3.1f) - 0.5f) +
                    0.4f * (E::Noise(mx / 10.0f + 1.3f, mz / 10.0f + 9.9f) - 0.5f),
                kNear);
    EXPECT_EQ(E::WornDroplets(1.0f, 1000), 600);
    EXPECT_EQ(E::WornDroplets(0.5f, 1000), 300);
    EXPECT_EQ(E::WornDroplets(3.0f, 1000), 1200);  // no more than at 2
}

// g = (right - left) / 2 spacing; n = -g / sqrt(gx^2 + gz^2 + 1)
TEST(TerrainEquations, APlaceFacesAwayFromItsSlope)
{
    float nx = 1.0f;
    float nz = 1.0f;
    E::SlopeNormal(0.0f, 2.0f, 1.0f, 0.0f, 1.0f, nx, nz);
    EXPECT_NEAR(nx, -2.0f / 3.0f, kNear);  // g (1, -0.5), length 1.5
    EXPECT_NEAR(nz, 1.0f / 3.0f, kNear);
    E::SlopeNormal(5.0f, 5.0f, 5.0f, 5.0f, 2.0f, nx, nz);
    EXPECT_NEAR(nx, 0.0f, kNear);
    EXPECT_NEAR(nz, 0.0f, kNear);
}

// hollow = 0.9 (close - here) + 0.3 (wide - here);
// shade = 1 - 0.22 s smooth(hollow / 1.2) + 0.1 s smooth(-hollow)
TEST(TerrainEquations, GulliesAreDarkerAndTheCrestsBetweenLighter)
{
    EXPECT_NEAR(E::Hollow(0.0f, 1.0f, 2.0f), 1.5f, kNear);
    EXPECT_NEAR(E::Hollow(1.0f, 0.0f, 0.0f), -1.2f, kNear);
    EXPECT_NEAR(E::GullyShade(0.0f, 2.0f), 1.0f, kNear);
    EXPECT_NEAR(E::GullyShade(1.2f, 1.0f), 0.78f, kNear);
    EXPECT_NEAR(E::GullyShade(0.6f, 1.0f), 0.89f, kNear);
    EXPECT_NEAR(E::GullyShade(5.0f, 1.0f), 0.78f, kNear);  // no darker past 1.2 m
    EXPECT_NEAR(E::GullyShade(-0.5f, 1.0f), 1.05f, kNear);
    EXPECT_NEAR(E::GullyShade(-1.0f, 2.0f), 1.2f, kNear);
    EXPECT_NEAR(E::GullyShade(-3.0f, 1.0f), 1.1f, kNear);  // no lighter past a metre
}

// pick = (rank + 0.5) / count
TEST(TerrainEquations, TheLayerPickTakesEveryValueAsOftenAsAnother)
{
    EXPECT_NEAR(E::PickValue(0, 4), 0.125f, kNear);
    EXPECT_NEAR(E::PickValue(3, 4), 0.875f, kNear);
}

// ----- The rules -----

// rock = smooth(0.22, 0.38, slope + 0.12 (fine - 0.5))
TEST(TerrainEquations, RockLiesWhereItIsSteep)
{
    EXPECT_NEAR(E::RockShare(0.1f, 0.5f), 0.0f, kNear);
    EXPECT_NEAR(E::RockShare(0.3f, 0.5f), 0.5f, kNear);
    EXPECT_NEAR(E::RockShare(0.5f, 0.5f), 1.0f, kNear);
    EXPECT_NEAR(E::RockShare(0.3f, 1.0f), 0.95703125f, kNear);  // 0.36: t 0.875
}

// snow = smooth(line, line + 0.06, here + 0.1 (broad - 0.5)) (1 - smooth(0.42, 0.62, slope))
TEST(TerrainEquations, SnowLiesHighAndNotWhereItWouldSlide)
{
    EXPECT_NEAR(E::SnowShare(0.0f, 0.9f, 0.5f, 0.0f), 0.0f, kNear);  // no snow line
    EXPECT_NEAR(E::SnowShare(0.6f, 0.63f, 0.5f, 0.0f), 0.5f, kNear);
    EXPECT_NEAR(E::SnowShare(0.6f, 0.58f, 1.0f, 0.0f), 0.5f, kNear);  // waved up by its noise
    EXPECT_NEAR(E::SnowShare(0.6f, 0.63f, 0.5f, 0.52f), 0.25f, kNear);
    EXPECT_NEAR(E::SnowShare(0.6f, 0.9f, 0.5f, 0.7f), 0.0f, kNear);
    EXPECT_NEAR(E::SnowShare(0.6f, 0.9f, 0.5f, 0.1f), 1.0f, kNear);
}

// sand = 1 - smooth(line, line + max(width, 0.001), here + 0.01 (fine - 0.5))
TEST(TerrainEquations, SandLiesAtTheShoreAndFadesAboveIt)
{
    EXPECT_NEAR(E::SandShare(0.0f, 0.1f, 0.0f, 0.5f), 0.0f, kNear);  // no shore line
    EXPECT_NEAR(E::SandShare(0.2f, 0.1f, 0.25f, 0.5f), 0.5f, kNear);
    EXPECT_NEAR(E::SandShare(0.2f, 0.1f, 0.1f, 0.5f), 1.0f, kNear);
    EXPECT_NEAR(E::SandShare(0.2f, 0.1f, 0.5f, 0.5f), 0.0f, kNear);
    EXPECT_NEAR(E::SandShare(0.2f, 0.1f, 0.245f, 1.0f), 0.5f, kNear);  // waved up by its noise
    EXPECT_NEAR(E::SandShare(0.2f, 0.0f, 0.2005f, 0.5f), 0.5f, 1e-3f);  // no width: a thousandth
}

// earth = smooth(0.62, 0.8, 0.65 broad + 0.35 fine + 0.3 bareEarth)
TEST(TerrainEquations, EarthLiesInPatchesMoreWithBareEarth)
{
    EXPECT_NEAR(E::EarthShare(0.5f, 0.5f, 0.0f), 0.0f, kNear);
    EXPECT_NEAR(E::EarthShare(1.0f, 1.0f, 0.0f), 1.0f, kNear);
    EXPECT_NEAR(E::EarthShare(0.71f, 0.71f, 0.0f), 0.5f, kNear);
    EXPECT_NEAR(E::EarthShare(0.5f, 0.5f, 0.7f), 0.5f, kNear);  // 0.5 + 0.21
    EXPECT_NEAR(E::EarthShare(0.8f, 0.5f, 0.0f), 0.376157f, kNear);  // 0.52 + 0.175 = 0.695: t 5/12
}

// open = (1 - rock)(1 - snow): ground (1 - earth)(1 - sand) open, earth earth (1 - sand) open,
// sand sand open, rock rock (1 - snow), snow snow
TEST(TerrainEquations, EarthAndSandLieOverTheGroundRockOverThemSnowOverAll)
{
    const E::RuleShares s = E::LayRules(0.5f, 0.2f, 0.25f, 0.4f);
    EXPECT_NEAR(s.ground, 0.18f, kNear);
    EXPECT_NEAR(s.earth, 0.12f, kNear);
    EXPECT_NEAR(s.sand, 0.1f, kNear);
    EXPECT_NEAR(s.rock, 0.4f, kNear);
    EXPECT_NEAR(s.snow, 0.2f, kNear);
    EXPECT_NEAR(s.ground + s.earth + s.sand + s.rock + s.snow, 1.0f, kNear);
}

TEST(TerrainEquations, ARuleWithNoLayerLaysOnTheOneItFallsBackTo)
{
    EXPECT_EQ(E::RuleLayer(2, 0, 4), 2);
    EXPECT_EQ(E::RuleLayer(-1, 1, 4), 1);
    EXPECT_EQ(E::RuleLayer(5, 1, 4), 1);   // past the count
    EXPECT_EQ(E::RuleLayer(4, 3, 4), 3);
    EXPECT_EQ(E::RuleLayer(-1, -1, 4), 0);
    EXPECT_EQ(E::RuleLayer(5, 7, 4), 0);
}

}  // namespace
