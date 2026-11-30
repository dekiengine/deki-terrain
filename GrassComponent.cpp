#include "GrassComponent.h"

#include "GroundColours.h"
#include "SceneFind.h"
#include "TerrainComponent.h"
#include "WaterComponent.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshComponent.h"

#include <deki/LogSystem.h>
#include <deki/Object.h>
#include <deki/Time.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiTerrain
{

namespace
{

// A square of grass, in metres a side: made and let go as one.
constexpr float kSquare = 4.0f;
// A tuft's blades, a triangle each.
constexpr int kBlades = 4;
constexpr int kTuftCorners = kBlades * 3;
// The steepest ground grass stands on, as rise over run.
constexpr float kGrassTooSteep = 0.9f;

uint32_t GrassHash(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 374761393u + b * 668265263u + c * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// 0 to 1 from three numbers, the same each time.
float GrassChance(uint32_t a, uint32_t b, uint32_t c)
{
    return static_cast<float>(GrassHash(a, b, c) & 0xFFFFu) / 65535.0f;
}

int Wrapped(int value, int side)
{
    return ((value % side) + side) % side;
}

}  // namespace

GrassComponent::GrassComponent()
{
    // This package's grass.shader (its GUID comes from its path in the package).
    shader.guid = "1036bf19-348b-703c-4001-03b58ea8b4c7";
    m_Mesh.layout = Deki3D::LayoutPNTC();
    m_Mesh.indexBytes = 4;
    m_Mesh.submeshes = &m_Whole;
    m_Mesh.submeshCount = 1;
    // A blade is seen from both sides.
    m_Material.doubleSided = true;
}

GrassComponent::~GrassComponent() = default;

void GrassComponent::Grow(int slot, int cx, int cz)
{
    Square& square = m_Squares[static_cast<size_t>(slot)];
    square.cx = cx;
    square.cz = cz;
    square.grown = true;
    square.tufts = 0;
    square.lowY = 1e30f;
    square.highY = -1e30f;
    Deki3D::VertexPNTC* corners = m_Vertices.Data() + static_cast<size_t>(slot) * m_Room * kTuftCorners;

    TerrainComponent* terrain = FirstInScene<TerrainComponent>(GetOwner());
    const TerrainAsset* asset = terrain && terrain->terrain.HasGuid() ? terrain->terrain.Get() : nullptr;
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    const Deki::Object* self = GetOwner();
    const WaterComponent* water = FirstInScene<WaterComponent>(self);
    const float waterLevel = water && water->GetOwner() ? water->GetOwner()->GetWorldY() : -1e30f;
    GroundColours colours(asset->Map());
    const TerrainHeights& heights = asset->Heights();
    const float half = heights.size * 0.5f;
    const int mapSide = colours.Known() ? colours.Side() : 0;
    const uint32_t ux = static_cast<uint32_t>(cx), uz = static_cast<uint32_t>(cz);

    for (uint32_t t = 0; t < m_Room; ++t)
    {
        Deki3D::VertexPNTC* tuft = corners + static_cast<size_t>(t) * kTuftCorners;
        // In the Grass's own space, then on the ground.
        const float x = (static_cast<float>(cx) + GrassChance(ux, uz, t * 4u)) * kSquare;
        const float z = (static_cast<float>(cz) + GrassChance(ux, uz, t * 4u + 1u)) * kSquare;
        const float gx = x + self->GetWorldX() - ground->GetWorldX();
        const float gz = z + self->GetWorldZ() - ground->GetWorldZ();
        bool grows = std::fabs(gx) < half - 1.0f && std::fabs(gz) < half - 1.0f;
        float y = 0.0f;
        uint8_t rgb[3] = { 90, 120, 50 };
        if (grows)
        {
            y = heights.Sample(gx, gz);
            const float dx = heights.Sample(gx + 0.5f, gz) - y;
            const float dz = heights.Sample(gx, gz + 0.5f) - y;
            grows =
                std::sqrt(dx * dx + dz * dz) * 2.0f < kGrassTooSteep && ground->GetWorldY() + y > waterLevel + 0.25f;
        }
        if (grows && mapSide > 0)
        {
            const float u = (gx + half) / heights.size, v = (gz + half) / heights.size;
            colours.At(std::min(static_cast<int>(u * static_cast<float>(mapSide - 1) + 0.5f), mapSide - 1),
                       std::min(static_cast<int>(v * static_cast<float>(mapSide - 1) + 0.5f), mapSide - 1), rgb);
            // Where the ground is green: grass, not sand, rock or snow. More
            // of the tufts the greener, so it thins out into bare ground.
            const float green = (static_cast<float>(rgb[1]) -
                                 std::max(static_cast<float>(rgb[0]) * 1.04f, static_cast<float>(rgb[2]) * 1.25f)) /
                                std::max(static_cast<float>(rgb[1]), 1.0f);
            grows = green * 9.0f > GrassChance(ux, uz, t * 4u + 2u);
        }
        const Deki::Vector3 root(x, ground->GetWorldY() + y - self->GetWorldY(), z);
        if (!grows)
        {
            // Its place stays, as triangles of no size.
            for (int c = 0; c < kTuftCorners; ++c)
            {
                tuft[c].position =
                    Deki::Vector3(static_cast<float>(cx) * kSquare, 0.0f, static_cast<float>(cz) * kSquare);
                tuft[c].normal = Deki::Vector3(0.0f, 1.0f, 0.0f);
                tuft[c].u = tuft[c].v = 0.0f;
                tuft[c].color = 0;
            }
            continue;
        }
        ++square.tufts;
        square.lowY = std::min(square.lowY, root.y);
        square.highY = std::max(square.highY, root.y + height * 1.5f);
        const uint32_t salt = GrassHash(ux, uz, t * 4u + 3u);
        for (int b = 0; b < kBlades; ++b)
        {
            const uint32_t blade = static_cast<uint32_t>(b);
            const float turn = GrassChance(salt, blade, 0u) * 6.2831853f;
            const float tall = height * (0.6f + 0.8f * GrassChance(salt, blade, 1u));
            const float wide = 0.018f + 0.018f * GrassChance(salt, blade, 2u);
            const float lean = tall * (0.2f + 0.5f * GrassChance(salt, blade, 3u));
            const float tone = 0.85f + 0.3f * GrassChance(salt, blade, 4u);
            const Deki::Vector3 across(std::cos(turn) * wide, 0.0f, std::sin(turn) * wide);
            const Deki::Vector3 out(-std::sin(turn) * lean, tall, std::cos(turn) * lean);
            const Deki::Vector3 foot = root + Deki::Vector3(std::cos(turn * 3.0f), 0.0f, std::sin(turn * 3.0f)) * 0.06f;
            Deki3D::VertexPNTC* tri = tuft + b * 3;
            tri[0].position = foot - across;
            tri[1].position = foot + across;
            tri[2].position = foot + out;
            // Facing up, so it takes the ground's light; twice as long at
            // the tip, which is how much of the wind it takes (grass.shader).
            tri[0].normal = tri[1].normal = Deki::Vector3(0.0f, 1.0f, 0.0f);
            tri[2].normal = Deki::Vector3(0.0f, 2.0f, 0.0f);
            // The ground's colour there: darker at the root, where blades
            // shade each other, lighter and a little yellower at the tip.
            const auto colour = [&](float r, float g, float bl)
            {
                const auto channel = [&](uint8_t value, float by)
                { return static_cast<uint32_t>(std::min(static_cast<float>(value) * by * tone, 255.0f)); };
                return 0xFF000000u | channel(rgb[2], bl) << 16 | channel(rgb[1], g) << 8 | channel(rgb[0], r);
            };
            tri[0].color = tri[1].color = colour(0.7f, 0.74f, 0.68f);
            tri[2].color = colour(1.22f, 1.25f, 0.95f);
            for (int c = 0; c < 3; ++c)
            {
                tri[c].u = tri[c].v = 0.0f;
            }
        }
    }
    if (square.tufts == 0)
    {
        square.lowY = square.highY = 0.0f;
    }
}

bool GrassComponent::GrowRound(float x, float z)
{
    TerrainComponent* terrain = FirstInScene<TerrainComponent>(GetOwner());
    const TerrainAsset* asset = terrain && terrain->terrain.HasGuid() ? terrain->terrain.Get() : nullptr;
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    const Deki::Object* self = GetOwner();
    if (!asset || !asset->Valid() || !ground || !self)
    {
        m_MadeOf = 0;
        return false;
    }
    // What the squares are made from: with any of it changed, all again.
    const float far = std::min(std::max(distance, kSquare), 60.0f);
    const int side = static_cast<int>(std::ceil(far / kSquare)) * 2 + 1;
    const float numbers[9] = { far,
                               density,
                               height,
                               self->GetWorldX(),
                               self->GetWorldY(),
                               self->GetWorldZ(),
                               ground->GetWorldX(),
                               ground->GetWorldY(),
                               ground->GetWorldZ() };
    uint64_t made = 14695981039346656037ull;
    const uint32_t revision = asset->Revision();
    for (const uint8_t* at = reinterpret_cast<const uint8_t*>(numbers);
         at < reinterpret_cast<const uint8_t*>(numbers + 9); ++at)
    {
        made = (made ^ *at) * 1099511628211ull;
    }
    made = ((made ^ revision) * 1099511628211ull) | 1u;
    if (made != m_MadeOf)
    {
        // As many tufts a square as Density asks.
        const size_t squares = static_cast<size_t>(side) * side;
        m_Room = std::max<uint32_t>(
            static_cast<uint32_t>(std::min(std::max(density, 0.1f), 30.0f) * kSquare * kSquare + 0.5f), 1);
        const size_t corners = squares * m_Room * kTuftCorners;
        if (!m_Vertices.Allocate(corners, Deki::Memory::External) ||
            !m_Indices.Allocate(corners, Deki::Memory::External))
        {
            DEKI_LOG_ERROR("deki-terrain: no room for %d squares of grass", static_cast<int>(squares));
            m_MadeOf = 0;
            return false;
        }
        for (size_t i = 0; i < corners; ++i)
        {
            m_Indices[i] = static_cast<uint32_t>(i);
        }
        m_Squares.assign(squares, Square{});
        m_Side = side;
        m_MadeOf = made;
        m_Grown = false;
        m_Mesh.vertices = m_Vertices.Data();
        m_Mesh.vertexCount = static_cast<uint32_t>(corners);
        m_Mesh.indices = m_Indices.Data();
        m_Mesh.indexCount = static_cast<uint32_t>(corners);
        m_Whole.firstIndex = 0;
        m_Whole.indexCount = static_cast<uint32_t>(corners);
    }
    // The squares round the eye that are not there yet, each in the place
    // of the one a whole ring's width away, which is out of reach now.
    const int ex = static_cast<int>(std::floor(x / kSquare));
    const int ez = static_cast<int>(std::floor(z / kSquare));
    const int reach = m_Side / 2;
    bool changed = false;
    for (int cz = ez - reach; cz <= ez + reach; ++cz)
    {
        for (int cx = ex - reach; cx <= ex + reach; ++cx)
        {
            const int slot = Wrapped(cz, m_Side) * m_Side + Wrapped(cx, m_Side);
            const Square& square = m_Squares[static_cast<size_t>(slot)];
            if (!square.grown || square.cx != cx || square.cz != cz)
            {
                Grow(slot, cx, cz);
                changed = true;
            }
        }
    }
    if (changed || !m_Grown)
    {
        float low = 1e30f, high = -1e30f;
        for (const Square& square : m_Squares)
        {
            if (square.tufts > 0)
            {
                low = std::min(low, square.lowY);
                high = std::max(high, square.highY);
            }
        }
        if (low > high)
        {
            low = high = 0.0f;
        }
        m_Mesh.boundsMin =
            Deki::Vector3(static_cast<float>(ex - reach) * kSquare, low, static_cast<float>(ez - reach) * kSquare);
        m_Mesh.boundsMax = Deki::Vector3(static_cast<float>(ex + reach + 1) * kSquare, high,
                                         static_cast<float>(ez + reach + 1) * kSquare);
        m_Mesh.revision = Deki3D::NextRevision();
        m_Grown = true;
    }
    m_GrownX = x;
    m_GrownZ = z;
    return true;
}

const Deki3D::Mesh3D* GrassComponent::ProvideMesh()
{
    if (Deki3D::MeshComponent* mesh = GetOwner() ? GetOwner()->GetComponent<Deki3D::MeshComponent>() : nullptr)
    {
        // Lit, so it takes the ground's light; it casts no shadow.
        mesh->shading = Deki3D::ShadingModel::VertexLit;
        mesh->castShadows = false;
        if (mesh->shader.guid != shader.guid)
        {
            mesh->shader.guid = shader.guid;
            mesh->shader.ptr = nullptr;
            mesh->shader.loadAttempted = false;
        }
        // uParams.x: how far a tip bends, in metres.
        const Deki::Vector3 params(std::min(std::max(wind, 0.0f), 1.0f) * 0.14f, 0.0f, 0.0f);
        if (mesh->shaderParams != params)
        {
            mesh->shaderParams = params;
        }
    }
    // Round where it last grew; the eye is known only when it is seen.
    return GrowRound(m_GrownX, m_GrownZ) ? &m_Mesh : nullptr;
}

const Deki3D::Mesh3D* GrassComponent::ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross)
{
    (void)pixelsAcross;
    if (!GrowRound(view.eye.x, view.eye.z))
    {
        return nullptr;
    }
    if (wind > 0.0f)
    {
        // It sways: the next frame is needed.
        Deki::Time::NoteTimeDrivenFrame();
    }
    m_Seen.clear();
    const float far = std::min(std::max(distance, kSquare), 60.0f);
    for (size_t slot = 0; slot < m_Squares.size(); ++slot)
    {
        const Square& square = m_Squares[slot];
        if (!square.grown || square.tufts == 0)
        {
            continue;
        }
        const Deki::Vector3 low(static_cast<float>(square.cx) * kSquare, square.lowY,
                                static_cast<float>(square.cz) * kSquare);
        const Deki::Vector3 high(low.x + kSquare, square.highY, low.z + kSquare);
        const float dx = std::max(std::max(low.x - view.eye.x, view.eye.x - high.x), 0.0f);
        const float dz = std::max(std::max(low.z - view.eye.z, view.eye.z - high.z), 0.0f);
        const float away = std::sqrt(dx * dx + dz * dz);
        if (away >= far)
        {
            continue;
        }
        // Out of the view: its box's corners all off one side of it, or behind.
        int off[5] = {};
        for (int corner = 0; corner < 8; ++corner)
        {
            const Deki::Vector3 p((corner & 1) ? high.x : low.x, (corner & 2) ? high.y : low.y,
                                  (corner & 4) ? high.z : low.z);
            const Deki::Mat4& m = view.toClip;
            const float cx = m.m[0][0] * p.x + m.m[1][0] * p.y + m.m[2][0] * p.z + m.m[3][0];
            const float cy = m.m[0][1] * p.x + m.m[1][1] * p.y + m.m[2][1] * p.z + m.m[3][1];
            const float w = m.m[0][3] * p.x + m.m[1][3] * p.y + m.m[2][3] * p.z + m.m[3][3];
            off[0] += cx < -w;
            off[1] += cx > w;
            off[2] += cy < -w;
            off[3] += cy > w;
            off[4] += w <= 0.0f;
        }
        if (off[0] == 8 || off[1] == 8 || off[2] == 8 || off[3] == 8 || off[4] == 8)
        {
            continue;
        }
        // All of its tufts within a third of the way, fewer from there on,
        // none at the end: it thins out and does not end at an edge.
        const float t = std::min(std::max((away / far - 0.33f) / 0.67f, 0.0f), 1.0f);
        const uint32_t tufts = static_cast<uint32_t>(static_cast<float>(m_Room) * (1.0f - t) * (1.0f - t));
        if (tufts == 0)
        {
            continue;
        }
        Deki3D::Submesh3D part;
        part.firstIndex = static_cast<uint32_t>(slot) * m_Room * kTuftCorners;
        part.indexCount = tufts * kTuftCorners;
        part.hasBounds = true;
        part.boundsMin = low;
        part.boundsMax = high;
        m_Seen.push_back(part);
    }
    if (m_Seen.empty())
    {
        return nullptr;
    }
    m_SeenMesh = m_Mesh;
    m_SeenMesh.submeshes = m_Seen.data();
    m_SeenMesh.submeshCount = static_cast<uint16_t>(m_Seen.size());
    return &m_SeenMesh;
}

const Deki3D::Material3D* GrassComponent::ProvideMaterials(uint16_t& outCount)
{
    outCount = 1;
    return &m_Material;
}

}  // namespace DekiTerrain
