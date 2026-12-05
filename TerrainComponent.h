#pragma once

#include "DekiTerrainAPI.h"
#include "TerrainAsset.h"
#include "TerrainGenerator.h"

#include "deki-2d/Sprite.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshSourceComponent.h"

#include <deki/assets/AssetRef.h>
#include <deki/reflection/Property.h>

namespace DekiTerrain
{

DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Terrain")
/// How much of the ground's fine detail the terrain's shader draws (its
/// uVariant). Each step up is one more read of an image for every pixel of
/// ground; the program made for a step has nothing of the steps above it.
enum class TerrainDetail : uint8_t
{
    Low = 0,     // the layers' colours and the shape map's light alone. The cheapest
    Medium = 1,  // and each layer's photo close by
    High = 2,    // and the photos' relief: their bumps catch the strongest light
};

DEKI_DESCRIPTION("Draws ground made in the editor: its heights, holes and painted layers, baked so nothing is made "
                 "when the scene starts. The Mesh on the same object draws it, with the Mesh's Shader.")
class DEKI_TERRAIN_API TerrainComponent : public Deki3D::MeshSourceComponent
{
public:
    DEKI_TOOLTIP("The terrain: a .terrain file, made and painted with this component's tools.")
    DEKI_EXPORT
    Deki::AssetRef<TerrainAsset> terrain;

    DEKI_TOOLTIP("How far, in pixels on the screen, the ground's outline may stray from its finest. The ground is "
                 "drawn in pieces, each as coarsely as this allows at its distance, and not at all off the screen; "
                 "its light and colours are the finest's at any distance. Higher draws fewer triangles.")
    DEKI_SLIDER(0.5, 16.0)
    DEKI_EXPORT
    float pixelError = 3.0f;

    DEKI_TOOLTIP("How much fine detail the ground is drawn with, where the Mesh's Shader is the terrain's. Low: its "
                 "layers' colours and light alone, the cheapest. Medium: each layer's photo close by, one image "
                 "read for every pixel of ground, two near an edge between layers. High: the photos' relief too, so their bumps catch the sun, "
                 "as bump mapping does: one more read.")
    DEKI_EXPORT
    TerrainDetail detail = TerrainDetail::Medium;

    DEKI_TOOLTIP("Mountains cast their shadows on the ground at any distance, where the sun or the moon is behind "
                 "them and the Mesh's Shader is the terrain's: one more image read for every pixel of ground. Off, "
                 "the ground is shadowed only as far as the sun's shadow maps reach.")
    DEKI_EXPORT
    bool mountainShadows = true;

