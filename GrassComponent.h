#pragma once

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshSourceComponent.h"
#include "deki-rendering/ShaderAsset.h"

#include <deki/assets/AssetRef.h>
#include <deki/providers/Buffer.h>
#include <deki/reflection/Property.h>

#include <cstdint>
#include <vector>

namespace DekiTerrain
{

/// Grass round the eye on the scene's Terrain: tufts of blades wherever the
/// ground is green, made as the eye comes near and let go as it leaves. Put
/// it on an object with a Mesh, at the scene's origin, unturned.
///
/// Each blade is one triangle in the ground's own colour there, darker at
/// its root and lighter at its tip, so the grass grows out of the ground it
/// stands on and ends, with distance, in the ground's colour and not at an
/// edge. It is one lit mesh with no image to read: a pixel of it costs less
/// than the ground it hides. What it costs is triangles, which Distance and
/// Density set; fewer are drawn the farther a square of it is.
DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Grass")
DEKI_DESCRIPTION("Grows grass round the camera wherever the scene's Terrain is green: tufts of blades in the ground's "
                 "own colour, swaying in the wind. Put it on an object with a Mesh.")
class DEKI_TERRAIN_API GrassComponent : public Deki3D::MeshSourceComponent
{
public:
    GrassComponent();
    ~GrassComponent() override;

    DEKI_TOOLTIP("How far from the camera grass grows, in metres. It thins out towards there. The triangles drawn go "
                 "up with its square.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(4, 60)
    DEKI_EXPORT
    float distance = 14.0f;

    DEKI_TOOLTIP("How many tufts stand on a square metre near the camera. A tuft is four blades, a triangle each: "
                 "a square metre at 10 is 40 triangles.")
    DEKI_RANGE(0.5f, 30)
    DEKI_EXPORT
    float density = 14.0f;

    DEKI_TOOLTIP("How tall the grass is, in metres. Each blade is a little taller or shorter.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(0.05f, 2)
    DEKI_EXPORT
    float height = 0.3f;

    DEKI_TOOLTIP("How far the wind bends the blades' tips, 0 for still grass.")
    DEKI_SLIDER(0, 1)
    DEKI_EXPORT
    float wind = 0.5f;

    DEKI_TOOLTIP("The shader that sways it: this package's shaders/grass.shader, or your own copy.")
    DEKI_EXPORT
    Deki::AssetRef<DekiRendering::ShaderAsset> shader;

    const Deki3D::Mesh3D* ProvideMesh() override;
    const Deki3D::Mesh3D* ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross) override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;

private:
    /// Makes the squares of grass round (x, z) of the Rocks' own space that
    /// are not made yet, in the places of those now too far. False without a
    /// Terrain or memory.
    bool GrowRound(float x, float z);
    /// Fills square (cx, cz)'s place in the mesh with its tufts.
    void Grow(int slot, int cx, int cz);

    // A square of ground's grass: which square, and how many of its tufts
    // grew (the rest of its place is empty triangles).
    struct Square
    {
        int cx = 0;
        int cz = 0;
        bool grown = false;
        uint32_t tufts = 0;
        float lowY = 0.0f;
        float highY = 0.0f;
    };

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Mesh3D m_SeenMesh;
    Deki3D::Material3D m_Material;
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    Deki::Buffer<uint32_t> m_Indices;
    std::vector<Square> m_Squares;
    std::vector<Deki3D::Submesh3D> m_Seen;
    Deki3D::Submesh3D m_Whole;
    int m_Side = 0;         // squares to a side of what is kept
    uint32_t m_Room = 0;    // tufts a square has room for
    uint64_t m_MadeOf = 0;  // what the squares were made from; 0 for nothing
    float m_GrownX = 0.0f;  // where GrowRound last grew round
    float m_GrownZ = 0.0f;
    bool m_Grown = false;
};

}  // namespace DekiTerrain
