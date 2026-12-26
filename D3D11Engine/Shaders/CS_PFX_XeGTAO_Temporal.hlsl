// Temporal AO accumulation pass for XeGTAO (adapted from Luma XeGTAOTemporal.hlsl).
// Uses two single-component R32_FLOAT history textures (universally guaranteed typed UAV store in D3D11.0).
// Stabilizes per-frame Hilbert/R2 noise under FSR3 without leaving ghosting trails:
//   - Reprojects unjittered clip-space depth using prevVP * currInvVP (row-vector HLSL mul).
//   - Rejects history taps whose view-space depth differs by > DepthTolerance (3%).
//   - Clamps accepted history to the current frame's 3x3 neighborhood.
//   - Bypasses history completely on sky pixels and NPC receiver pixels (zero NPC ghosting).

cbuffer GTAOTemporalCB : register( b0 )
{
    float4x4 Reprojection;   // CPU stores prevVP * currInvVP (HLSL column-major reads transpose -> row-vec mul)
    float2   JitterOffset;   // UV offset matching PS_PFX_SkyVelocity (currentUV = uv - JitterOffset)
    float2   InvSize;        // (1/width, 1/height)
    int      Width;
    int      Height;
    float    HistoryWeight;  // 0 on reset/first frame, ~0.85 during steady frames
    float    DepthTolerance; // Relative view-Z rejection threshold (0.03)
};

Texture2D<uint>  g_srcCurrentAO    : register( t0 ); // R8_UINT (0..255)
Texture2D<float> g_srcHistoryAO    : register( t1 ); // R32_FLOAT (AO [0..1])
Texture2D<float> g_srcViewDepth    : register( t2 ); // R32_FLOAT mip 0 linear view-Z
Texture2D<float> g_srcRawDepth     : register( t3 ); // Reversed-Z infinite device depth
Texture2D<float> g_srcNpcMask      : register( t4 ); // NPC receiver mask (>0.5 = NPC)
Texture2D<float> g_srcHistoryDepth : register( t5 ); // R32_FLOAT (linear view-Z)

RWTexture2D<uint>  g_outTemporalAO   : register( u0 ); // R8_UINT (0..255)
RWTexture2D<float> g_outHistoryAO    : register( u1 ); // R32_FLOAT
RWTexture2D<float> g_outHistoryDepth : register( u2 ); // R32_FLOAT

[numthreads( 8, 8, 1 )]
void CSTemporalPass( uint2 dtid : SV_DispatchThreadID )
{
    if ( dtid.x >= (uint)Width || dtid.y >= (uint)Height )
        return;

    const int2 pix = int2( dtid );
    const float currentAO = float( g_srcCurrentAO.Load( int3( pix, 0 ) ) ) * ( 1.0f / 255.0f );
    const float viewZ = max( g_srcViewDepth.Load( int3( pix, 0 ) ), 0.0f );
    const float rawDepth = g_srcRawDepth.Load( int3( pix, 0 ) );
    const bool isNpc = g_srcNpcMask.Load( int3( pix, 0 ) ) > 0.5f;

    // Never accumulate sky or dynamic NPC pixels (prevents dark AO trails/smearing).
    if ( HistoryWeight <= 0.001f || rawDepth <= 1.0e-7f || isNpc )
    {
        g_outTemporalAO[dtid] = uint( round( saturate( currentAO ) * 255.0f ) );
        g_outHistoryAO[dtid] = currentAO;
        g_outHistoryDepth[dtid] = viewZ;
        return;
    }

    const float2 uv = ( float2( dtid ) + 0.5f ) * InvSize;
    const float2 unjitUV = uv - JitterOffset;
    const float4 currentClip = float4(
        unjitUV.x * 2.0f - 1.0f,
        ( 1.0f - unjitUV.y ) * 2.0f - 1.0f,
        rawDepth,
        1.0f );
    const float4 prevClip = mul( currentClip, Reprojection );

    float outAO = currentAO;
    if ( prevClip.w > 1.0e-5f )
    {
        const float2 prevNDC = prevClip.xy / prevClip.w;
        const float2 prevUV = float2( prevNDC.x * 0.5f + 0.5f, 1.0f - ( prevNDC.y * 0.5f + 0.5f ) );
        const float expectedZ = viewZ * prevClip.w;

        if ( all( prevUV >= 0.0f ) && all( prevUV <= 1.0f ) && expectedZ > 1.0e-4f )
        {
            const float2 prevPx = prevUV * float2( Width, Height ) - 0.5f;
            const int2 base = int2( floor( prevPx ) );
            const float2 f = prevPx - float2( base );

            float histSum = 0.0f;
            float wSum = 0.0f;
            const float tol = DepthTolerance * expectedZ;

            [unroll]
            for ( uint i = 0u; i < 4u; ++i )
            {
                const int2 tap = base + int2( int( i & 1u ), int( i >> 1u ) );
                if ( tap.x < 0 || tap.y < 0 || tap.x >= Width || tap.y >= Height )
                    continue;
                const float prevZ = g_srcHistoryDepth.Load( int3( tap, 0 ) );
                if ( abs( prevZ - expectedZ ) <= tol )
                {
                    const float prevAO = g_srcHistoryAO.Load( int3( tap, 0 ) );
                    const float w = ( ( i & 1u ) ? f.x : ( 1.0f - f.x ) ) *
                                    ( ( i >> 1u ) ? f.y : ( 1.0f - f.y ) );
                    histSum += prevAO * w;
                    wSum += w;
                }
            }

            if ( wSum > 0.25f )
            {
                // Clamp reprojected history to current frame's 3x3 range (kills moving-occluder trails).
                float nMin = currentAO;
                float nMax = currentAO;
                const int2 maxP = int2( Width - 1, Height - 1 );
                [unroll]
                for ( int dy = -1; dy <= 1; ++dy )
                {
                    [unroll]
                    for ( int dx = -1; dx <= 1; ++dx )
                    {
                        if ( dx == 0 && dy == 0 )
                            continue;
                        const int2 np = clamp( pix + int2( dx, dy ), int2( 0, 0 ), maxP );
                        const float nAO = float( g_srcCurrentAO.Load( int3( np, 0 ) ) ) * ( 1.0f / 255.0f );
                        nMin = min( nMin, nAO );
                        nMax = max( nMax, nAO );
                    }
                }
                const float histAO = clamp( histSum / wSum, nMin, nMax );
                outAO = lerp( currentAO, histAO, HistoryWeight );
            }
        }
    }

    outAO = saturate( outAO );
    g_outTemporalAO[dtid] = uint( round( outAO * 255.0f ) );
    g_outHistoryAO[dtid] = outAO;
    g_outHistoryDepth[dtid] = viewZ;
}
