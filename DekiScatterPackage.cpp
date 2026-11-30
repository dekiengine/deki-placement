// Package entry point for deki-scatter.
#include "DekiScatterAPI.h"
#include <deki/interop/Plugin.h>

extern void DekiScatterRegisterComponents();
extern int DekiScatterGetAutoComponentCount();
extern const Deki::ComponentMeta* DekiScatterGetAutoComponentMeta(int index);

#ifdef DEKI_EDITOR

static bool s_ScatterRegistered = false;

extern "C"
{
    DEKI_SCATTER_API int DekiScatterEnsureRegistered(void)
    {
        if (s_ScatterRegistered)
        {
            return ::DekiScatterGetAutoComponentCount();
        }
        s_ScatterRegistered = true;
        ::DekiScatterRegisterComponents();
        return ::DekiScatterGetAutoComponentCount();
    }

    DEKI_PLUGIN_API const char* DekiPluginGetName(void)
    {
        return "Deki Scatter Package";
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
        s_ScatterRegistered = false;
    }
    DEKI_PLUGIN_API int DekiPluginGetComponentCount(void)
    {
        return ::DekiScatterGetAutoComponentCount();
    }
    DEKI_PLUGIN_API const Deki::ComponentMeta* DekiPluginGetComponentMeta(int index)
    {
        return ::DekiScatterGetAutoComponentMeta(index);
    }
    DEKI_PLUGIN_API void DekiPluginRegisterComponents(void)
    {
        DekiScatterEnsureRegistered();
    }
}  // extern "C"

#endif  // DEKI_EDITOR
