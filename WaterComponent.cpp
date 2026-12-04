#include "WaterComponent.h"

#include "TerrainComponent.h"
#include "WaterGrid.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshComponent.h"

#include <deki/Object.h>
#include <deki/Scene.h>
#include <deki/Time.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiTerrain
{
namespace
{
// Cells to a side of the sheet with no Terrain under it, and the most to a
// side of the ground (WaterGrid.h).
constexpr int kCells = 128;
// Its three parts, each a material: the film at the water's edge, the
// shallows, and the deep.
constexpr uint16_t kShore = 0;
constexpr uint16_t kShallow = 1;
constexpr uint16_t kDeep = 2;
constexpr int kParts = 3;
// How deep the film at the edge goes, in metres: water.shader fades the
// water in over it.
constexpr float kFilm = 0.18f;
// The deepest the bed's image tells apart, in metres, and its most texels to a side.
constexpr float kDeepest = 16.0f;
// The bed image's alpha at the water line: under it, how high the ground
// stands above the water, up to kDryRange metres; over it, the square root of
// how deep the water is, to kDeepest. With the dry ground all at 0, the shore
// between two texels was cut along the image's rows and columns in steps.
constexpr uint8_t kWaterLine = 16;
constexpr float kDryRange = 0.5f;

// The bed image's alpha for water `depth` metres deep (the ground's height
// above it, negative): water.shader's DepthOf the other way.
uint8_t DepthByte(float depth)
{
    if (depth <= 0.0f)
    {
        return static_cast<uint8_t>((1.0f - std::min(-depth / kDryRange, 1.0f)) * kWaterLine + 0.5f);
    }
    const float root = std::sqrt(std::min(depth, kDeepest) / kDeepest);
    return static_cast<uint8_t>(kWaterLine + root * (255.0f - kWaterLine) + 0.5f);
}
// The ripples' image: its side, a power of two.
constexpr int kWaveShift = 7;
constexpr int kWaveSide = 1 << kWaveShift;
constexpr int kMostBedSide = 1024;

// The scene's first Terrain.
TerrainComponent* FirstTerrain(const Deki::Object* owner)
{
    const Deki::Scene* scene = owner ? owner->GetOwnerScene() : nullptr;
    if (!scene)
    {
        return nullptr;
    }
    const auto find = [](const auto& self, Deki::Object* object) -> TerrainComponent*
    {
        if (TerrainComponent* terrain = object->GetComponent<TerrainComponent>())
        {
            return terrain;
        }
        for (Deki::Object* child : object->GetChildren())
        {
            if (TerrainComponent* terrain = self(self, child))
            {
                return terrain;
            }
        }
        return nullptr;
    };
    for (Deki::Object* root : scene->GetObjects())
    {
        if (TerrainComponent* terrain = find(find, root))
        {
            return terrain;
        }
    }
    return nullptr;
}

uint64_t Mixed(uint64_t hash, const void* data, size_t bytes)
{
    const uint8_t* at = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i)
    {
        hash = (hash ^ at[i]) * 1099511628211ull;
    }
    return hash;
}
}  // namespace

WaterComponent::WaterComponent()
{
    // This package's water.shader (its GUID comes from its path in the package).
    shader.guid = "e537d525-14d8-7861-9bcb-407f4a2afa61";
    m_Mesh.layout = Deki3D::LayoutPNTC();
    m_Mesh.indexBytes = 2;
    m_Mesh.submeshes = m_Parts;
    m_Mesh.submeshCount = kParts;
    for (uint16_t part = 0; part < kParts; ++part)
    {
        m_Parts[part].materialIndex = part;
        // water.shader's uVariant: each part's own way through it (and what
        // it reflects, set as it is drawn).
        m_Materials[part].shaderVariant = static_cast<uint8_t>(part);
    }
    for (Deki3D::Material3D& material : m_Materials)
    {
        material.shading = Deki3D::ShadingModel::VertexLit;
    }
    // At its very edge it is laid over the ground, which it fades into, and
    // still hides what is drawn after it: the sky, the rain beyond. From
    // there on it is solid and draws the bed itself, so the GPU need not
    // draw the ground under it at all: on a small one that is more than the
    // water costs.
    m_Materials[kShore].opacity = 0.999f;
    m_Materials[kShore].hides = true;
}

