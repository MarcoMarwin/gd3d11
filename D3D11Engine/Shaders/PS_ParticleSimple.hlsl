//--------------------------------------------------------------------------------------
// Non-additive particle pixel shader with scene lighting adaptation.
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>
SamplerState SS_Linear : register( s0 );
Texture2D TX_Texture0 : register( t0 );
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
bool IsSoapFoamTexture(Texture2D tex)
{
    uint w, h;
    tex.GetDimensions(w, h);
    [branch] if (w != 64 || h != 64)
        return false;
    // SOAPFOAM.TGA is 64x64 with its asymmetrical foam blob in the upper-left quadrant (UV ~0.25).
    // The center (0.5) and corners (0.85) are completely transparent empty space.
    float4 pBlob = tex.SampleLevel(SS_Linear, float2(0.25f, 0.25f), 0);
    float4 pCorner = tex.SampleLevel(SS_Linear, float2(0.85f, 0.85f), 0);
    return (pBlob.a > 0.35f) && (pBlob.r > 0.50f) && (pCorner.a < 0.15f);
}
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
    color = ApplySceneParticleLighting(color, Input.vParticleLightingScale);

    const bool soapFoam = (Input.vParticleLightingScale >= 5.5f && Input.vParticleLightingScale < 6.5f)
        || IsSoapFoamTexture(TX_Texture0);
    if (soapFoam)
    {
        // Soap foam is non-emissive floor cleaning lather. Scale daytime brightness down
        // to a natural matte level (35%) and soften opacity (70%) so it sits believably on indoor and shadowed floors.
        color.rgb *= 0.35f;
        color.a *= 0.35f;
    }

    return color;
}
