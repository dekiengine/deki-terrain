#pragma once

// Editor-only translation unit (a firmware build compiles nothing from it).
#ifdef DEKI_EDITOR

// A terrain as the editor keeps it, in a .terrain file in the project: what
// is authored, from which everything a game loads is baked (TerrainAsset.h).
//
//   heights   resolution x resolution samples, 0 to 65535 for 0 to the
//             terrain's height: made by the generator, a heightmap or the
//             brushes
//   holes     a mask the weights' size, a byte a texel, 255 where the ground
//             is left out: a way into a cave. Cells it covers wholly are cut
//             from the mesh; its edge is cut finer by an alpha test
//   layers    each a photo (a texture in the project) laid where it is
//             painted; how a shader draws it (tiling, from the side on
//             steep ground) is the shader's
//   weights   how much of each layer lies where: a byte a layer a texel,
//             painted or laid by rules
//   masks     painted for others to read, each under a name and the
//             weights' size: where grass grows, where nothing is to stand.
//             One with nothing painted on it is not baked
//
// It also keeps the generator's settings and the rules, so either can be run
// again. Nothing of it reaches a game but through the bake.

#include "../TerrainGenerator.h"
#include "../TerrainTextures.h"

#include <cstdint>
#include <string>
#include <vector>

namespace DekiTerrain
{

class TerrainAsset;

constexpr uint32_t kTerrainSourceVersion = 1;

struct TerrainLayer
{
    std::string texture;  // the photo's GUID; empty for none

    bool operator==(const TerrainLayer&) const = default;
};

struct TerrainMask
{
    std::string name;             // up to kMaskNameChars - 1 bytes
    std::vector<uint8_t> values;  // weightSide x weightSide, 255 for all of it
};

struct TerrainSource
{
    int32_t resolution = 257;
    float size = 240.0f;
    float height = 40.0f;
    bool bakeGrain = true;  // the base layers' grain, for a shader that reads it
    // How far layers meet by height rather than fading into each other, 0
    // to 1 (GroundMapSpec::heightBlend), and how many metres a photo spans
    // on the ground where they do (the shader's uParams.x; 6 as it draws).
    float heightBlend = 0.0f;
    float photoSpan = 6.0f;
    // How patchy the ground's colour is, and how craggy its steep faces
    // (GroundMapSpec's patches and crags): 0 to 2, 1 as nature has them.
    float patches = 1.0f;
    float crags = 1.0f;
    std::vector<TerrainLayer> layers = std::vector<TerrainLayer>(4);
    int32_t weightSide = 512;
    std::vector<uint16_t> heights;  // resolution x resolution
    std::vector<uint8_t> holes;     // weightSide x weightSide
    std::vector<uint8_t> weights;   // weightSide x weightSide x layers
    std::vector<TerrainMask> masks;
    TerrainSpec generator;
    PaintRules rules;

    int32_t LayerCount() const { return static_cast<int32_t>(layers.size()); }
    /// The mask of that name, or -1.
    int32_t FindMask(const std::string& name) const;
    /// The mask of that name, made empty when there is none; -1 when there
    /// is no room for another or the name is empty or too long.
    int32_t AddMask(const std::string& name);
    /// Heights, holes and weights of the right sizes: flat at `level` (0 to
    /// 1 of the height), no holes, all first layer, the masks empty.
    void Reset(float level);
    bool Valid() const;
};

/// The file's bytes, and back. Decode says why it cannot read one.
bool EncodeTerrainSource(const TerrainSource& source, std::vector<uint8_t>& out);
bool DecodeTerrainSource(const uint8_t* data, size_t size, TerrainSource& out, std::string& error);

/// Runs the generator (source.generator) over the source's resolution, size
/// and height into its heights.
bool GenerateTerrainHeights(TerrainSource& source);

/// Wears down the summits of its heights (WearPeaks): `steepest` in degrees,
/// `radius` in its units.
bool WearTerrainPeaks(TerrainSource& source, float steepest, float radius);

/// Lays the weights by source.rules over its heights.
bool PaintTerrainByRules(TerrainSource& source);

/// Bakes `source` into `out`, `photos` its layers' images in order (an
/// invalid one leaves that layer grey and without grain).
bool BakeTerrain(const TerrainSource& source, const GroundImage* photos, TerrainAsset& out);

}  // namespace DekiTerrain

#endif  // DEKI_EDITOR