WaterComponent::~WaterComponent() = default;

void WaterComponent::Build(float across)
{
    const float half = across * 0.5f;
    m_Mesh.boundsMin = Deki::Vector3(-half, -0.5f, -half);
    m_Mesh.boundsMax = Deki::Vector3(half, 0.5f, half);
    for (Deki3D::Submesh3D& part : m_Parts)
    {
        part.hasBounds = true;
        part.boundsMin = m_Mesh.boundsMin;
        part.boundsMax = m_Mesh.boundsMax;
    }
    m_Built = across;
    m_PartsOf = 0;
}

bool WaterComponent::BuildParts(float solidFrom)
{
    m_Mesh.vertexCount = 0;
    m_Mesh.indexCount = 0;
    for (Deki3D::Submesh3D& part : m_Parts)
    {
        part.firstIndex = 0;
        part.indexCount = 0;
    }
    const float across = m_Built;
    const float half = across * 0.5f;
    // Where a place on the sheet is on the ground, as the ground's corners and the
    // image of the depth are laid: 0 to 1 across it. Across the sheet itself
    // with no Terrain.
    const bool known = m_BedOf != 0 && m_GroundSize > 0.0f;
    const auto onGround = [&](float x, float z, float& u, float& v)
    {
        if (known)
        {
            u = (m_GroundX + x) / m_GroundSize + 0.5f;
            v = (m_GroundZ + z) / m_GroundSize + 0.5f;
        }
        else
        {
            u = x / across + 0.5f;
            v = z / across + 0.5f;
        }
    };
    if (!m_Lines.Allocate(static_cast<size_t>(kMostWaterLines) * 2, Deki::Memory::External))
    {
        return false;
    }
    float* xs = m_Lines.Data();
    float* zs = xs + kMostWaterLines;
    const int side = known ? static_cast<int>(m_Bed.width) : 0;
    const uint8_t solidRoot = DepthByte(solidFrom);
    const uint8_t filmRoot = static_cast<uint8_t>(std::min(DepthByte(kFilm) + 1, 255));
    // Over the ground, a cell about two texels of the bed, so the film along
    // the shore is no wider than the shore (WaterGrid.h); off it, cells
    // doubling to the sheet's edges. Fewer over the ground while the corners
    // would not fit 16-bit indices.
    for (int fine = known ? std::min(side / 2, kCells) : kCells;; fine /= 2)
    {
        const float groundHalf = m_GroundSize * 0.5f;
        const int nx = known ? WaterGridLines(-half, half, -groundHalf - m_GroundX, groundHalf - m_GroundX, fine, xs,
                                              kMostWaterLines)
                             : WaterGridLines(-half, half, -half, half, fine, xs, kMostWaterLines);
        const int nz = known ? WaterGridLines(-half, half, -groundHalf - m_GroundZ, groundHalf - m_GroundZ, fine, zs,
                                              kMostWaterLines)
                             : WaterGridLines(-half, half, -half, half, fine, zs, kMostWaterLines);
        if (nx < 2 || nz < 2)
        {
            return false;
        }
        const int cellsX = nx - 1;
        const int cellsZ = nz - 1;
        if (!m_CellPart.Allocate(static_cast<size_t>(cellsX) * cellsZ, Deki::Memory::External) ||
            !m_CornerAt.Allocate(static_cast<size_t>(nx) * nz, Deki::Memory::External))
        {
            return false;
        }
        // Which part each cell of the sheet is: none where the ground stands
        // above the water all over it, the film where the water is that
        // shallow anywhere in it, the deep where nothing of the bed shows
        // anywhere in it, the shallows otherwise. With no image of the depth,
        // and off the ground's edge, deep.
        const auto partOf = [&](int x, int z)
        {
            if (!known)
            {
                return static_cast<int>(kDeep);
            }
            float u0, v0, u1, v1;
            onGround(xs[x], zs[z], u0, v0);
            onGround(xs[x + 1], zs[z + 1], u1, v1);
            if (u1 <= 0.0f || v1 <= 0.0f || u0 >= 1.0f || v0 >= 1.0f)
            {
                return static_cast<int>(kDeep);
            }
            // The cell's texels, and the ones round them: the image is read between them.
            const int x0 = std::min(std::max(static_cast<int>(std::floor(u0 * side - 0.5f)), 0), side - 1);
            const int z0 = std::min(std::max(static_cast<int>(std::floor(v0 * side - 0.5f)), 0), side - 1);
            const int x1 = std::min(std::max(static_cast<int>(std::floor(u1 * side - 0.5f)) + 1, 0), side - 1);
            const int z1 = std::min(std::max(static_cast<int>(std::floor(v1 * side - 0.5f)) + 1, 0), side - 1);
            uint8_t least = 255;
            uint8_t most = 0;
            for (int tz = z0; tz <= z1; ++tz)
            {
                // How deep, in each texel's alpha.
                const uint8_t* row = m_BedPixels.Data() + static_cast<size_t>(tz) * side * 4 + 3;
                for (int tx = x0; tx <= x1; ++tx)
                {
                    least = std::min(least, row[tx * 4]);
                    most = std::max(most, row[tx * 4]);
                }
            }
            if (most <= kWaterLine)
            {
                return -1;
            }
            return static_cast<int>(least <= filmRoot ? kShore : (least <= solidRoot ? kShallow : kDeep));
        };
        uint32_t drawn = 0;
        for (int z = 0; z < cellsZ; ++z)
        {
            for (int x = 0; x < cellsX; ++x)
            {
                const int part = partOf(x, z);
                m_CellPart[static_cast<size_t>(z) * cellsX + x] = static_cast<int8_t>(part);
                drawn += part >= 0 ? 1u : 0u;
            }
        }
        if (drawn == 0)
        {
            return true;
        }
        // Each part's corners side by side, and only the ones it uses: a GPU
        // works on every vertex between the lowest and the highest a draw
        // names, and most of a sheet laid across a valley is over dry land. A
        // corner where parts meet is in each.
        constexpr uint16_t kNone = 0xFFFF;
        constexpr uint16_t kUsed = 0;
        uint32_t room = 0;
        for (int part = 0; part < kParts; ++part)
        {
            for (size_t i = 0; i < m_CornerAt.Count(); ++i)
            {
                m_CornerAt[i] = kNone;
            }
            for (int z = 0; z < cellsZ; ++z)
            {
                for (int x = 0; x < cellsX; ++x)
                {
                    if (m_CellPart[static_cast<size_t>(z) * cellsX + x] != part)
                    {
                        continue;
                    }
                    for (int c = 0; c < 4; ++c)
                    {
                        uint16_t& at = m_CornerAt[static_cast<size_t>(z + c / 2) * nx + x + c % 2];
                        room += at == kNone ? 1u : 0u;
                        at = kUsed;
                    }
                }
            }
        }
        if (room > 0xFFFFu)
        {
            if (fine <= 8)
            {
                return false;
            }
            continue;
        }
        if (!m_Vertices.Allocate(room, Deki::Memory::External) ||
            !m_Indices.Allocate(static_cast<size_t>(drawn) * 6, Deki::Memory::External))
        {
            return false;
        }
        Deki3D::VertexPNTC* vertices = m_Vertices.Data();
        uint16_t* index = m_Indices.Data();
        uint32_t written = 0;
        uint32_t corners = 0;
        for (int part = 0; part < kParts; ++part)
        {
            for (size_t i = 0; i < m_CornerAt.Count(); ++i)
            {
                m_CornerAt[i] = kNone;
            }
            const auto corner = [&](int x, int z)
            {
                uint16_t& at = m_CornerAt[static_cast<size_t>(z) * nx + x];
                if (at == kNone)
                {
                    at = static_cast<uint16_t>(corners);
                    Deki3D::VertexPNTC& vertex = vertices[corners++];
                    vertex.position = Deki::Vector3(xs[x], 0.0f, zs[z]);
                    vertex.normal = Deki::Vector3(0.0f, 1.0f, 0.0f);
                    onGround(xs[x], zs[z], vertex.u, vertex.v);
                    vertex.color = 0xFFFFFFFFu;
                }
                return at;
            };
            m_Parts[part].firstIndex = written;
            for (int z = 0; z < cellsZ; ++z)
            {
                for (int x = 0; x < cellsX; ++x)
                {
                    if (m_CellPart[static_cast<size_t>(z) * cellsX + x] != part)
                    {
                        continue;
                    }
                    const uint16_t a = corner(x, z);
                    const uint16_t b = corner(x + 1, z);
                    const uint16_t c = corner(x, z + 1);
                    const uint16_t d = corner(x + 1, z + 1);
                    // Facing up.
                    index[written++] = a;
                    index[written++] = c;
                    index[written++] = b;
                    index[written++] = b;
                    index[written++] = c;
                    index[written++] = d;
                }
            }
            m_Parts[part].indexCount = written - m_Parts[part].firstIndex;
        }
        m_Mesh.vertices = vertices;
        m_Mesh.indices = index;
        m_Mesh.vertexCount = corners;
        m_Mesh.indexCount = written;
        m_Mesh.revision = Deki3D::NextRevision();
        return true;
    }
}

