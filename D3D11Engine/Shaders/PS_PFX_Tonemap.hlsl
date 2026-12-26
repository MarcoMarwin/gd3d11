//--------------------------------------------------------------------------------------
// FL10 / pixel-shader fallback Karis-weighted linear HDR soft-knee bloom prefilter.
// Matches the threshold and energy scale of the SM5 6-mip compute bloom pyramid so
// PS_PFX_HDR.hlsl produces consistent BloomStrength response on both paths.
//--------------------------------------------------------------------------------------

#include <hdr.h>

SamplerState SS_Linear : register( s0 );
Texture2D TX_Scene : register( t0 );

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float SanitizeBloomChannel( float v )
{
#if FEATURE_LEVEL_10
    return clamp( v, 0.0f, 4096.0f );
#else
    return ( ( asuint( v ) & 0x7F800000u ) == 0x7F800000u ) ? 0.0f : clamp( v, 0.0f, 4096.0f );
#endif
}

float3 SampleBloomSafe( float2 uv )
{
    float3 c = TX_Scene.SampleLevel( SS_Linear, uv, 0 ).rgb;
    return float3( SanitizeBloomChannel( c.r ), SanitizeBloomChannel( c.g ), SanitizeBloomChannel( c.b ) );
}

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

    // 5-tap cross Karis average suppresses single-pixel spark/specular fireflies.
    // Clamp UVs to half-texel bounds because Gothic's linear sampler uses ADDRESS_WRAP.
    const float2 halfTexel = 0.5f * invRes;
    const float2 maxUV = 1.0f - halfTexel;
    const float2 o = invRes * 1.5f;
    const float3 c0 = SampleBloomSafe( clamp( Input.vTexcoord, halfTexel, maxUV ) );
    const float3 c1 = SampleBloomSafe( clamp( Input.vTexcoord + float2(  o.x,  o.y ), halfTexel, maxUV ) );
    const float3 c2 = SampleBloomSafe( clamp( Input.vTexcoord + float2( -o.x,  o.y ), halfTexel, maxUV ) );
    const float3 c3 = SampleBloomSafe( clamp( Input.vTexcoord + float2(  o.x, -o.y ), halfTexel, maxUV ) );
    const float3 c4 = SampleBloomSafe( clamp( Input.vTexcoord + float2( -o.x, -o.y ), halfTexel, maxUV ) );

    const float3 lumaW = float3( 0.2126f, 0.7152f, 0.0722f );
    const float w0 = rcp( 1.0f + dot( c0, lumaW ) );
    const float w1 = rcp( 1.0f + dot( c1, lumaW ) );
    const float w2 = rcp( 1.0f + dot( c2, lumaW ) );
    const float w3 = rcp( 1.0f + dot( c3, lumaW ) );
    const float w4 = rcp( 1.0f + dot( c4, lumaW ) );
    const float3 avg = ( c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3 + c4 * w4 ) * rcp( max( w0 + w1 + w2 + w3 + w4, 1.0e-5f ) );

    const float threshold = max( HDR_Threshold, 0.05f );
    const float softKnee = min( threshold, 0.50f );
    // Scale up 2.25x so the averaged 3-mip PS fallback matches the energy of the 6-mip additive CS pyramid.
    return float4( max( QuadraticSoftKneeThreshold( avg, threshold, softKnee ) * 2.25f, 0.0f ), 1.0f );
}
