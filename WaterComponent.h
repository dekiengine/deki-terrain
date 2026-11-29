#pragma once

#include "DekiTerrainAPI.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshSourceComponent.h"
#include "deki-rendering/ShaderAsset.h"

#include <deki/Color.h>
#include <deki/assets/AssetRef.h>
#include <deki/providers/Buffer.h>
#include <deki/reflection/Property.h>

#include <cstdint>

namespace DekiTerrain
{

/// A sheet of water: a lake, a pond, the sea. It lies level at its object's
/// height, Size across, centred on it; put it where the ground dips below it
/// and the ground makes its shore. Put it on an object with a Mesh.
///
/// Its shader mirrors the scene more the lower the eye looks across it (the
/// frame before, so nothing is drawn twice), shows its own colour looking
/// down, ripples with the time and glints towards the sun. Over the scene's
/// Terrain it knows how deep it is: clear in the shallows, where the ground
/// shows through, its own colour in the deep, and foam where it laps the
/// shore. It is laid over the ground, which deki-3d draws first wherever the
/// two are in the hierarchy. It takes the scene's light, shadows, cloud shade and haze as
/// any lit mesh does. A board drawing in software draws it as a flat sheet
/// of its colour.
DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Water")
DEKI_DESCRIPTION("A level sheet of water that mirrors the scene and ripples, clear in the shallows with foam "
                 "along the shore: a lake, a pond, the sea. Put it on an object with a Mesh, at the height of "
                 "the water.")
class DEKI_TERRAIN_API WaterComponent : public Deki3D::MeshSourceComponent
{
public:
    WaterComponent();
    ~WaterComponent() override;

    DEKI_TOOLTIP("How wide the sheet is, in metres. It is level, centred on the object, at the object's height.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(1, 100000)
    DEKI_EXPORT
    float size = 500.0f;

    DEKI_TOOLTIP("The water's own colour in the deep, seen looking down into it. Over the shallows it is paler "
                 "and clear.")
    DEKI_EXPORT
    Deki::Color color = Deki::Color(22, 62, 92);

    DEKI_TOOLTIP("How deep the eye sees into it, in metres: the ground shows through water shallower than "
                 "this, as on a beach. Small for murky water, large for a clear lake.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(0.05f, 16)
    DEKI_EXPORT
    float clearDepth = 1.5f;

    DEKI_TOOLTIP("How rough the surface is: 0 a still mirror, 1 a breeze's ripples.")
    DEKI_SLIDER(0, 1)
    DEKI_EXPORT
    float ripples = 0.5f;

    DEKI_TOOLTIP("How long a ripple is, in metres.")
    DEKI_RANGE(0.1f, 100)
    DEKI_EXPORT
    float rippleSize = 3.0f;

    DEKI_TOOLTIP("How far away what the water mirrors is taken to be, in metres: the hills, trees and clouds "
                 "round it. It mirrors the picture on the screen, so nothing is drawn twice. 0: the sky's "
                 "colour alone.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(0, 100000)
    DEKI_EXPORT
    float mirrorDistance = 400.0f;

    DEKI_TOOLTIP("The shader that draws it: this package's shaders/water.shader, or your own copy.")
    DEKI_EXPORT
    Deki::AssetRef<DekiRendering::ShaderAsset> shader;

    const Deki3D::Mesh3D* ProvideMesh() override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;

private:
    /// Everything below, when what it is made from has changed. False when
    /// there is no memory for the sheet.
    bool Refresh();
    /// Sets the bounds of a sheet `across` metres wide.
    void Build(float across);
    /// Makes the sheet, a grid so the light and the haze worked out at its
    /// corners follow it into the distance, in its three parts: none over
    /// ground that stands above the water; the film at the water's edge,
    /// laid over the ground; the shallows, solid, where the bed shows as
    /// water.shader draws it; and the deep (deeper than `solidFrom` all over
    /// a cell), solid. False when there is no memory for it.
    bool BuildParts(float solidFrom);
    /// Makes the image of the ripples (water.shader's uTexture2), once.
    bool BuildWaves();
    /// Makes the image of how deep the water is over the scene's Terrain
    /// again when either has changed; none where there is no Terrain.
    void RefreshDepth();

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Submesh3D m_Parts[3];
    Deki3D::Material3D m_Materials[3];
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    Deki::Buffer<uint16_t> m_Indices;
    Deki::Buffer<uint16_t> m_CornerAt;  // while a part is made: where each corner of the grid is in it
    Deki::Buffer<int8_t> m_CellPart;    // while the parts are made: each cell's, -1 for none
    float m_Built = 0.0f;
    // How deep the water is across the Terrain (water.shader's uTexture1),
    // laid as the ground map is, so one place on the ground reads both.
    Deki3D::Texture3D m_Depth;
    // The bed's colour for a Terrain without a ground map: sand, one texel.
    Deki3D::Texture3D m_Sand;
    // The Terrain's size, and where the sheet's middle is from the ground's;
    // a size of 0 with no Terrain.
    float m_GroundSize = 0.0f;
    float m_GroundX = 0.0f;
    float m_GroundZ = 0.0f;
    Deki::Buffer<uint8_t> m_DepthPixels;
    uint64_t m_DepthOf = 0;  // what it was made from; 0 for nothing
    uint64_t m_PartsOf = 0;  // what the parts were made from; 0 for nothing
    // The ripples: which way the surface tilts (red and green), what breaks
    // the foam up along the shore (blue) and where a breeze ruffles it
    // (alpha). It repeats; the shader reads it at two sizes, turned, so the
    // eye finds no repeat.
    Deki3D::Texture3D m_Waves;
    Deki::Buffer<uint8_t> m_WavePixels;
};

}  // namespace DekiTerrain
