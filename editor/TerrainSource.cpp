// Editor-only translation unit (a firmware build compiles nothing from it).
#ifdef DEKI_EDITOR

#include "TerrainSource.h"

#include "../TerrainAsset.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiTerrain
{

namespace
{

constexpr size_t kGuidChars = 40;

// The file's start; then a SourceLayer a layer, the heights, the holes and
// the weights.
struct SourceHeader
{
    char magic[4] = { 'D', 'T', 'E', 'R' };
    uint32_t version = kTerrainSourceVersion;
    int32_t resolution = 0;
    float size = 0.0f;
    float height = 0.0f;
    int32_t layerCount = 0;
    int32_t weightSide = 0;
    // Once whether to bake the grain and the height blend: read no more, as
    // the terrain bakes no grain.
    uint8_t retired[2] = { 1, 0 };
    // How far up sand fades, a thousandth of the height each: 0, the old
    // 20, in a file from before it (once how far a photo spans, never set).
    uint8_t shoreWidth = 0;
    // A hundredth each: 0, none, in a file from before it.
    uint8_t gullies = 0;
    // The generator.
    int32_t seed = 0;
    float mountains = 0.0f;
    float features = 0.0f;
    float warp = 0.0f;
    float erosion = 0.0f;
    int32_t erodeSteps = 0;
    // The rules.
    int32_t ruleSeed = 0;
    float snowLine = 0.0f;
    float shoreLine = 0.0f;
    float bareEarth = 0.0f;
    int8_t ruleLayers[5] = {};  // ground, earth, rock, snow, sand
    // A hundredth each, and 1: 0 in a file from before them, which is 1.
    uint8_t patches = 0;
    uint8_t crags = 0;
    // A SourceMask and its values each, after the weights; 0 in a file from
    // before them.
    uint8_t maskCount = 0;
};

struct SourceMask
{
    char name[kMaskNameChars] = {};
};

struct SourceLayer
{
    char texture[kGuidChars] = {};
};

size_t HeightCount(int32_t resolution)
{
    return static_cast<size_t>(resolution) * resolution;
}

size_t HoleCount(int32_t side)
{
    return static_cast<size_t>(side) * side;
}

size_t WeightCount(int32_t side, int32_t layers)
{
    return static_cast<size_t>(side) * side * layers;
}

/// The cells a hole covers wholly, a byte a cell: the hole mask over each
/// cell's corners and middle, all at least half way.
std::vector<uint8_t> CutCells(const TerrainSource& source)
{
    const int n = source.resolution;
    const int side = source.weightSide;
    std::vector<uint8_t> cut(static_cast<size_t>(n - 1) * (n - 1), 0);
    const auto holeAt = [&](float u, float v)
    {
        const int x = std::clamp(static_cast<int>(std::lround(u * static_cast<float>(side - 1))), 0, side - 1);
        const int y = std::clamp(static_cast<int>(std::lround(v * static_cast<float>(side - 1))), 0, side - 1);
        return source.holes[static_cast<size_t>(y) * side + x] >= 128;
    };
    const float cell = 1.0f / static_cast<float>(n - 1);
    for (int z = 0; z < n - 1; ++z)
    {
        for (int x = 0; x < n - 1; ++x)
        {
            const float u = static_cast<float>(x) * cell;
            const float v = static_cast<float>(z) * cell;
            cut[static_cast<size_t>(z) * (n - 1) + x] = holeAt(u, v) && holeAt(u + cell, v) && holeAt(u, v + cell) &&
                                                                holeAt(u + cell, v + cell) &&
                                                                holeAt(u + cell * 0.5f, v + cell * 0.5f)
                                                            ? 1
                                                            : 0;
        }
    }
    return cut;
}

}  // namespace

void TerrainSource::Reset(float level)
{
    resolution = ChunkedResolution(resolution);
    weightSide = std::clamp(weightSide, 64, 2048);
    if (layers.empty())
    {
        layers.resize(1);
    }
    if (layers.size() > static_cast<size_t>(kMaxTerrainLayers))
    {
        layers.resize(kMaxTerrainLayers);
    }
    const uint16_t flat = static_cast<uint16_t>(std::clamp(level, 0.0f, 1.0f) * 65535.0f + 0.5f);
    heights.assign(HeightCount(resolution), flat);
    holes.assign(HoleCount(weightSide), 0);
    weights.assign(WeightCount(weightSide, LayerCount()), 0);
    for (size_t t = 0; t < static_cast<size_t>(weightSide) * weightSide; ++t)
    {
        weights[t * layers.size()] = 255;
    }
    for (TerrainMask& mask : masks)
    {
        mask.values.assign(HoleCount(weightSide), 0);
    }
}

int32_t TerrainSource::FindMask(const std::string& name) const
{
    for (size_t i = 0; i < masks.size(); ++i)
    {
        if (masks[i].name == name)
        {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

int32_t TerrainSource::AddMask(const std::string& name)
{
    if (const int32_t found = FindMask(name); found >= 0)
    {
        return found;
    }
    if (name.empty() || name.size() >= static_cast<size_t>(kMaskNameChars) ||
        masks.size() >= static_cast<size_t>(kMaxTerrainMasks))
    {
        return -1;
    }
    masks.push_back({ name, std::vector<uint8_t>(HoleCount(weightSide), 0) });
    return static_cast<int32_t>(masks.size()) - 1;
}

bool TerrainSource::Valid() const
{
    for (const TerrainMask& mask : masks)
    {
        if (mask.values.size() != HoleCount(weightSide) || mask.name.size() >= static_cast<size_t>(kMaskNameChars))
        {
            return false;
        }
    }
    return resolution == ChunkedResolution(resolution) && !layers.empty() && LayerCount() <= kMaxTerrainLayers &&
           weightSide >= 2 && heights.size() == HeightCount(resolution) && holes.size() == HoleCount(weightSide) &&
           weights.size() == WeightCount(weightSide, LayerCount()) && size > 0.0f && height > 0.0f &&
           masks.size() <= static_cast<size_t>(kMaxTerrainMasks);
}

bool EncodeTerrainSource(const TerrainSource& source, std::vector<uint8_t>& out)
{
    if (!source.Valid())
    {
        return false;
    }
    SourceHeader h;
    h.resolution = source.resolution;
    h.size = source.size;
    h.height = source.height;
    h.layerCount = source.LayerCount();
    h.weightSide = source.weightSide;
    h.patches = static_cast<uint8_t>(std::lround(std::clamp(source.patches, 0.0f, 2.0f) * 100.0f) + 1);
    h.crags = static_cast<uint8_t>(std::lround(std::clamp(source.crags, 0.0f, 2.0f) * 100.0f) + 1);
    h.gullies = static_cast<uint8_t>(std::lround(std::clamp(source.gullies, 0.0f, 2.0f) * 100.0f));
    const TerrainSpec& g = source.generator;
    h.seed = g.seed;
    h.mountains = g.mountains;
    h.features = g.features;
    h.warp = g.warp;
    h.erosion = g.erosion;
    h.erodeSteps = g.erodeSteps;
    const PaintRules& r = source.rules;
    h.ruleSeed = r.seed;
    h.snowLine = r.snowLine;
    h.shoreLine = r.shoreLine;
    h.shoreWidth = static_cast<uint8_t>(std::clamp<long>(std::lround(r.shoreWidth * 1000.0f), 1, 255));
    h.bareEarth = r.bareEarth;
    const int8_t ruleLayers[5] = { r.ground, r.earth, r.rock, r.snow, r.sand };
    std::memcpy(h.ruleLayers, ruleLayers, sizeof(ruleLayers));

    const size_t layerBytes = sizeof(SourceLayer) * source.layers.size();
    const size_t heightBytes = source.heights.size() * sizeof(uint16_t);
    h.maskCount = static_cast<uint8_t>(source.masks.size());
    const size_t maskBytes = source.masks.size() * (sizeof(SourceMask) + source.holes.size());
    out.resize(sizeof(h) + layerBytes + heightBytes + source.holes.size() + source.weights.size() + maskBytes);
    uint8_t* at = out.data();
    std::memcpy(at, &h, sizeof(h));
    at += sizeof(h);
    for (const TerrainLayer& layer : source.layers)
    {
        SourceLayer l;
        std::memcpy(l.texture, layer.texture.data(), std::min(layer.texture.size(), kGuidChars - 1));
        std::memcpy(at, &l, sizeof(l));
        at += sizeof(l);
    }
    std::memcpy(at, source.heights.data(), heightBytes);
    at += heightBytes;
    std::memcpy(at, source.holes.data(), source.holes.size());
    at += source.holes.size();
    std::memcpy(at, source.weights.data(), source.weights.size());
    at += source.weights.size();
    for (const TerrainMask& mask : source.masks)
    {
        SourceMask m;
        std::memcpy(m.name, mask.name.data(), mask.name.size());
        std::memcpy(at, &m, sizeof(m));
        at += sizeof(m);
        std::memcpy(at, mask.values.data(), mask.values.size());
        at += mask.values.size();
    }
    return true;
}

bool DecodeTerrainSource(const uint8_t* data, size_t size, TerrainSource& out, std::string& error)
{
    SourceHeader h;
    if (!data || size < sizeof(h))
    {
        error = "not a terrain file";
        return false;
    }
    std::memcpy(&h, data, sizeof(h));
    if (std::memcmp(h.magic, "DTER", 4) != 0)
    {
        error = "not a terrain file";
        return false;
    }
    if (h.version != kTerrainSourceVersion)
    {
        error = "a terrain file of a version this editor does not read";
        return false;
    }
    if (h.layerCount > kMaxTerrainLayers)
    {
        error = "a terrain file with more layers than " + std::to_string(kMaxTerrainLayers);
        return false;
    }
    if (h.resolution != ChunkedResolution(h.resolution) || h.layerCount < 1 || h.weightSide < 2 || h.weightSide > 4096)
    {
        error = "a terrain file with sizes out of range";
        return false;
    }
    const size_t layerBytes = sizeof(SourceLayer) * static_cast<size_t>(h.layerCount);
    const size_t heightBytes = HeightCount(h.resolution) * sizeof(uint16_t);
    const size_t holeBytes = HoleCount(h.weightSide);
    const size_t weightBytes = WeightCount(h.weightSide, h.layerCount);
    if (h.maskCount > kMaxTerrainMasks)
    {
        error = "a terrain file with sizes out of range";
        return false;
    }
    const size_t maskBytes = static_cast<size_t>(h.maskCount) * (sizeof(SourceMask) + holeBytes);
    if (size < sizeof(h) + layerBytes + heightBytes + holeBytes + weightBytes + maskBytes)
    {
        error = "the file ends before the terrain does";
        return false;
    }
    TerrainSource s;
    s.resolution = h.resolution;
    s.size = h.size;
    s.height = h.height;
    s.weightSide = h.weightSide;
    s.patches = h.patches > 0 ? static_cast<float>(h.patches - 1) / 100.0f : 1.0f;
    s.crags = h.crags > 0 ? static_cast<float>(h.crags - 1) / 100.0f : 1.0f;
    s.gullies = static_cast<float>(std::min<int>(h.gullies, 200)) / 100.0f;
    s.generator.seed = h.seed;
    s.generator.mountains = h.mountains;
    s.generator.features = h.features;
    s.generator.warp = h.warp;
    s.generator.erosion = h.erosion;
    s.generator.erodeSteps = h.erodeSteps;
    s.rules.seed = h.ruleSeed;
    s.rules.snowLine = h.snowLine;
    s.rules.shoreLine = h.shoreLine;
    s.rules.shoreWidth = h.shoreWidth > 0 ? static_cast<float>(h.shoreWidth) / 1000.0f : 0.02f;
    s.rules.bareEarth = h.bareEarth;
    s.rules.ground = h.ruleLayers[0];
    s.rules.earth = h.ruleLayers[1];
    s.rules.rock = h.ruleLayers[2];
    s.rules.snow = h.ruleLayers[3];
    s.rules.sand = h.ruleLayers[4];
    const uint8_t* at = data + sizeof(h);
    s.layers.resize(static_cast<size_t>(h.layerCount));
    for (TerrainLayer& layer : s.layers)
    {
        SourceLayer l;
        std::memcpy(&l, at, sizeof(l));
        at += sizeof(l);
        layer.texture.assign(l.texture, strnlen(l.texture, kGuidChars));
    }
    s.heights.resize(HeightCount(h.resolution));
    std::memcpy(s.heights.data(), at, heightBytes);
    at += heightBytes;
    s.holes.assign(at, at + holeBytes);
    at += holeBytes;
    s.weights.assign(at, at + weightBytes);
    at += weightBytes;
    s.masks.resize(h.maskCount);
    for (TerrainMask& mask : s.masks)
    {
        SourceMask m;
        std::memcpy(&m, at, sizeof(m));
        at += sizeof(m);
        mask.name.assign(m.name, strnlen(m.name, kMaskNameChars - 1));
        mask.values.assign(at, at + holeBytes);
        at += holeBytes;
    }
    out = std::move(s);
    return true;
}

bool GenerateTerrainHeights(TerrainSource& source)
{
    TerrainSpec spec = source.generator;
    spec.size = source.size;
    spec.height = source.height;
    spec.resolution = source.resolution;
    TerrainHeights made;
    if (!GenerateHeights(spec, made) || made.resolution != source.resolution)
    {
        return false;
    }
    const float scale = source.height > 0.0f ? 65535.0f / source.height : 0.0f;
    source.heights.resize(made.heights.Count());
    for (size_t i = 0; i < made.heights.Count(); ++i)
    {
        source.heights[i] = static_cast<uint16_t>(std::clamp(std::lround(made.heights[i] * scale), 0L, 65535L));
    }
    return true;
}

bool WearTerrainPeaks(TerrainSource& source, float steepest, float radius)
{
    if ((steepest <= 0.0f && radius <= 0.0f) || source.height <= 0.0f)
    {
        return true;
    }
    Deki::Buffer<float> heights;
    if (!heights.Allocate(source.heights.size(), Deki::Memory::External))
    {
        return false;
    }
    const float scale = source.height / 65535.0f;
    for (size_t i = 0; i < source.heights.size(); ++i)
    {
        heights[i] = static_cast<float>(source.heights[i]) * scale;
    }
    if (!WearPeaks(heights.Data(), source.resolution, source.size, steepest, radius))
    {
        return false;
    }
    for (size_t i = 0; i < source.heights.size(); ++i)
    {
        source.heights[i] = static_cast<uint16_t>(std::clamp(heights[i] / scale + 0.5f, 0.0f, 65535.0f));
    }
    return true;
}

bool PaintTerrainByRules(TerrainSource& source)
{
    TerrainHeights heights;
    TerrainMesh mesh;
    Deki::Buffer<uint8_t> weights;
    if (!HeightsFromSamples(source.heights.data(), source.resolution, source.size, source.height, heights) ||
        !BuildTerrainMesh(heights, mesh) ||
        !PaintByRules(source.rules, heights, source.height, mesh, source.LayerCount(), source.weightSide, weights))
    {
        return false;
    }
    source.weights.assign(weights.Data(), weights.Data() + weights.Count());
    return true;
}

bool BakeTerrain(const TerrainSource& source, const GroundImage* photos, TerrainAsset& out)
{
    if (!source.Valid())
    {
        return false;
    }
    TerrainHeights heights;
    TerrainMesh mesh;
    const std::vector<uint8_t> cut = CutCells(source);
    if (!HeightsFromSamples(source.heights.data(), source.resolution, source.size, source.height, heights) ||
        !BuildTerrainMesh(heights, mesh, cut.data()))
    {
        return false;
    }
    const int32_t layers = source.LayerCount();
    // Each layer's colour, its photo's average.
    float colours[kMaxTerrainLayers][3] = {};
    for (int32_t i = 0; i < layers; ++i)
    {
        AverageColour(photos ? photos[i] : GroundImage{}, colours[i]);
    }
    GroundSpec spec;
    spec.surface = mesh.surface.Data();
    spec.surfaceResolution = mesh.resolution;
    spec.weights = source.weights.data();
    spec.weightSide = source.weightSide;
    spec.layerCount = layers;
    spec.colours = colours;
    spec.size = source.size;
    spec.patches = source.patches;
    spec.crags = source.crags;
    spec.gullies = source.gullies;
    // The heights, for steep ground's crags: a corner each, as the mesh's are.
    spec.heights = heights.resolution == mesh.resolution ? heights.heights.Data() : nullptr;
    Deki::Buffer<uint8_t> shape;
    Deki::Buffer<TerrainCorner> corners;
    if (!BuildShapeMap(spec, shape) || !PaintTerrainMesh(spec, mesh, &corners))
    {
        return false;
    }

    // The holes: as coverage for the alpha test, and the pieces they touch.
    const int side = source.weightSide;
    bool anyHole = false;
    Deki::Buffer<uint8_t> coverage;
    if (coverage.Allocate(static_cast<size_t>(side) * side, Deki::Memory::External))
    {
        for (size_t t = 0; t < coverage.Count(); ++t)
        {
            coverage[t] = static_cast<uint8_t>(255 - source.holes[t]);
            anyHole = anyHole || source.holes[t] >= 128;
        }
    }
    if (anyHole)
    {
        const int cells = mesh.chunkCells;
        const float texels = static_cast<float>(side - 1) / static_cast<float>(mesh.resolution - 1);
        for (int cz = 0; cz < mesh.chunksAcross; ++cz)
        {
            for (int cx = 0; cx < mesh.chunksAcross; ++cx)
            {
                // The piece's texels, and one more round, as its edge is read between them.
                const int x0 = std::max(0, static_cast<int>(static_cast<float>(cx * cells) * texels) - 1);
                const int x1 = std::min(side - 1, static_cast<int>(static_cast<float>((cx + 1) * cells) * texels) + 1);
                const int z0 = std::max(0, static_cast<int>(static_cast<float>(cz * cells) * texels) - 1);
                const int z1 = std::min(side - 1, static_cast<int>(static_cast<float>((cz + 1) * cells) * texels) + 1);
                bool edge = false;
                for (int z = z0; z <= z1 && !edge; ++z)
                {
                    for (int x = x0; x <= x1 && !edge; ++x)
                    {
                        edge = source.holes[static_cast<size_t>(z) * side + x] >= 64;
                    }
                }
                mesh.chunks[static_cast<size_t>(cz) * mesh.chunksAcross + cx].holeEdge = edge ? 1 : 0;
            }
        }
    }
    // The mountains' shadows; the ground is drawn without them when there
    // is no room for them.
    Deki::Buffer<uint8_t> horizons;
    const bool horizonsMade = BuildHorizonMap(heights, horizons);
    // Drawn from here on: each piece its own corners.
    if (!PackTerrainMesh(mesh))
    {
        return false;
    }
    out.Adopt(std::move(mesh), std::move(heights), source.height, layers, std::move(corners), std::move(shape));
    if (horizonsMade)
    {
        out.AdoptHorizons(std::move(horizons));
    }
    if (anyHole)
    {
        out.AdoptHoles(std::move(coverage), side);
    }
    // Each layer's photo, for the shader to draw it by; none when no layer
    // has one.
    bool anyPhoto = false;
    for (int32_t i = 0; photos && i < layers; ++i)
    {
        anyPhoto = anyPhoto || photos[i].Valid();
    }
    Deki::Buffer<uint8_t> layerTextures;
    if (anyPhoto && BuildLayerTextures(photos, layers, layerTextures))
    {
        out.AdoptLayerTextures(std::move(layerTextures), layers);
    }
    // The masks with something painted on them.
    std::vector<const char*> names;
    for (const TerrainMask& mask : source.masks)
    {
        if (std::any_of(mask.values.begin(), mask.values.end(), [](uint8_t value) { return value != 0; }))
        {
            names.push_back(mask.name.c_str());
        }
    }
    Deki::Buffer<uint8_t> painted;
    if (!names.empty() && painted.Allocate(names.size() * HoleCount(side), Deki::Memory::External))
    {
        size_t at = 0;
        for (const TerrainMask& mask : source.masks)
        {
            if (at < names.size() && names[at] == mask.name.c_str())
            {
                std::memcpy(painted.Data() + at * HoleCount(side), mask.values.data(), HoleCount(side));
                ++at;
            }
        }
        out.AdoptMasks(names.data(), static_cast<int32_t>(names.size()), std::move(painted), side);
    }
    return true;
}

}  // namespace DekiTerrain

#endif  // DEKI_EDITOR
