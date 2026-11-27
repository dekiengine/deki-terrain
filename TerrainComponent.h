#pragma once

#include "DekiTerrainAPI.h"
#include "TerrainGenerator.h"
#include "TerrainTextures.h"

#include "deki-2d/Sprite.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshSourceComponent.h"

#include <deki/Color.h>
#include <deki/assets/AssetRef.h>
#include <deki/reflection/Property.h>

namespace DekiTerrain
{

DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Terrain")
DEKI_DESCRIPTION("Makes ground: mountains and valleys worn by water, coloured grass, rock, snow and sand. The "
                 "Mesh on the same object draws it.")
class DEKI_TERRAIN_API TerrainComponent : public Deki3D::MeshSourceComponent
{
public:
    DEKI_TOOLTIP("Another number, other ground of the same kind.")
    DEKI_EXPORT
    int32_t seed = 7;

    DEKI_TOOLTIP("How wide the ground is on each side, in the object's own units.")
    DEKI_EXPORT
    float size = 512.0f;

    DEKI_TOOLTIP("From the lowest ground to the highest, in the object's own units.")
    DEKI_EXPORT
    float height = 80.0f;

    DEKI_TOOLTIP("Heights to a side, made one more than a power of two: 65, 129, 257 or 513. More is finer ground and "
                 "takes longer to make when the scene loads; what is drawn follows Pixel Error, not this.")
    DEKI_RANGE(33, 513)
    DEKI_EXPORT
    int32_t resolution = 257;

    DEKI_TOOLTIP("How far, in pixels on the screen, the ground's outline may stray from its finest. The ground is "
                 "drawn in pieces, each as coarsely as this allows at its distance, and not at all off the screen; "
                 "its light and colours are the finest's at any distance. Higher draws fewer triangles.")
    DEKI_SLIDER(0.5, 16.0)
    DEKI_EXPORT
    float pixelError = 3.0f;

    DEKI_GROUP("Shape")
    DEKI_TOOLTIP("How much of the ground is sharp ranges; the rest is rolling hills.")
    DEKI_SLIDER(0.0, 1.0)
    DEKI_EXPORT
    float mountains = 0.7f;

    DEKI_GROUP("Shape")
    DEKI_TOOLTIP("About how many ranges across the ground.")
    DEKI_SLIDER(0.5, 12.0)
    DEKI_EXPORT
    float features = 2.0f;

    DEKI_GROUP("Shape")
    DEKI_TOOLTIP("How far the ranges bend and twist.")
    DEKI_SLIDER(0.0, 2.0)
    DEKI_EXPORT
    float warp = 0.55f;

    DEKI_GROUP("Shape")
    DEKI_TOOLTIP("How much water wears the ground: gullies down the slopes, flat valley floors. 0 leaves it "
                 "as it rose.")
    DEKI_SLIDER(0.0, 3.0)
    DEKI_EXPORT
    float erosion = 1.0f;

    DEKI_GROUP("Shape")
    DEKI_TOOLTIP("How far each drop of water runs: longer cuts longer gullies.")
    DEKI_RANGE(1, 256)
    DEKI_EXPORT
    int32_t erodeSteps = 64;

    DEKI_GROUP("Colours")
    DEKI_TOOLTIP("Of the height, where snow lies above. 0: no snow.")
    DEKI_SLIDER(0.0, 1.0)
    DEKI_EXPORT
    float snowLine = 0.62f;

    DEKI_GROUP("Colours")
    DEKI_TOOLTIP("Of the height, where sand lies below. 0: no sand.")
    DEKI_SLIDER(0.0, 0.5)
    DEKI_EXPORT
    float shoreLine = 0.0f;

    DEKI_GROUP("Colours")
    DEKI_EXPORT
    Deki::Color grass = Deki::Color(92, 150, 62);

    DEKI_GROUP("Colours")
    DEKI_TOOLTIP("Where the ground is steep.")
    DEKI_EXPORT
    Deki::Color rock = Deki::Color(120, 108, 96);

    DEKI_GROUP("Colours")
    DEKI_EXPORT
    Deki::Color snow = Deki::Color(236, 240, 244);

    DEKI_GROUP("Colours")
    DEKI_EXPORT
    Deki::Color sand = Deki::Color(196, 178, 132);

    DEKI_GROUP("Textures")
    DEKI_TOOLTIP("A photo of grass, tiled over the ground. The four textures are drawn by the terrain shader "
                 "(deki-terrain's assets/shaders/terrain.shader) set as the Mesh's Shader; without it the ground keeps "
                 "the colours above.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> grassTexture;

    DEKI_GROUP("Textures")
    DEKI_TOOLTIP("Bare earth, in patches through the grass.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> dirtTexture;

    DEKI_GROUP("Textures")
    DEKI_TOOLTIP("Rock, where the ground is steep. It is laid on from the side, so cliffs are not stretched.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> rockTexture;

    DEKI_GROUP("Textures")
    DEKI_TOOLTIP("Snow, above the snow line.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> snowTexture;

    /// The numbers the ground is made from now.
    TerrainSpec Spec() const;

    /// The height of the ground under a place in the object's own space, so
    /// trees, grass and the player can stand on it.
    float HeightAt(float x, float z);

    /// Every piece at its finest.
    const Deki3D::Mesh3D* ProvideMesh() override;
    /// Each piece as coarse as Pixel Error allows where `view` sees it, and
    /// none that is off the screen.
    const Deki3D::Mesh3D* ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross) override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;

    /// The triangles the last view drew, and the finest ground's, for a
    /// tool to show what the pieces save.
    uint32_t DrawnTriangles() const;
    uint32_t FinestTriangles() const;

private:
    /// Makes the ground again when a number changed since it was last made.
    void Refresh();
    /// Makes the terrain shader's images (TerrainTextures.h): each photo once
    /// it has loaded, and again when it changes; the ground map once they
    /// all have, and again when the ground or a photo changes. The ground
    /// keeps its vertex colours while one is missing or the Mesh has no
    /// shader to draw them.
    void RefreshTextures();
    /// Points each submesh at a piece, in m_Order, at its level in m_Levels.
    void PointPieces();
    /// Puts the pieces nearest `eye` first in m_Order. A GPU skips the
    /// pixels of ground already hidden by nearer ground drawn before it, so
    /// the hills behind cost far less than when drawn first.
    void OrderNearestFirst(const Deki::Vector3& eye);

    TerrainSpec m_MadeSpec;
    bool m_Made = false;
    TerrainHeights m_Heights;
    TerrainMesh m_Ground;
    Deki3D::Mesh3D m_Mesh;
    // One a piece, each pointed at the level it is drawn at.
    Deki::Buffer<Deki3D::Submesh3D> m_Pieces;
    Deki::Buffer<int8_t> m_Levels;
    // The order the pieces are drawn in: which piece each submesh is.
    Deki::Buffer<uint16_t> m_Order;
    Deki3D::Material3D m_Material;
    // The photos the images were made from, and the ground's revision and
    // bare earth the map was, to see when one changes.
    const uint8_t* m_PhotoPixels[kGroundLayers] = {};
    uint32_t m_MapGround = 0;
    float m_MapBareEarth = 0.0f;
    GroundPhoto m_Photos[kGroundLayers];
    Deki::Buffer<uint8_t> m_GrainPixels;
    Deki3D::Texture3D m_Grain;
    Deki::Buffer<uint8_t> m_MapPixels;
    Deki3D::Texture3D m_Map;
};

}  // namespace DekiTerrain
