//--------------------------------------------------------------------------------------
// Karis-weighted linear HDR soft-knee bloom prefilter (replaces post-tonemap cutoff).
// Runs in linear HDR space scaled by auto-exposure so torches, spells, and daylight stay
// consistent with F11 BloomThreshold / BloomStrength without firefly strobing.
//--------------------------------------------------------------------------------------

#include <hdr.h>

SamplerState SS_Linear : register( s0 );
Texture2D TX_Scene : register( t0 );
Texture2D TX_Lum : register( t1 );

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float3 QuadraticSoftKneeThreshold( float3 color, float threshold, float softKnee )
{
    const float eps = 1.0e-6f;
    float br = max( max( color.r, color.g ), max( color.b, eps ) );
    float k = max( eps, softKnee );
    float3 curve = float3( threshold - k, k * 2.0f, 0.25f / k );
    float rq = clamp( br - curve.x, 0.0f, curve.y );
    rq = curve.z * rq * rq;
    return color * max( rq, br - threshold ) * rcp( br );
}

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    uint sw, sh;
    TX_Scene.GetDimensions( sw, sh );
    const float2 invRes = float2( rcp( max( float( sw ), 1.0f ) ), rcp( max( float( sh ), 1.0f ) ) );
    const float exposure = GetToneMapExposure( TX_Lum, SS_Linear, 0.18f, 1.00f, 1.50f );

    // 5-tap cross Karis average suppresses single-pixel spark/specular fireflies.
    // Clamp UVs to half-texel bounds because Gothic's linear sampler uses ADDRESS_WRAP.
    const float2 halfTexel = 0.5f * invRes;
    const float2 maxUV = 1.0f - halfTexel;
    const float2 o = invRes * 1.5f;
    const float3 c0 = clamp( TX_Scene.SampleLevel( SS_Linear, clamp( Input.vTexcoord, halfTexel, maxUV ), 0 ).rgb * exposure, 0.0f, 16.0f );
    const float3 c1 = clamp( TX_Scene.SampleLevel( SS_Linear, clamp( Input.vTexcoord + float2(  o.x,  o.y ), halfTexel, maxUV ), 0 ).rgb * exposure, 0.0f, 16.0f );
    const float3 c2 = clamp( TX_Scene.SampleLevel( SS_Linear, clamp( Input.vTexcoord + float2( -o.x,  o.y ), halfTexel, maxUV ), 0 ).rgb * exposure, 0.0f, 16.0f );
    const float3 c3 = clamp( TX_Scene.SampleLevel( SS_Linear, clamp( Input.vTexcoord + float2(  o.x, -o.y ), halfTexel, maxUV ), 0 ).rgb * exposure, 0.0f, 16.0f );
    const float3 c4 = clamp( TX_Scene.SampleLevel( SS_Linear, clamp( Input.vTexcoord + float2( -o.x, -o.y ), halfTexel, maxUV ), 0 ).rgb * exposure, 0.0f, 16.0f );

    const float3 lumaW = float3( 0.2126f, 0.7152f, 0.0722f );
    const float w0 = rcp( 1.0f + dot( c0, lumaW ) );
    const float w1 = rcp( 1.0f + dot( c1, lumaW ) );
    const float w2 = rcp( 1.0f + dot( c2, lumaW ) );
    const float w3 = rcp( 1.0f + dot( c3, lumaW ) );
    const float w4 = rcp( 1.0f + dot( c4, lumaW ) );
    const float3 avg = ( c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3 + c4 * w4 ) * rcp( max( w0 + w1 + w2 + w3 + w4, 1.0e-5f ) );

    const float threshold = max( HDR_Threshold * 1.15f, 0.05f );
    // Clamp softKnee <= threshold so curve.x >= 0 (zero amplification/haze near black at low BloomThreshold).
    const float softKnee = min( threshold, max( 0.35f, threshold * 0.50f ) );
    return float4( max( QuadraticSoftKneeThreshold( avg, threshold, softKnee ), 0.0f ), 1.0f );
}
