#include "TerrainProjectSettings.h"

#include <deki/ProjectSettings.h>
#include <deki/reflection/SettingsRegistry.h>

namespace DekiTerrain
{

TerrainParts DrawnTerrainParts()
{
    // In the editor the registry holds the loaded instance, and a change in
    // the panel is drawn at once.
    if (const auto* settings = Deki::SettingsRegistry::Instance().Get<TerrainProjectSettings>())
    {
        return { settings->photos, settings->relief, settings->reliefDistance };
    }
    // On a device there is no registry: the values come from
    // project_data.bin, once. "Terrain" is the settings' section.
    static const TerrainParts kParts = []
    {
        TerrainParts parts;
        bool on = true;
        if (Deki::ProjectSettings::ReadPackageSettingBool("Terrain", "photos", on))
        {
            parts.photos = on;
        }
        if (Deki::ProjectSettings::ReadPackageSettingBool("Terrain", "relief", on))
        {
            parts.relief = on;
        }
        float metres = 0.0f;
        if (Deki::ProjectSettings::ReadPackageSettingFloat("Terrain", "reliefDistance", metres))
        {
            parts.reliefDistance = metres;
        }
        return parts;
    }();
    return kParts;
}

}  // namespace DekiTerrain
