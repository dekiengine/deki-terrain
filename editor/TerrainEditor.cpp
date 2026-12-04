// Terrains in the editor: the .terrain asset type and its bake, the
// Terrain's Inspector with its brushes, and the `terrain_create` tool.
//
// The brushes work in the Scene view's 3D view: the Terrain selected and a
// brush chosen in its Inspector, a press over the ground starts a stroke.
// While it lasts the terrain is drawn from a mesh the stroke changes as it
// goes, coloured from its corners; when it ends the file is saved and baked,
// the whole stroke one step of Undo.
//
// Another package's brush (TerrainBrush.h) has its button in the same row:
// the Terrain finds the ground under the mouse and the brush does the rest.
//
// A .terrain file is what is authored (TerrainSource.h). The editor bakes it
// into what a game loads (TerrainAsset.h): into the asset cache for the
// editor's own views, and per target when a build is exported. Its layers'
// photos are part of what it is baked from, so changing one bakes it again.
#ifdef DEKI_EDITOR

#include "TerrainBrush.h"
#include "TerrainHeightmap.h"
#include "TerrainSource.h"

#include "../TerrainAsset.h"
#include "../TerrainComponent.h"

#include <deki-editor/AssetDatabase.h>
#include <deki-editor/AssetPicker.h>
#include <deki-editor/AssetPipeline.h>
#include <deki-editor/AssetTypeRegistry.h>
#include <deki-editor/CliTool.h>
#include <deki-editor/Command.h>
#include <deki-editor/CommandHistory.h>
#include <deki-editor/CustomEditor.h>
#include <deki-editor/EditorApplication.h>
#include <deki-editor/EditorExtension.h>
#include <deki-editor/EditorRegistry.h>
#include <deki-editor/EditorUI.h>
#include <deki-editor/Localization.h>
#include <deki-editor/Paths.h>
#include <deki-editor/SceneView.h>
#include <deki-editor/TextureImporter.h>
#include <deki/LogSystem.h>
#include <deki/Object.h>
#include <deki/assets/AssetManager.h>

