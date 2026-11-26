#include "TerrainComponent.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshComponent.h"

#include <deki/Object.h>

namespace DekiTerrain
{

namespace
{

TerrainColor ToTerrainColor(const Deki::Color& color)
{
    return TerrainColor{ color.r, color.g, color.b };
}

/// A loaded photo as the atlas reads it; invalid while it has not loaded.
GroundImage ImageOf(const Deki::AssetRef<Deki2D::Sprite>& ref)
{
    const Deki2D::Sprite* sprite = ref.HasGuid() ? ref.Get() : nullptr;
    GroundImage image;
    if (sprite && sprite->data && sprite->width > 0 && sprite->height > 0)
    {
        image.pixels = sprite->data;
        image.width = sprite->width;
        image.height = sprite->height;
        // Texture2D's formats are numbered as TexelFormat's.
        image.format = static_cast<Deki3D::TexelFormat>(sprite->format);
    }
    return image;
}

}  // namespace

TerrainSpec TerrainComponent::Spec() const
{
    TerrainSpec spec;
    spec.seed = seed;
    spec.size = size;
    spec.height = height;
    spec.resolution = resolution;
    spec.mountains = mountains;
    spec.features = features;
    spec.warp = warp;
    spec.erosion = erosion;
    spec.erodeSteps = erodeSteps;
    spec.snowLine = snowLine;
    spec.shoreLine = shoreLine;
    spec.grass = ToTerrainColor(grass);
    spec.rock = ToTerrainColor(rock);
    spec.snow = ToTerrainColor(snow);
    spec.sand = ToTerrainColor(sand);
    return spec;
}

void TerrainComponent::Refresh()
{
    const TerrainSpec spec = Spec();
    if (m_Made && spec == m_MadeSpec)
    {
        return;
    }
    m_MadeSpec = spec;
    m_Made = true;
    m_Mesh = Deki3D::Mesh3D{};
    if (!GenerateHeights(spec, m_Heights) || !BuildTerrainMesh(spec, m_Heights, m_Ground))
    {
        return;
    }

    if (!m_Pieces.Allocate(m_Ground.ChunkCount(), Deki::Memory::External) ||
        !m_Levels.Allocate(m_Ground.ChunkCount(), Deki::Memory::External))
    {
        m_Ground = TerrainMesh{};
        return;
    }
    for (uint32_t c = 0; c < m_Ground.ChunkCount(); ++c)
    {
        m_Pieces[c] = Deki3D::Submesh3D{};
        m_Levels[c] = 0;
    }
    m_Material = Deki3D::Material3D{};

    m_Mesh.vertices = m_Ground.vertices.Data();
    m_Mesh.vertexCount = m_Ground.VertexCount();
    m_Mesh.layout = Deki3D::LayoutPNTC();
    m_Mesh.indices = m_Ground.indices.Data();
    m_Mesh.indexCount = m_Ground.IndexCount();
    m_Mesh.indexBytes = 4;
    m_Mesh.submeshes = m_Pieces.Data();
    m_Mesh.submeshCount = static_cast<uint16_t>(m_Ground.ChunkCount());
    m_Mesh.boundsMin = m_Ground.boundsMin;
    m_Mesh.boundsMax = m_Ground.boundsMax;
    m_Mesh.revision = Deki3D::NextRevision();
}

float TerrainComponent::HeightAt(float x, float z)
{
    Refresh();
    return m_Heights.Sample(x, z);
}

void TerrainComponent::PointPieces()
{
    for (uint32_t c = 0; c < m_Ground.ChunkCount(); ++c)
    {
        const TerrainChunk& chunk = m_Ground.chunks[c];
        const int8_t level = m_Levels[c];
        m_Pieces[c].firstIndex = level >= 0 ? chunk.firstIndex[level] : 0;
        m_Pieces[c].indexCount = level >= 0 ? chunk.indexCount[level] : 0;
    }
}

const Deki3D::Mesh3D* TerrainComponent::ProvideMesh()
{
    Refresh();
    if (m_Mesh.vertexCount == 0)
    {
        return nullptr;
    }
    for (uint32_t c = 0; c < m_Ground.ChunkCount(); ++c)
    {
        m_Levels[c] = 0;
    }
    PointPieces();
    return &m_Mesh;
}

const Deki3D::Mesh3D* TerrainComponent::ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross)
{
    (void)pixelsAcross;
    Refresh();
    if (m_Mesh.vertexCount == 0)
    {
        return nullptr;
    }
    ChooseLevels(m_Ground, view.toClip, view.eye, view.pixelsAtOne, pixelError, m_Levels.Data());
    PointPieces();
    return &m_Mesh;
}

