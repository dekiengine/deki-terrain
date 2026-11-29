#include "WaterComponent.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshComponent.h"

#include <deki/Object.h>
#include <deki/Time.h>

#include <algorithm>

namespace DekiTerrain
{
namespace
{
// Cells to a side of the sheet.
constexpr int kCells = 32;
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
        if (mesh->shaderColor.r != color.r || mesh->shaderColor.g != color.g || mesh->shaderColor.b != color.b)
        {
            mesh->shaderColor = Deki::Color(color.r, color.g, color.b, 255);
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
    outCount = 1;
    return &m_Material;
}

}  // namespace DekiTerrain
