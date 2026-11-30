#include "RocksComponent.h"

#include "SceneFind.h"
#include "TerrainComponent.h"
#include "WaterComponent.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision

#include <deki/LogSystem.h>
#include <deki/Object.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiTerrain
{

namespace
{

// Pieces to a side of the ground: each draws, or not, as one.
constexpr int kAcross = 16;
// A rock is drawn while it is at least this many pixels across.
constexpr float kPixels = 3.0f;
// From this size, in metres, a rock is large: rounder, and drawn far away.
constexpr float kLargeFrom = 0.9f;
// The steepest ground a rock stays on, as rise over run: about 50 degrees.
constexpr float kTooSteep = 1.2f;

uint32_t RockHash(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 374761393u + b * 668265263u + c * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// 0 to 1 from three numbers, the same each time.
float RockChance(uint32_t a, uint32_t b, uint32_t c)
{
    return static_cast<float>(RockHash(a, b, c) & 0xFFFFu) / 65535.0f;
}

float RockSmooth(float from, float to, float value)
{
    const float t = std::min(std::max((value - from) / (to - from), 0.0f), 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

uint64_t RockMixed(uint64_t hash, const void* data, size_t bytes)
{
    const uint8_t* at = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i)
    {
        hash = (hash ^ at[i]) * 1099511628211ull;
    }
    return hash;
}

// A ball of triangles a rock is knocked out of: the twenty faces of an
// icosahedron, or each of those cut in four.
struct Ball
{
    std::vector<Deki::Vector3> corners;
    std::vector<uint32_t> faces;
};

Ball Icosahedron()
{
    const float t = 1.618034f;
    const float points[12][3] = {
        { -1, t, 0 },  { 1, t, 0 },  { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t },  { 0, 1, t },
        { 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 },  { t, 0, 1 },  { -t, 0, -1 }, { -t, 0, 1 }
    };
    const uint32_t faces[60] = { 0, 11, 5,  0, 5,  1, 0, 1, 7, 0, 7,  10, 0, 10, 11, 1, 5, 9, 5, 11,
                                 4, 11, 10, 2, 10, 7, 6, 7, 1, 8, 3,  9,  4, 3,  4,  2, 3, 2, 6, 3,
                                 6, 8,  3,  8, 9,  4, 9, 5, 2, 4, 11, 6,  2, 10, 8,  6, 7, 9, 8, 1 };
    Ball ball;
    for (const auto& p : points)
    {
        ball.corners.push_back(Deki::Vector3(p[0], p[1], p[2]).Normalized());
    }
    ball.faces.assign(faces, faces + 60);
    return ball;
}

// Each face of `from` cut in four, the new corners out on the ball.
Ball Finer(const Ball& from)
{
    Ball ball;
    ball.corners = from.corners;
    std::vector<uint64_t> made;  // the two corners a new one lies between
    const auto between = [&](uint32_t a, uint32_t b)
    {
        const uint64_t key = static_cast<uint64_t>(std::min(a, b)) << 32 | std::max(a, b);
        for (size_t i = 0; i < made.size(); ++i)
        {
            if (made[i] == key)
            {
                return static_cast<uint32_t>(from.corners.size() + i);
            }
        }
        made.push_back(key);
        ball.corners.push_back(((from.corners[a] + from.corners[b]) * 0.5f).Normalized());
        return static_cast<uint32_t>(ball.corners.size() - 1);
    };
    for (size_t f = 0; f + 2 < from.faces.size(); f += 3)
    {
        const uint32_t a = from.faces[f], b = from.faces[f + 1], c = from.faces[f + 2];
        const uint32_t ab = between(a, b), bc = between(b, c), ca = between(c, a);
        const uint32_t four[12] = { a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca };
        ball.faces.insert(ball.faces.end(), four, four + 12);
    }
    return ball;
}

// A rock to be: where it lies in the Rocks' own space, how large it is, what
// its shape is drawn from, and which piece holds it.
struct Rock
{
    Deki::Vector3 at;
    float size;
    uint32_t salt;
    int piece;
};

}  // namespace

RocksComponent::RocksComponent()
{
    m_Mesh.layout = Deki3D::LayoutPNTC();
    m_Mesh.indexBytes = 4;
}

RocksComponent::~RocksComponent() = default;

bool RocksComponent::Refresh()
{
    TerrainComponent* terrain = FirstInScene<TerrainComponent>(GetOwner());
    const TerrainAsset* asset = terrain && terrain->terrain.HasGuid() ? terrain->terrain.Get() : nullptr;
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    const Deki::Object* self = GetOwner();
    if (!asset || !asset->Valid() || !ground || !self || amount <= 0.0f)
    {
        m_MadeOf = 0;
        return false;
    }
    // Under water there are none, but for the stones of its shallows.
    const WaterComponent* water = FirstInScene<WaterComponent>(self);
    const float waterLevel = water && water->GetOwner() ? water->GetOwner()->GetWorldY() : -1e30f;

    const float numbers[13] = { amount,
                                largest,
                                smallest,
                                scree,
                                static_cast<float>(seed),
                                static_cast<float>(color.r) + static_cast<float>(color.g) * 256.0f +
                                    static_cast<float>(color.b) * 65536.0f,
                                self->GetWorldX(),
                                self->GetWorldY(),
                                self->GetWorldZ(),
                                ground->GetWorldX(),
                                ground->GetWorldY(),
                                ground->GetWorldZ(),
                                waterLevel };
    const uint32_t revision = asset->Revision();
    uint64_t made = RockMixed(14695981039346656037ull, numbers, sizeof(numbers));
    made = RockMixed(made, &revision, sizeof(revision)) | 1u;
    if (made == m_MadeOf)
    {
        return m_Mesh.indexCount > 0;
    }
    m_MadeOf = made;
    m_Mesh.vertexCount = 0;
    m_Mesh.indexCount = 0;
    m_Pieces.clear();
    m_All.clear();
    m_RockSize.clear();
    m_RockEnd.clear();

    // Where they lie: one place tried in each square of a grid as fine as
    // Amount asks, kept by the lie of the ground there.
    const TerrainHeights& heights = asset->Heights();
    const float size = heights.size;
    const float half = size * 0.5f;
    const float cell = std::sqrt(10000.0f / amount);
    const int cells = std::min(static_cast<int>(size / cell), 4096);
    const float least = std::min(smallest, largest);
    const uint32_t salt = static_cast<uint32_t>(seed) * 7919u + 13u;
    const auto steepAt = [&](float x, float z)
    {
        const float dx = (heights.Sample(x + 1.0f, z) - heights.Sample(x - 1.0f, z)) * 0.5f;
        const float dz = (heights.Sample(x, z + 1.0f) - heights.Sample(x, z - 1.0f)) * 0.5f;
        return std::sqrt(dx * dx + dz * dz);
    };
    std::vector<Rock> rocks;
    for (int gz = 0; gz < cells; ++gz)
    {
        for (int gx = 0; gx < cells; ++gx)
        {
            const uint32_t ux = static_cast<uint32_t>(gx), uz = static_cast<uint32_t>(gz);
            const float x = (static_cast<float>(gx) + RockChance(ux, uz, salt)) * cell - half;
            const float z = (static_cast<float>(gz) + RockChance(ux, uz, salt + 1u)) * cell - half;
            if (std::fabs(x) > half - 2.0f || std::fabs(z) > half - 2.0f)
            {
                continue;
            }
            const float y = heights.Sample(x, z);
            const float worldY = ground->GetWorldY() + y;
            // Not in deep water, and none stays on a cliff.
            const float steep = steepAt(x, z);
            if (worldY < waterLevel - 0.7f || steep > kTooSteep)
            {
                continue;
            }
            // On a slope, or at the foot of steep ground a dozen metres off.
            const float around = std::max(std::max(steepAt(x + 12.0f, z), steepAt(x - 12.0f, z)),
                                          std::max(steepAt(x, z + 12.0f), steepAt(x, z - 12.0f)));
            const float lies = std::max(RockSmooth(0.18f, 0.55f, steep), RockSmooth(0.5f, 1.1f, around) * 0.85f);
            float keeps = 1.0f + (std::max(lies, 0.07f) - 1.0f) * std::min(std::max(scree, 0.0f), 1.0f);
            // Along a shore, stones whatever the ground.
            if (std::fabs(worldY - waterLevel) < 0.6f)
            {
                keeps = std::max(keeps, 0.3f);
            }
            if (RockChance(ux, uz, salt + 2u) > keeps)
            {
                continue;
            }
            // Most are small; the large ones lie where the ground is steep.
            const float draw = RockChance(ux, uz, salt + 3u);
            const float rockSize =
                least + (std::max(largest, least) - least) * std::pow(draw, 1.8f) * (0.5f + 0.5f * lies);
            Rock rock;
            rock.at = Deki::Vector3(ground->GetWorldX() + x - self->GetWorldX(), worldY - self->GetWorldY(),
                                    ground->GetWorldZ() + z - self->GetWorldZ());
            rock.size = rockSize;
            rock.salt = RockHash(ux, uz, salt + 4u);
            const int px = std::min(static_cast<int>((x + half) / size * kAcross), kAcross - 1);
            const int pz = std::min(static_cast<int>((z + half) / size * kAcross), kAcross - 1);
            rock.piece = pz * kAcross + px;
            rocks.push_back(rock);
        }
    }
    if (rocks.empty())
    {
        return false;
    }
    // A piece's rocks together, its large ones first.
    std::sort(rocks.begin(), rocks.end(),
              [](const Rock& a, const Rock& b) { return a.piece != b.piece ? a.piece < b.piece : a.size > b.size; });

    static const Ball kCoarse = Icosahedron();
    static const Ball kRound = Finer(kCoarse);
    size_t corners = 0, indices = 0;
    for (const Rock& rock : rocks)
    {
        const Ball& ball = rock.size >= kLargeFrom ? kRound : kCoarse;
        corners += ball.corners.size();
        indices += ball.faces.size();
    }
    if (!m_Vertices.Allocate(corners, Deki::Memory::External) || !m_Indices.Allocate(indices, Deki::Memory::External))
    {
        DEKI_LOG_ERROR("deki-terrain: no room for %d rocks", static_cast<int>(rocks.size()));
        m_MadeOf = 0;
        return false;
    }

    uint32_t corner = 0, index = 0;
    Deki::Vector3 low(1e30f, 1e30f, 1e30f), high(-1e30f, -1e30f, -1e30f);
    int piece = -1;
    for (const Rock& rock : rocks)
    {
        if (rock.piece != piece)
        {
            piece = rock.piece;
            Piece next;
            next.firstIndex = index;
            next.firstRock = static_cast<uint32_t>(m_RockSize.size());
            next.low = Deki::Vector3(1e30f, 1e30f, 1e30f);
            next.high = Deki::Vector3(-1e30f, -1e30f, -1e30f);
            m_Pieces.push_back(next);
        }
        Piece& into = m_Pieces.back();
        const Ball& ball = rock.size >= kLargeFrom ? kRound : kCoarse;
        // Its own shape: longer one way than another, lower than it is wide,
        // turned any way round, each corner knocked in or out.
        const float wide = 0.8f + 0.4f * RockChance(rock.salt, 1u, 0u);
        const float tall = 0.5f + 0.35f * RockChance(rock.salt, 2u, 0u);
        const float deep = 0.8f + 0.4f * RockChance(rock.salt, 3u, 0u);
        const float turn = RockChance(rock.salt, 4u, 0u) * 6.2831853f;
        const float tone = 0.78f + 0.34f * RockChance(rock.salt, 5u, 0u);
        const float cosTurn = std::cos(turn), sinTurn = std::sin(turn);
        const float radius = rock.size * 0.5f;
        const uint32_t first = corner;
        for (size_t c = 0; c < ball.corners.size(); ++c)
        {
            const Deki::Vector3& out = ball.corners[c];
            const float knocked = 0.62f + 0.5f * RockChance(rock.salt, 6u, static_cast<uint32_t>(c));
            const Deki::Vector3 shaped(out.x * wide * knocked, out.y * tall * knocked, out.z * deep * knocked);
            Deki3D::VertexPNTC& vertex = m_Vertices[corner++];
            // A fifth of it in the ground.
            vertex.position = rock.at + Deki::Vector3(shaped.x * cosTurn + shaped.z * sinTurn, shaped.y + tall * 0.3f,
                                                      shaped.z * cosTurn - shaped.x * sinTurn) *
                                            radius;
            // Its faces' normals are added up below.
            vertex.normal = Deki::Vector3(0.0f, 0.0f, 0.0f);
            vertex.u = 0.0f;
            vertex.v = 0.0f;
            // Darker underneath, where the sky does not reach.
            const float shade = tone * (0.72f + 0.28f * std::min(std::max(out.y * 0.8f + 0.6f, 0.0f), 1.0f));
            const auto channel = [&](uint8_t value)
            { return static_cast<uint32_t>(std::min(static_cast<float>(value) * shade, 255.0f)); };
            vertex.color = 0xFF000000u | channel(color.b) << 16 | channel(color.g) << 8 | channel(color.r);
            into.low = Deki::Vector3(std::min(into.low.x, vertex.position.x), std::min(into.low.y, vertex.position.y),
                                     std::min(into.low.z, vertex.position.z));
            into.high =
                Deki::Vector3(std::max(into.high.x, vertex.position.x), std::max(into.high.y, vertex.position.y),
                              std::max(into.high.z, vertex.position.z));
        }
        for (const uint32_t f : ball.faces)
        {
            m_Indices[index++] = first + f;
        }
        // Each corner faces as the faces round it do, the larger the more:
        // the light then shows the rock's knocks, which the ball's own
        // normals would smooth away.
        for (size_t f = 0; f + 2 < ball.faces.size(); f += 3)
        {
            Deki3D::VertexPNTC& a = m_Vertices[first + ball.faces[f]];
            Deki3D::VertexPNTC& b = m_Vertices[first + ball.faces[f + 1]];
            Deki3D::VertexPNTC& c = m_Vertices[first + ball.faces[f + 2]];
            const Deki::Vector3 face = (b.position - a.position).Cross(c.position - a.position);
            a.normal = a.normal + face;
            b.normal = b.normal + face;
            c.normal = c.normal + face;
        }
        for (uint32_t c = first; c < corner; ++c)
        {
            m_Vertices[c].normal = m_Vertices[c].normal.LengthSquared() > 0.0f ? m_Vertices[c].normal.Normalized()
                                                                               : Deki::Vector3(0.0f, 1.0f, 0.0f);
        }
        into.indexCount = index - into.firstIndex;
        ++into.rockCount;
        m_RockSize.push_back(rock.size);
        m_RockEnd.push_back(index);
    }
    for (const Piece& made : m_Pieces)
    {
        Deki3D::Submesh3D part;
        part.firstIndex = made.firstIndex;
        part.indexCount = made.indexCount;
        part.hasBounds = true;
        part.boundsMin = made.low;
        part.boundsMax = made.high;
        m_All.push_back(part);
        low = Deki::Vector3(std::min(low.x, made.low.x), std::min(low.y, made.low.y), std::min(low.z, made.low.z));
        high =
            Deki::Vector3(std::max(high.x, made.high.x), std::max(high.y, made.high.y), std::max(high.z, made.high.z));
    }
    m_Mesh.vertices = m_Vertices.Data();
    m_Mesh.vertexCount = corner;
    m_Mesh.indices = m_Indices.Data();
    m_Mesh.indexCount = index;
    m_Mesh.submeshes = m_All.data();
    m_Mesh.submeshCount = static_cast<uint16_t>(m_All.size());
    m_Mesh.boundsMin = low;
    m_Mesh.boundsMax = high;
    m_Mesh.revision = Deki3D::NextRevision();
    return true;
}

const Deki3D::Mesh3D* RocksComponent::ProvideMesh()
{
    return Refresh() ? &m_Mesh : nullptr;
}

const Deki3D::Mesh3D* RocksComponent::ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross)
{
    (void)pixelsAcross;
    if (!Refresh())
    {
        return nullptr;
    }
    m_Seen.clear();
    const float far = std::max(distance, 1.0f);
    for (const Piece& piece : m_Pieces)
    {
        // How far the eye is from the piece's box.
        const Deki::Vector3 nearest(std::min(std::max(view.eye.x, piece.low.x), piece.high.x),
                                    std::min(std::max(view.eye.y, piece.low.y), piece.high.y),
                                    std::min(std::max(view.eye.z, piece.low.z), piece.high.z));
        const float away = (nearest - view.eye).Length();
        if (away > far)
        {
            continue;
        }
        // Out of the view: its box's corners all off one side of it, or behind.
        int off[5] = {};
        for (int corner = 0; corner < 8; ++corner)
        {
            const Deki::Vector3 p((corner & 1) ? piece.high.x : piece.low.x, (corner & 2) ? piece.high.y : piece.low.y,
                                  (corner & 4) ? piece.high.z : piece.low.z);
            const Deki::Mat4& m = view.toClip;
            const float x = m.m[0][0] * p.x + m.m[1][0] * p.y + m.m[2][0] * p.z + m.m[3][0];
            const float y = m.m[0][1] * p.x + m.m[1][1] * p.y + m.m[2][1] * p.z + m.m[3][1];
            const float w = m.m[0][3] * p.x + m.m[1][3] * p.y + m.m[2][3] * p.z + m.m[3][3];
            off[0] += x < -w;
            off[1] += x > w;
            off[2] += y < -w;
            off[3] += y > w;
            off[4] += w <= 0.0f;
        }
        if (off[0] == 8 || off[1] == 8 || off[2] == 8 || off[3] == 8 || off[4] == 8)
        {
            continue;
        }
        // Its rocks that cover a few pixels from there, which are its first:
        // a stone under them is not seen, and is most of what there is.
        const float least = view.pixelsAtOne > 0.0f ? kPixels * away / view.pixelsAtOne : 0.0f;
        uint32_t rocks = 0;
        while (rocks < piece.rockCount && m_RockSize[piece.firstRock + rocks] >= least)
        {
            ++rocks;
        }
        if (rocks == 0)
        {
            continue;
        }
        const uint32_t count = m_RockEnd[piece.firstRock + rocks - 1] - piece.firstIndex;
        Deki3D::Submesh3D part;
        part.firstIndex = piece.firstIndex;
        part.indexCount = count;
        part.hasBounds = true;
        part.boundsMin = piece.low;
        part.boundsMax = piece.high;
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

const Deki3D::Material3D* RocksComponent::ProvideMaterials(uint16_t& outCount)
{
    outCount = 1;
    return &m_Material;
}

}  // namespace DekiTerrain
