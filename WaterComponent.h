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
/// shore. It is laid over the ground, so it belongs after the Terrain in the
/// hierarchy. It takes the scene's light, shadows, cloud shade and haze as
/// any lit mesh does. A board drawing in software draws it as a flat sheet
/// of its colour.
DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Water")
DEKI_DESCRIPTION("A level sheet of water that mirrors the scene and ripples, clear in the shallows with foam "
                 "along the shore: a lake, a pond, the sea. Put it on an object with a Mesh, at the height of "
                 "the water, after the Terrain in the hierarchy.")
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
    /// Makes the sheet `across` metres wide: a grid, so the light and the
    /// haze worked out at its corners follow it into the distance.
    bool Build(float across);
    /// Makes the image of how deep the water is over the scene's Terrain
    /// again when either has changed; none where there is no Terrain.
    void RefreshDepth();

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Submesh3D m_Part;
    Deki3D::Material3D m_Material;
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    Deki::Buffer<uint16_t> m_Indices;
    float m_Built = 0.0f;
    // How deep the water is across the sheet (water.shader's uTexture1).
    Deki3D::Texture3D m_Depth;
    Deki::Buffer<uint8_t> m_DepthPixels;
    uint64_t m_DepthOf = 0;  // what it was made from; 0 for nothing
};

}  // namespace DekiTerrain
