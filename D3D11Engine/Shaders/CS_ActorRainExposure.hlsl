cbuffer ActorRainExposureCB : register( b0 )
{
    matrix AE_RainViewProj;
    uint AE_ActorCount;
    float3 AE_Pad;
    float4 AE_Actors[64]; // xyz = upper-body probe world position, w = shoulder spread radius
};

Texture2D<float> TX_RainShadowmap : register( t0 );
SamplerState SS_Clamp : register( s0 );
RWStructuredBuffer<float> RW_ActorExposures : register( u0 );

float SampleActorPointExposure( float3 wsPos )
{
    float4 clipPos = mul( float4( wsPos, 1.0f ), AE_RainViewProj );
    if ( clipPos.w <= 1e-5f )
        return 1.0f;
    clipPos.xyz /= clipPos.w;
    float2 uv = clipPos.xy * float2( 0.5f, -0.5f ) + float2( 0.5f, 0.5f );
    if ( any( uv < 0.01f ) || any( uv > 0.99f ) || clipPos.z <= 0.0f || clipPos.z >= 1.0f )
        return 1.0f;

    float surfaceDepth = TX_RainShadowmap.SampleLevel( SS_Clamp, uv, 0 ).r;
    return ( surfaceDepth >= clipPos.z - 0.00045f ) ? 1.0f : 0.0f;
}

[numthreads( 64, 1, 1 )]
void CSMain( uint3 dispatchThreadID : SV_DispatchThreadID )
{
    uint idx = dispatchThreadID.x;
    if ( idx >= AE_ActorCount || idx >= 64u )
        return;

    float4 actor = AE_Actors[idx];
    float3 centerPos = actor.xyz;
    float r = max( actor.w, 18.0f );

    float sum = SampleActorPointExposure( centerPos ) * 2.0f;
    sum += SampleActorPointExposure( centerPos + float3(  r, 0.0f,  0.0f ) );
    sum += SampleActorPointExposure( centerPos + float3( -r, 0.0f,  0.0f ) );
    sum += SampleActorPointExposure( centerPos + float3(  0.0f, 0.0f,  r ) );
    sum += SampleActorPointExposure( centerPos + float3(  0.0f, 0.0f, -r ) );
    RW_ActorExposures[idx] = saturate( sum / 6.0f );
}
