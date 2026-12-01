//--------------------------------------------------------------------------------------
// Compute Shader - God Ray Mask Pass
// Reads backbuffer + depth, outputs mask to UAV
//--------------------------------------------------------------------------------------
#include "DepthReconstruction.h"

SamplerState SS_Linear : register( s0 );
Texture2D TX_Texture0 : register( t0 ); // Backbuffer
Texture2D TX_Depth : register( t1 ); // Depth
Texture2D TX_LowClouds : register( t2 ); // Premultiplied low-cloud layer

RWTexture2D<float4> OutputTexture : register( u0 );

[numthreads(8, 8, 1)]
void CSMain( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outSize;
    OutputTexture.GetDimensions( outSize.x, outSize.y );

    if ( DTid.x >= outSize.x || DTid.y >= outSize.y )
        return;

    float2 uv = ( float2( DTid.xy ) + 0.5 ) / float2( outSize );
    float2 subTexelStep = 0.34f / max( float2( outSize ), 1.0f );
    float3 skyMask = GR_EvaluateSoftSkyMask( TX_Texture0, TX_Depth, TX_LowClouds, SS_Linear, uv, subTexelStep );
    OutputTexture[DTid.xy] = float4( skyMask, skyMask.r + skyMask.g + skyMask.b > 0.0001f ? 1.0f : 0.0f );
}
