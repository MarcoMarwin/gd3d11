//--------------------------------------------------------------------------------------
// Pre-tonemap linear HDR bloom composition -> single FidelityFX LPM tonemap pass.
// Bloom buffer holds raw linear HDR bloom (from 6-mip Jimenez/CoD compute pyramid on
// SM5 or energy-matched PS pyramid on FL10), added directly before LpmFilter().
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

    float3 combinedHDR = HDRColor;
    [branch] if ( HDR_BloomStrength > 0.001f )
    {
        const float3 bloomLin = max( TX_Bloom.SampleLevel( SS_Linear, Input.vTexcoord, 0 ).rgb, 0.0f );
        // Normalized for 6-mip additive tent pyramid so BloomStrength 0.00=off, 1.00=balanced, 2.00=strong.
        combinedHDR = max( HDRColor + bloomLin * ( 0.20f * HDR_BloomStrength ), 0.0f );
    }

    FfxFloat32x3 color = max( combinedHDR * exposure, 0.0f );
    LpmFilter( color.r, color.g, color.b,
        FFX_TRUE, FFX_FALSE, FFX_FALSE, FFX_FALSE, FFX_FALSE, FFX_FALSE );
    const float3 toneMapped = saturate( lerp( saturate( combinedHDR ), saturate( color ), HDRToneMapBlend() ) );
    return float4( toneMapped, 1.0f );
}
