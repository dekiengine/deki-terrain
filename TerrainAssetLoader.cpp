// Registers a loader for baked terrains with the engine's AssetManager.
//
// Kept apart from TerrainAsset.cpp, as deki-3d's ImpostorAssetLoader.cpp is:
// the parser is pure and its tests run in a plain test binary, while this
// file is glue that needs a running engine.

#include "TerrainAsset.h"

#include <deki/assets/AssetManager.h>

#include <memory>

namespace DekiTerrain
{

void DekiTerrainRegisterAssetLoader()
{
    static bool s_Registered = false;
    if (s_Registered)
    {
        return;
    }
    s_Registered = true;

    auto loader = [](const char* path) -> void*
    {
        auto terrain = std::make_unique<TerrainAsset>();
        if (terrain->LoadFromFile(path))
        {
            return terrain.release();
        }
        return nullptr;
    };
    auto memLoader = [](const uint8_t* data, size_t size) -> void*
    {
        auto terrain = std::make_unique<TerrainAsset>();
        if (terrain->LoadFromMemory(data, size))
        {
            return terrain.release();
        }
        return nullptr;
    };
    auto unloader = [](void* asset) { delete static_cast<TerrainAsset*>(asset); };

    Deki::AssetManager::RegisterLoader(TerrainAsset::kAssetTypeName, loader, unloader, memLoader);
}

namespace
{
// A static registrar: the device build has no DekiPluginInit.
struct TerrainLoaderRegistrar
{
    TerrainLoaderRegistrar() { DekiTerrainRegisterAssetLoader(); }
};
static TerrainLoaderRegistrar s_TerrainLoaderRegistrar;
}  // namespace

}  // namespace DekiTerrain
