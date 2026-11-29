#include "WaterComponent.h"

#include "TerrainComponent.h"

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
// Cells to a side of the sheet.
constexpr int kCells = 64;
// Its two parts, each a material: near the shore, and the deep.
constexpr uint16_t kShore = 0;
constexpr uint16_t kDeep = 1;
// The deepest the depth image tells apart, in metres, and its most texels to a side.
constexpr float kDeepest = 16.0f;
// The ripples' image: its side, a power of two.
constexpr int kWaveShift = 6;
constexpr int kWaveSide = 1 << kWaveShift;
constexpr int kMostDepthSide = 1024;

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
    m_Mesh.submeshCount = 2;
    m_Parts[kShore].materialIndex = kShore;
    m_Parts[kDeep].materialIndex = kDeep;
    for (Deki3D::Material3D& material : m_Materials)
    {
        material.shading = Deki3D::ShadingModel::VertexLit;
    }
    // Near the shore it is laid over the ground under it, which shows
    // through the shallows, and still hides what is drawn after it: the sky,
    // the rain beyond. In the deep nothing shows through, so it is solid
    // there and the GPU need not draw the bed under it at all.
    m_Materials[kShore].opacity = 0.999f;
    m_Materials[kShore].hides = true;
}

WaterComponent::~WaterComponent() = default;

bool WaterComponent::Build(float across)
{
    // Room for every corner in both parts: a corner where they meet is in each.
    constexpr int kCorners = kCells + 1;
    if (!m_Vertices.Allocate(static_cast<size_t>(kCorners) * kCorners * 2, Deki::Memory::External) ||
        !m_Indices.Allocate(static_cast<size_t>(kCells) * kCells * 6, Deki::Memory::External) ||
        !m_CornerAt.Allocate(static_cast<size_t>(kCorners) * kCorners, Deki::Memory::External))
    {
        return false;
    }
    const float half = across * 0.5f;
    m_Mesh.vertices = m_Vertices.Data();
    m_Mesh.indices = m_Indices.Data();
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
    return true;
}

