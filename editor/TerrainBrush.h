#pragma once

// A brush of another package in the Terrain's Brushes row.
//
// The Terrain paints ground and nothing on it. A package that paints what
// stands on the ground (objects, grass, paths) adds its brush here: its
// button shows beside Raise and Paint, the Terrain finds the ground under the
// mouse and draws the ring, and the brush is told where each dab lands. What
// a dab does, and where it is kept, is the brush's own.
//
//   class MyBrush : public DekiEditor::TerrainBrush { ... };
//   static MyBrush s_Brush;
//   static DekiEditor::TerrainBrushRegistrar s_Registrar(&s_Brush);

#ifdef DEKI_EDITOR

#include "../DekiTerrainAPI.h"
#include "../TerrainGenerator.h"

#include <deki/Vector.h>

#include <string>

namespace Deki
{
class Object;
}

namespace DekiTerrain
{
class TerrainComponent;
}

namespace DekiEditor
{

/// The ground a brush works on: the Terrain selected in the Inspector.
struct TerrainGround
{
    DekiTerrain::TerrainComponent* terrain = nullptr;
    Deki::Object* object = nullptr;
    std::string projectPath;
    std::string terrainPath;  // the .terrain file, in the project
    /// The ground's heights as the file has them, in the object's own space.
    const DekiTerrain::TerrainHeights* heights = nullptr;
};

/// One touch of a brush on the ground: every frame of a stroke has one.
struct TerrainDab
{
    Deki::Vector3 place;    // on the ground, in the object's own space
    float size = 0.0f;      // the brush's radius, in the object's units
    float strength = 0.0f;  // the Strength slider, 0 to 1
    float seconds = 0.0f;   // since the dab before
    bool shift = false;     // Shift is held: the brush's other way
};

class TerrainBrush
{
public:
    virtual ~TerrainBrush() = default;

    /// On its button, as it is shown. Also what tells it from the others.
    virtual const char* Name() const = 0;
    /// Its own settings, drawn under Brush Size and Strength while it is the
    /// brush out.
    virtual void DrawSettings([[maybe_unused]] const TerrainGround& ground) {}
    /// The button went down over the ground.
    virtual void BeginStroke([[maybe_unused]] const TerrainGround& ground) {}
    virtual void Dab(const TerrainGround& ground, const TerrainDab& dab) = 0;
    /// The button came up, or the brush was put away mid stroke.
    virtual void EndStroke([[maybe_unused]] const TerrainGround& ground) {}
};

/// Adds `brush` to every Terrain's Brushes row, and takes it out again. The
/// brush is its package's and outlives its place in the row.
DEKI_TERRAIN_API void AddTerrainBrush(TerrainBrush* brush);
DEKI_TERRAIN_API void RemoveTerrainBrush(TerrainBrush* brush);

/// Keeps a brush in the row for as long as its package is loaded.
struct TerrainBrushRegistrar
{
    explicit TerrainBrushRegistrar(TerrainBrush* brush)
        : m_Brush(brush)
    {
        AddTerrainBrush(brush);
    }
    ~TerrainBrushRegistrar() { RemoveTerrainBrush(m_Brush); }
    TerrainBrushRegistrar(const TerrainBrushRegistrar&) = delete;
    TerrainBrushRegistrar& operator=(const TerrainBrushRegistrar&) = delete;

private:
    TerrainBrush* m_Brush;
};

}  // namespace DekiEditor

#endif  // DEKI_EDITOR