bool WaterComponent::BuildWaves()
{
    if (m_Waves.Valid())
    {
        return true;
    }
    if (!m_WavePixels.Allocate(static_cast<size_t>(kWaveSide) * kWaveSide * 4, Deki::Memory::External))
    {
        return false;
    }
    // A number from two whole ones, 0 to 1, the same each time.
    const auto chance = [](int x, int y, uint32_t salt)
    {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + salt * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
    };
    // Smooth noise that repeats every `period` cells, `cells` of them across
    // the image, so the image repeats without a seam.
    const auto noise = [&](int x, int y, int cells, uint32_t salt)
    {
        const float fx = static_cast<float>(x) * static_cast<float>(cells) / kWaveSide;
        const float fy = static_cast<float>(y) * static_cast<float>(cells) / kWaveSide;
        const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
        const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
        const float sx = tx * tx * (3.0f - 2.0f * tx), sy = ty * ty * (3.0f - 2.0f * ty);
        const auto at = [&](int cx, int cy) { return chance(cx % cells, cy % cells, salt); };
        const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * sx;
        const float bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * sx;
        return top + (bottom - top) * sy;
    };
    // The surface's height: wind ripples of every size from a couple of
    // metres down, sharp along their crests as ripples are, not the round
    // swell a few sine waves make (which bent a mirror image into slow
    // curls).
    Deki::Buffer<float> height;
    if (!height.Allocate(static_cast<size_t>(kWaveSide) * kWaveSide, Deki::Memory::External))
    {
        return false;
    }
    for (int y = 0; y < kWaveSide; ++y)
    {
        for (int x = 0; x < kWaveSide; ++x)
        {
            float sum = 0.0f, share = 1.0f;
            int cells = 5;
            for (uint32_t octave = 0; octave < 4; ++octave)
            {
                // A crest where the noise crosses half way.
                sum += (1.0f - std::fabs(noise(x, y, cells, 11u + octave) * 2.0f - 1.0f)) * share;
                share *= 0.55f;
                cells *= 2;
            }
            height[static_cast<size_t>(y) * kWaveSide + x] = sum;
        }
    }
    // The light ripples gather on the bed: bright lines along the edges of
    // cells, one point to a cell (the distance to the nearest point against
    // the next nearest). The shader takes the less of two readings of it,
    // which leaves a net of light that changes as they drift.
    constexpr int kCells = 7;
    const auto net = [&](int x, int y)
    {
        const float fx = static_cast<float>(x) * kCells / kWaveSide;
        const float fy = static_cast<float>(y) * kCells / kWaveSide;
        const int cx = static_cast<int>(fx), cy = static_cast<int>(fy);
        float nearest = 9.0f, next = 9.0f;
        for (int dy = -1; dy <= 1; ++dy)
        {
            for (int dx = -1; dx <= 1; ++dx)
            {
                const int px = cx + dx, py = cy + dy;
                const int wx = (px % kCells + kCells) % kCells, wy = (py % kCells + kCells) % kCells;
                const float ax = static_cast<float>(px) + chance(wx, wy, 71u) - fx;
                const float ay = static_cast<float>(py) + chance(wx, wy, 72u) - fy;
                const float d = std::sqrt(ax * ax + ay * ay);
                if (d < nearest)
                {
                    next = nearest;
                    nearest = d;
                }
                else if (d < next)
                {
                    next = d;
                }
            }
        }
        const float line = std::max(1.0f - (next - nearest) * 2.2f, 0.0f);
        return line * line;
    };
    const auto byte = [](float value)
    { return static_cast<uint8_t>(std::min(std::max(value, 0.0f), 1.0f) * 255.0f + 0.5f); };
    const auto high = [&](int x, int y)
    { return height[static_cast<size_t>(y & (kWaveSide - 1)) * kWaveSide + (x & (kWaveSide - 1))]; };
    for (int y = 0; y < kWaveSide; ++y)
    {
        for (int x = 0; x < kWaveSide; ++x)
        {
            uint8_t* texel = m_WavePixels.Data() + (static_cast<size_t>(y) * kWaveSide + x) * 4;
            // The surface's tilt: its height's slope each way.
            texel[0] = byte((high(x + 1, y) - high(x - 1, y)) * 1.6f + 0.5f);
            texel[1] = byte((high(x, y + 1) - high(x, y - 1)) * 1.6f + 0.5f);
            texel[2] = byte(net(x, y));
            // Where a breeze ruffles it: wide patches.
            texel[3] = byte(noise(x, y, 2, 91u) * 0.65f + noise(x, y, 4, 92u) * 0.35f);
        }
    }
    m_Waves = Deki3D::Texture3D{};
    m_Waves.pixels = m_WavePixels.Data();
    m_Waves.format = Deki3D::TexelFormat::RGBA8888;
    m_Waves.width = kWaveSide;
    m_Waves.height = kWaveSide;
    m_Waves.widthShift = kWaveShift;
    m_Waves.heightShift = kWaveShift;
    // Trilinear: far away, where a pixel holds many ripples, they even out by themselves.
    m_Waves.filter = Deki::TextureFilter::Trilinear;
    m_Waves.revision = Deki3D::NextRevision();
    return true;
}

