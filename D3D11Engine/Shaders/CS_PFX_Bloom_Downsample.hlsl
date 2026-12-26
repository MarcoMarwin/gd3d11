//--------------------------------------------------------------------------------------
// Compute Shader - Bloom Downsample (6-mip Jimenez / CoD pyramid, adapted from Kirides)
// 13-tap downsample filter. Reads the source texture (t0), writes half-size UAV (u0).
// With BLOOM_PREFILTER=1 this is the first pass: NaN/Inf sanitization, Karis 2x2 group
// averaging (firefly suppression), and soft-knee quadratic threshold.
//--------------------------------------------------------------------------------------

SamplerState SS_LinearClamp : register( s0 );
Texture2D TX_Source : register( t0 );

RWTexture2D<float4> OutputTexture : register( u0 );

cbuffer BloomConstantBuffer : register( b0 )
{
    float2 B_TexelSize;    // 1 / source dimensions
    float  B_Threshold;    // brightness threshold (prefilter only)
    float  B_Knee;         // soft-knee width (prefilter only)
    float  B_Intensity;    // composite strength (unused here)
    float  B_FilterRadius; // upsample tent radius (unused here)
    float2 B_Pad;
};

float Luma( float3 c )
{
    return dot( c, float3( 0.2126f, 0.7152f, 0.0722f ) );
}

#if BLOOM_PREFILTER
// Guard against stray NaN/Inf/negative values in HDR scene color (fp16 overflow or
// degenerate normalize) so Karis weights never poison the entire mip pyramid.
static const float kBloomMaxInput = 4096.0f;

float SanitizeChannel( float v )
{
    return ( ( asuint( v ) & 0x7F800000u ) == 0x7F800000u ) ? 0.0f : clamp( v, 0.0f, kBloomMaxInput );
}

float3 SampleSrc( float2 uv, float2 offset )
{
    float3 c = TX_Source.SampleLevel( SS_LinearClamp, uv + offset * B_TexelSize, 0 ).rgb;
    return float3( SanitizeChannel( c.r ), SanitizeChannel( c.g ), SanitizeChannel( c.b ) );
}

float KarisWeight( float3 c )
{
    return 1.0f / ( 1.0f + Luma( c ) );
}

float3 KarisGroup( float3 a, float3 b, float3 c, float3 d )
{
    float wa = KarisWeight( a );
    float wb = KarisWeight( b );
    float wc = KarisWeight( c );
    float wd = KarisWeight( d );
    float wsum = wa + wb + wc + wd;
    return ( a * wa + b * wb + c * wc + d * wd ) / max( wsum, 1.0e-5f );
}

float3 ApplyThreshold( float3 color )
{
    float br = max( color.r, max( color.g, color.b ) );
    float threshold = max( B_Threshold, 0.05f );
    float knee = max( min( threshold, B_Knee ), 1.0e-4f );
    float3 curve = float3( threshold - knee, 2.0f * knee, 0.25f / knee );
    float rq = clamp( br - curve.x, 0.0f, curve.y );
    rq = curve.z * rq * rq;
    return max( color * max( rq, br - threshold ) / max( br, 1.0e-5f ), 0.0f );
}
#else
float3 SampleSrc( float2 uv, float2 offset )
{
    return max( TX_Source.SampleLevel( SS_LinearClamp, uv + offset * B_TexelSize, 0 ).rgb, 0.0f );
}
#endif

[numthreads(8, 8, 1)]
void CSMain( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outSize;
    OutputTexture.GetDimensions( outSize.x, outSize.y );

    if ( DTid.x >= outSize.x || DTid.y >= outSize.y )
        return;

    float2 uv = ( float2( DTid.xy ) + 0.5f ) / float2( outSize );

    float3 a = SampleSrc( uv, float2( -2, -2 ) );
    float3 b = SampleSrc( uv, float2(  0, -2 ) );
    float3 c = SampleSrc( uv, float2(  2, -2 ) );
    float3 d = SampleSrc( uv, float2( -2,  0 ) );
    float3 e = SampleSrc( uv, float2(  0,  0 ) );
    float3 f = SampleSrc( uv, float2(  2,  0 ) );
    float3 g = SampleSrc( uv, float2( -2,  2 ) );
    float3 h = SampleSrc( uv, float2(  0,  2 ) );
    float3 i = SampleSrc( uv, float2(  2,  2 ) );
    float3 j = SampleSrc( uv, float2( -1, -1 ) );
    float3 k = SampleSrc( uv, float2(  1, -1 ) );
    float3 l = SampleSrc( uv, float2( -1,  1 ) );
    float3 m = SampleSrc( uv, float2(  1,  1 ) );

#if BLOOM_PREFILTER
    float3 result  = KarisGroup( j, k, l, m ) * 0.5f;
    result += KarisGroup( a, b, d, e ) * 0.125f;
    result += KarisGroup( b, c, e, f ) * 0.125f;
    result += KarisGroup( d, e, g, h ) * 0.125f;
    result += KarisGroup( e, f, h, i ) * 0.125f;
    result = ApplyThreshold( result );
#else
    float3 result  = e * 0.125f;
    result += ( a + c + g + i ) * 0.03125f;
    result += ( b + d + f + h ) * 0.0625f;
    result += ( j + k + l + m ) * 0.125f;
#endif

    OutputTexture[DTid.xy] = float4( max( result, 0.0f ), 1.0f );
}
