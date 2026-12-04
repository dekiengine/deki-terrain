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

/// How the water looks.
enum class WaterStyle : uint8_t
{
    Natural = 0,   // as light and depth make it: the bed fading into the deep, a clear mirror
    Stylized = 1,  // painted: a soft fade of colour by depth, a softer mirror, white ripple streaks and foam lines
};

/// What the water reflects.
enum class WaterReflection : uint8_t
{
    Mirror = 0,  // the scene drawn once more for it, as a level mirror shows it: right from any angle
    Screen = 1,  // read from the frame already drawn: no second drawing, only what is on the screen
    Off = 2,     // nothing drawn for it: a painted sky and a darker band under the far shore
    Probe = 3,   // the scene round the water, drawn small now and then: one read a pixel, from any angle
    None = 4,    // nothing, not even the sun: only its own colour, the cheapest
};

/// A sheet of water: a lake, a pond, the sea. It lies level at its object's
/// height, Size across, centred on it; put it where the ground dips below it
/// and the ground makes its shore. Put it on an object with a Mesh.
///
/// Its shader mirrors the scene more the lower the eye looks across it (the
/// scene's mirror image, which deki-3d draws for it), shows its own colour
/// looking down, ripples with the time and glints towards the sun. Over the scene's Terrain it knows how
/// deep it is: clear in the shallows, where the ground shows through, its
/// own colour in the deep, and a faint line of foam where it laps the shore.
/// It draws the bed under it itself and is solid; only a film at its very
/// edge is laid over the ground. It takes the scene's light and haze as any
/// lit mesh does, darker in the shade of clouds and in shadow. A board drawing in software draws
/// it as a flat sheet of its colour.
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

    DEKI_TOOLTIP("What it reflects. Mirror: the hills, trees and clouds round it, right from any angle; the scene "
                 "is drawn once more for it, small, which on a small GPU can cost as much as the scene. Screen: "
                 "read from the frame already drawn, as most games do, for next to nothing: only what is on the "
                 "screen, the sky's colour where nothing is, and what stands right at the water a little off. "
                 "Off: nothing drawn for it, for nothing: a painted sky, a darker band under the far shore and more of "
                 "its own deep colour. Probe: the scene round the water, drawn small now and then from "
                 "above its middle, for one read a pixel: from any angle, though what stands near the "
                 "water does not line up with it exactly and the trees do not sway in it. None: nothing, not even "
                 "the sun's glint: only its own colour and the bed through it, the cheapest of all.")
    DEKI_EXPORT
    WaterReflection reflection = WaterReflection::Mirror;

    DEKI_TOOLTIP("The shade of clouds and the shadows of hills and trees darken its own colour and foam, and no "
                 "sun glints in them; what it mirrors keeps its own light. Off costs a third less on a small GPU.")
    DEKI_EXPORT
    bool shadows = true;

    DEKI_TOOLTIP("How it looks. Natural: the bed fades into the deep and it mirrors clearly. Stylized: a soft fade "
                 "of colour from the shore to the deep, a softer mirror, white streaks on the ripples, sharp "
                 "sparkles and a white line of foam along the shore, as in a painted game. Both cost the same.")
    DEKI_EXPORT
    WaterStyle style = WaterStyle::Natural;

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
    /// corners follow it into the distance, fine over the ground and
    /// doubling off it (WaterGrid.h), in its three parts: none over
    /// ground that stands above the water; the film at the water's edge,
    /// laid over the ground; the shallows, solid, where the bed shows as
    /// water.shader draws it; and the deep (deeper than `solidFrom` all over
    /// a cell), solid. False when there is no memory for it.
    bool BuildParts(float solidFrom);
    /// Makes the image of the ripples (water.shader's uTexture2), once.
    bool BuildWaves();
    /// Makes the image of the bed under the water, the scene's Terrain,
    /// again when either has changed; none where there is no Terrain.
    void RefreshBed();

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Submesh3D m_Parts[3];
    Deki3D::Material3D m_Materials[3];
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    Deki::Buffer<uint16_t> m_Indices;
    Deki::Buffer<uint16_t> m_CornerAt;  // while a part is made: where each corner of the grid is in it
    Deki::Buffer<int8_t> m_CellPart;    // while the parts are made: each cell's, -1 for none
    Deki::Buffer<float> m_Lines;        // while the parts are made: the grid's lines across, then down (WaterGrid.h)
    float m_Built = 0.0f;
    // The bed across the Terrain (water.shader's uTexture1): the ground's
    // colour, and how deep the water is over it. One image, so the shader
    // reads both at once.
    Deki3D::Texture3D m_Bed;
    // The Terrain's size, and where the sheet's middle is from the ground's;
    // a size of 0 with no Terrain.
    float m_GroundSize = 0.0f;
    float m_GroundX = 0.0f;
    float m_GroundZ = 0.0f;
    Deki::Buffer<uint8_t> m_BedPixels;
    uint64_t m_BedOf = 0;    // what it was made from; 0 for nothing
    uint64_t m_PartsOf = 0;  // what the parts were made from; 0 for nothing
    // The ripples: which way the surface tilts (red and green), the net of
    // light they gather on the bed (blue), and where a breeze ruffles it
    // (alpha). It repeats; the shader reads it at two sizes, turned, so the
    // eye finds no repeat.
    Deki3D::Texture3D m_Waves;
    Deki::Buffer<uint8_t> m_WavePixels;
};

}  // namespace DekiTerrain
