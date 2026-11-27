#include "TerrainComponent.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshComponent.h"

#include <deki/Object.h>

#include <algorithm>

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

/// An RGBA8888 image for the GPU, with mipmaps, so it does not shimmer far off.
Deki3D::Texture3D ImageTexture(const uint8_t* pixels, int width, int height)
{
    const auto shiftOf = [](int side)
    {
        uint8_t shift = 0;
        while ((1 << shift) < side)
        {
            ++shift;
        }
        return shift;
    };
    Deki3D::Texture3D texture;
    texture.pixels = pixels;
    texture.format = Deki3D::TexelFormat::RGBA8888;
    texture.width = static_cast<uint16_t>(width);
    texture.height = static_cast<uint16_t>(height);
    texture.widthShift = shiftOf(width);
    texture.heightShift = shiftOf(height);
    texture.filter = Deki::TextureFilter::Trilinear;
    texture.revision = Deki3D::NextRevision();
    return texture;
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
        !m_Levels.Allocate(m_Ground.ChunkCount(), Deki::Memory::External) ||
        !m_Order.Allocate(m_Ground.ChunkCount(), Deki::Memory::External))
    {
        m_Ground = TerrainMesh{};
        return;
    }
    for (uint32_t c = 0; c < m_Ground.ChunkCount(); ++c)
    {
        m_Pieces[c] = Deki3D::Submesh3D{};
        m_Levels[c] = 0;
        m_Order[c] = static_cast<uint16_t>(c);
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
    for (uint32_t s = 0; s < m_Ground.ChunkCount(); ++s)
    {
        const uint16_t c = m_Order[s];
        const TerrainChunk& chunk = m_Ground.chunks[c];
        const int8_t level = m_Levels[c];
        m_Pieces[s].firstIndex = level >= 0 ? chunk.firstIndex[level] : 0;
        m_Pieces[s].indexCount = level >= 0 ? chunk.indexCount[level] : 0;
    }
}

void TerrainComponent::OrderNearestFirst(const Deki::Vector3& eye)
{
    // How far the eye is from each piece's box, squared: 0 inside it.
    const auto distance = [&](uint16_t c)
    {
        const TerrainChunk& chunk = m_Ground.chunks[c];
        const float dx = std::max({ chunk.boundsMin.x - eye.x, 0.0f, eye.x - chunk.boundsMax.x });
        const float dy = std::max({ chunk.boundsMin.y - eye.y, 0.0f, eye.y - chunk.boundsMax.y });
        const float dz = std::max({ chunk.boundsMin.z - eye.z, 0.0f, eye.z - chunk.boundsMax.z });
        return dx * dx + dy * dy + dz * dz;
    };
    std::sort(m_Order.Data(), m_Order.Data() + m_Order.Count(),
              [&](uint16_t a, uint16_t b) { return distance(a) < distance(b); });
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
    OrderNearestFirst(view.eye);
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
    for (const GroundImage& photo : photos)
    {
        ready = ready && photo.Valid();
    }
    // The software rasteriser, and the shader without its images, draw the
    // vertex colours.
    m_Material.texture = nullptr;
    for (const Deki3D::Texture3D*& texture : m_Material.shaderTextures)
    {
        texture = nullptr;
    }
    if (!ready)
    {
        return;
    }

    bool photoChanged = false;
    for (int i = 0; i < kGroundLayers; ++i)
    {
        if (photos[i].pixels == m_PhotoPixels[i])
        {
            continue;
        }
        m_PhotoPixels[i] = photos[i].pixels;
        photoChanged = true;
        BuildGroundPhoto(photos[i], m_Photos[i]);
    }
    if (photoChanged)
    {
        m_Grain = Deki3D::Texture3D{};
        if (BuildGroundGrain(m_Photos, m_GrainPixels))
        {
            m_Grain = ImageTexture(m_GrainPixels.Data(), kGroundPhotoSide, kGroundPhotoSide);
        }
    }

    // The bare earth is the shader's second parameter, as it was when the
    // shader worked it out itself.
    const float bareEarth = mesh->shaderParams.y;
    if (photoChanged || m_MapGround != m_Mesh.revision || bareEarth != m_MapBareEarth)
    {
        m_MapGround = m_Mesh.revision;
        m_MapBareEarth = bareEarth;
        GroundMapSpec spec;
        spec.surface = m_Ground.surface.Data();
        spec.surfaceResolution = m_Ground.resolution;
        spec.size = size;
        spec.bareEarth = bareEarth;
        for (int i = 0; i < kGroundLayers; ++i)
        {
            for (int ch = 0; ch < 3; ++ch)
            {
                spec.average[i][ch] = m_Photos[i].average[ch];
            }
        }
        m_Map = Deki3D::Texture3D{};
        if (BuildGroundMap(spec, m_MapPixels))
        {
            m_Map = ImageTexture(m_MapPixels.Data(), kGroundMapWidth, kGroundMapHeight);
        }
    }

    if (m_Map.Valid() && m_Grain.Valid())
    {
        m_Material.shaderTextures[0] = &m_Map;
        m_Material.shaderTextures[1] = &m_Grain;
    }
}

const Deki3D::Material3D* TerrainComponent::ProvideMaterials(uint16_t& outCount)
{
    Refresh();
    RefreshTextures();
    outCount = m_Mesh.vertexCount > 0 ? 1 : 0;
    return &m_Material;
}

}  // namespace DekiTerrain
