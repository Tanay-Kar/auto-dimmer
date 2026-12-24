#include "app.h"
#include "curve.h"
#include "system.h"
#include "worker.h"
#include "window.h"
#include "overlay.h"

void SaveInt(const wchar_t* key, int v) {
    WritePrivateProfileStringW(L"dimmer", key, std::to_wstring(v).c_str(), g_ini.c_str());
}

// ---------------- Backlight (WMI) ----------------

// ---------------- Capture (Desktop Duplication) ----------------
std::wstring InternalDisplayName() {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm)) return L"";
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr))
        return L"";
    for (UINT32 i = 0; i < np; i++) {
        auto t = paths[i].targetInfo.outputTechnology;
        if (t != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL &&
            t != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED &&
            t != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED) continue;
        DISPLAYCONFIG_SOURCE_DEVICE_NAME n{};
        n.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(n),
                    paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id};
        if (!DisplayConfigGetDeviceInfo(&n.header)) return n.viewGdiDeviceName;
    }
    return L"";
}
