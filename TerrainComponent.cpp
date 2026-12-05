#include "TerrainComponent.h"

#include "TerrainProjectSettings.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision

#include "deki-3d/MeshComponent.h"

#include <algorithm>
#include <cmath>
#include <deki/Object.h>
#include <deki/profiling/Profiler.h>

namespace DekiTerrain
{

namespace
{

uint8_t SpriteShift(int side)
{
    uint8_t shift = 0;
    while ((1 << shift) < side)
    {
        ++shift;
    }
    return shift;
}

}  // namespace

const TerrainMesh* TerrainComponent::Ground() const
{
    if (m_Editing)
    {
        return m_Editing;
    }
    return m_Asset ? &m_Asset->Mesh() : nullptr;
}

bool TerrainComponent::TakeGround(const TerrainMesh& ground)
{
    if (m_Pieces.Count() != ground.ChunkCount())
    {
        if (!m_Pieces.Allocate(ground.ChunkCount(), Deki::Memory::External) ||
            !m_Levels.Allocate(ground.ChunkCount(), Deki::Memory::External) ||
            !m_Order.Allocate(ground.ChunkCount(), Deki::Memory::External))
        {
            return false;
        }
    }
    for (uint32_t c = 0; c < ground.ChunkCount(); ++c)
    {
        m_Pieces[c] = Deki3D::Submesh3D{};
        m_Levels[c] = 0;
        m_Order[c] = static_cast<uint16_t>(c);
    }
    m_Mesh = Deki3D::Mesh3D{};
    m_Mesh.vertices = ground.vertices.Data();
    m_Mesh.vertexCount = ground.VertexCount();
    // Each corner's layers ride in its data: a shader's f.data0 and f.data1.
    m_Mesh.layout = Deki3D::LayoutPNTCD();
    m_Mesh.indices = ground.indices.Data();
    m_Mesh.indexCount = ground.IndexCount();
    m_Mesh.indexBytes = 4;
    m_Mesh.submeshes = m_Pieces.Data();
    m_Mesh.submeshCount = static_cast<uint16_t>(ground.ChunkCount());
    m_Mesh.boundsMin = ground.boundsMin;
    m_Mesh.boundsMax = ground.boundsMax;
    m_Mesh.revision = Deki3D::NextRevision();
    return true;
}

#ifdef DEKI_EDITOR
void TerrainComponent::ShowEditing(const TerrainMesh* ground)
{
    m_Editing = ground;
    if (ground)
    {
        TakeGround(*ground);
    }
    else
    {
        // The asset again, as it is now.
        m_Asset = nullptr;
        m_AssetRevision = 0;
        m_Mesh = Deki3D::Mesh3D{};
    }
}
#endif

void TerrainComponent::Refresh()
{
    if (m_Editing)
    {
        return;
    }
    const TerrainAsset* asset = terrain.HasGuid() ? terrain.Get() : nullptr;
    if (asset && !asset->Valid())
    {
        asset = nullptr;
    }
    const uint32_t revision = asset ? asset->Revision() : 0;
    if (asset == m_Asset && revision == m_AssetRevision)
    {
        return;
    }
    m_Asset = asset;
    m_AssetRevision = revision;
    m_Mesh = Deki3D::Mesh3D{};
    m_Materials[0] = Deki3D::Material3D{};
    m_Materials[1] = Deki3D::Material3D{};
    if (!asset)
    {
        return;
    }
    if (!TakeGround(asset->Mesh()))
    {
        m_Asset = nullptr;
    }
}

float TerrainComponent::HeightAt(float x, float z)
{
    Refresh();
    return m_Asset ? m_Asset->Heights().Sample(x, z) : 0.0f;
}

Deki::Vector3 TerrainComponent::NormalAt(float x, float z)
{
    Refresh();
    return m_Asset ? m_Asset->NormalAt(x, z) : Deki::Vector3(0.0f, 1.0f, 0.0f);
}

bool TerrainComponent::ColourAt(float x, float z, float rgb[3])
{
    Refresh();
    if (!m_Asset)
    {
        rgb[0] = rgb[1] = rgb[2] = 0.5f;
        return false;
    }
    return m_Asset->ColourAt(x, z, rgb);
}

void TerrainComponent::LayersAt(float x, float z, float* shares, int32_t count)
{
    Refresh();
    if (m_Asset)
    {
        m_Asset->LayersAt(x, z, shares, count);
        return;
    }
    for (int32_t i = 0; shares && i < count; ++i)
    {
        shares[i] = i == 0 ? 1.0f : 0.0f;
    }
}

bool TerrainComponent::GroundCoat(Deki3D::Material3D& out)
{
    uint16_t count = 0;
    const Deki3D::Material3D* materials = ProvideMaterials(count);
    if (count == 0)
    {
        return false;
    }
    out = materials[0];
    // What Mesh3DPass puts on the ground's material from the Mesh beside
    // the terrain: the coat is drawn by another Mesh, whose own are not it.
    if (const Deki3D::MeshComponent* mesh = GetOwner() ? GetOwner()->GetComponent<Deki3D::MeshComponent>() : nullptr)
    {
        const uint32_t tint = mesh->tintColor.ToABGR8888();
        uint32_t mixed = 0xFF000000u;
        for (int shift = 0; shift < 24; shift += 8)
        {
            mixed |= (((out.tint >> shift) & 0xFFu) * ((tint >> shift) & 0xFFu) + 127u) / 255u << shift;
        }
        out.tint = mixed;
        out.shading = mesh->shading;
        out.shader = mesh->shader.HasGuid() ? mesh->shader.Get() : nullptr;
        out.shaderParams = mesh->shaderParams;
        out.shaderColor = mesh->shaderColor.ToABGR8888();
    }
    // Just under 1: laid over, and all of what its corners say showing.
    out.opacity = std::nextafter(1.0f, 0.0f);
    out.coat = true;
    return true;
}

void TerrainComponent::CoatCorner(float x, float z, float above, Deki3D::VertexPNTCD& corner)
{
    const float size = Size();
    corner.u = size > 0.0f ? x / size + 0.5f : 0.0f;
    corner.v = size > 0.0f ? z / size + 0.5f : 0.0f;
    const auto byte = [](float v)
    { return static_cast<uint32_t>(std::lround(std::min(std::max(v, 0.0f), 1.0f) * 255.0f)); };
    float rgb[3];
    ColourAt(x, z, rgb);
    corner.color = (corner.color & 0xFF000000u) | byte(rgb[2]) << 16 | byte(rgb[1]) << 8 | byte(rgb[0]);
    float shares[kMaxTerrainLayers];
    LayersAt(x, z, shares, kMaxTerrainLayers);
    for (int layer = 0; layer < kMaxTerrainLayers; ++layer)
    {
        corner.data[layer] = static_cast<uint8_t>(byte(shares[layer]));
    }
    corner.data[kMaxTerrainLayers - 1] = static_cast<uint8_t>(byte(above / kCoatAbove));
}

int32_t TerrainComponent::FindMask(const char* name)
{
    Refresh();
    return m_Asset ? m_Asset->FindMask(name) : -1;
}

float TerrainComponent::MaskAt(int32_t mask, float x, float z)
{
    Refresh();
    return m_Asset ? m_Asset->MaskAt(mask, x, z) : 0.0f;
}

uint32_t TerrainComponent::Revision()
{
    Refresh();
    return m_Asset ? m_Asset->Revision() : 0;
}

float TerrainComponent::Size()
{
    Refresh();
    return m_Asset ? m_Asset->Heights().size : 0.0f;
}

int32_t TerrainComponent::SquaresAcross()
{
    Refresh();
    return m_Asset ? m_Asset->Mesh().chunksAcross : 0;
}

void TerrainComponent::PointPieces()
{
    const TerrainMesh& ground = *Ground();
    // The pieces holding part of a hole after the rest, in the order they
    // had: alpha tested, they would keep the GPU from skipping what they hide.
    const bool holes = !m_Editing && m_Asset && m_Asset->Holes().Valid();
    if (holes)
    {
        std::stable_partition(m_Order.Data(), m_Order.Data() + m_Order.Count(),
                              [&](uint16_t c) { return ground.chunks[c].holeEdge == 0; });
    }
    for (uint32_t s = 0; s < ground.ChunkCount(); ++s)
    {
        const uint16_t c = m_Order[s];
        const TerrainChunk& chunk = ground.chunks[c];
        const int8_t level = m_Levels[c];
        m_Pieces[s].firstIndex = level >= 0 ? chunk.firstIndex[level] : 0;
        m_Pieces[s].indexCount = level >= 0 ? chunk.indexCount[level] : 0;
        m_Pieces[s].materialIndex = holes && chunk.holeEdge ? 1 : 0;
    }
}

void TerrainComponent::OrderNearestFirst(const Deki::Vector3& eye)
{
    const TerrainMesh& ground = *Ground();
    // How far the eye is from each piece's box, squared: 0 inside it.
    const auto distance = [&](uint16_t c)
    {
        const TerrainChunk& chunk = ground.chunks[c];
        const float dx = std::max({ chunk.boundsMin.x - eye.x, 0.0f, eye.x - chunk.boundsMax.x });
        const float dy = std::max({ chunk.boundsMin.y - eye.y, 0.0f, eye.y - chunk.boundsMax.y });
        const float dz = std::max({ chunk.boundsMin.z - eye.z, 0.0f, eye.z - chunk.boundsMax.z });
        return dx * dx + dy * dy + dz * dz;
    };
    // Pieces as far as each other in their number's order: the same order
    // whatever order they had, so the same view gives the same pieces (a
    // shadow map kept from a frame before depends on it).
    std::sort(m_Order.Data(), m_Order.Data() + m_Order.Count(),
              [&](uint16_t a, uint16_t b)
              {
                  const float da = distance(a);
                  const float db = distance(b);
                  return da < db || (da == db && a < b);
              });
}

const Deki3D::Mesh3D* TerrainComponent::ProvideMesh()
{
    Refresh();
    if (!Ground())
    {
        return nullptr;
    }
    for (uint32_t c = 0; c < Ground()->ChunkCount(); ++c)
    {
        m_Levels[c] = 0;
    }
    PointPieces();
    return &m_Mesh;
}

const Deki3D::Mesh3D* TerrainComponent::ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross)
{
    DEKI_PROFILE_SCOPE_C("rendering", "Terrain levels of detail");
    (void)pixelsAcross;
    Refresh();
    if (!Ground())
    {
        return nullptr;
    }
    // Left out of the sun's far shadow map while the mountains' own shadows
    // darken the ground: they reach as far, and the ground was most of
    // what that map drew, each time the sun moved.
    if (view.farShadow && mountainShadows && m_Asset && m_Asset->Horizons().Valid())
    {
        return nullptr;
    }
    ChooseLevels(*Ground(), view.toClip, view.eye, view.pixelsAtOne, pixelError, m_Levels.Data());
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
    if (const TerrainMesh* ground = Ground())
    {
        for (uint32_t c = 0; c < ground->ChunkCount(); ++c)
        {
            triangles += ground->chunks[c].indexCount[0] / 3;
        }
    }
    return triangles;
}