    DEKI_GROUP("Shader")
    DEKI_TOOLTIP("A texture of your own for the Mesh's shader, as uTexture3. The terrain gives the shader uTexture1, "
                 "its shape map, uTexture2, its horizons, uTextureArray, each layer's photo, and each corner's "
                 "layers as f.data0 and f.data1, a share each.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> shaderTexture3;

    DEKI_GROUP("Shader")
    DEKI_TOOLTIP("A texture of your own for the Mesh's shader, as uTexture4.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> shaderTexture4;

    DEKI_GROUP("Shader")
    DEKI_TOOLTIP("A texture of your own for the Mesh's shader, as uTexture5.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> shaderTexture5;

    DEKI_GROUP("Shader")
    DEKI_TOOLTIP("A texture of your own for the Mesh's shader, as uTexture6.")
    DEKI_EXPORT
    Deki::AssetRef<Deki2D::Sprite> shaderTexture6;

    /// The height of the ground under a place in the object's own space, so
    /// trees, grass and the player can stand on it; 0 without a terrain.
    float HeightAt(float x, float z);

    // What else lies at a place, for whatever stands or grows on the ground:
    // a package of grass, a scattering of rocks, a game's own code. All in
    // the object's own space, read from what the terrain bakes for drawing.

    /// Which way the ground faces there, a unit long; up without a terrain.
    Deki::Vector3 NormalAt(float x, float z);
    /// The ground's colour there before the scene's light, 0 to 1 a channel.
    /// False, and mid grey, without a terrain.
    bool ColourAt(float x, float z, float rgb[3]);
    /// How much of each layer lies there: `count` shares adding up to 1.
    void LayersAt(float x, float z, float* shares, int32_t count);
    /// A mask painted on the terrain, by its name: where grass grows, where
    /// nothing is to stand, whatever its painter meant. -1 for none, which
    /// MaskAt reads as 0. Ask again when Revision changes.
    int32_t FindMask(const char* name);
    /// How much of `mask` is painted there, 0 to 1.
    float MaskAt(int32_t mask, float x, float z);
    /// Changes whenever the ground does: another terrain, or this one
    /// shaped or painted again in the editor. What was made from the ground
    /// is made again then. 0 without a terrain.
    uint32_t Revision();

    // What stands in the ground can have its foot drawn as the ground, so it
    // grows out of it: the foot's triangles drawn a second time with the
    // ground's own material, which lays the ground's layers on them from
    // above, each corner told what the ground is under it.

    /// The material the ground is drawn with as it is now, the tint, shading,
    /// shader and values of the Mesh beside the terrain on it, laid over
    /// what it is drawn on as a coat (deki-3d's Material3D::coat): for a mesh
    /// a source lays over its first (MeshSourceComponent::ProvideLaidOver).
    /// It shows as much of the ground as each corner's alpha says. False,
    /// and `out` as it was, without a terrain. Ask again each frame: its
    /// textures and the Mesh's values change.
    bool GroundCoat(Deki3D::Material3D& out);
    /// A corner of a mesh drawn with GroundCoat, `above` the ground at a
    /// place in the object's own space: the ground's uv, colour and layers
    /// there, and how far over it the corner is, so the ground's shader
    /// can lay its textures along the model's surface from where it meets
    /// the ground. That is kept where the last layer's share was (over
    /// kCoatAbove; the shader takes that share as what the others leave).
    /// Its position, its normal and its colour's alpha are the caller's:
    /// the normal that of what it lies on, as it is lit by it.
    void CoatCorner(float x, float z, float above, Deki3D::VertexPNTCD& corner);

    // The ground is drawn in squares, each at its own detail and not at all
    // off the screen. What stands on it is best kept in the same squares, a
    // batch each, so it is left out and simplified with the ground under it.

    /// How long the ground's side is, in the object's units: it lies from
    /// -Size() / 2 to Size() / 2 along x and z. 0 without a terrain.
    float Size();
    /// How many squares the ground has to a side; 0 without a terrain.
    int32_t SquaresAcross();

    /// Every piece at its finest.
    const Deki3D::Mesh3D* ProvideMesh() override;
    /// Each piece as coarse as Pixel Error allows where `view` sees it, and
    /// none that is off the screen.
    const Deki3D::Mesh3D* ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross) override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;
    /// Drawn after what stands on it, so its pixels they hide are not shaded.
    bool IsGround() const override { return true; }

    /// The triangles the last view drew, and the finest ground's, for a
    /// tool to show what the pieces save.
    uint32_t DrawnTriangles() const;
    uint32_t FinestTriangles() const;

#ifdef DEKI_EDITOR
    /// While a brush works on the terrain: draws `ground` (the editor's,
    /// kept alive by it) from its vertex colours, without the baked images,
    /// and again as it changes each time this is called. Null goes back to
    /// the terrain asset.
    void ShowEditing(const TerrainMesh* ground);
#endif

private:
    static constexpr int kExtraTextures = 4;

    /// Takes the terrain's mesh again when the asset changed.
    void Refresh();
    /// The terrain's images and the shader textures of its own, on the
    /// material.
    void RefreshTextures();
    /// Points each submesh at a piece, in m_Order, at its level in m_Levels.
    void PointPieces();
    /// Puts the pieces nearest `eye` first in m_Order. A GPU skips the
    /// pixels of ground already hidden by nearer ground drawn before it, so
    /// the hills behind cost far less than when drawn first.
    void OrderNearestFirst(const Deki::Vector3& eye);

    /// The ground drawn: the editor's while a brush works, else the asset's.
    const TerrainMesh* Ground() const;
    /// Points m_Mesh at `ground`'s buffers, its pieces at their finest.
    bool TakeGround(const TerrainMesh& ground);

    const TerrainAsset* m_Asset = nullptr;
    uint32_t m_AssetRevision = 0;
    const TerrainMesh* m_Editing = nullptr;
    Deki3D::Mesh3D m_Mesh;
    // One a piece, each pointed at the level it is drawn at.
    Deki::Buffer<Deki3D::Submesh3D> m_Pieces;
    Deki::Buffer<int8_t> m_Levels;
    // The order the pieces are drawn in: which piece each submesh is.
    Deki::Buffer<uint16_t> m_Order;
    // The ground's, and the same alpha tested by the holes for the pieces
    // that hold part of one, drawn after the rest.
    Deki3D::Material3D m_Materials[2];
    // The shader textures of its own, and the sprites they were made from.
    Deki3D::Texture3D m_Extra[kExtraTextures];
    const Deki2D::Sprite* m_ExtraFrom[kExtraTextures] = {};
};

}  // namespace DekiTerrain
