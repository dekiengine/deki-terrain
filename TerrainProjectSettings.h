#pragma once

#include "DekiTerrainAPI.h"

#include <deki/Engine.h>
#include <deki/reflection/Property.h>

namespace DekiTerrain
{

/// The parts of the ground's look a project may leave out, in the "Terrain"
/// section of the editor's Project Settings panel: one switch for each part.
///
/// A board that cannot afford a part gives its own value for it (the
/// platform's settings/packages/deki-terrain/terrain.json), and every scene
/// stays as it was made.
DEKI_CATEGORY("Settings")
DEKI_SETTINGS_SECTION("Terrain")
class TerrainProjectSettings : public Deki::Component
{
public:
    DEKI_TOOLTIP("Draw each layer's photo close by, where a terrain's Detail is Medium or High. Off, every terrain "
                 "is drawn with its layers' colours and light alone, as with Detail Low.")
    DEKI_EXPORT
    bool photos = true;

    DEKI_TOOLTIP("Draw the relief of the layers' photos, where a terrain's Detail is High. Off, such a terrain is "
                 "drawn as with Detail Medium: one image read less for every pixel of ground.")
    DEKI_EXPORT
    bool relief = true;
};

/// The parts of the ground's look this build draws.
struct TerrainParts
{
    bool photos = true;
    bool relief = true;
};

/// TerrainProjectSettings as this build has it: the editor's follow the
/// panel, a device's are the ones its platform was built with.
DEKI_TERRAIN_API TerrainParts DrawnTerrainParts();

}  // namespace DekiTerrain