void TerrainComponent::RefreshTextures()
{
    DEKI_PROFILE_SCOPE_C("rendering", "Terrain textures");
    Deki3D::Material3D& ground = m_Materials[0];
    // terrain.shader's uVariant: how much detail its program has, less the
    // parts this build leaves out.
    const TerrainParts parts = DrawnTerrainParts();
    TerrainDetail drawn = detail;
    if (!parts.relief && drawn == TerrainDetail::High)
    {
        drawn = TerrainDetail::Medium;
    }
    if (!parts.photos)
    {
        drawn = TerrainDetail::Low;
    }
    ground.shaderVariant = static_cast<uint8_t>(drawn);
    for (const Deki3D::Texture3D*& texture : ground.shaderTextures)
    {
        texture = nullptr;
    }
    ground.shaderArray = nullptr;
    m_Materials[1] = Deki3D::Material3D{};
    // While a brush works, the vertices' colours alone: the images are the
    // terrain as it was.
    if (!m_Asset || m_Editing)
    {
        return;
    }
    // The terrain's own images: uTexture1, its shape map, uTexture2, its
    // horizons, and uTextureArray, each layer's photo.
    if (m_Asset->ShapeMap().Valid())
    {
        ground.shaderTextures[0] = &m_Asset->ShapeMap();
    }
    if (mountainShadows && m_Asset->Horizons().Valid())
    {
        ground.shaderTextures[1] = &m_Asset->Horizons();
    }
    if (m_Asset->LayerTextures().Valid())
    {
        ground.shaderArray = &m_Asset->LayerTextures();
    }
    // The ones the scene gives it: uTexture3 to uTexture6.
    const Deki::AssetRef<Deki2D::Sprite>* refs[kExtraTextures] = { &shaderTexture3, &shaderTexture4, &shaderTexture5,
                                                                   &shaderTexture6 };
    for (int i = 0; i < kExtraTextures; ++i)
    {
        const Deki2D::Sprite* sprite = refs[i]->HasGuid() ? refs[i]->Get() : nullptr;
        if (!sprite || !sprite->data || sprite->width == 0 || sprite->height == 0)
        {
            m_ExtraFrom[i] = nullptr;
            continue;
        }
        if (sprite != m_ExtraFrom[i])
        {
            m_ExtraFrom[i] = sprite;
            Deki3D::Texture3D& texture = m_Extra[i];
            texture = Deki3D::Texture3D{};
            texture.pixels = sprite->data;
            // Texture2D's formats are numbered as TexelFormat's.
            texture.format = static_cast<Deki3D::TexelFormat>(sprite->format);
            texture.width = static_cast<uint16_t>(sprite->width);
            texture.height = static_cast<uint16_t>(sprite->height);
            texture.widthShift = SpriteShift(sprite->width);
            texture.heightShift = SpriteShift(sprite->height);
            texture.filter = Deki::TextureFilter::Trilinear;
            texture.revision = Deki3D::NextRevision();
        }
        ground.shaderTextures[2 + i] = &m_Extra[i];
    }
    // The pieces at a hole's edge: the same, cut where the ground is open.
    m_Materials[1] = ground;
    if (m_Asset->Holes().Valid())
    {
        m_Materials[1].texture = &m_Asset->Holes();
        m_Materials[1].alphaTest = true;
    }
}

const Deki3D::Material3D* TerrainComponent::ProvideMaterials(uint16_t& outCount)
{
    Refresh();
    RefreshTextures();
    outCount = Ground() ? (!m_Editing && m_Asset && m_Asset->Holes().Valid() ? 2 : 1) : 0;
    return m_Materials;
}

}  // namespace DekiTerrain
