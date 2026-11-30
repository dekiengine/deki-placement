// Registers a loader for baked scatters with the engine's AssetManager.
//
// Kept apart from ScatterAsset.cpp, as deki-3d's ImpostorAssetLoader.cpp is:
// the parser is pure and its tests run in a plain test binary, while this
// file is glue that needs a running engine.

#include "ScatterAsset.h"

#include <deki/assets/AssetManager.h>

namespace DekiScatter
{

void DekiScatterRegisterAssetLoader()
{
    static bool s_Registered = false;
    if (s_Registered)
    {
        return;
    }
    s_Registered = true;

    auto loader = [](const char* path) -> void*
    {
        auto* scatter = new ScatterAsset();
        if (scatter->LoadFromFile(path))
        {
            return scatter;
        }
        delete scatter;
        return nullptr;
    };
    auto memLoader = [](const uint8_t* data, size_t size) -> void*
    {
        auto* scatter = new ScatterAsset();
        if (scatter->LoadFromMemory(data, size))
        {
            return scatter;
        }
        delete scatter;
        return nullptr;
    };
    auto unloader = [](void* asset) { delete static_cast<ScatterAsset*>(asset); };

    Deki::AssetManager::RegisterLoader(ScatterAsset::kAssetTypeName, loader, unloader, memLoader);
}

namespace
{
// A static registrar: the device build has no DekiPluginInit.
struct ScatterLoaderRegistrar
{
    ScatterLoaderRegistrar() { DekiScatterRegisterAssetLoader(); }
};
static ScatterLoaderRegistrar s_ScatterLoaderRegistrar;
}  // namespace

}  // namespace DekiScatter
