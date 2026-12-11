// Package entry point for deki-terrain.
#include "DekiTerrainAPI.h"
#include <deki/interop/Plugin.h>

extern void DekiTerrainRegisterComponents();
extern int DekiTerrainGetAutoComponentCount();
extern const Deki::ComponentMeta* DekiTerrainGetAutoComponentMeta(int index);

#ifdef DEKI_EDITOR

static bool s_TerrainRegistered = false;

extern "C"
{
    DEKI_TERRAIN_API int DekiTerrainEnsureRegistered()
    {
        if (s_TerrainRegistered)
        {
            return ::DekiTerrainGetAutoComponentCount();
        }
        s_TerrainRegistered = true;
        ::DekiTerrainRegisterComponents();
        return ::DekiTerrainGetAutoComponentCount();
    }

    DEKI_PLUGIN_API const char* DekiPluginGetName()
    {
        return "Deki Terrain Package";
    }
    DEKI_PLUGIN_API const char* DekiPluginGetVersion()
    {
#ifdef DEKI_PACKAGE_VERSION
        return DEKI_PACKAGE_VERSION;
#else
        return "0.0.0-dev";
#endif
    }
    DEKI_PLUGIN_API int DekiPluginInit()
    {
        return 0;
    }
    DEKI_PLUGIN_API void DekiPluginShutdown()
    {
        s_TerrainRegistered = false;
    }
    DEKI_PLUGIN_API int DekiPluginGetComponentCount()
    {
        return ::DekiTerrainGetAutoComponentCount();
    }
    DEKI_PLUGIN_API const Deki::ComponentMeta* DekiPluginGetComponentMeta(int index)
    {
        return ::DekiTerrainGetAutoComponentMeta(index);
    }
    DEKI_PLUGIN_API void DekiPluginRegisterComponents()
    {
        DekiTerrainEnsureRegistered();
    }
}  // extern "C"

#endif  // DEKI_EDITOR