void WaterComponent::RefreshBed()
{
    const bool waves = BuildWaves();
    for (Deki3D::Material3D& material : m_Materials)
    {
        material.shaderTextures[0] = nullptr;
        material.shaderTextures[1] = waves ? &m_Waves : nullptr;
        material.shaderTextures[2] = nullptr;
    }
    m_GroundSize = 0.0f;
    TerrainComponent* terrain = FirstTerrain(GetOwner());
    const TerrainAsset* asset = terrain && terrain->terrain.HasGuid() ? terrain->terrain.Get() : nullptr;
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    const Deki::Object* self = GetOwner();
    if (!asset || !asset->Valid() || !ground || !self)
    {
        m_BedOf = 0;
        return;
    }
    // What it is made from: the ground's heights, and where the two lie.
    const float across = std::max(size, 1.0f);
    const float numbers[7] = { across,
                               self->GetWorldX(),
                               self->GetWorldY(),
                               self->GetWorldZ(),
                               ground->GetWorldX(),
                               ground->GetWorldY(),
                               ground->GetWorldZ() };
    const uint32_t revision = asset->Revision();
    uint64_t made = Mixed(14695981039346656037ull, numbers, sizeof(numbers));
    made = Mixed(made, &revision, sizeof(revision)) | 1u;
    if (made != m_BedOf)
    {
        // A texel a cell of the ground, about: the shore is as fine as the
        // ground that makes it.
        const TerrainHeights& heights = asset->Heights();
        int shift = 6;
        while ((1 << shift) < kMostBedSide && (1 << shift) < heights.resolution - 1)
        {
            ++shift;
        }
        const int side = 1 << shift;
        const size_t bytes = static_cast<size_t>(side) * side * 4;
        if (m_BedPixels.Count() != bytes && !m_BedPixels.Allocate(bytes, Deki::Memory::External))
        {
            m_BedOf = 0;
            return;
        }
        // The bed's colour: the ground's own, as its corners have it; sand
        // for a Terrain without their paint.
        const float level = self->GetWorldY() - ground->GetWorldY();
        for (int z = 0; z < side; ++z)
        {
            const float v = (static_cast<float>(z) + 0.5f) / static_cast<float>(side);
            const float gz = (v - 0.5f) * heights.size;
            for (int x = 0; x < side; ++x)
            {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(side);
                const float gx = (u - 0.5f) * heights.size;
                // The square root of the depth, so the shallows, where it
                // matters, are told apart finely (DepthByte).
                const float depth = level - heights.Sample(gx, gz);
                uint8_t* texel = m_BedPixels.Data() + (static_cast<size_t>(z) * side + x) * 4;
                float rgb[3];
                if (!asset->ColourAt(gx, gz, rgb))
                {
                    rgb[0] = 158.0f / 255.0f;
                    rgb[1] = 143.0f / 255.0f;
                    rgb[2] = 108.0f / 255.0f;
                }
                for (int ch = 0; ch < 3; ++ch)
                {
                    texel[ch] = static_cast<uint8_t>(std::min(rgb[ch] * 255.0f + 0.5f, 255.0f));
                }
                texel[3] = DepthByte(depth);
            }
        }
        m_Bed = Deki3D::Texture3D{};
        m_Bed.pixels = m_BedPixels.Data();
        m_Bed.format = Deki3D::TexelFormat::RGBA8888;
        m_Bed.width = static_cast<uint16_t>(side);
        m_Bed.height = static_cast<uint16_t>(side);
        m_Bed.widthShift = static_cast<uint8_t>(shift);
        m_Bed.heightShift = static_cast<uint8_t>(shift);
        m_Bed.filter = Deki::TextureFilter::Bilinear;
        m_Bed.revision = Deki3D::NextRevision();
        m_BedOf = made;
    }
    m_GroundSize = asset->Heights().size;
    m_GroundX = self->GetWorldX() - ground->GetWorldX();
    m_GroundZ = self->GetWorldZ() - ground->GetWorldZ();
    // The film and the shallows read the bed; the deep does not.
    for (const uint16_t part : { kShore, kShallow })
    {
        m_Materials[part].shaderTextures[0] = &m_Bed;
    }
}

