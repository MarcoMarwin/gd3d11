//--------------------------------------------------------------------------------------
// FSR 1.2 RCAS sharpening for the non-FSR SHARPEN_SIMPLE path (with lower-limiter
// halo suppression and safe black/NaN guards, adapted from Luma RCAS.hlsl).
//--------------------------------------------------------------------------------------

#if FEATURE_LEVEL_10
#define rcp(x) (1.0f / (x))
#endif

Texture2D TX_Texture0 : register( t0 );

cbuffer PfxSharpenConstantBuffer : register( b0 )
{
    float2 G_Pad0; // Keeps legacy 16-byte CB ABI layout (previously TextureSize)
    float G_SharpenStrength;
    float G_pad1;
};

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

#define RCAS_LIMIT ( 0.25f - ( 1.0f / 16.0f ) )

float RCASLuma( float3 rgb )
{
    return dot( rgb, float3( 0.5f, 1.0f, 0.5f ) );
}

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    uint tw, th;
    TX_Texture0.GetDimensions( tw, th );
    const int2 maxP = int2( max( int( tw ) - 1, 0 ), max( int( th ) - 1, 0 ) );
    const int2 p = clamp( int2( Input.vPosition.xy ), int2( 0, 0 ), maxP );

    const float4 center = TX_Texture0.Load( int3( p, 0 ) );
    const float sharpness = saturate( G_SharpenStrength );
    if ( sharpness <= 0.001f )
        return center;

    const float3 e = max( center.rgb, 0.0f );
    const float3 b = max( TX_Texture0.Load( int3( p.x, max( p.y - 1, 0 ), 0 ) ).rgb, 0.0f );
    const float3 h = max( TX_Texture0.Load( int3( p.x, min( p.y + 1, maxP.y ), 0 ) ).rgb, 0.0f );
    const float3 d = max( TX_Texture0.Load( int3( max( p.x - 1, 0 ), p.y, 0 ) ).rgb, 0.0f );
    const float3 f = max( TX_Texture0.Load( int3( min( p.x + 1, maxP.x ), p.y, 0 ) ).rgb, 0.0f );

    // Normalize relative to local peak across ALL RGB channels of all 5 taps.
    const float pE = max( e.r, max( e.g, e.b ) );
    const float pB = max( b.r, max( b.g, b.b ) );
    const float pH = max( h.r, max( h.g, h.b ) );
    const float pD = max( d.r, max( d.g, d.b ) );
    const float pF = max( f.r, max( f.g, f.b ) );
    const float localPeak = max( 1.0f, max( pE, max( max( pB, pH ), max( pD, pF ) ) ) );
    const float invPeak = rcp( localPeak );
    const float3 en = e * invPeak;
    const float3 bn = b * invPeak;
    const float3 hn = h * invPeak;
    const float3 dn = d * invPeak;
    const float3 fn = f * invPeak;

    const float bL = RCASLuma( bn );
    const float dL = RCASLuma( dn );
    const float eL = RCASLuma( en );
    const float fL = RCASLuma( fn );
    const float hL = RCASLuma( hn );

    // FSR 1.2 lower-limiter compensation eliminates dark undershoot rings.
    const float minRingL = max( min( min( bL, dL ), min( fL, hL ) ), 1.0e-6f );
    const float lowerLimiterMultiplier = saturate( eL * rcp( minRingL ) );

    const float3 minRGB = min( min( bn, dn ), min( fn, hn ) );
    const float3 maxRGB = max( max( bn, dn ), max( fn, hn ) );
    const float3 hitMin = minRGB * rcp( max( 4.0f * maxRGB, 1.0e-6f ) ) * lowerLimiterMultiplier;
    const float3 hitMax = ( 1.0f - maxRGB ) * rcp( min( 4.0f * minRGB - 4.0f, -1.0e-6f ) );

    const float3 lobeRGB = max( -hitMin, hitMax );
    const float localLobe = max( lobeRGB.r, max( lobeRGB.g, lobeRGB.b ) );
    const float lobe = max( -RCAS_LIMIT, min( localLobe, 0.0f ) ) * sharpness;
    const float3 outColor = ( ( bn + dn + fn + hn ) * lobe + en ) * rcp( 4.0f * lobe + 1.0f );

    return float4( max( outColor * localPeak, 0.0f ), center.a );
}
