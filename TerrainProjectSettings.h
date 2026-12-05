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

    DEKI_TOOLTIP("How far from the camera the relief is drawn, in metres: in steps of 3, up to 39. Its bumps fade "
                 "out towards there, and the ground past it is drawn as with Detail Medium. 0: wherever a photo is "
                 "fine enough to show any.")
    DEKI_EXPORT
    float reliefDistance = 0.0f;
};

/// The parts of the ground's look this build draws.
struct TerrainParts
{
    bool photos = true;
    bool relief = true;
    float reliefDistance = 0.0f;
};

/// TerrainProjectSettings as this build has it: the editor's follow the
/// panel, a device's are the ones its platform was built with.
DEKI_TERRAIN_API TerrainParts DrawnTerrainParts();

}  // namespace DekiTerrain
