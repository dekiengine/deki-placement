// Package entry point for deki-placement.
#include "DekiPlacementAPI.h"
#include <deki/interop/Plugin.h>

extern void DekiPlacementRegisterComponents();
extern int DekiPlacementGetAutoComponentCount();
extern const Deki::ComponentMeta* DekiPlacementGetAutoComponentMeta(int index);

#ifdef DEKI_EDITOR

static bool s_PlacementRegistered = false;

extern "C"
{
    DEKI_PLACEMENT_API int DekiPlacementEnsureRegistered(void)
    {
        if (s_PlacementRegistered)
        {
            return ::DekiPlacementGetAutoComponentCount();
        }
        s_PlacementRegistered = true;
        ::DekiPlacementRegisterComponents();
        return ::DekiPlacementGetAutoComponentCount();
    }

    DEKI_PLUGIN_API const char* DekiPluginGetName(void)
    {
        return "Deki Placement Package";
    }
    DEKI_PLUGIN_API const char* DekiPluginGetVersion(void)
    {
#ifdef DEKI_PACKAGE_VERSION
        return DEKI_PACKAGE_VERSION;
#else
        return "0.0.0-dev";
#endif
    }
    DEKI_PLUGIN_API int DekiPluginInit(void)
    {
        return 0;
    }
    DEKI_PLUGIN_API void DekiPluginShutdown(void)
    {
        s_PlacementRegistered = false;
    }
    DEKI_PLUGIN_API int DekiPluginGetComponentCount(void)
    {
        return ::DekiPlacementGetAutoComponentCount();
    }
    DEKI_PLUGIN_API const Deki::ComponentMeta* DekiPluginGetComponentMeta(int index)
    {
        return ::DekiPlacementGetAutoComponentMeta(index);
    }
    DEKI_PLUGIN_API void DekiPluginRegisterComponents(void)
    {
        DekiPlacementEnsureRegistered();
    }
}  // extern "C"

#endif  // DEKI_EDITOR