void WaterComponent::BuildParts(float solidFrom)
{
    constexpr int kCorners = kCells + 1;
    // Which part each cell of the sheet is: none where the ground stands
    // above the water all over it, the deep where nothing of the bed shows
    // anywhere in it, the shore otherwise. With no image of the depth, deep
    // everywhere.
    const bool known = m_DepthOf != 0;
    const int side = known ? static_cast<int>(m_Depth.width) : 0;
    const uint8_t solidRoot =
        static_cast<uint8_t>(std::min(std::sqrt(std::max(solidFrom, 0.0f) / kDeepest), 1.0f) * 255.0f);
    const auto partOf = [&](int x, int z)
    {
        if (!known)
        {
            return static_cast<int>(kDeep);
        }
        // The cell's texels, and one more round: the image is read between them.
        const int perCell = side / kCells;
        const int x0 = std::max(x * perCell - 1, 0);
        const int z0 = std::max(z * perCell - 1, 0);
        const int x1 = std::min((x + 1) * perCell, side - 1);
        const int z1 = std::min((z + 1) * perCell, side - 1);
        uint8_t least = 255;
        uint8_t most = 0;
        for (int tz = z0; tz <= z1; ++tz)
        {
            const uint8_t* row = m_DepthPixels.Data() + static_cast<size_t>(tz) * side;
            for (int tx = x0; tx <= x1; ++tx)
            {
                least = std::min(least, row[tx]);
                most = std::max(most, row[tx]);
            }
        }
        return most == 0 ? -1 : (least > solidRoot ? static_cast<int>(kDeep) : static_cast<int>(kShore));
    };
    // Each part's corners side by side, and only the ones it uses: a GPU
    // works on every vertex between the lowest and the highest a draw names,
    // and most of a sheet laid across a valley is over dry land.
    constexpr uint16_t kNone = 0xFFFF;
    const float across = m_Built;
    const float half = across * 0.5f;
    Deki3D::VertexPNTC* vertices = m_Vertices.Data();
    uint16_t* index = m_Indices.Data();
    uint32_t written = 0;
    uint32_t corners = 0;
    for (int part = 0; part < 2; ++part)
    {
        for (size_t i = 0; i < m_CornerAt.Count(); ++i)
        {
            m_CornerAt[i] = kNone;
        }
        const auto corner = [&](int x, int z)
        {
            uint16_t& at = m_CornerAt[static_cast<size_t>(z) * kCorners + x];
            if (at == kNone)
            {
                at = static_cast<uint16_t>(corners);
                Deki3D::VertexPNTC& vertex = vertices[corners++];
                const float u = static_cast<float>(x) / kCells;
                const float v = static_cast<float>(z) / kCells;
                vertex.position = Deki::Vector3(u * across - half, 0.0f, v * across - half);
                vertex.normal = Deki::Vector3(0.0f, 1.0f, 0.0f);
                vertex.u = u;
                vertex.v = v;
                vertex.color = 0xFFFFFFFFu;
            }
            return at;
        };
        m_Parts[part].firstIndex = written;
        for (int z = 0; z < kCells; ++z)
        {
            for (int x = 0; x < kCells; ++x)
            {
                if (partOf(x, z) != part)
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
    m_Mesh.vertexCount = corners;
    m_Mesh.indexCount = written;
    m_Mesh.revision = Deki3D::NextRevision();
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
    // Waves that go a whole number of times across the image each way, so
    // it repeats without a seam: how many times across and down, how high,
    // and where each starts.
    struct Wave
    {
        int across, down;
        float height, start;
    };
    constexpr Wave kRipples[] = { { 5, 2, 1.0f, 0.3f },  { -2, 6, 0.8f, 1.7f },   { 7, -4, 0.55f, 4.1f },
                                  { 3, 8, 0.45f, 2.6f }, { -9, -3, 0.35f, 5.3f }, { 11, 5, 0.25f, 0.9f } };
    constexpr Wave kBroken[] = { { 3, 1, 1.0f, 2.2f }, { -1, 4, 0.8f, 0.4f }, { 6, -5, 0.5f, 3.9f } };
    constexpr Wave kRuffled[] = { { 1, 0, 1.0f, 1.1f }, { 0, 1, 0.8f, 4.4f }, { 1, -2, 0.5f, 2.9f } };
    constexpr float kTurn = 6.2831853f / kWaveSide;
    const auto byte = [](float value)
    { return static_cast<uint8_t>(std::min(std::max(value, 0.0f), 1.0f) * 255.0f + 0.5f); };
    for (int y = 0; y < kWaveSide; ++y)
    {
        for (int x = 0; x < kWaveSide; ++x)
        {
            // The surface's tilt: the slope of the waves' sum, each way.
            float tiltX = 0.0f, tiltY = 0.0f, tiltMost = 0.0f;
            for (const Wave& wave : kRipples)
            {
                const float slope =
                    wave.height * std::cos(kTurn * static_cast<float>(wave.across * x + wave.down * y) + wave.start);
                const float length = std::sqrt(static_cast<float>(wave.across * wave.across + wave.down * wave.down));
                tiltX += slope * static_cast<float>(wave.across) / length;
                tiltY += slope * static_cast<float>(wave.down) / length;
                tiltMost += wave.height;
            }
            const auto sum = [&](const Wave* waves, size_t count)
            {
                float value = 0.0f, most = 0.0f;
                for (size_t i = 0; i < count; ++i)
                {
                    value +=
                        waves[i].height *
                        std::sin(kTurn * static_cast<float>(waves[i].across * x + waves[i].down * y) + waves[i].start);
                    most += waves[i].height;
                }
                return value / most * 0.5f + 0.5f;
            };
            uint8_t* texel = m_WavePixels.Data() + (static_cast<size_t>(y) * kWaveSide + x) * 4;
            texel[0] = byte(tiltX / tiltMost * 0.5f + 0.5f);
            texel[1] = byte(tiltY / tiltMost * 0.5f + 0.5f);
            texel[2] = byte(sum(kBroken, sizeof(kBroken) / sizeof(kBroken[0])));
            texel[3] = byte(sum(kRuffled, sizeof(kRuffled) / sizeof(kRuffled[0])));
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

void WaterComponent::RefreshDepth()
{
    const bool waves = BuildWaves();
    for (Deki3D::Material3D& material : m_Materials)
    {
        material.shaderTextures[0] = nullptr;
        material.shaderTextures[1] = waves ? &m_Waves : nullptr;
    }
    TerrainComponent* terrain = FirstTerrain(GetOwner());
    const TerrainAsset* asset = terrain && terrain->terrain.HasGuid() ? terrain->terrain.Get() : nullptr;
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    const Deki::Object* self = GetOwner();
    if (!asset || !asset->Valid() || !ground || !self)
    {
        m_DepthOf = 0;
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
    if (made != m_DepthOf)
    {
        // A texel a cell of the ground, about: the shore is as fine as the
        // ground that makes it. No fewer than the sheet's own cells.
        const TerrainHeights& heights = asset->Heights();
        const float cell = heights.size / static_cast<float>(std::max(heights.resolution - 1, 1));
        int shift = 6;
        while ((1 << shift) < kMostDepthSide && static_cast<float>(1 << shift) * cell < across)
        {
            ++shift;
        }
        const int side = 1 << shift;
        if (m_DepthPixels.Count() != static_cast<size_t>(side) * side &&
            !m_DepthPixels.Allocate(static_cast<size_t>(side) * side, Deki::Memory::External))
        {
            m_DepthOf = 0;
            return;
        }
        const float half = across * 0.5f;
        const float level = self->GetWorldY() - ground->GetWorldY();
        for (int z = 0; z < side; ++z)
        {
            const float wz =
                self->GetWorldZ() - half + (static_cast<float>(z) + 0.5f) / static_cast<float>(side) * across;
            for (int x = 0; x < side; ++x)
            {
                const float wx =
                    self->GetWorldX() - half + (static_cast<float>(x) + 0.5f) / static_cast<float>(side) * across;
                const float depth = level - heights.Sample(wx - ground->GetWorldX(), wz - ground->GetWorldZ());
                // The square root, so the shallows, where it matters, are
                // told apart finely.
                const float root = std::sqrt(std::min(std::max(depth, 0.0f), kDeepest) / kDeepest);
                m_DepthPixels[static_cast<size_t>(z) * side + x] = static_cast<uint8_t>(root * 255.0f + 0.5f);
            }
        }
        m_Depth = Deki3D::Texture3D{};
        m_Depth.pixels = m_DepthPixels.Data();
        m_Depth.format = Deki3D::TexelFormat::ALPHA8;
        m_Depth.width = static_cast<uint16_t>(side);
        m_Depth.height = static_cast<uint16_t>(side);
        m_Depth.widthShift = static_cast<uint8_t>(shift);
        m_Depth.heightShift = static_cast<uint8_t>(shift);
        m_Depth.filter = Deki::TextureFilter::Bilinear;
        m_Depth.revision = Deki3D::NextRevision();
        m_DepthOf = made;
    }
    for (Deki3D::Material3D& material : m_Materials)
    {
        material.shaderTextures[0] = &m_Depth;
    }
}

bool WaterComponent::Refresh()
{
    const float across = std::max(size, 1.0f);
    if (m_Built != across && !Build(across))
    {
        return false;
    }
    RefreshDepth();
    // Past this depth less than a hundredth of the bed shows (e^-4.6): solid.
    // Within what the image tells apart.
    const float solidFrom = std::min(std::max(clearDepth, 0.05f) * 4.6f, kDeepest * 0.9f);
    uint64_t parts = Mixed(m_DepthOf ^ 0x9E3779B97F4A7C15ull, &solidFrom, sizeof(solidFrom)) | 1u;
    if (parts != m_PartsOf)
    {
        BuildParts(solidFrom);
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
        // Lit, so it takes the scene's light and shadows; it casts none.
        mesh->shading = Deki3D::ShadingModel::VertexLit;
        mesh->castShadows = false;
        if (mesh->shader.guid != shader.guid)
        {
            mesh->shader.guid = shader.guid;
            mesh->shader.ptr = nullptr;
            mesh->shader.loadAttempted = false;
        }
        // uParams: how rough, how long a ripple is, and how far what it
        // mirrors is. uColor: its colour.
        const Deki::Vector3 params(std::min(std::max(ripples, 0.0f), 1.0f), std::max(rippleSize, 0.1f),
                                   std::max(mirrorDistance, 0.0f));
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
    outCount = 2;
    return m_Materials;
}

}  // namespace DekiTerrain