bool WaterComponent::Refresh()
{
    // Shadows off: none is read for it, a third of its cost on a small GPU.
    for (Deki3D::Material3D& material : m_Materials)
    {
        material.shadowed = shadows;
    }
    const float across = std::max(size, 1.0f);
    if (m_Built != across)
    {
        Build(across);
    }
    RefreshBed();
    // Three times as deep as the eye sees clearly, the bed is lost to sight
    // (water.shader fades it out by there): solid from there on. Within what
    // the image tells apart.
    const float solidFrom = std::min(std::max(clearDepth, 0.05f) * 3.0f, kDeepest * 0.9f);
    uint64_t parts = Mixed(m_BedOf ^ 0x9E3779B97F4A7C15ull, &solidFrom, sizeof(solidFrom)) | 1u;
    if (parts != m_PartsOf)
    {
        if (!BuildParts(solidFrom))
        {
            return false;
        }
        m_PartsOf = parts;
    }
    return true;
}

const Deki3D::Mesh3D* WaterComponent::ProvideMesh()
{
    if (!Refresh())
    {
        return nullptr;
    }
    if (Deki3D::MeshComponent* mesh = GetOwner() ? GetOwner()->GetComponent<Deki3D::MeshComponent>() : nullptr)
    {
        // Lit, so it takes the scene's light; it casts no shadow.
        mesh->shading = Deki3D::ShadingModel::VertexLit;
        mesh->castShadows = false;
        // The scene's mirror image is drawn for it, for Mirror only.
        mesh->mirrorsScene = reflection == WaterReflection::Mirror;
        mesh->wantsProbe = reflection == WaterReflection::Probe;
        // The ground is wet where it laps it (terrain.shader).
        mesh->levelWater = true;
        if (mesh->shader.guid != shader.guid)
        {
            mesh->shader.guid = shader.guid;
            mesh->shader.ptr = nullptr;
            mesh->shader.loadAttempted = false;
        }
        // uVariant: the part and three times what it reflects (1 the mirror
        // image, 2 the frame before, 3 the probe, 4 nothing, 0 the sky),
        // 0 to 14, written into each part's program, so a program holds
        // only its own reflection's way through water.shader. Carried as a
        // uniform, the screen reflection's steps alone made a small GPU's
        // program for every water twice as heavy.
        const uint8_t reflects = reflection == WaterReflection::Mirror   ? 1
                                 : reflection == WaterReflection::Screen ? 2
                                 : reflection == WaterReflection::Probe  ? 3
                                 : reflection == WaterReflection::None   ? 4
                                                                         : 0;
        for (uint16_t part = 0; part < kParts; ++part)
        {
            m_Materials[part].shaderVariant = static_cast<uint8_t>(part + kParts * reflects);
        }
        // uParams: how rough, how long a ripple is, and 1 when stylized.
        // uColor: its colour.
        const Deki::Vector3 params(std::min(std::max(ripples, 0.0f), 1.0f), std::max(rippleSize, 0.1f),
                                   style == WaterStyle::Stylized ? 1.0f : 0.0f);
        if (mesh->shaderParams != params)
        {
            mesh->shaderParams = params;
        }
        // uColor's alpha: how deep the eye sees, a sixteenth of the metres.
        const uint8_t clear =
            static_cast<uint8_t>(std::min(std::max(clearDepth, 0.0f), kDeepest) / kDeepest * 255.0f + 0.5f);
        if (mesh->shaderColor.r != color.r || mesh->shaderColor.g != color.g || mesh->shaderColor.b != color.b ||
            mesh->shaderColor.a != clear)
        {
            mesh->shaderColor = Deki::Color(color.r, color.g, color.b, clear);
        }
        if (mesh->tintColor.r != color.r || mesh->tintColor.g != color.g || mesh->tintColor.b != color.b)
        {
            // Where no shader draws it (a board drawing in software), its colour.
            mesh->tintColor = Deki::Color(color.r, color.g, color.b, 255);
        }
    }
    if (ripples > 0.0f)
    {
        // Ripples move: the next frame is needed.
        Deki::Time::NoteTimeDrivenFrame();
    }
    return &m_Mesh;
}

const Deki3D::Material3D* WaterComponent::ProvideMaterials(uint16_t& outCount)
{
    Refresh();
    outCount = kParts;
    return m_Materials;
}

}  // namespace DekiTerrain
