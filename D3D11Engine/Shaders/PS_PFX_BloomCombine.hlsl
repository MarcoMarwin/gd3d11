//--------------------------------------------------------------------------------------
// Multi-resolution bloom combine pass with 4-fetch uniform cubic B-spline bicubic
// upsampling (adapted from Luma Bloom.hlsl) to eliminate bilinear ringing/blockiness.
//--------------------------------------------------------------------------------------

#if FEATURE_LEVEL_10
#define rcp(x) (1.0f / (x))
#endif

SamplerState SS_Linear : register( s0 );
Texture2D TX_BaseBloom : register( t0 );
Texture2D TX_WideBloom : register( t1 );

cbuffer BloomCombineSettings : register( b0 )
{
    float BC_BaseWeight;
    float BC_WideWeight;
    float2 BC_Pad;
};

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float3 SampleBicubicBSpline( Texture2D tex, float2 uv )
{
    uint w, h;
    tex.GetDimensions( w, h );
    const float2 srcSize = float2( max( float( w ), 1.0f ), max( float( h ), 1.0f ) );
    const float2 invSrcSize = rcp( srcSize );

    const float2 coordGrid = uv * srcSize - 0.5f;
    const float2 idx = floor( coordGrid );
    const float2 fracP = coordGrid - idx;
    const float2 oneF = 1.0f - fracP;
    const float2 oneF2 = oneF * oneF;
    const float2 frac2 = fracP * fracP;

    const float2 w0 = ( 1.0f / 6.0f ) * oneF2 * oneF;
    const float2 w1 = ( 2.0f / 3.0f ) - 0.5f * frac2 * ( 2.0f - fracP );
    const float2 w2 = ( 2.0f / 3.0f ) - 0.5f * oneF2 * ( 2.0f - oneF );
    const float2 w3 = ( 1.0f / 6.0f ) * frac2 * fracP;
    const float2 g0 = w0 + w1;
    const float2 g1 = w2 + w3;

    const float2 h0 = ( w1 / max( g0, 1.0e-5f ) ) - 0.5f + idx;
    const float2 h1 = ( w3 / max( g1, 1.0e-5f ) ) + 1.5f + idx;

    const float2 halfTexel = 0.5f * invSrcSize;
    const float2 maxUV = 1.0f - halfTexel;
    float3 t00 = tex.SampleLevel( SS_Linear, clamp( float2( h0.x, h0.y ) * invSrcSize, halfTexel, maxUV ), 0 ).rgb;
    float3 t10 = tex.SampleLevel( SS_Linear, clamp( float2( h1.x, h0.y ) * invSrcSize, halfTexel, maxUV ), 0 ).rgb;
    float3 t01 = tex.SampleLevel( SS_Linear, clamp( float2( h0.x, h1.y ) * invSrcSize, halfTexel, maxUV ), 0 ).rgb;
    float3 t11 = tex.SampleLevel( SS_Linear, clamp( float2( h1.x, h1.y ) * invSrcSize, halfTexel, maxUV ), 0 ).rgb;

    t00 = lerp( t01, t00, g0.y );
    t10 = lerp( t11, t10, g0.y );
    return max( lerp( t10, t00, g0.x ), 0.0f );
}

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    const float3 baseBloom = max( TX_BaseBloom.SampleLevel( SS_Linear, Input.vTexcoord, 0 ).rgb, 0.0f );
    const float3 wideBloom = SampleBicubicBSpline( TX_WideBloom, Input.vTexcoord );
    return float4( max( baseBloom * BC_BaseWeight + wideBloom * BC_WideWeight, 0.0f ), 1.0f );
}
