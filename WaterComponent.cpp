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
constexpr int kCells = 32;
// The deepest the depth image tells apart, in metres, and its most texels to a side.
constexpr float kDeepest = 16.0f;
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
    m_Mesh.submeshes = &m_Part;
    m_Mesh.submeshCount = 1;
    m_Part.materialIndex = 0;
    m_Material.shading = Deki3D::ShadingModel::VertexLit;
    // Laid over the ground under it, which shows through the shallows, and
    // still hiding what is drawn after it: the sky, the rain beyond.
    m_Material.opacity = 0.999f;
    m_Material.hides = true;
}

WaterComponent::~WaterComponent() = default;

bool WaterComponent::Build(float across)
{
    constexpr int kCorners = kCells + 1;
    if (!m_Vertices.Allocate(static_cast<size_t>(kCorners) * kCorners, Deki::Memory::External) ||
        !m_Indices.Allocate(static_cast<size_t>(kCells) * kCells * 6, Deki::Memory::External))
    {
        return false;
    }
    const float half = across * 0.5f;
    Deki3D::VertexPNTC* vertex = m_Vertices.Data();
    for (int z = 0; z < kCorners; ++z)
    {
        for (int x = 0; x < kCorners; ++x)
        {
            const float u = static_cast<float>(x) / kCells;
            const float v = static_cast<float>(z) / kCells;
            vertex->position = Deki::Vector3(u * across - half, 0.0f, v * across - half);
            vertex->normal = Deki::Vector3(0.0f, 1.0f, 0.0f);
            vertex->u = u;
            vertex->v = v;
            vertex->color = 0xFFFFFFFFu;
            ++vertex;
        }
    }
    uint16_t* index = m_Indices.Data();
    for (int z = 0; z < kCells; ++z)
    {
        for (int x = 0; x < kCells; ++x)
        {
            const uint16_t a = static_cast<uint16_t>(z * kCorners + x);
            const uint16_t b = static_cast<uint16_t>(a + 1);
            const uint16_t c = static_cast<uint16_t>(a + kCorners);
            const uint16_t d = static_cast<uint16_t>(c + 1);
            // Facing up.
            *index++ = a;
            *index++ = c;
            *index++ = b;
            *index++ = b;
            *index++ = c;
            *index++ = d;
        }
    }
    m_Mesh.vertices = m_Vertices.Data();
    m_Mesh.vertexCount = static_cast<uint32_t>(kCorners * kCorners);
    m_Mesh.indices = m_Indices.Data();
    m_Mesh.indexCount = static_cast<uint32_t>(kCells * kCells * 6);
    m_Mesh.boundsMin = Deki::Vector3(-half, -0.5f, -half);
    m_Mesh.boundsMax = Deki::Vector3(half, 0.5f, half);
    m_Part.firstIndex = 0;
    m_Part.indexCount = m_Mesh.indexCount;
    m_Part.hasBounds = true;
    m_Part.boundsMin = m_Mesh.boundsMin;
    m_Part.boundsMax = m_Mesh.boundsMax;
    m_Mesh.revision = Deki3D::NextRevision();
    m_Built = across;
    return true;
}

void WaterComponent::RefreshDepth()
{
    TerrainComponent* terrain = FirstTerrain(GetOwner());
    const TerrainAsset* asset = terrain && terrain->terrain.HasGuid() ? terrain->terrain.Get() : nullptr;
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    const Deki::Object* self = GetOwner();
    if (!asset || !asset->Valid() || !ground || !self)
    {
        m_DepthOf = 0;
        m_Material.shaderTextures[0] = nullptr;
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
    if (made == m_DepthOf)
    {
        m_Material.shaderTextures[0] = &m_Depth;
        return;
    }
    // A texel a cell of the ground, about: the shore is as fine as the
    // ground that makes it.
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
        m_Material.shaderTextures[0] = nullptr;
        return;
    }
    const float half = across * 0.5f;
    const float level = self->GetWorldY() - ground->GetWorldY();
    for (int z = 0; z < side; ++z)
    {
        const float wz = self->GetWorldZ() - half + (static_cast<float>(z) + 0.5f) / static_cast<float>(side) * across;
        for (int x = 0; x < side; ++x)
        {
            const float wx =
                self->GetWorldX() - half + (static_cast<float>(x) + 0.5f) / static_cast<float>(side) * across;
            const float depth = level - heights.Sample(wx - ground->GetWorldX(), wz - ground->GetWorldZ());
            // The square root, so the shallows, where it matters, are told
            // apart finely.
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
    m_Material.shaderTextures[0] = &m_Depth;
}

const Deki3D::Mesh3D* WaterComponent::ProvideMesh()
{
    const float across = std::max(size, 1.0f);
    if (m_Built != across && !Build(across))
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
    RefreshDepth();
    outCount = 1;
    return &m_Material;
}

}  // namespace DekiTerrain
