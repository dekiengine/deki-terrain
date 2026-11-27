// Terrains in the editor: the .terrain asset type and its bake, the
// Terrain's Inspector, and the `terrain_create` tool.
//
// A .terrain file is what is authored (TerrainSource.h). The editor bakes it
// into what a game loads (TerrainAsset.h): into the asset cache for the
// editor's own views, and per target when a build is exported. Its layers'
// photos are part of what it is baked from, so changing one bakes it again.
#ifdef DEKI_EDITOR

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
#include <deki-editor/TextureImporter.h>
#include <deki/LogSystem.h>
#include <deki/Object.h>
#include <deki/assets/AssetManager.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace DekiEditor
{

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

/// The absolute path of the asset with `guid`, or empty.
std::string PathOf(const std::string& projectPath, const std::string& guid)
{
    if (guid.empty())
    {
        return {};
    }
    const std::string relative = AssetDatabase::GUIDToAssetPath(guid);
    return relative.empty() ? std::string() : (fs::path(projectPath) / relative).string();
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
        }

        if (ui.SectionHeader(Tr("Layers")))
        {
            DrawLayers(projectPath, relative);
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

private:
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
        bool grain = m_Source.bakeGrain;
        if (ui.Checkbox(Tr("Bake Grain"), &grain))
        {
            TerrainSource after = m_Source;
            after.bakeGrain = grain;
            Change(Tr("Bake a terrain's grain"), projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
        }
        ui.Hint(Tr("The first four layers cost no more than one to draw; more mix into the colour."));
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
    std::string m_Error;
    AssetPicker m_Picker;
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
"bakeGrain":{"type":"boolean"},
"generator":{"type":"object","description":"seed, mountains, features, warp, erosion, erodeSteps"},
"rules":{"type":"object","description":"snowLine, shoreLine, bareEarth, and the layer each lays: ground, earth, rock, snow, sand (-1 none)"}},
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
        s.bakeGrain = args.value("bakeGrain", s.bakeGrain);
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

// ---------------------------------------------------------------------------
// The bake, for the editor's cache and for each build
// ---------------------------------------------------------------------------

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
                        if (ctx.hasCachedVersion && ctx.cacheIsFresh)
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
            });
    }
};

static TerrainAssetRegistrar s_TerrainAssetRegistrar;

}  // namespace

}  // namespace DekiEditor

#endif  // DEKI_EDITOR
