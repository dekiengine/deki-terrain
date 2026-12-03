#pragma once

// Where the lines of a water sheet's grid lie along one side (WaterComponent).
//
// Over the ground the cells are fine, so the film at the water's edge, which
// is laid over the ground and so costs the ground under it too, is only as
// wide as the shore is; off the ground, where the water is all deep, each
// cell is twice as wide as the one before it, so a sheet far wider than the
// ground has few corners. Every line runs the whole sheet, so neighbouring
// cells always share their corners and no crack opens between them.

#include "DekiTerrainAPI.h"

namespace DekiTerrain
{

/// The most lines WaterGridLines writes.
constexpr int kMostWaterLines = 512;

/// The lines across [from, to] (the sheet's side): `fineCells` cells evenly
/// over [fineFrom, fineTo] (the ground's side), as much of it as is on the
/// sheet, and cells doubling in width away from it to the sheet's edges
/// (`fineCells` even across the sheet with none of the ground on it).
/// Writes them in order into `out`, from `from` to `to`, and returns how
/// many; at most `most`.
DEKI_TERRAIN_API int WaterGridLines(float from, float to, float fineFrom, float fineTo, int fineCells, float* out,
                                    int most);

}  // namespace DekiTerrain
