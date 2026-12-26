#ifndef _HDR_H
#define _HDR_H

cbuffer HDR_Settings : register(b0)
{
    float HDR_MiddleGray;
    float HDR_LumWhite;
    float HDR_Threshold;
    float HDR_BloomStrength;
};

#define FFX_GPU
#define FFX_HLSL
#include "FidelityFX/ffx_core.h"
#if FEATURE_LEVEL_10
// ps_4_0 does not support the SM5 rcp() intrinsic required inside ffx_lpm.h.
#define rcp(x) (1.0f / (x))
#endif

cbuffer LPM_Constants : register(b1)
{
    uint4 LPM_Ctl[24];
};

FfxUInt32x4 LpmFilterCtl(FfxUInt32 index)
{
    return LPM_Ctl[index];
}

#include "FidelityFX/lpm/ffx_lpm.h"
// Note: HDR_MiddleGray and HDR_LumWhite are retained in HDR_Settings for cbuffer
// layout compatibility with HDRSettingsConstantBuffer (ConstantBufferStructs.h).
// GetToneMapExposure() intentionally keeps Gothic's calibrated 0.18 middle gray
// and [1.00, 1.50] exposure clamp (default HDRMiddleGray=0.8 is legacy).
float GetToneMapExposure(Texture2D lumTex, SamplerState samplerState, float middleGray, float minimumExposure, float maximumExposure)
{
    // Mip 16 clamps to the highest mip (2x2 linear average / 1x1) for any power-of-2 LUM_SIZE.
    const float fLumAvg = max(lumTex.SampleLevel(samplerState, float2(0.5f, 0.5f), 16).r, 0.001f);
    return clamp(middleGray / fLumAvg, minimumExposure, maximumExposure);
}

float HDRToneMapBlend()
{
    return 0.90f;
}

float3 LPMToneMap(float3 vColor, Texture2D lumTex, SamplerState samplerState)
{
    FfxFloat32x3 color = max(vColor * GetToneMapExposure(lumTex, samplerState, 0.18f, 1.00f, 1.50f), 0.0f);
    LpmFilter(color.r, color.g, color.b,
        FFX_TRUE, FFX_FALSE, FFX_FALSE, FFX_FALSE, FFX_FALSE, FFX_FALSE);
    return saturate(lerp(saturate(vColor), saturate(color), HDRToneMapBlend()));
}
#endif