#include "deki-3d/Math3D.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace DekiEditor
{

namespace
{

/// The brushes other packages added, in the order they came.
std::vector<TerrainBrush*>& OtherBrushes()
{
    static std::vector<TerrainBrush*> s_Brushes;
    return s_Brushes;
}

}  // namespace

void AddTerrainBrush(TerrainBrush* brush)
{
    if (brush && std::find(OtherBrushes().begin(), OtherBrushes().end(), brush) == OtherBrushes().end())
    {
        OtherBrushes().push_back(brush);
    }
}

void RemoveTerrainBrush(TerrainBrush* brush)
{
    std::erase(OtherBrushes(), brush);
}

namespace
{

using json = nlohmann::json;
namespace fs = std::filesystem;
using namespace DekiTerrain;

class TerrainAssetType : public AssetTypeEditor
{
public:
    const char* GetTypeName() const override { return TerrainAsset::kAssetTypeName; }
    const char* GetDisplayName() const override { return TrMark("Terrain"); }
    std::vector<std::string> GetExtensions() const override { return { ".terrain" }; }
};

REGISTER_EDITOR(TerrainAssetType)

bool ReadBytes(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool WriteBytes(const std::string& path, const uint8_t* data, size_t size)
{
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(out);
}

bool LoadSource(const std::string& absolutePath, TerrainSource& out, std::string& error)
{
    std::vector<uint8_t> bytes;
    if (!ReadBytes(absolutePath, bytes))
    {
        error = "cannot read " + absolutePath;
        return false;
    }
    return DecodeTerrainSource(bytes.data(), bytes.size(), out, error);
}

/// The absolute path of the asset with `guid`, or empty. While the editor
/// is still finding the project's assets (a terrain baked as it opens), from
/// the sidecar beside the asset, which holds its GUID.
std::string PathOf(const std::string& projectPath, const std::string& guid)
{
    if (guid.empty())
    {
        return {};
    }
    const std::string relative = AssetDatabase::GUIDToAssetPath(guid);
    if (!relative.empty())
    {
        return (fs::path(projectPath) / relative).string();
    }
    std::error_code ec;
    for (const char* root : { "assets", "packages" })
    {
        for (auto it = fs::recursive_directory_iterator(fs::path(projectPath) / root, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        {
            const fs::path& sidecar = it->path();
            if (sidecar.extension() != ".data" || !it->is_regular_file(ec))
            {
                continue;
            }
            std::ifstream in(sidecar);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (text.find(guid) != std::string::npos)
            {
                fs::path asset = sidecar;
                asset.replace_extension();
                if (fs::exists(asset, ec))
                {
                    return asset.string();
                }
            }
        }
    }
    return {};
}

/// The layers' photos as their image files hold them: the bake reads them
/// from the source, so it needs nothing loaded.
struct Photos
{
    std::vector<DecodedImage> decoded;
    std::vector<GroundImage> images;
};

Photos LoadPhotos(const TerrainSource& source, const std::string& projectPath)
{
    Photos photos;
    photos.decoded.resize(source.layers.size());
    photos.images.resize(source.layers.size());
    for (size_t i = 0; i < source.layers.size(); ++i)
    {
        const std::string path = PathOf(projectPath, source.layers[i].texture);
        if (!path.empty() && DecodeImageFile(path, photos.decoded[i]))
        {
            photos.images[i].pixels = photos.decoded[i].rgba.data();
            photos.images[i].width = photos.decoded[i].width;
            photos.images[i].height = photos.decoded[i].height;
            photos.images[i].format = Deki3D::TexelFormat::RGBA8888;
        }
    }
    return photos;
}

/// Bakes the .terrain at `sourcePath` into what a game loads, at `outPath`.
bool BakeFile(const std::string& sourcePath, const std::string& projectPath, const std::string& outPath,
              std::string& error)
{
    TerrainSource source;
    if (!LoadSource(sourcePath, source, error))
    {
        return false;
    }
    const Photos photos = LoadPhotos(source, projectPath);
    TerrainAsset baked;
    if (!BakeTerrain(source, photos.images.data(), baked))
    {
        error = "the terrain could not be baked";
        return false;
    }
    Deki::Buffer<uint8_t> bytes;
    if (!baked.Encode(bytes) || !WriteBytes(outPath, bytes.Data(), bytes.Count()))
    {
        error = "the baked terrain could not be written";
        return false;
    }
    return true;
}

/// Saves `source` at `relative` in the project and has the editor bake it
/// and show it again.
bool SaveSource(const std::string& projectPath, const std::string& relative, const TerrainSource& source)
{
    std::vector<uint8_t> bytes;
    if (!EncodeTerrainSource(source, bytes) ||
        !WriteBytes((fs::path(projectPath) / relative).string(), bytes.data(), bytes.size()))
    {
        DEKI_LOG_ERROR("deki-terrain: %s could not be saved", relative.c_str());
        return false;
    }
    AssetDatabase::ImportAsset(relative);
    EditorApplication::Get().RequestAssetInvalidation();
    if (Deki::AssetManager* assets = Deki::AssetManager::Get())
    {
        assets->AdvanceEpoch();
    }
    return true;
}

/// One change to a .terrain file, as its bytes before and after: undone by
/// writing the old ones back.
class TerrainFileCommand : public Command
{
public:
    TerrainFileCommand(std::string description, std::string projectPath, std::string relative,
                       std::vector<uint8_t> before, std::vector<uint8_t> after)
        : m_Description(std::move(description)),
          m_ProjectPath(std::move(projectPath)),
          m_Relative(std::move(relative)),
          m_Before(std::move(before)),
          m_After(std::move(after))
    {
    }

    std::string GetDescription() const override { return m_Description; }
    void Execute() override { Write(m_After); }
    void Undo() override { Write(m_Before); }

private:
    void Write(const std::vector<uint8_t>& bytes) const
    {
        TerrainSource source;
        std::string error;
        if (DecodeTerrainSource(bytes.data(), bytes.size(), source, error))
        {
            SaveSource(m_ProjectPath, m_Relative, source);
        }
    }

    std::string m_Description;
    std::string m_ProjectPath;
    std::string m_Relative;
    std::vector<uint8_t> m_Before;
    std::vector<uint8_t> m_After;
};

/// Records `after` as an undoable change of the file at `relative`, whose
/// bytes were `before`, and saves it.
void Change(const char* description, const std::string& projectPath, const std::string& relative,
            const std::vector<uint8_t>& before, const TerrainSource& after)
{
    std::vector<uint8_t> bytes;
    if (!EncodeTerrainSource(after, bytes))
    {
        return;
    }
    CommandHistory::Instance().Execute(
        std::make_unique<TerrainFileCommand>(description, projectPath, relative, before, std::move(bytes)));
}

/// A new terrain: `source`'s numbers, generated and laid by its rules.
bool MakeNew(TerrainSource& source)
{
    source.Reset(0.0f);
    return GenerateTerrainHeights(source) && PaintTerrainByRules(source);
}

/// A free name for a new terrain under assets/terrains.
std::string NewTerrainPath(const std::string& projectPath, const std::string& name)
{
    std::string base;
    for (char c : name)
    {
        base += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') ? c : '_';
    }
    if (base.empty())
    {
        base = "terrain";
    }
    for (int n = 0;; ++n)
    {
        const std::string relative = "assets/terrains/" + base + (n == 0 ? "" : "-" + std::to_string(n)) + ".terrain";
        if (!fs::exists(fs::path(projectPath) / relative))
        {
            return relative;
        }
    }
}

// ---------------------------------------------------------------------------
// Where the brush is
// ---------------------------------------------------------------------------

/// The object's world transform, as deki-3d draws it.
Deki::Mat4 ModelOf(const Deki::Object& obj)
{
    return Deki3D::Compose(obj.GetWorldX(), obj.GetWorldY(), obj.GetWorldZ(), obj.GetWorldRotationX(),
                           obj.GetWorldRotationY(), obj.GetWorldRotation(), obj.GetWorldScaleX(), obj.GetWorldScaleY(),
                           obj.GetWorldScaleZ());
}

/// `place` in the object's own space: unmoved, unturned and unscaled.
Deki::Vector3 ToObject(const Deki::Object& obj, const Deki::Vector3& place)
{
    const Deki::Vector3 origin(obj.GetWorldX(), obj.GetWorldY(), obj.GetWorldZ());
    const Deki::Mat4 rotation =
        Deki3D::Mul(Deki3D::RotateZ(obj.GetWorldRotation()),
                    Deki3D::Mul(Deki3D::RotateY(obj.GetWorldRotationY()), Deki3D::RotateX(obj.GetWorldRotationX())));
    const Deki::Vector3 offset = place - origin;
    const auto along = [&](const Deki::Vector3& axis, float scale)
    {
        const float length = offset.Dot(Deki3D::TransformDirection(rotation, axis));
        return std::fabs(scale) > 1e-6f ? length / scale : length;
    };
    return Deki::Vector3(along(Deki::Vector3(1.0f, 0.0f, 0.0f), obj.GetWorldScaleX()),
                         along(Deki::Vector3(0.0f, 1.0f, 0.0f), obj.GetWorldScaleY()),
                         along(Deki::Vector3(0.0f, 0.0f, 1.0f), obj.GetWorldScaleZ()));
}

/// Where the ray from `origin` along `direction` (the object's own space)
/// first meets the ground of `heights`. False when it misses.
bool HitGround(const TerrainHeights& heights, const Deki::Vector3& origin, const Deki::Vector3& direction,
               Deki::Vector3& hit)
{
    if (heights.resolution < 2)
    {
        return false;
    }
    const float half = heights.size * 0.5f;
    const float step = heights.size / static_cast<float>(heights.resolution - 1) * 0.5f;
    const auto above = [&](float t)
    {
        const Deki::Vector3 p = origin + direction * t;
        return p.y - heights.Sample(p.x, p.z);
    };
    const auto inside = [&](float t)
    {
        const Deki::Vector3 p = origin + direction * t;
        return p.x >= -half && p.x <= half && p.z >= -half && p.z <= half;
    };
    const float reach = heights.size * 8.0f + origin.Length();
    float last = 0.0f;
    bool lastInside = inside(0.0f);
    float lastAbove = lastInside ? above(0.0f) : 1.0f;
    for (float t = step; t < reach; t += step)
    {
        const bool in = inside(t);
        if (in)
        {
            const float now = above(t);
            if (lastInside && now <= 0.0f && lastAbove > 0.0f)
            {
                float lo = last, hi = t;
                for (int i = 0; i < 12; ++i)
                {
                    const float mid = (lo + hi) * 0.5f;
                    (above(mid) > 0.0f ? lo : hi) = mid;
                }
                hit = origin + direction * hi;
                return true;
            }
            lastAbove = now;
        }
        last = t;
        lastInside = in;
    }
    return false;
}

// ---------------------------------------------------------------------------
// The Inspector
// ---------------------------------------------------------------------------

class TerrainCustomEditor : public CustomEditor
{
public:
    const char* GetComponentName() const override { return "TerrainComponent"; }

    bool WantsInspectorOverride(Deki::Component*) override { return true; }

    void OnInspectorGUI(Deki::Component* comp) override
    {
        auto* component = static_cast<TerrainComponent*>(comp);
        Deki::Object* object = component ? component->GetOwner() : nullptr;
        if (!object)
        {
            return;
        }
        auto& ui = EditorUI::Get();
        const std::string projectPath = EditorApplication::Get().GetProjectPath();
        ui.PropertyField("terrain");
        ui.PropertyField("pixelError");
        ui.PropertyField("detail");
        m_Component = component;

        const std::string relative =
            component->terrain.HasGuid() ? AssetDatabase::GUIDToAssetPath(component->terrain.guid) : std::string();
        if (relative.empty())
        {
            ui.Spacing();
            if (ui.ActionButton(TrLabel("New terrain")))
            {
                CreateFor(*component, *object, projectPath);
            }
            ui.Hint(Tr("Makes a .terrain file in assets/terrains: generated ground you can then shape and paint."));
            ShowError();
            return;
        }
        if (!Load(projectPath, relative))
        {
            ShowError();
            return;
        }

        if (ui.SectionHeader(Tr("Brushes")))
        {
            DrawBrushes();
        }

        if (ui.SectionHeader(Tr("Ground")))
        {
            ui.FloatField(Tr("Size"), &m_Edit.size, 1.0f, 1.0f, 100000.0f);
            ui.FloatField(Tr("Height"), &m_Edit.height, 0.5f, 0.1f, 100000.0f);
            ui.SliderField(Tr("Resolution"), &m_Edit.resolution, 33, kMaxResolution);
            const bool changed = m_Edit.size != m_Source.size || m_Edit.height != m_Source.height ||
                                 ChunkedResolution(m_Edit.resolution) != m_Source.resolution;
            if (changed && ui.ActionButton(TrLabel("Apply")))
            {
                TerrainSource after = m_Source;
                after.size = m_Edit.size;
                after.height = std::max(m_Edit.height, 0.1f);
                Resample(after, ChunkedResolution(m_Edit.resolution));
                Change(Tr("Change the terrain's size"), projectPath, relative, m_Bytes, after);
                m_Loaded.clear();
            }
            if (ui.ActionButton(TrLabel("Import Heightmap")))
            {
                std::string picked;
                m_Picker.Open("terrainHeightmap", {}, AssetFilterType::Textures, picked);
            }
            std::string heightmap;
            if (m_Picker.Draw("terrainHeightmap", heightmap) && !heightmap.empty())
            {
                ImportHeightmap(projectPath, relative, heightmap);
            }
            ui.Hint(Tr("A greyscale image in the project: black the lowest ground, white the highest. A 16-bit PNG "
                       "keeps slopes smooth."));
            ui.SliderField(Tr("Steepest Peak"), &m_PeakSlope, 20.0f, 80.0f);
            ui.FloatField(Tr("Sharpest Peak"), &m_PeakRadius, 0.5f, 0.0f, 100000.0f);
            if (ui.ActionButton(TrLabel("Wear Peaks")))
            {
                TerrainSource after = m_Source;
                if (WearTerrainPeaks(after, m_PeakSlope, m_PeakRadius))
                {
                    Change(Tr("Wear the terrain's peaks"), projectPath, relative, m_Bytes, after);
                    m_Loaded.clear();
                }
            }
            ui.Hint(Tr("Wears needle peaks and knife ridges down, as mountains have none: no summit stays steeper "
                       "than Steepest Peak, in degrees, nor sharper at its top than a dome of Sharpest Peak's "
                       "radius. Peaks keep their points and ridges; gentler ground stays as it is."));
        }

        if (ui.SectionHeader(Tr("Layers")))
        {
            DrawLayers(projectPath, relative);
        }

        if (ui.SectionHeader(Tr("Masks")))
        {
            DrawMasks(projectPath, relative);
        }

        if (ui.SectionHeader(Tr("Generator")))
        {
            TerrainSpec& g = m_Edit.generator;
            ui.IntField(Tr("Seed"), &g.seed);
            ui.SliderField(Tr("Mountains"), &g.mountains, 0.0f, 1.0f);
            ui.SliderField(Tr("Features"), &g.features, 0.5f, 12.0f);
            ui.SliderField(Tr("Warp"), &g.warp, 0.0f, 2.0f);
            ui.SliderField(Tr("Erosion"), &g.erosion, 0.0f, 3.0f);
            ui.SliderField(Tr("Erosion Steps"), &g.erodeSteps, 1, 256);
            if (ui.ActionButton(TrLabel("Generate")))
            {
                TerrainSource after = m_Source;
                after.generator = m_Edit.generator;
                if (GenerateTerrainHeights(after))
                {
                    Change(Tr("Generate the terrain"), projectPath, relative, m_Bytes, after);
                    m_Loaded.clear();
                }
            }
            ui.Hint(Tr("Replaces the heights. Undo brings them back."));
        }

        if (ui.SectionHeader(Tr("Paint By Rules")))
        {
            PaintRules& r = m_Edit.rules;
            ui.SliderField(Tr("Snow Line"), &r.snowLine, 0.0f, 1.0f);
            ui.SliderField(Tr("Shore Line"), &r.shoreLine, 0.0f, 0.5f);
            ui.SliderField(Tr("Shore Width"), &r.shoreWidth, 0.001f, 0.1f);
            ui.SliderField(Tr("Bare Earth"), &r.bareEarth, -1.0f, 1.0f);
            const auto layerField = [&](const char* label, int8_t& layer)
            {
                int value = layer;
                if (ui.SliderField(label, &value, -1, m_Source.LayerCount() - 1))
                {
                    layer = static_cast<int8_t>(value);
                }
            };
            layerField(Tr("Ground Layer"), r.ground);
            layerField(Tr("Earth Layer"), r.earth);
            layerField(Tr("Rock Layer"), r.rock);
            layerField(Tr("Snow Layer"), r.snow);
            layerField(Tr("Sand Layer"), r.sand);
            if (ui.ActionButton(TrLabel("Paint")))
            {
                TerrainSource after = m_Source;
                after.rules = m_Edit.rules;
                if (PaintTerrainByRules(after))
                {
                    Change(Tr("Paint the terrain by rules"), projectPath, relative, m_Bytes, after);
                    m_Loaded.clear();
                }
            }
            ui.Hint(Tr("Lays the layers by the lie of the ground, over what is painted. -1: none."));
        }

        if (ui.SectionHeader(Tr("Shader")))
        {
            ui.PropertyField("shaderTexture3");
            ui.PropertyField("shaderTexture4");
            ui.PropertyField("shaderTexture5");
            ui.PropertyField("shaderTexture6");
        }
        ShowError();
    }

    void OnDrawGizmosSelected(Deki::Component* comp) override
    {
        auto* component = static_cast<TerrainComponent*>(comp);
        Deki::Object* object = component ? component->GetOwner() : nullptr;
        auto& view = SceneView::Get();
        if (m_Brush == Brush::None || !object || !view.Is3D() || m_Loaded.empty() || component != m_Component)
        {
            EndStroke();
            ShowMask(false);
            return;
        }
        // The mask being painted shows on the ground while its brush is out.
        ShowMask(m_Brush == Brush::Mask && PaintedMask() >= 0);
        auto& ui = EditorUI::Get();
        Deki::Vector3 eye, way;
        view.MouseRay(eye, way);
        const Deki::Vector3 from = ToObject(*object, eye);
        Deki::Vector3 along = ToObject(*object, eye + way) - from;
        along.Normalize();
        const TerrainHeights& heights = m_Stroking ? m_LiveHeights : m_Heights;
        Deki::Vector3 hit;
        const bool onGround = HitGround(heights, from, along, hit);
        if (view.IsPointerOnCanvas() && !ui.IsKeyAlt())
        {
            // The brush has the left button: it does not pick objects.
            view.ClaimMouse();
        }
        if (onGround)
        {
            DrawRing(*object, heights, hit);
        }
        const bool press = view.IsPointerOnCanvas() && onGround && ui.IsMouseClicked(0) && !ui.IsKeyAlt();
        if (m_Brush == Brush::Other)
        {
            StrokeOther(*component, *object, onGround, hit, press);
            return;
        }
        if (press && m_Brush == Brush::Flatten && ui.IsKeyCtrl())
        {
            m_FlattenLevel = std::clamp(hit.y / std::max(m_Source.height, 1e-3f), 0.0f, 1.0f);
            return;
        }
        if (press)
        {
            BeginStroke(*component);
        }
        if (m_Stroking && ui.IsMouseDown(0))
        {
            if (onGround)
            {
                Dab(hit, std::min(ui.GetDeltaTime(), 0.1f), ui.IsKeyShift());
                component->ShowEditing(&m_LiveMesh);
                // The Scene view draws again when the assets change.
                if (Deki::AssetManager* assets = Deki::AssetManager::Get())
                {
                    assets->AdvanceEpoch();
                }
            }
        }
        else if (m_Stroking)
        {
            EndStroke();
        }
    }

private:
    enum class Brush
    {
        None,
        Raise,
        Smooth,
        Flatten,
        Paint,
        Holes,
        Mask,
        Other,  // another package's, by m_OtherName
    };

    /// The brush of another package that is out, or null: none is, or its
    /// package is gone.
    TerrainBrush* Other() const
    {
        if (m_Brush != Brush::Other)
        {
            return nullptr;
        }
        for (TerrainBrush* brush : OtherBrushes())
        {
            if (m_OtherName == brush->Name())
            {
                return brush;
            }
        }
        return nullptr;
    }

    TerrainGround GroundOf(TerrainComponent& component, Deki::Object& object) const
    {
        TerrainGround ground;
        ground.terrain = &component;
        ground.object = &object;
        ground.projectPath = EditorApplication::Get().GetProjectPath();
        ground.terrainPath = m_Loaded;
        ground.heights = &m_Heights;
        return ground;
    }

    /// A frame of another package's brush: its stroke begun, dabbed or ended.
    void StrokeOther(TerrainComponent& component, Deki::Object& object, bool onGround, const Deki::Vector3& hit,
                     bool press)
    {
        auto& ui = EditorUI::Get();
        TerrainBrush* brush = Other();
        if (!brush)
        {
            m_OtherStroking = false;
            return;
        }
        const TerrainGround ground = GroundOf(component, object);
        if (press && !m_OtherStroking)
        {
            m_OtherStroking = true;
            brush->BeginStroke(ground);
        }
        if (m_OtherStroking && ui.IsMouseDown(0))
        {
            if (onGround)
            {
                TerrainDab dab;
                dab.place = hit;
                dab.size = m_BrushSize;
                dab.strength = m_Strength;
                dab.seconds = std::min(ui.GetDeltaTime(), 0.1f);
                dab.shift = ui.IsKeyShift();
                brush->Dab(ground, dab);
            }
        }
        else if (m_OtherStroking)
        {
            m_OtherStroking = false;
            brush->EndStroke(ground);
        }
    }

    void DrawBrushes()
    {
        auto& ui = EditorUI::Get();
        const struct
        {
            Brush brush;
            const char* label;
        } brushes[] = { { Brush::Raise, TrMark("Raise") },     { Brush::Smooth, TrMark("Smooth") },
                        { Brush::Flatten, TrMark("Flatten") }, { Brush::Paint, TrMark("Paint") },
                        { Brush::Holes, TrMark("Holes") },     { Brush::Mask, TrMark("Mask") } };
        bool first = true;
        for (const auto& b : brushes)
        {
            if (!first)
            {
                ui.SameLine();
            }
            first = false;
            // The brush in use marked, as a pressed button would be.
            // Its own id: the rules have a Paint button too.
            const std::string label =
                (m_Brush == b.brush ? std::string("> ") : std::string()) + Tr(b.label) + "##brush" + b.label;
            if (ui.Button(label.c_str()))
            {
                m_Brush = m_Brush == b.brush ? Brush::None : b.brush;
            }
        }
        // The other packages' brushes, after the Terrain's own.
        for (TerrainBrush* other : OtherBrushes())
        {
            ui.SameLine();
            const bool out = m_Brush == Brush::Other && m_OtherName == other->Name();
            const std::string label = (out ? std::string("> ") : std::string()) + other->Name() + "##otherBrush";
            if (ui.Button(label.c_str()))
            {
                m_Brush = out ? Brush::None : Brush::Other;
                m_OtherName = out ? std::string() : other->Name();
            }
        }
        if (m_Brush == Brush::Other && !Other())
        {
            m_Brush = Brush::None;  // its package is gone
        }
        if (m_Brush == Brush::None)
        {
            ui.Hint(Tr("Pick a brush, then drag over the ground in the Scene view's 3D view."));
            return;
        }
        ui.SliderField(Tr("Brush Size"), &m_BrushSize, 0.5f, std::max(1.0f, m_Source.size * 0.5f));
        ui.SliderField(Tr("Strength"), &m_Strength, 0.01f, 1.0f);
        switch (m_Brush)
        {
            case Brush::Raise: ui.Hint(Tr("Raises the ground; with Shift, lowers it.")); break;
            case Brush::Smooth: ui.Hint(Tr("Evens the ground out.")); break;
            case Brush::Flatten:
                ui.SliderField(Tr("Level"), &m_FlattenLevel, 0.0f, 1.0f);
                ui.Hint(Tr("Pulls the ground to the level, of the height. Ctrl and click picks the ground's."));
                break;
            case Brush::Paint:
                ui.SliderField(Tr("Layer"), &m_PaintLayer, 0, std::max(0, m_Source.LayerCount() - 1));
                ui.Hint(Tr("Lays the layer over the others."));
                break;
            case Brush::Holes:
                ui.Hint(Tr("Cuts a way into the ground, for a cave; with Shift, fills it again. It shows once the "
                           "stroke ends."));
                break;
            case Brush::Mask:
                if (m_Source.masks.empty())
                {
                    ui.Hint(Tr("The terrain has no mask yet: add one under Masks."));
                    break;
                }
                ui.SliderField(Tr("Mask"), &m_PaintMask, 0, static_cast<int>(m_Source.masks.size()) - 1);
                ui.ValueText(m_Source.masks[static_cast<size_t>(PaintedMask())].name.c_str());
                ui.Hint(Tr("Paints the mask, shown in pink; with Shift, rubs it out. What reads the mask decides "
                           "what it means."));
                break;
            case Brush::Other:
                if (m_Component && m_Component->GetOwner())
                {
                    Other()->DrawSettings(GroundOf(*m_Component, *m_Component->GetOwner()));
                }
                break;
            case Brush::None: break;
        }
    }

    /// The mask the Mask brush paints, or -1 with none.
    int PaintedMask() const
    {
        return m_Source.masks.empty() ? -1 : std::clamp(m_PaintMask, 0, static_cast<int>(m_Source.masks.size()) - 1);
    }

    /// The ground as the brushes draw it, from the source: its heights, its
    /// mesh and the layers' colours on it.
    bool MakeLive()
    {
        if (!HeightsFromSamples(m_Source.heights.data(), m_Source.resolution, m_Source.size, m_Source.height,
                                m_LiveHeights) ||
            !BuildTerrainMesh(m_LiveHeights, m_LiveMesh))
        {
            return false;
        }
        LayerColours();
        Recolour();
        return true;
    }

    /// Shows the ground with the painted mask on it, or goes back to the
    /// terrain as it is drawn. Between strokes the file is read again, so
    /// what is shown is made again from it.
    void ShowMask(bool show)
    {
        if (m_Stroking || !m_Component)
        {
            return;
        }
        const std::string shown = show ? m_Loaded + "#" + std::to_string(PaintedMask()) + "#" +
                                             std::to_string(m_Written.time_since_epoch().count())
                                       : std::string();
        if (shown == m_MaskShown)
        {
            return;
        }
        m_MaskShown = show && MakeLive() ? shown : std::string();
        m_Component->ShowEditing(m_MaskShown.empty() ? nullptr : &m_LiveMesh);
        if (Deki::AssetManager* assets = Deki::AssetManager::Get())
        {
            assets->AdvanceEpoch();
        }
    }

    /// The brush's ring over the ground round `centre` (own space).
    void DrawRing(const Deki::Object& object, const TerrainHeights& heights, const Deki::Vector3& centre) const
    {
        auto& view = SceneView::Get();
        const Deki::Mat4 model = ModelOf(object);
        constexpr int kSegments = 48;
        float lastX = 0.0f, lastY = 0.0f;
        bool lastOk = false;
        for (int i = 0; i <= kSegments; ++i)
        {
            const float a = static_cast<float>(i) / kSegments * 6.2831853f;
            Deki::Vector3 p(centre.x + std::cos(a) * m_BrushSize, 0.0f, centre.z + std::sin(a) * m_BrushSize);
            p.y = heights.Sample(p.x, p.z) + 0.05f;
            float w = 1.0f;
            const Deki::Vector3 world = Deki3D::TransformPoint(model, p, w);
            float x = 0.0f, y = 0.0f;
            const bool ok = view.WorldToScreen(world, x, y);
            if (ok && lastOk)
            {
                view.DrawLine(lastX, lastY, x, y, SceneView::Rgba(255, 220, 90), 2.0f);
            }
            lastX = x;
            lastY = y;
            lastOk = ok;
        }
    }

    void BeginStroke(TerrainComponent& component)
    {
        if (m_Stroking)
        {
            return;
        }
        if (m_Brush == Brush::Mask && PaintedMask() < 0)
        {
            return;
        }
        m_StrokeBefore = m_Bytes;
        if (!MakeLive())
        {
            return;
        }
        m_Stroking = true;
        m_Stroked = false;
        component.ShowEditing(&m_LiveMesh);
    }

    void EndStroke()
    {
        if (m_OtherStroking)
        {
            // Put away mid stroke: its brush ends it on the ground it began on.
            m_OtherStroking = false;
            TerrainBrush* brush = Other();
            if (brush && m_Component && m_Component->GetOwner())
            {
                brush->EndStroke(GroundOf(*m_Component, *m_Component->GetOwner()));
            }
        }
        if (!m_Stroking)
        {
            return;
        }
        m_Stroking = false;
        if (m_Stroked)
        {
            const char* what = m_Brush == Brush::Paint   ? Tr("Paint the terrain")
                               : m_Brush == Brush::Holes ? Tr("Cut holes in the terrain")
                               : m_Brush == Brush::Mask  ? Tr("Paint a terrain's mask")
                                                         : Tr("Shape the terrain");
            Change(what, EditorApplication::Get().GetProjectPath(), m_Loaded, m_StrokeBefore, m_Source);
            m_Loaded.clear();
        }
        // The mask's brush keeps the ground it paints on showing.
        if (m_Component && m_Brush != Brush::Mask)
        {
            m_Component->ShowEditing(nullptr);
        }
        m_MaskShown.clear();
    }

    /// Each layer's photo's average colour, for the stroke's vertex colours.
    void LayerColours()
    {
        std::string key;
        for (const TerrainLayer& layer : m_Source.layers)
        {
            key += layer.texture + ";";
        }
        if (key == m_ColoursFor)
        {
            return;
        }
        m_ColoursFor = key;
        const Photos photos = LoadPhotos(m_Source, EditorApplication::Get().GetProjectPath());
        for (int i = 0; i < m_Source.LayerCount(); ++i)
        {
            AverageColour(photos.images[static_cast<size_t>(i)], m_Colours[i]);
        }
    }

    void Recolour()
    {
        GroundSpec spec;
        spec.surface = m_LiveMesh.surface.Data();
        spec.surfaceResolution = m_LiveMesh.resolution;
        spec.weights = m_Source.weights.data();
        spec.weightSide = m_Source.weightSide;
        spec.layerCount = m_Source.LayerCount();
        spec.colours = m_Colours;
        spec.size = m_Source.size;
        spec.patches = m_Source.patches;
        PaintTerrainMesh(spec, m_LiveMesh);
        // The mask being painted over it, in pink.
        const int mask = m_Brush == Brush::Mask ? PaintedMask() : -1;
        const int n = m_LiveMesh.resolution;
        if (mask < 0 || m_LiveMesh.vertices.Count() != static_cast<size_t>(n) * n)
        {
            return;
        }
        const std::vector<uint8_t>& values = m_Source.masks[static_cast<size_t>(mask)].values;
        const int side = m_Source.weightSide;
        const float texels = static_cast<float>(side - 1) / static_cast<float>(n - 1);
        constexpr float kPink[3] = { 255.0f, 60.0f, 190.0f };
        for (int z = 0; z < n; ++z)
        {
            const int tz = std::min(side - 1, static_cast<int>(static_cast<float>(z) * texels + 0.5f));
            for (int x = 0; x < n; ++x)
            {
                const int tx = std::min(side - 1, static_cast<int>(static_cast<float>(x) * texels + 0.5f));
                const float k = static_cast<float>(values[static_cast<size_t>(tz) * side + tx]) / 255.0f * 0.75f;
                if (k <= 0.0f)
                {
                    continue;
                }
                uint32_t& colour = m_LiveMesh.vertices[static_cast<size_t>(z) * n + x].color;
                uint32_t mixed = colour & 0xFF000000u;
                for (int ch = 0; ch < 3; ++ch)
                {
                    const float was = static_cast<float>((colour >> (ch * 8)) & 0xFFu);
                    mixed |= static_cast<uint32_t>(was + (kPink[ch] - was) * k + 0.5f) << (ch * 8);
                }
                colour = mixed;
            }
        }
    }

    /// The brush at `hit` (own space) for `dt` seconds; `shift` the other way.
    void Dab(const Deki::Vector3& hit, float dt, bool shift)
    {
        const float r = std::max(m_BrushSize, 1e-3f);
        const float half = m_Source.size * 0.5f;
        const auto falloff = [&](float x, float z)
        {
            const float d = std::sqrt((x - hit.x) * (x - hit.x) + (z - hit.z) * (z - hit.z)) / r;
            if (d >= 1.0f)
            {
                return 0.0f;
            }
            const float t = 1.0f - d;
            return t * t * (3.0f - 2.0f * t);
        };
        m_Stroked = true;
        if (m_Brush == Brush::Paint || m_Brush == Brush::Holes || m_Brush == Brush::Mask)
        {
            const int side = m_Source.weightSide;
            const float texel = m_Source.size / static_cast<float>(side - 1);
            const int x0 = std::max(0, static_cast<int>((hit.x - r + half) / texel));
            const int x1 = std::min(side - 1, static_cast<int>((hit.x + r + half) / texel) + 1);
            const int z0 = std::max(0, static_cast<int>((hit.z - r + half) / texel));
            const int z1 = std::min(side - 1, static_cast<int>((hit.z + r + half) / texel) + 1);
            const int layers = m_Source.LayerCount();
            const int layer = std::clamp(m_PaintLayer, 0, layers - 1);
            for (int z = z0; z <= z1; ++z)
            {
                for (int x = x0; x <= x1; ++x)
                {
                    const float k = falloff(static_cast<float>(x) * texel - half, static_cast<float>(z) * texel - half);
                    if (k <= 0.0f)
                    {
                        continue;
                    }
                    const float amount = k * m_Strength * dt * 255.0f * 4.0f;
                    const size_t t = static_cast<size_t>(z) * side + x;
                    if (m_Brush == Brush::Holes)
                    {
                        const float hole = m_Source.holes[t] + (shift ? -amount : amount);
                        m_Source.holes[t] = static_cast<uint8_t>(std::clamp(hole + 0.5f, 0.0f, 255.0f));
                        continue;
                    }
                    if (m_Brush == Brush::Mask)
                    {
                        uint8_t& value = m_Source.masks[static_cast<size_t>(PaintedMask())].values[t];
                        value = static_cast<uint8_t>(
                            std::clamp(static_cast<float>(value) + (shift ? -amount : amount) + 0.5f, 0.0f, 255.0f));
                        continue;
                    }
                    // The layer up, the others down in proportion: the texel's sum stays 255.
                    uint8_t* w = &m_Source.weights[t * layers];
                    float others = 0.0f;
                    for (int l = 0; l < layers; ++l)
                    {
                        others += l == layer ? 0.0f : w[l];
                    }
                    const float mine = std::min(255.0f, static_cast<float>(w[layer]) + amount);
                    const float scale = others > 0.0f ? (255.0f - mine) / others : 0.0f;
                    for (int l = 0; l < layers; ++l)
                    {
                        w[l] = l == layer ? static_cast<uint8_t>(mine + 0.5f)
                                          : static_cast<uint8_t>(std::clamp(w[l] * scale + 0.5f, 0.0f, 255.0f));
                    }
                }
            }
            if (m_Brush != Brush::Holes)
            {
                Recolour();
            }
            return;
        }

        // The heights.
        const int n = m_Source.resolution;
        const float step = m_Source.size / static_cast<float>(n - 1);
        const int x0 = std::max(0, static_cast<int>((hit.x - r + half) / step));
        const int x1 = std::min(n - 1, static_cast<int>((hit.x + r + half) / step) + 1);
        const int z0 = std::max(0, static_cast<int>((hit.z - r + half) / step));
        const int z1 = std::min(n - 1, static_cast<int>((hit.z + r + half) / step) + 1);
        std::vector<uint16_t>& h = m_Source.heights;
        const std::vector<uint16_t> before(h.begin(), h.end());
        const auto at = [&](int x, int z)
        {
            return static_cast<float>(
                before[static_cast<size_t>(std::clamp(z, 0, n - 1)) * n + std::clamp(x, 0, n - 1)]);
        };
        for (int z = z0; z <= z1; ++z)
        {
            for (int x = x0; x <= x1; ++x)
            {
                const float k = falloff(static_cast<float>(x) * step - half, static_cast<float>(z) * step - half);
                if (k <= 0.0f)
                {
                    continue;
                }
                const float now = at(x, z);
                float next = now;
                switch (m_Brush)
                {
                    case Brush::Raise:
                        next = now + (shift ? -1.0f : 1.0f) * k * m_Strength * dt * 65535.0f * 0.35f;
                        break;
                    case Brush::Smooth:
                    {
                        const float mean =
                            (at(x - 1, z) + at(x + 1, z) + at(x, z - 1) + at(x, z + 1) + at(x - 1, z - 1) +
                             at(x + 1, z + 1) + at(x - 1, z + 1) + at(x + 1, z - 1) + now) /
                            9.0f;
                        next = now + (mean - now) * std::min(1.0f, k * m_Strength * dt * 12.0f);
                        break;
                    }
                    case Brush::Flatten:
                        next = now + (m_FlattenLevel * 65535.0f - now) * std::min(1.0f, k * m_Strength * dt * 8.0f);
                        break;
                    default: break;
                }
                h[static_cast<size_t>(z) * n + x] = static_cast<uint16_t>(std::clamp(next + 0.5f, 0.0f, 65535.0f));
            }
        }
        // The stroke's mesh: its heights, and the corners' places and normals
        // a corner round them.
        const float scale = m_Source.height / 65535.0f;
        for (int z = std::max(0, z0 - 1); z <= std::min(n - 1, z1 + 1); ++z)
        {
            for (int x = std::max(0, x0 - 1); x <= std::min(n - 1, x1 + 1); ++x)
            {
                m_LiveHeights.heights[static_cast<size_t>(z) * n + x] =
                    static_cast<float>(h[static_cast<size_t>(z) * n + x]) * scale;
            }
        }
        for (int z = std::max(0, z0 - 1); z <= std::min(n - 1, z1 + 1); ++z)
        {
            for (int x = std::max(0, x0 - 1); x <= std::min(n - 1, x1 + 1); ++x)
            {
                Deki3D::VertexPNTCD& v = m_LiveMesh.vertices[static_cast<size_t>(z) * n + x];
                v.position.y = m_LiveHeights.At(x, z);
                const float hx = m_LiveHeights.At(x + 1, z) - m_LiveHeights.At(x - 1, z);
                const float hz = m_LiveHeights.At(x, z + 1) - m_LiveHeights.At(x, z - 1);
                Deki::Vector3 normal(-hx, 2.0f * step, -hz);
                normal.Normalize();
                v.normal = normal;
            }
        }
    }

    /// Reads the file at `relative` unless it is the one read last and has
    /// not changed since.
    bool Load(const std::string& projectPath, const std::string& relative)
    {
        const fs::path path = fs::path(projectPath) / relative;
        std::error_code ec;
        const auto written = fs::last_write_time(path, ec);
        if (relative == m_Loaded && !ec && written == m_Written)
        {
            return true;
        }
        m_Loaded.clear();
        if (!ReadBytes(path.string(), m_Bytes) ||
            !DecodeTerrainSource(m_Bytes.data(), m_Bytes.size(), m_Source, m_Error))
        {
            if (m_Error.empty())
            {
                m_Error = relative + Tr(" cannot be read");
            }
            return false;
        }
        m_Loaded = relative;
        m_Written = written;
        m_Edit = m_Source;
        m_Error.clear();
        HeightsFromSamples(m_Source.heights.data(), m_Source.resolution, m_Source.size, m_Source.height, m_Heights);
        return true;
    }

    void DrawLayers(const std::string& projectPath, const std::string& relative)
    {
        auto& ui = EditorUI::Get();
        int remove = -1;
        for (int i = 0; i < m_Source.LayerCount(); ++i)
        {
            const std::string& guid = m_Source.layers[static_cast<size_t>(i)].texture;
            const std::string path = guid.empty() ? std::string() : AssetDatabase::GUIDToAssetPath(guid);
            const std::string name = path.empty() ? std::string(Tr("(no photo)")) : fs::path(path).filename().string();
            const std::string label = std::to_string(i) + ": " + name + "##layer" + std::to_string(i);
            const std::string popup = "terrainLayer" + std::to_string(i);
            if (ui.Button(label.c_str()))
            {
                std::string picked;
                m_Picker.Open(popup, path, AssetFilterType::Textures, picked);
            }
            std::string picked;
            if (m_Picker.Draw(popup, picked))
            {
                const std::string pickedGuid = picked.empty() ? std::string() : AssetDatabase::AssetPathToGUID(picked);
                TerrainSource after = m_Source;
                after.layers[static_cast<size_t>(i)].texture = pickedGuid.empty() ? picked : pickedGuid;
                Change(Tr("Set a terrain layer's photo"), projectPath, relative, m_Bytes, after);
                m_Loaded.clear();
            }
            if (m_Source.LayerCount() > 1)
            {
                ui.SameLine();
                const std::string removeLabel = std::string(Tr("Remove")) + "##remove" + std::to_string(i);
                if (ui.Button(removeLabel.c_str()))
                {
                    remove = i;
                }
            }
        }
        if (remove >= 0)
        {
            TerrainSource after = m_Source;
            RemoveLayer(after, remove);
            Change(Tr("Remove a terrain layer"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        if (m_Source.LayerCount() < kMaxTerrainLayers && ui.ActionButton(TrLabel("Add Layer")))
        {
            TerrainSource after = m_Source;
            AddLayer(after);
            Change(Tr("Add a terrain layer"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        ui.Hint(Tr("Up to eight layers, each drawn with its photo. Each corner of the ground carries how much of each "
                   "lies there, and the Mesh's shader gets every layer's photo to draw as it likes."));
        float patches = m_Source.patches;
        if (ui.SliderField(Tr("Patches"), &patches, 0.0f, 2.0f))
        {
            TerrainSource after = m_Source;
            after.patches = patches;
            Change(Tr("Change how patchy a terrain's ground is"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        ui.Hint(Tr("How patchy the ground's colour is: lighter and darker, drier and lusher, as no meadow is one "
                   "green. 0 for one colour a layer. Baked into the ground, so it costs nothing to draw."));
        float crags = m_Source.crags;
        if (ui.SliderField(Tr("Crags"), &crags, 0.0f, 2.0f))
        {
            TerrainSource after = m_Source;
            after.crags = crags;
            Change(Tr("Change how craggy a terrain's steep ground is"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        ui.Hint(Tr("How far ledges and lumps of rock stand out of steep ground, in its light and its colour. 0 for "
                   "smooth faces. Baked into the ground, so it costs nothing to draw."));
        float gullies = m_Source.gullies;
        if (ui.SliderField(Tr("Gullies"), &gullies, 0.0f, 2.0f))
        {
            TerrainSource after = m_Source;
            after.gullies = gullies;
            Change(Tr("Change how worn a terrain's slopes are"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        ui.Hint(Tr("How worn the slopes are by water: gullies down them and ridges between, finer than the mesh, in "
                   "the ground's light and shade, so mountains far off have their shape. Its outline stays as it is. "
                   "0 for none. Baked into the ground, so it costs nothing to draw; it adds a few seconds to a bake."));
    }

    void DrawMasks(const std::string& projectPath, const std::string& relative)
    {
        auto& ui = EditorUI::Get();
        int remove = -1;
        for (size_t i = 0; i < m_Source.masks.size(); ++i)
        {
            ui.AlignTextToFramePadding();
            ui.Text((std::to_string(i) + ": " + m_Source.masks[i].name).c_str());
            ui.SameLine();
            const std::string removeLabel = std::string(Tr("Remove")) + "##removeMask" + std::to_string(i);
            if (ui.Button(removeLabel.c_str()))
            {
                remove = static_cast<int>(i);
            }
        }
        if (remove >= 0)
        {
            TerrainSource after = m_Source;
            after.masks.erase(after.masks.begin() + remove);
            Change(Tr("Remove a terrain's mask"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        if (m_Source.masks.size() < static_cast<size_t>(kMaxTerrainMasks))
        {
            ui.InputText("##terrainMaskName", m_MaskName, sizeof(m_MaskName));
            ui.SameLine();
            if (ui.Button(TrLabel("Add Mask")) && m_MaskName[0] != 0 && m_Source.FindMask(m_MaskName) < 0)
            {
                TerrainSource after = m_Source;
                if (after.AddMask(m_MaskName) >= 0)
                {
                    Change(Tr("Add a terrain's mask"), projectPath, relative, m_Bytes, after);
                    m_Loaded.clear();
                    m_MaskName[0] = 0;
                }
            }
        }
        ui.Hint(Tr("A mask is painted with the Mask brush and kept under its name for whatever reads it: where "
                   "grass grows, where nothing is to stand. The terrain does not read it. One with nothing painted "
                   "on it adds nothing to a build."));
    }

    void ImportHeightmap(const std::string& projectPath, const std::string& relative, const std::string& picked)
    {
        // The picker gives a project path, or a GUID for an asset it lists so.
        std::string path = picked;
        if (picked.find('/') == std::string::npos && picked.find('\\') == std::string::npos)
        {
            const std::string fromGuid = AssetDatabase::GUIDToAssetPath(picked);
            path = fromGuid.empty() ? picked : fromGuid;
        }
        TerrainSource after = m_Source;
        std::string error;
        if (!HeightsFromImage((fs::path(projectPath) / path).string(), after.resolution, after.heights, error))
        {
            m_Error = path + ": " + error;
            return;
        }
        Change(Tr("Import a heightmap"), projectPath, relative, m_Bytes, after);
        m_Loaded.clear();
    }

    void CreateFor(TerrainComponent& component, Deki::Object& object, const std::string& projectPath)
    {
        TerrainSource source;
        if (!MakeNew(source))
        {
            m_Error = Tr("The terrain could not be made.");
            return;
        }
        const std::string relative = NewTerrainPath(projectPath, object.GetName());
        if (!SaveSource(projectPath, relative, source))
        {
            m_Error = Tr("The terrain could not be saved.");
            return;
        }
        component.terrain = Deki::AssetRef<TerrainAsset>{};
        component.terrain.guid = AssetDatabase::AssetPathToGUID(relative);
        CommandHistory::Instance().MarkDirty();
        m_Loaded.clear();
    }

    void ShowError()
    {
        if (!m_Error.empty())
        {
            EditorUI::Get().Hint(m_Error.c_str());
        }
    }

    /// The heights at a new resolution, read between the old ones; holes and
    /// weights keep their own sizes.
    static void Resample(TerrainSource& source, int32_t resolution)
    {
        if (resolution == source.resolution)
        {
            return;
        }
        const int from = source.resolution;
        std::vector<uint16_t> heights(static_cast<size_t>(resolution) * resolution);
        const float scale = static_cast<float>(from - 1) / static_cast<float>(resolution - 1);
        for (int z = 0; z < resolution; ++z)
        {
            for (int x = 0; x < resolution; ++x)
            {
                const float sx = static_cast<float>(x) * scale;
                const float sz = static_cast<float>(z) * scale;
                const int x0 = std::min(static_cast<int>(sx), from - 2);
                const int z0 = std::min(static_cast<int>(sz), from - 2);
                const float fx = sx - static_cast<float>(x0);
                const float fz = sz - static_cast<float>(z0);
                const auto at = [&](int ax, int az)
                { return static_cast<float>(source.heights[static_cast<size_t>(az) * from + ax]); };
                const float top = at(x0, z0) + (at(x0 + 1, z0) - at(x0, z0)) * fx;
                const float bottom = at(x0, z0 + 1) + (at(x0 + 1, z0 + 1) - at(x0, z0 + 1)) * fx;
                heights[static_cast<size_t>(z) * resolution + x] =
                    static_cast<uint16_t>(std::clamp(top + (bottom - top) * fz + 0.5f, 0.0f, 65535.0f));
            }
        }
        source.resolution = resolution;
        source.heights = std::move(heights);
    }

    static void AddLayer(TerrainSource& source)
    {
        const size_t layers = source.layers.size();
        std::vector<uint8_t> weights;
        weights.reserve(source.weights.size() / layers * (layers + 1));
        for (size_t t = 0; t < source.weights.size() / layers; ++t)
        {
            weights.insert(weights.end(), source.weights.begin() + t * layers,
                           source.weights.begin() + (t + 1) * layers);
            weights.push_back(0);
        }
        source.weights = std::move(weights);
        source.layers.emplace_back();
    }

    static void RemoveLayer(TerrainSource& source, int remove)
    {
        const size_t layers = source.layers.size();
        std::vector<uint8_t> weights;
        weights.reserve(source.weights.size() / layers * (layers - 1));
        for (size_t t = 0; t < source.weights.size() / layers; ++t)
        {
            for (size_t l = 0; l < layers; ++l)
            {
                if (static_cast<int>(l) != remove)
                {
                    weights.push_back(source.weights[t * layers + l]);
                }
            }
        }
        source.weights = std::move(weights);
        source.layers.erase(source.layers.begin() + remove);
        // A rule's layer after the one removed moves down; the one removed is none.
        for (int8_t* layer :
             { &source.rules.ground, &source.rules.earth, &source.rules.rock, &source.rules.snow, &source.rules.sand })
        {
            if (*layer == remove)
            {
                *layer = -1;
            }
            else if (*layer > remove)
            {
                --*layer;
            }
        }
    }

    std::string m_Loaded;  // the file m_Source is, relative; empty to read it again
    fs::file_time_type m_Written;
    std::vector<uint8_t> m_Bytes;
    TerrainSource m_Source;
    TerrainSource m_Edit;  // the fields being edited, applied by their buttons
    float m_PeakSlope = 60.0f;  // Wear Peaks: the steepest summit it leaves, in degrees
    float m_PeakRadius = 2.0f;  // and the sharpest, a dome's radius
    std::string m_Error;
    AssetPicker m_Picker;
    TerrainHeights m_Heights;  // m_Source's, for finding the ground under the mouse

    // The brushes.
    TerrainComponent* m_Component = nullptr;  // the one the Inspector shows
    Brush m_Brush = Brush::None;
    float m_BrushSize = 8.0f;
    float m_Strength = 0.5f;
    float m_FlattenLevel = 0.3f;
    int m_PaintLayer = 0;
    int m_PaintMask = 0;
    std::string m_OtherName;               // the other package's brush that is out, by its name
    bool m_OtherStroking = false;          // its stroke is going
    char m_MaskName[kMaskNameChars] = {};  // the name being typed for a new one
    std::string m_MaskShown;               // the file and mask the ground shows painted; empty for none
    // A stroke: the file as it was, and the ground as it goes.
    bool m_Stroking = false;
    bool m_Stroked = false;
    std::vector<uint8_t> m_StrokeBefore;
    TerrainHeights m_LiveHeights;
    TerrainMesh m_LiveMesh;
    float m_Colours[kMaxTerrainLayers][3] = {};
    std::string m_ColoursFor;  // the layers' photos the colours are of
};

REGISTER_EDITOR(TerrainCustomEditor)

// ---------------------------------------------------------------------------
// The tool
// ---------------------------------------------------------------------------

class CreateTerrainTool : public CliTool
{
public:
    const char* GetToolName() const override { return "terrain_create"; }
    const char* GetToolDescription() const override
    {
        return "Make a .terrain file: generated ground laid by rules, with the layers' photos given. Returns its "
               "path and GUID, for a Terrain's `terrain` property. Overwrites a file at the path.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative, e.g. assets/terrains/ground.terrain"},
"resolution":{"type":"integer"},"size":{"type":"number"},"height":{"type":"number"},
"layers":{"type":"array","items":{"type":"string"},"description":"Each layer's photo: a texture's GUID or project path"},
"heightmap":{"type":"string","description":"A greyscale image (project path) for the heights, instead of the generator"},
"masks":{"type":"array","items":{"type":"string"},"description":"Names of empty masks to add, for terrain_mask and the Mask brush"},
"patches":{"type":"number","description":"0 to 2: how patchy the ground's colour is (1 as a meadow is, 0 one colour a layer)"},
"crags":{"type":"number","description":"0 to 2: how far ledges and lumps of rock stand out of steep ground (0 smooth faces)"},
"gullies":{"type":"number","description":"0 to 2: how worn the slopes are by water, in their light and shade (0 none)"},
"peakSlope":{"type":"number","description":"Degrees: no summit stays steeper (0: as made)"},
"peakRadius":{"type":"number","description":"Metres: no summit stays sharper at its top than a dome of this radius (0: as made)"},
"generator":{"type":"object","description":"seed, mountains, features, warp, erosion, erodeSteps"},
"rules":{"type":"object","description":"snowLine, shoreLine, shoreWidth (how far above the shore line sand fades, of the height), bareEarth, and the layer each lays: ground, earth, rock, snow, sand (-1 none)"}},
"required":["path"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path"))
        {
            error = "needs a path";
            return false;
        }
        TerrainSource s;
        s.resolution = args.value("resolution", s.resolution);
        s.size = args.value("size", s.size);
        s.height = args.value("height", s.height);
        s.patches = args.value("patches", s.patches);
        s.crags = args.value("crags", s.crags);
        s.gullies = args.value("gullies", s.gullies);
        if (args.contains("layers") && args["layers"].is_array() && !args["layers"].empty())
        {
            s.layers.clear();
            for (const json& layer : args["layers"])
            {
                std::string value = layer.is_string() ? layer.get<std::string>() : std::string();
                if (value.find('/') != std::string::npos)
                {
                    const std::string guid = AssetDatabase::AssetPathToGUID(value);
                    value = guid.empty() ? value : guid;
                }
                s.layers.push_back(TerrainLayer{ value });
            }
        }
        if (s.LayerCount() > kMaxTerrainLayers)
        {
            error = "at most " + std::to_string(kMaxTerrainLayers) + " layers";
            return false;
        }
        if (const auto g = args.find("generator"); g != args.end() && g->is_object())
        {
            s.generator.seed = g->value("seed", s.generator.seed);
            s.generator.mountains = g->value("mountains", s.generator.mountains);
            s.generator.features = g->value("features", s.generator.features);
            s.generator.warp = g->value("warp", s.generator.warp);
            s.generator.erosion = g->value("erosion", s.generator.erosion);
            s.generator.erodeSteps = g->value("erodeSteps", s.generator.erodeSteps);
        }
        if (const auto r = args.find("rules"); r != args.end() && r->is_object())
        {
            s.rules.snowLine = r->value("snowLine", s.rules.snowLine);
            s.rules.shoreLine = r->value("shoreLine", s.rules.shoreLine);
            s.rules.shoreWidth = r->value("shoreWidth", s.rules.shoreWidth);
            s.rules.bareEarth = r->value("bareEarth", s.rules.bareEarth);
            s.rules.ground = static_cast<int8_t>(r->value("ground", static_cast<int>(s.rules.ground)));
            s.rules.earth = static_cast<int8_t>(r->value("earth", static_cast<int>(s.rules.earth)));
            s.rules.rock = static_cast<int8_t>(r->value("rock", static_cast<int>(s.rules.rock)));
            s.rules.snow = static_cast<int8_t>(r->value("snow", static_cast<int>(s.rules.snow)));
            s.rules.sand = static_cast<int8_t>(r->value("sand", static_cast<int>(s.rules.sand)));
        }
        if (!MakeNew(s))
        {
            error = "the terrain could not be made";
            return false;
        }
        if (args.contains("heightmap") && args["heightmap"].is_string())
        {
            const std::string image = (fs::path(context.projectPath) / args["heightmap"].get<std::string>()).string();
            if (!HeightsFromImage(image, s.resolution, s.heights, error) || !PaintTerrainByRules(s))
            {
                error = args["heightmap"].get<std::string>() + ": " + error;
                return false;
            }
        }
        if (args.contains("masks") && args["masks"].is_array())
        {
            for (const json& mask : args["masks"])
            {
                if (!mask.is_string() || s.AddMask(mask.get<std::string>()) < 0)
                {
                    error = "a mask needs a name of up to " + std::to_string(kMaskNameChars - 1) +
                            " bytes, and a terrain has at most " + std::to_string(kMaxTerrainMasks);
                    return false;
                }
            }
        }
        const float peakSlope = args.value("peakSlope", 0.0f);
        const float peakRadius = args.value("peakRadius", 0.0f);
        if ((peakSlope > 0.0f || peakRadius > 0.0f) &&
            (!WearTerrainPeaks(s, peakSlope, peakRadius) || !PaintTerrainByRules(s)))
        {
            error = "the terrain's peaks could not be worn";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        std::vector<uint8_t> bytes;
        if (!EncodeTerrainSource(s, bytes) ||
            !WriteBytes((fs::path(context.projectPath) / relative).string(), bytes.data(), bytes.size()))
        {
            error = "could not write " + relative;
            return false;
        }
        if (context.refreshAsset)
        {
            context.refreshAsset(relative);
        }
        if (Deki::AssetManager* assets = Deki::AssetManager::Get())
        {
            assets->AdvanceEpoch();
        }
        resultJson = json{
            { "path", relative },
            { "guid", AssetDatabase::AssetPathToGUID(relative) },
            { "resolution", s.resolution },
            { "layers", s.LayerCount() }
        }.dump();
        return true;
    }
};

REGISTER_EDITOR(CreateTerrainTool)

class WearTerrainPeaksTool : public CliTool
{
public:
    const char* GetToolName() const override { return "terrain_wear_peaks"; }
    const char* GetToolDescription() const override
    {
        return "Wear a .terrain file's summits down: none stays steeper than the slope given, nor sharper at its "
               "top than a dome of the radius given, so needle peaks go and peaks keep their points and ridges. "
               "Lays the layers by the rules again unless told not to.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative, e.g. assets/terrains/ground.terrain"},
"steepest":{"type":"number","description":"Degrees: no summit stays steeper (0: leave slopes)"},
"radius":{"type":"number","description":"Metres: no summit stays sharper at its top than a dome of this radius (0: leave tops)"},
"repaint":{"type":"boolean","description":"Lay the layers by the rules again (default true)"}},
"required":["path"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path"))
        {
            error = "path is required";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        const std::string absolute = (fs::path(context.projectPath) / relative).string();
        std::vector<uint8_t> bytes;
        TerrainSource s;
        if (!ReadBytes(absolute, bytes) || !DecodeTerrainSource(bytes.data(), bytes.size(), s, error))
        {
            error = relative + ": " + (error.empty() ? "could not be read" : error);
            return false;
        }
        if (!WearTerrainPeaks(s, args.value("steepest", 0.0f), args.value("radius", 0.0f)) ||
            (args.value("repaint", true) && !PaintTerrainByRules(s)))
        {
            error = "the terrain could not be made";
            return false;
        }
        if (!EncodeTerrainSource(s, bytes) || !WriteBytes(absolute, bytes.data(), bytes.size()))
        {
            error = "could not write " + relative;
            return false;
        }
        if (context.refreshAsset)
        {
            context.refreshAsset(relative);
        }
        if (Deki::AssetManager* assets = Deki::AssetManager::Get())
        {
            assets->AdvanceEpoch();
        }
        resultJson = json{ { "path", relative }, { "guid", AssetDatabase::AssetPathToGUID(relative) } }.dump();
        return true;
    }
};

REGISTER_EDITOR(WearTerrainPeaksTool)

class TerrainPaintTool : public CliTool
{
public:
    const char* GetToolName() const override { return "terrain_paint"; }
    const char* GetToolDescription() const override
    {
        return "Paint a layer of a .terrain file along a line through `points`, as the Paint brush does: a "
               "path, a clearing round one place (one point). The layer rises to `value` across the middle of "
               "the line's width and fades to its edge; the others give way, so a texel's layers still add up.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative, e.g. assets/terrains/ground.terrain"},
"layer":{"type":"integer","description":"The layer painted, from 0"},
"points":{"type":"array","items":{"type":"array","items":{"type":"number"}},"description":"[x, z] each, metres from the terrain's middle; the line runs through them in order"},
"radius":{"type":"number","description":"Half the line's width in metres; its outer half fades"},
"value":{"type":"number","description":"0 to 1: how much of the layer lies along the middle (default 1)"}},
"required":["path","layer","points","radius"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson.empty() ? "{}" : argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path") || !args.contains("points") || !args["points"].is_array() ||
            args["points"].empty())
        {
            error = "needs a path, a layer, points and a radius";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        TerrainSource s;
        if (!LoadSource((fs::path(context.projectPath) / relative).string(), s, error))
        {
            return false;
        }
        const int layers = s.LayerCount();
        const int layer = args.value("layer", 0);
        if (layer < 0 || layer >= layers)
        {
            error = "the terrain has " + std::to_string(layers) + " layers";
            return false;
        }
        std::vector<Deki::Vector2> points;
        for (const json& p : args["points"])
        {
            if (p.is_array() && p.size() >= 2)
            {
                points.emplace_back(p[0].get<float>(), p[1].get<float>());
            }
        }
        const float radius = std::max(args.value("radius", 4.0f), 0.1f);
        const float value = std::clamp(args.value("value", 1.0f), 0.0f, 1.0f) * 255.0f;
        // How far a place is from the line.
        const auto away = [&](float x, float z)
        {
            float best = 1e30f;
            for (size_t i = 0; i < points.size(); ++i)
            {
                const Deki::Vector2 a = points[i];
                const Deki::Vector2 b = points[i + 1 < points.size() ? i + 1 : i];
                const float abx = b.x - a.x, abz = b.y - a.y;
                const float length = abx * abx + abz * abz;
                const float t =
                    length > 0.0f ? std::clamp(((x - a.x) * abx + (z - a.y) * abz) / length, 0.0f, 1.0f) : 0.0f;
                const float dx = x - (a.x + abx * t), dz = z - (a.y + abz * t);
                best = std::min(best, dx * dx + dz * dz);
            }
            return std::sqrt(best);
        };
        const int side = s.weightSide;
        const float texel = s.size / static_cast<float>(side - 1);
        const float half = s.size * 0.5f;
        int changed = 0;
        for (int z = 0; z < side; ++z)
        {
            for (int x = 0; x < side; ++x)
            {
                const float d =
                    away(static_cast<float>(x) * texel - half, static_cast<float>(z) * texel - half) / radius;
                if (d >= 1.0f)
                {
                    continue;
                }
                // Whole across the middle half, then easing out.
                const float t = std::clamp((1.0f - d) * 2.0f, 0.0f, 1.0f);
                const float k = t * t * (3.0f - 2.0f * t);
                uint8_t* w = &s.weights[(static_cast<size_t>(z) * side + x) * layers];
                const float mine = std::max(static_cast<float>(w[layer]), value * k);
                if (mine <= static_cast<float>(w[layer]))
                {
                    continue;
                }
                // The layer up, the others down in proportion: the texel's sum stays 255.
                float others = 0.0f;
                for (int l = 0; l < layers; ++l)
                {
                    others += l == layer ? 0.0f : w[l];
                }
                const float scale = others > 0.0f ? (255.0f - mine) / others : 0.0f;
                for (int l = 0; l < layers; ++l)
                {
                    w[l] = l == layer ? static_cast<uint8_t>(mine + 0.5f)
                                      : static_cast<uint8_t>(std::clamp(w[l] * scale + 0.5f, 0.0f, 255.0f));
                }
                ++changed;
            }
        }
        if (!SaveSource(context.projectPath, relative, s))
        {
            error = "could not write " + relative;
            return false;
        }
        if (context.refreshAsset)
        {
            context.refreshAsset(relative);
        }
        resultJson = json{ { "path", relative }, { "texels", changed } }.dump();
        return true;
    }
};

class TerrainMaskTool : public CliTool
{
public:
    const char* GetToolName() const override { return "terrain_mask"; }
    const char* GetToolDescription() const override
    {
        return "Paint a mask of a .terrain file: a disc round a place, or all of it. A mask is kept under its name "
               "for whatever reads it (TerrainComponent::FindMask, MaskAt); it is made when the terrain has none of "
               "that name.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative, e.g. assets/terrains/ground.terrain"},
"mask":{"type":"string","description":"The mask's name"},
"value":{"type":"number","description":"0 to 1: how much of the mask is laid (default 1; 0 rubs out)"},
"x":{"type":"number","description":"The disc's middle, metres from the terrain's middle"},
"z":{"type":"number"},
"radius":{"type":"number","description":"Metres; its edge fades. Without it, the whole terrain is filled"},
"remove":{"type":"boolean","description":"Removes the mask instead"}},
"required":["path","mask"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson.empty() ? "{}" : argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path") || !args.contains("mask") || !args["mask"].is_string())
        {
            error = "needs a path and a mask";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        const std::string name = args["mask"].get<std::string>();
        TerrainSource s;
        if (!LoadSource((fs::path(context.projectPath) / relative).string(), s, error))
        {
            return false;
        }
        if (args.value("remove", false))
        {
            if (const int32_t found = s.FindMask(name); found >= 0)
            {
                s.masks.erase(s.masks.begin() + found);
            }
        }
        else
        {
            const int32_t mask = s.AddMask(name);
            if (mask < 0)
            {
                error = "a mask needs a name of up to " + std::to_string(kMaskNameChars - 1) +
                        " bytes, and a terrain has at most " + std::to_string(kMaxTerrainMasks);
                return false;
            }
            std::vector<uint8_t>& values = s.masks[static_cast<size_t>(mask)].values;
            const float value = std::clamp(args.value("value", 1.0f), 0.0f, 1.0f) * 255.0f;
            const float radius = args.value("radius", 0.0f);
            if (radius <= 0.0f)
            {
                std::fill(values.begin(), values.end(), static_cast<uint8_t>(value + 0.5f));
            }
            else
            {
                const float cx = args.value("x", 0.0f);
                const float cz = args.value("z", 0.0f);
                const int side = s.weightSide;
                const float texel = s.size / static_cast<float>(side - 1);
                const float half = s.size * 0.5f;
                for (int z = 0; z < side; ++z)
                {
                    for (int x = 0; x < side; ++x)
                    {
                        const float dx = static_cast<float>(x) * texel - half - cx;
                        const float dz = static_cast<float>(z) * texel - half - cz;
                        const float d = std::sqrt(dx * dx + dz * dz) / radius;
                        if (d >= 1.0f)
                        {
                            continue;
                        }
                        // Whole to four fifths of the way out, then fading.
                        const float k = std::min(1.0f, (1.0f - d) * 5.0f);
                        uint8_t& at = values[static_cast<size_t>(z) * side + x];
                        at = static_cast<uint8_t>(static_cast<float>(at) + (value - static_cast<float>(at)) * k + 0.5f);
                    }
                }
            }
        }
        if (!SaveSource(context.projectPath, relative, s))
        {
            error = "could not write " + relative;
            return false;
        }
        if (context.refreshAsset)
        {
            context.refreshAsset(relative);
        }
        json names = json::array();
        for (const TerrainMask& mask : s.masks)
        {
            names.push_back(mask.name);
        }
        resultJson = json{ { "path", relative }, { "masks", names } }.dump();
        return true;
    }
};

REGISTER_EDITOR(TerrainMaskTool)
REGISTER_EDITOR(TerrainPaintTool)

class TerrainAtTool : public CliTool
{
public:
    const char* GetToolName() const override { return "terrain_at"; }
    const char* GetToolDescription() const override
    {
        return "What lies at a place of a terrain, as a game reads it (TerrainComponent's HeightAt, NormalAt, "
               "ColourAt, LayersAt, MaskAt): its height, which way it faces, its colour, its layers' shares and "
               "its masks.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"The .terrain file, project-relative"},
"x":{"type":"number","description":"Metres from the terrain's middle"},
"z":{"type":"number"}},
"required":["path","x","z"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        (void)context;
        const json args = json::parse(argsJson.empty() ? "{}" : argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path"))
        {
            error = "needs a path";
            return false;
        }
        Deki::AssetRef<TerrainAsset> ref;
        ref.guid = AssetDatabase::AssetPathToGUID(args["path"].get<std::string>());
        const TerrainAsset* asset = ref.HasGuid() ? ref.Get() : nullptr;
        if (!asset || !asset->Valid())
        {
            error = "no baked terrain for " + args["path"].get<std::string>();
            return false;
        }
        const float x = args.value("x", 0.0f);
        const float z = args.value("z", 0.0f);
        const Deki::Vector3 normal = asset->NormalAt(x, z);
        float rgb[3];
        asset->ColourAt(x, z, rgb);
        float shares[kMaxTerrainLayers];
        asset->LayersAt(x, z, shares, asset->LayerCount());
        json layers = json::array();
        for (int32_t i = 0; i < asset->LayerCount(); ++i)
        {
            layers.push_back(std::round(shares[i] * 1000.0f) / 1000.0f);
        }
        json masks = json::object();
        for (int32_t i = 0; i < asset->MaskCount(); ++i)
        {
            masks[asset->MaskName(i)] = std::round(asset->MaskAt(i, x, z) * 1000.0f) / 1000.0f;
        }
        resultJson = json{
            { "height", asset->Heights().Sample(x, z) },
            { "normal", { normal.x, normal.y, normal.z } },
            { "colour", { rgb[0], rgb[1], rgb[2] } },
            { "layers", layers },
            { "masks", masks },
            { "revision", asset->Revision() }
        }.dump();
        return true;
    }
};

REGISTER_EDITOR(TerrainAtTool)

// ---------------------------------------------------------------------------
// The bake, for the editor's cache and for each build
// ---------------------------------------------------------------------------

/// Whether the baked file at `path` is of the version this package reads.
bool CachedIsCurrent(const std::string& path)
{
    TerrainAssetHeader header;
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    return in && std::memcmp(header.magic, "DTRB", 4) == 0 && header.version == kTerrainAssetVersion;
}

/// Bakes again every terrain whose cache an older version of the package
/// baked. A package rebuilt while the editor is open reads only its own
/// format, and the pipeline looks at a cache again only when its source
/// changes: without this the ground would be gone until the editor reopened.
void RebakeStale(AssetPipeline* pipeline)
{
    const std::string& projectPath = pipeline->GetProjectPath();
    if (projectPath.empty())
    {
        return;
    }
    std::error_code ec;
    for (const char* root : { "assets", "packages" })
    {
        for (auto it = fs::recursive_directory_iterator(fs::path(projectPath) / root, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        {
            if (it->path().extension() != ".terrain" || !it->is_regular_file(ec))
            {
                continue;
            }
            const std::string relative = fs::relative(it->path(), projectPath, ec).generic_string();
            const std::string guid = AssetDatabase::AssetPathToGUID(relative);
            const std::string cache = guid.empty() ? std::string() : GetCachePath(projectPath, guid);
            // Baked here and now, before the scene loads it again: the
            // pipeline would skip it, as the package's asset type registers
            // after this runs.
            std::string error;
            if (!cache.empty() && fs::exists(cache, ec) && !CachedIsCurrent(cache) &&
                !BakeFile(it->path().string(), projectPath, cache, error))
            {
                DEKI_LOG_WARNING("deki-terrain: %s: %s", relative.c_str(), error.c_str());
            }
        }
    }
}

struct TerrainAssetRegistrar
{
    TerrainAssetRegistrar()
    {
        AssetTypeRegistry::Instance().RegisterCategory(".terrain", AssetCategory::Data);
        AssetPipeline::OnStarted(
            [](AssetPipeline* pipeline)
            {
                pipeline->RegisterCacheHandler(
                    ".terrain",
                    [](const AssetCacheContext& ctx)
                    {
                        // Fresh, and baked by this version of the package: a
                        // newer one bakes a format the old cache is not.
                        if (ctx.hasCachedVersion && ctx.cacheIsFresh && CachedIsCurrent(ctx.cachePath))
                        {
                            return AssetCacheResult::Cached;
                        }
                        std::string error;
                        if (!BakeFile(ctx.absolutePath, ctx.projectPath, ctx.cachePath, error))
                        {
                            DEKI_LOG_WARNING("deki-terrain: %s: %s", ctx.relativePath.c_str(), error.c_str());
                            return AssetCacheResult::NotCached;
                        }
                        return AssetCacheResult::Cached;
                    });
                pipeline->RegisterExportEncoder(
                    ".terrain",
                    [](const AssetExportContext& ctx)
                    {
                        std::string error;
                        if (!BakeFile(ctx.absolutePath, ctx.projectPath, ctx.outPath, error))
                        {
                            *ctx.error = ctx.relativePath + ": " + error;
                            return false;
                        }
                        return true;
                    });
                // Its layers' photos are baked into it.
                pipeline->RegisterSourceFilesReporter(".terrain",
                                                      [](const std::string& absolutePath)
                                                      {
                                                          std::vector<std::string> files;
                                                          TerrainSource source;
                                                          std::string error;
                                                          if (!LoadSource(absolutePath, source, error))
                                                          {
                                                              return files;
                                                          }
                                                          const std::string projectPath =
                                                              EditorApplication::Get().GetProjectPath();
                                                          for (const TerrainLayer& layer : source.layers)
                                                          {
                                                              const std::string path =
                                                                  PathOf(projectPath, layer.texture);
                                                              if (!path.empty())
                                                              {
                                                                  files.push_back(path);
                                                              }
                                                          }
                                                          return files;
                                                      });
                RebakeStale(pipeline);
            });
    }
};

static TerrainAssetRegistrar s_TerrainAssetRegistrar;

}  // namespace

}  // namespace DekiEditor

#endif  // DEKI_EDITOR
