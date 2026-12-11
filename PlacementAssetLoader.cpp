// Registers a loader for baked placements with the engine's AssetManager.
//
// Kept apart from PlacementAsset.cpp, as deki-3d's ImpostorAssetLoader.cpp is:
// the parser is pure and its tests run in a plain test binary, while this
// file is glue that needs a running engine.

#include "PlacementAsset.h"

#include <deki/assets/AssetManager.h>

#include <memory>

namespace DekiPlacement
{

void DekiPlacementRegisterAssetLoader()
{
    static bool s_Registered = false;
    if (s_Registered)
    {
        return;
    }
    s_Registered = true;

    auto loader = [](const char* path) -> void*
    {
        auto placement = std::make_unique<PlacementAsset>();
        if (placement->LoadFromFile(path))
        {
            return placement.release();
        }
        return nullptr;
    };
    auto memLoader = [](const uint8_t* data, size_t size) -> void*
    {
        auto placement = std::make_unique<PlacementAsset>();
        if (placement->LoadFromMemory(data, size))
        {
            return placement.release();
        }
        return nullptr;
    };
    auto unloader = [](void* asset) { delete static_cast<PlacementAsset*>(asset); };

    Deki::AssetManager::RegisterLoader(PlacementAsset::kAssetTypeName, loader, unloader, memLoader);
}

namespace
{
// A static registrar: the device build has no DekiPluginInit.
struct PlacementLoaderRegistrar
{
    PlacementLoaderRegistrar() { DekiPlacementRegisterAssetLoader(); }
};
static PlacementLoaderRegistrar s_PlacementLoaderRegistrar;
}  // namespace

}  // namespace DekiPlacement
