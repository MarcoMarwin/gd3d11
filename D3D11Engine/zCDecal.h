#pragma once

#include "HookedFunctions.h"
#include "zCMaterial.h"
#include "zCVisual.h"

struct DecalSettings {
    zCMaterial* DecalMaterial;
    XMFLOAT2 DecalSize;
    XMFLOAT2 DecalOffset;
    BOOL DecalTwoSided;
    BOOL IgnoreDayLight;
    BOOL DecalOnTop;
};

class zCDecal : public zCVisual {
public:
    DecalSettings* GetDecalSettings() {
        return reinterpret_cast<DecalSettings*>(THISPTR_OFFSET( GothicMemoryLocations::zCDecal::Offset_DecalSettings ));
    }

    bool GetAlphaTestEnabled() {
        int alphaFunc = GetDecalSettings()->DecalMaterial->GetAlphaFunc();
        return alphaFunc == zMAT_ALPHA_FUNC_NONE || alphaFunc == zMAT_ALPHA_FUNC_TEST;
    }

    float GetDecalTexAniFPS() {
        DecalSettings* settings = GetDecalSettings();
        if ( settings && settings->DecalMaterial ) {
            zCTexAniCtrl* ctrl = settings->DecalMaterial->GetTexAniCtrl();
            if ( ctrl ) {
                return ctrl->AniFPS * 1000.0f;
            }
        }
        return 0.0f;
    }

    void SetDecalTexAniFPS( float fps ) {
        DecalSettings* settings = GetDecalSettings();
        if ( settings && settings->DecalMaterial ) {
            zCTexAniCtrl* ctrl = settings->DecalMaterial->GetTexAniCtrl();
            if ( ctrl ) {
                ctrl->AniFPS = fps * 0.001f;
            }
        }
    }
};
