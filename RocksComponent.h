#pragma once

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshSourceComponent.h"

#include <deki/Color.h>
#include <deki/providers/Buffer.h>
#include <deki/reflection/Property.h>

#include <cstdint>
#include <vector>

namespace DekiTerrain
{

/// Boulders and stones lying on the scene's Terrain: most on steep ground
/// and at its foot, as scree lies, some anywhere, a few along a shore. Put it
/// on an object with a Mesh, at the scene's origin, unturned.
///
/// The rocks are made once, from a few numbers, into one mesh in pieces a
/// square of ground each: a piece out of sight or past Distance is not drawn,
/// and of one that is, only the rocks large enough to cover a few pixels
/// from there, so a far piece draws its boulders alone and a small picture
/// (a handheld's screen, water's mirror image) fewer than a large one. They are plain lit meshes in
/// their corners' colours, so they take the scene's light, shadows, weather
/// and haze, show in water's mirror image, and cost a GPU no image to draw.
DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Rocks")
DEKI_DESCRIPTION("Scatters boulders and stones over the scene's Terrain: most on steep ground and at its foot, some "
                 "anywhere, a few along a shore. Put it on an object with a Mesh.")
class DEKI_TERRAIN_API RocksComponent : public Deki3D::MeshSourceComponent
{
public:
    RocksComponent();
    ~RocksComponent() override;

    DEKI_TOOLTIP("How many rocks lie on a hectare (100 by 100 metres) of the ground they keep to, at most. Each is "
                 "20 to 80 triangles, and is drawn only while it covers a few pixels.")
    DEKI_RANGE(0, 400)
    DEKI_EXPORT
    float amount = 60.0f;

    DEKI_TOOLTIP("How large the largest boulders are, in metres across. Most rocks are much smaller.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(0.1f, 30)
    DEKI_EXPORT
    float largest = 2.6f;

    DEKI_TOOLTIP("How small the smallest stones are, in metres across.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(0.05f, 10)
    DEKI_EXPORT
    float smallest = 0.3f;

    DEKI_TOOLTIP("How much the rocks keep to steep ground and its foot, as scree lies under a cliff: 0 spreads them "
                 "evenly, 1 leaves level ground nearly bare.")
    DEKI_SLIDER(0, 1)
    DEKI_EXPORT
    float scree = 0.75f;

    DEKI_TOOLTIP("The rocks' colour. Each is a little lighter or darker, and darker underneath.")
    DEKI_EXPORT
    Deki::Color color = Deki::Color(168, 158, 144);

    DEKI_TOOLTIP("The farthest any rock is drawn, in metres. Nearer than that each is drawn while it covers a "
                 "few pixels, so stones go first and boulders last.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(10, 20000)
    DEKI_EXPORT
    float distance = 420.0f;

    DEKI_TOOLTIP("Another number, other rocks in other places.")
    DEKI_EXPORT
    int32_t seed = 1;

    const Deki3D::Mesh3D* ProvideMesh() override;
    const Deki3D::Mesh3D* ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross) override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;

private:
    /// Makes the rocks again when what they are made from has changed. False
    /// while there are none: no Terrain, none asked for, no memory.
    bool Refresh();

    // A square of ground's rocks: where they are in the indices, the large
    // ones first, and the box round them.
    struct Piece
    {
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
        uint32_t firstRock = 0;  // in m_RockSize and m_RockEnd
        uint32_t rockCount = 0;
        Deki::Vector3 low;
        Deki::Vector3 high;
    };

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Mesh3D m_SeenMesh;
    Deki3D::Material3D m_Material;
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    Deki::Buffer<uint32_t> m_Indices;
    std::vector<Piece> m_Pieces;
    // Each rock's size and where its indices end, piece after piece, a
    // piece's largest first: how many of a piece's rocks a view draws.
    std::vector<float> m_RockSize;
    std::vector<uint32_t> m_RockEnd;
    std::vector<Deki3D::Submesh3D> m_All;   // every piece, whole
    std::vector<Deki3D::Submesh3D> m_Seen;  // what the last view draws
    uint64_t m_MadeOf = 0;                  // what they were made from; 0 for nothing
};

}  // namespace DekiTerrain
