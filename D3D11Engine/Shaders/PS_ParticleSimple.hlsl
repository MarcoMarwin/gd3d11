//--------------------------------------------------------------------------------------
// Non-additive particle pixel shader with scene lighting adaptation.
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>
SamplerState SS_Linear : register( s0 );
SamplerComparisonState SS_Comp : register( s2 );
Texture2D TX_Texture0 : register( t0 );
Texture2D TX_RainShadowmap : register( t4 );
cbuffer ParticleWeatherShadow : register( b2 ) {
    matrix PW_RainViewProj;
    float PW_HasRainShadowmap;
    float3 PW_Pad;
};
#ifdef USE_FFDATA
struct FFData {
    float4 textureFactor;
};
cbuffer cbFFData : register( b0 ) {
    FFData cbFFData;
};
#endif
struct PS_INPUT
{
    float2 vTexcoord        : TEXCOORD0;
    float2 vTexcoord2       : TEXCOORD1;
    float4 vDiffuse         : TEXCOORD2;
    float3 vNormalVS        : TEXCOORD4;
    float3 vViewPosition    : TEXCOORD5;
    float4 vCurrClipPos     : TEXCOORD6;
    float4 vPrevClipPos     : TEXCOORD7;
    float vParticleLightingScale : TEXCOORD8;
    float4 vPosition        : SV_POSITION;
};
float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    float4 color = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);
    const bool alphaTestParticle = Input.vParticleLightingScale >= 3.5f && Input.vParticleLightingScale < 4.5f;
    if (alphaTestParticle)
    {
        clip(color.a - 0.20f);
        color.a = saturate((color.a - 0.20f) / 0.30f);
    }
    color *= Input.vDiffuse;
#ifdef USE_FFDATA
    color *= cbFFData.textureFactor;
#endif
    float outdoorExposure = 1.0f;
#ifndef USE_FFDATA
    if (PW_HasRainShadowmap > 0.5f && (AC_RainFXWeight > 0.001f || AC_SnowAccumulation >= 0.14f))
    {
        float4 rainPos = mul(float4(Input.vNormalVS, 1.0f), PW_RainViewProj);
        if (abs(rainPos.w) > 1.0e-5f)
        {
            float3 rainNDC = rainPos.xyz / rainPos.w;
            float2 rainUV = rainNDC.xy * float2(0.5f, -0.5f) + 0.5f;
            if (rainUV.x > 0.002f && rainUV.x < 0.998f && rainUV.y > 0.002f && rainUV.y < 0.998f && rainNDC.z > 0.0f && rainNDC.z < 1.0f)
            {
                outdoorExposure = TX_RainShadowmap.SampleCmpLevelZero(SS_Comp, rainUV, rainNDC.z - 0.0005f);
            }
        }
    }
#endif
    const bool dustParticle = (Input.vParticleLightingScale >= 6.5f && Input.vParticleLightingScale < 7.5f);
    if (dustParticle && AC_SnowAccumulation >= 0.14f && outdoorExposure > 0.25f)
    {
        float snowDustWeight = smoothstep(0.14f, 0.45f, AC_SnowAccumulation) * smoothstep(0.25f, 0.75f, outdoorExposure);
        float dustLuma = dot(color.rgb, float3(0.2126f, 0.7152f, 0.0722f));
        float3 snowDustColor = float3(0.86f, 0.87f, 0.87f) * lerp(0.88f, 1.12f, saturate(dustLuma * 1.4f));
        color.rgb = lerp(color.rgb, snowDustColor, snowDustWeight);
    }
    color = ApplySceneParticleLightingEx(color, Input.vParticleLightingScale, outdoorExposure, length(Input.vViewPosition));

    const bool soapFoam = (Input.vParticleLightingScale >= 5.5f && Input.vParticleLightingScale < 6.5f);
    if (soapFoam)
    {
        // Soap foam is non-emissive floor cleaning lather. Scale daytime brightness down
        // to a natural matte level (35%) and soften opacity (70%) so it sits believably on indoor and shadowed floors.
        color.rgb *= 0.35f;
        color.a *= 0.35f;
    }

    return color;
}
