//--------------------------------------------------------------------------------------
// Pre-tonemap linear HDR bloom composition -> single FidelityFX LPM tonemap pass.
// Bloom buffer holds exposure-scaled linear HDR bloom; convert back to pre-exposure
// linear scale so LPMToneMap() applies exposure and highlight rolloff exactly once.
//--------------------------------------------------------------------------------------

#include <hdr.h>

SamplerState SS_Linear : register( s0 );
Texture2D TX_Scene : register( t0 );
Texture2D TX_Lum : register( t1 );
Texture2D TX_Bloom : register( t2 );

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    const float3 HDRColor = max( TX_Scene.SampleLevel( SS_Linear, Input.vTexcoord, 0 ).rgb, 0.0f );
    const float exposure = GetToneMapExposure( TX_Lum, SS_Linear, 0.18f, 1.00f, 1.50f );
    const float3 bloomLin = max( TX_Bloom.SampleLevel( SS_Linear, Input.vTexcoord, 0 ).rgb, 0.0f ) / max( exposure, 0.10f );

    // Add calibrated bloom in linear HDR space BEFORE LPMToneMap() (prevents milky snow/sky at default BloomStrength=1.0).
    const float3 combinedHDR = max( HDRColor + bloomLin * ( 0.10f * HDR_BloomStrength ), 0.0f );
    FfxFloat32x3 color = max( combinedHDR * exposure, 0.0f );
    LpmFilter( color.r, color.g, color.b,
        FFX_TRUE, FFX_FALSE, FFX_FALSE, FFX_FALSE, FFX_FALSE, FFX_FALSE );
    const float3 toneMapped = saturate( lerp( saturate( combinedHDR ), saturate( color ), HDRToneMapBlend() ) );
    return float4( toneMapped, 1.0f );
}