uint32_t TerrainComponent::DrawnTriangles() const
{
    uint32_t triangles = 0;
    for (uint32_t c = 0; c < m_Pieces.Count(); ++c)
    {
        triangles += m_Pieces[c].indexCount / 3;
    }
    return triangles;
}

uint32_t TerrainComponent::FinestTriangles() const
{
    uint32_t triangles = 0;
    for (uint32_t c = 0; c < m_Ground.ChunkCount(); ++c)
    {
        triangles += m_Ground.chunks[c].indexCount[0] / 3;
    }
    return triangles;
}

void TerrainComponent::RefreshTextures()
{
    const Deki::Object* owner = GetOwner();
    const Deki3D::MeshComponent* mesh = owner ? owner->GetComponent<Deki3D::MeshComponent>() : nullptr;
    const GroundImage photos[kGroundLayers] = { ImageOf(grassTexture), ImageOf(dirtTexture), ImageOf(rockTexture),
                                                ImageOf(snowTexture) };
    bool ready = mesh && mesh->shader.HasGuid() && m_Mesh.vertexCount > 0;
    bool changed = m_AtlasGround != m_Mesh.revision;
    for (int i = 0; i < kGroundLayers; ++i)
    {
        ready = ready && photos[i].Valid();
        changed = changed || photos[i].pixels != m_PhotoPixels[i];
    }
    if (!ready)
    {
        // Untextured, the vertex colours show.
        m_Material.texture = nullptr;
        return;
    }
    if (changed || !m_Atlas.Valid())
    {
        for (int i = 0; i < kGroundLayers; ++i)
        {
            m_PhotoPixels[i] = photos[i].pixels;
        }
        m_AtlasGround = m_Mesh.revision;
        m_Atlas = Deki3D::Texture3D{};
        if (BuildGroundAtlas(photos, m_Ground.surface.Data(), m_Ground.resolution, m_AtlasPixels))
        {
            const auto shiftOf = [](int size)
            {
                uint8_t shift = 0;
                while ((1 << shift) < size)
                {
                    ++shift;
                }
                return shift;
            };
            m_Atlas.pixels = m_AtlasPixels.Data();
            m_Atlas.format = Deki3D::TexelFormat::RGBA8888;
            m_Atlas.width = static_cast<uint16_t>(kGroundAtlasWidth);
            m_Atlas.height = static_cast<uint16_t>(kGroundAtlasHeight);
            m_Atlas.widthShift = shiftOf(kGroundAtlasWidth);
            m_Atlas.heightShift = shiftOf(kGroundAtlasHeight);
            // Its mipmaps keep the far ground from shimmering.
            m_Atlas.filter = Deki::TextureFilter::Trilinear;
            m_Atlas.revision = Deki3D::NextRevision();
        }
    }
    m_Material.texture = m_Atlas.Valid() ? &m_Atlas : nullptr;
}

const Deki3D::Material3D* TerrainComponent::ProvideMaterials(uint16_t& outCount)
{
    Refresh();
    RefreshTextures();
    outCount = m_Mesh.vertexCount > 0 ? 1 : 0;
    return &m_Material;
}

}  // namespace DekiTerrain
