#ifndef VOLUMETRIC_GODRAYS
#define VOLUMETRIC_GODRAYS 0
#endif
#ifndef COMBINE_GODRAYS
#define COMBINE_GODRAYS 0
#endif
#ifndef TEMPORAL_GODRAYS
#define TEMPORAL_GODRAYS 0
#endif
#if TEMPORAL_GODRAYS
#include "DepthReconstruction.h"
cbuffer GodRayVolumetricConstantBuffer : register( b0 )
{
    float4 GRV_ProjParams;
    float4x4 GRV_InvView;
    float3 GRV_CameraPosition;
    float GRV_MaxDistance;
    float4x4 GRV_ShadowViewProj[4];
    float4 GRV_LightColor;
    float3 GRV_LightDirectionWS;
    float GRV_ShadowmapSize;
    float GRV_FogHeight;
    float GRV_HeightFalloff;
    float GRV_GlobalDensity;
    float GRV_WeightZNear;
    float GRV_WeightZFar;
    float GRV_RainFogHeight;
    float GRV_RainHeightFalloff;
    float GRV_RainGlobalDensity;
    float GRV_RainWeightZNear;
    float GRV_RainWeightZFar;
    float GRV_FogOverride;
    float GRV_RainWeight;
    float GRV_SunVisibility;
    float GRV_Strength;
    uint GRV_FrameIndex;
    uint GRV_NumCascades;
    float4x4 GRV_PreviousViewProjection;
    float2 GRV_InvOutputSize;
    float GRV_HistoryValid;
    float GRV_HistoryWeight;
};
Texture2D TX_CurrentVolumetric : register( t0 );
Texture2D TX_PreviousVolumetric : register( t1 );
Texture2D TX_CurrentDepth : register( t2 );
Texture2D TX_PreviousDepth : register( t3 );
SamplerState SS_TemporalClamp : register( s0 );
RWTexture2D<float4> OutputTexture : register( u0 );
RWTexture2D<float> OutputDepth : register( u1 );
float GRV_TemporalViewZ( float depth )
{
    return GRV_ProjParams.z / max( abs( depth - GRV_ProjParams.w ), 0.000001f );
}
[numthreads(8, 8, 1)]
void CSTemporal( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outputSize;
    OutputTexture.GetDimensions( outputSize.x, outputSize.y );
    if ( DTid.x >= outputSize.x || DTid.y >= outputSize.y )
        return;
    float2 uv = (float2( DTid.xy ) + 0.5f) / float2( outputSize );
    uint currentDepthWidth;
    uint currentDepthHeight;
    TX_CurrentDepth.GetDimensions( currentDepthWidth, currentDepthHeight );
    int2 currentDepthPixel = clamp( int2( uv * float2( currentDepthWidth, currentDepthHeight ) ), int2( 0, 0 ), int2( currentDepthWidth, currentDepthHeight ) - 1 );
    float depth = TX_CurrentDepth.Load( int3( currentDepthPixel, 0 ) ).r;
    float3 current = max( TX_CurrentVolumetric.Load( int3( DTid.xy, 0 ) ).rgb, 0.0f );
    float3 minCurrent = current;
    float3 maxCurrent = current;
    float3 meanCurrent = 0.0f;
    float meanWeight = 0.0f;
    [unroll]
    for ( int y = -1; y <= 1; ++y )
    {
        [unroll]
        for ( int x = -1; x <= 1; ++x )
        {
            int2 samplePixel = clamp( int2( DTid.xy ) + int2( x, y ), int2( 0, 0 ), int2( outputSize ) - 1 );
            float3 sampleValue = max( TX_CurrentVolumetric.Load( int3( samplePixel, 0 ) ).rgb, 0.0f );
            minCurrent = min( minCurrent, sampleValue );
            maxCurrent = max( maxCurrent, sampleValue );
            float sampleWeight = x == 0 && y == 0 ? 2.0f : 1.0f;
            meanCurrent += sampleValue * sampleWeight;
            meanWeight += sampleWeight;
        }
    }
    meanCurrent /= max( meanWeight, 0.0001f );
    float valid = saturate( GRV_HistoryValid );
    float2 previousUV = uv;
    if ( depth > 0.0000001f )
    {
        float3 viewPosition = ReconstructVSPositionFromDepthReverseZInfinite( depth, uv, GRV_ProjParams.xy );
        float3 worldPosition = mul( float4( viewPosition, 1.0f ), GRV_InvView ).xyz;
        float4 previousClip = mul( float4( worldPosition, 1.0f ), GRV_PreviousViewProjection );
        valid *= step( 0.000001f, previousClip.w );
        float2 previousNdc = previousClip.xy / max( previousClip.w, 0.000001f );
        previousUV = previousNdc * float2( 0.5f, -0.5f ) + 0.5f;
    }
    else
    {
        float3 viewDirection = normalize( ReconstructVSPositionFromDepthReverseZInfinite( 1.0f, uv, GRV_ProjParams.xy ) );
        float3 worldDirection = normalize( mul( float4( viewDirection, 0.0f ), GRV_InvView ).xyz );
        float3 skyWorldPosition = GRV_CameraPosition + worldDirection * max( GRV_MaxDistance, 1.0f );
        float4 previousClip = mul( float4( skyWorldPosition, 1.0f ), GRV_PreviousViewProjection );
        valid *= step( 0.000001f, previousClip.w );
        float2 previousNdc = previousClip.xy / max( previousClip.w, 0.000001f );
        previousUV = previousNdc * float2( 0.5f, -0.5f ) + 0.5f;
        valid *= 0.55f;
    }
    valid *= step( 0.0f, previousUV.x ) * step( previousUV.x, 1.0f );
    valid *= step( 0.0f, previousUV.y ) * step( previousUV.y, 1.0f );
    uint previousDepthWidth;
    uint previousDepthHeight;
    TX_PreviousDepth.GetDimensions( previousDepthWidth, previousDepthHeight );
    int2 previousDepthPixel = clamp( int2( saturate( previousUV ) * float2( previousDepthWidth, previousDepthHeight ) ), int2( 0, 0 ), int2( previousDepthWidth, previousDepthHeight ) - 1 );
    float previousDepth = TX_PreviousDepth.Load( int3( previousDepthPixel, 0 ) ).r;
    float currentIsSky = depth <= 0.0000001f ? 1.0f : 0.0f;
    float previousIsSky = previousDepth <= 0.0000001f ? 1.0f : 0.0f;
    valid *= 1.0f - abs( currentIsSky - previousIsSky );
    if ( currentIsSky < 0.5f )
    {
        float currentViewZ = GRV_TemporalViewZ( depth );
        float previousViewZ = GRV_TemporalViewZ( previousDepth );
        float depthDifference = abs( currentViewZ - previousViewZ );
        float depthThreshold = max( 18.0f, currentViewZ * 0.025f );
        valid *= 1.0f - smoothstep( depthThreshold, depthThreshold * 3.0f, depthDifference );
    }
    float3 history = max( TX_PreviousVolumetric.SampleLevel( SS_TemporalClamp, saturate( previousUV ), 0 ).rgb, 0.0f );
    float3 clampMargin = max( (maxCurrent - minCurrent) * 0.12f, 0.0015f );
    history = clamp( history, minCurrent - clampMargin, maxCurrent + clampMargin );
    float currentDelta = length( current - meanCurrent );
    float localRange = length( maxCurrent - minCurrent );
    float localStability = 1.0f - smoothstep( 0.008f, max( localRange, 0.035f ), currentDelta );
    float historyWeight = saturate( GRV_HistoryWeight ) * valid * lerp( 0.30f, 1.0f, localStability );
    float3 resolved = lerp( current, history, historyWeight );
    OutputTexture[DTid.xy] = float4( max( resolved, 0.0f ), 1.0f );
    OutputDepth[DTid.xy] = depth;
}
#elif COMBINE_GODRAYS
Texture2D TX_VolumetricGodRays : register( t0 );
Texture2D TX_RadialGodRays : register( t1 );
Texture2D TX_VolumetricDepth : register( t2 );
Texture2D TX_FullDepth : register( t3 );
SamplerState SS_CombineClamp : register( s0 );
RWTexture2D<float4> OutputTexture : register( u0 );
[numthreads(8, 8, 1)]
void CSCombine( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outputSize;
    OutputTexture.GetDimensions( outputSize.x, outputSize.y );
    if ( DTid.x >= outputSize.x || DTid.y >= outputSize.y )
        return;
    uint2 volumetricSize;
    TX_VolumetricGodRays.GetDimensions( volumetricSize.x, volumetricSize.y );
    float2 fullUV = (float2( DTid.xy ) + 0.5f) / float2( outputSize );
    float fullDepth = TX_FullDepth.Load( int3( DTid.xy, 0 ) ).r;
    float fullSky = fullDepth <= 0.0000001f ? 1.0f : 0.0f;
    float2 volumetricPosition = fullUV * float2( volumetricSize ) - 0.5f;
    int2 basePixel = int2( floor( volumetricPosition ) );
    float2 fractionValue = frac( volumetricPosition );
    float3 volumetric = 0.0f;
    float weightSum = 0.0f;
    [unroll]
    for ( int y = 0; y <= 1; ++y )
    {
        [unroll]
        for ( int x = 0; x <= 1; ++x )
        {
            int2 samplePixel = clamp( basePixel + int2( x, y ), int2( 0, 0 ), int2( volumetricSize ) - 1 );
            float sampleDepth = TX_VolumetricDepth.Load( int3( samplePixel, 0 ) ).r;
            float sampleSky = sampleDepth <= 0.0000001f ? 1.0f : 0.0f;
            float classWeight = 1.0f - abs( fullSky - sampleSky );
            float depthWeight = 1.0f;
            if ( fullSky < 0.5f && sampleSky < 0.5f )
            {
                float logDifference = abs( log2( max( fullDepth, 0.0000001f ) ) - log2( max( sampleDepth, 0.0000001f ) ) );
                depthWeight = exp2( -logDifference * 8.0f );
            }
            float bilinearWeight = (x == 0 ? 1.0f - fractionValue.x : fractionValue.x)
                * (y == 0 ? 1.0f - fractionValue.y : fractionValue.y);
            float weight = bilinearWeight * classWeight * depthWeight;
            volumetric += max( TX_VolumetricGodRays.Load( int3( samplePixel, 0 ) ).rgb, 0.0f ) * weight;
            weightSum += weight;
        }
    }
    if ( weightSum > 0.0001f )
        volumetric /= weightSum;
    else
    {
        float bestDifference = 1000000.0f;
        float3 bestVolumetric = 0.0f;
        float foundCompatible = 0.0f;
        int2 centerPixel = clamp( int2( round( volumetricPosition ) ), int2( 0, 0 ), int2( volumetricSize ) - 1 );
        [unroll]
        for ( int searchY = -1; searchY <= 1; ++searchY )
        {
            [unroll]
            for ( int searchX = -1; searchX <= 1; ++searchX )
            {
                int2 searchPixel = clamp( centerPixel + int2( searchX, searchY ), int2( 0, 0 ), int2( volumetricSize ) - 1 );
                float searchDepth = TX_VolumetricDepth.Load( int3( searchPixel, 0 ) ).r;
                float searchSky = searchDepth <= 0.0000001f ? 1.0f : 0.0f;
                if ( abs( fullSky - searchSky ) > 0.5f )
                    continue;
                float difference = fullSky > 0.5f
                    ? float( searchX * searchX + searchY * searchY )
                    : abs( log2( max( fullDepth, 0.0000001f ) ) - log2( max( searchDepth, 0.0000001f ) ) );
                if ( difference < bestDifference )
                {
                    bestDifference = difference;
                    bestVolumetric = max( TX_VolumetricGodRays.Load( int3( searchPixel, 0 ) ).rgb, 0.0f );
                    foundCompatible = 1.0f;
                }
            }
        }
        volumetric = foundCompatible > 0.5f ? bestVolumetric : 0.0f;
    }
    float3 radialContribution = max( TX_RadialGodRays.SampleLevel( SS_CombineClamp, fullUV, 0 ).rgb, 0.0f );
    // Tamed atmospheric balance: delicate volumetric light shafts without scene bleaching
    const float volumetricContributionStrength = 0.30f;
    const float radialContributionStrength = 0.20f;
    OutputTexture[DTid.xy] = float4(
        volumetric * volumetricContributionStrength + radialContribution * radialContributionStrength,
        1.0f );
}
#elif VOLUMETRIC_GODRAYS
#include "DepthReconstruction.h"
#define MAX_CSM_CASCADES 4
cbuffer GodRayVolumetricConstantBuffer : register( b0 )
{
    float4 GRV_ProjParams;
    float4x4 GRV_InvView;
    float3 GRV_CameraPosition;
    float GRV_MaxDistance;
    float4x4 GRV_ShadowViewProj[MAX_CSM_CASCADES];
    float4 GRV_LightColor;
    float3 GRV_LightDirectionWS;
    float GRV_ShadowmapSize;
    float GRV_FogHeight;
    float GRV_HeightFalloff;
    float GRV_GlobalDensity;
    float GRV_WeightZNear;
    float GRV_WeightZFar;
    float GRV_RainFogHeight;
    float GRV_RainHeightFalloff;
    float GRV_RainGlobalDensity;
    float GRV_RainWeightZNear;
    float GRV_RainWeightZFar;
    float GRV_FogOverride;
    float GRV_RainWeight;
    float GRV_SunVisibility;
    float GRV_Strength;
    uint GRV_FrameIndex;
    uint GRV_NumCascades;
    float4x4 GRV_PreviousViewProjection;
    float2 GRV_InvOutputSize;
    float GRV_HistoryValid;
    float GRV_HistoryWeight;
};
Texture2D TX_Depth : register( t0 );
Texture2DArray<float> TX_ShadowmapArray : register( t1 );
Texture2D TX_LowClouds : register( t2 );
SamplerComparisonState SS_Shadow : register( s0 );
SamplerState SS_Clamp : register( s1 );
RWTexture2D<float4> OutputTexture : register( u0 );

float GRV_Noise( uint2 p )
{
    return frac( 52.9829189f * frac( dot( float2( p ) + GRV_FrameIndex, float2( 0.06711056f, 0.00583715f ) ) ) );
}

float CornetteShanksPhase( float cosTheta, float g )
{
    float g2 = g * g;
    float cosTheta2 = cosTheta * cosTheta;
    float denom = 1.0f + g2 - 2.0f * g * cosTheta;
    float num = 1.0f + cosTheta2;
    return (1.5f * (1.0f - g2) / (2.0f + g2)) * num / max( pow( abs( denom ), 1.5f ), 0.0001f );
}

float VolumetricPhase( float cosTheta )
{
    // Soft forward Mie scattering with subtle side-angle visibility (no overblown glare)
    const float g = 0.40f;
    const float isotropicWeight = 0.15f;
    float mie = min( CornetteShanksPhase( cosTheta, g ), 2.5f );
    return lerp( mie, 1.0f, isotropicWeight );
}

float GRV_Density( float3 worldPos, float distanceToCamera, float fogHeight, float falloff, float density, float nearDistance, float farDistance )
{
    float heightDensity = exp( -max( worldPos.y - fogHeight, 0.0f ) * max( falloff, 0.000001f ) );
    // Smooth near fade (first 60 units / 60cm) to prevent camera near-plane slicing
    float nearFade = saturate( distanceToCamera / 60.0f );
    // Smooth far fade near the shadow cascade boundary
    float farFade = 1.0f - smoothstep( farDistance * 0.80f, farDistance, distanceToCamera );
    return max( density, 0.0f ) * heightDensity * nearFade * farFade;
}

float GRV_ShadowVisibility( float3 worldPos )
{
    [unroll]
    for ( uint cascade = 0; cascade < MAX_CSM_CASCADES; ++cascade )
    {
        if ( cascade >= GRV_NumCascades )
            break;
        float4 shadowPosition = mul( float4( worldPos, 1.0f ), GRV_ShadowViewProj[cascade] );
        if ( abs( shadowPosition.w ) <= 0.000001f )
            continue;
        shadowPosition.xyz /= shadowPosition.w;
        float2 uv = shadowPosition.xy * float2( 0.5f, -0.5f ) + 0.5f;
        if ( all( uv >= 0.0f ) && all( uv <= 1.0f ) && shadowPosition.z >= 0.0f && shadowPosition.z <= 1.0f )
            return TX_ShadowmapArray.SampleCmpLevelZero( SS_Shadow, float3( uv, cascade ), shadowPosition.z - 0.0005f );
    }
    return 1.0f;
}

[numthreads(8, 8, 1)]
void CSVolumetric( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outputSize;
    OutputTexture.GetDimensions( outputSize.x, outputSize.y );
    if ( DTid.x >= outputSize.x || DTid.y >= outputSize.y )
        return;
    float2 uv = (float2( DTid.xy ) + 0.5f) / float2( outputSize );
    float depth = TX_Depth.SampleLevel( SS_Clamp, uv, 0 ).r;
    float3 viewPosition = depth > 0.0000001f
        ? ReconstructVSPositionFromDepthReverseZInfinite( depth, uv, GRV_ProjParams.xy )
        : normalize( ReconstructVSPositionFromDepthReverseZInfinite( 1.0f, uv, GRV_ProjParams.xy ) ) * GRV_MaxDistance;
    float viewDistance = min( length( viewPosition ), GRV_MaxDistance );
    float3 viewDirectionWS = normalize( mul( float4( normalize( viewPosition ), 0.0f ), GRV_InvView ).xyz );
    // Adaptive sample budget: scale steps smoothly with view distance.
    // Close geometry (interiors, close walls, caves <= 8m) uses 16 steps,
    // scaling up to the full 64 steps for open landscapes (>= 60m) and sky.
    float distanceFactor = saturate( (viewDistance - 800.0f) / 5200.0f );
    uint sampleCount = (uint)clamp( round( lerp( 16.0f, 64.0f, distanceFactor ) ), 16.0f, 64.0f );
    float stepLength = viewDistance / max( float( sampleCount ), 1.0f );
    float jitter = GRV_Noise( DTid.xy );
    float transmittance = 1.0f;
    float scattering = 0.0f;
    float cosTheta = dot( viewDirectionWS, normalize( GRV_LightDirectionWS ) );
    float phase = VolumetricPhase( cosTheta );
    float cloudTransmission = 1.0f;
    uint cloudWidth;
    uint cloudHeight;
    TX_LowClouds.GetDimensions( cloudWidth, cloudHeight );
    if ( cloudWidth > 0 && cloudHeight > 0 )
    {
        float cloudAlpha = saturate( TX_LowClouds.SampleLevel( SS_Clamp, uv, 0 ).a );
        cloudTransmission = 1.0f - smoothstep( 0.03f, 0.62f, cloudAlpha );
    }
    [loop]
    for ( uint sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex )
    {
        float distanceToCamera = (sampleIndex + 0.15f + jitter * 0.70f) * stepLength;
        float3 worldPosition = GRV_CameraPosition + viewDirectionWS * distanceToCamera;
        float worldDensity = GRV_Density( worldPosition, distanceToCamera, GRV_FogHeight, GRV_HeightFalloff, GRV_GlobalDensity, GRV_WeightZNear, GRV_WeightZFar );
        float rainDensity = GRV_Density( worldPosition, distanceToCamera, GRV_RainFogHeight, GRV_RainHeightFalloff, GRV_RainGlobalDensity, GRV_RainWeightZNear, GRV_RainWeightZFar );
        float mediumDensity = lerp( worldDensity, rainDensity, saturate( GRV_RainWeight ) );
        float extinction = mediumDensity * stepLength;
        float sampleTransmittance = exp( -extinction );
        float visibility = GRV_ShadowVisibility( worldPosition );
        scattering += transmittance * (1.0f - sampleTransmittance) * visibility;
        transmittance *= sampleTransmittance;
        if ( transmittance < 0.01f )
            break;
    }
    float3 lightColor = max( GRV_LightColor.rgb, 0.0f );
    float3 result = scattering * lightColor * phase * GRV_SunVisibility * cloudTransmission * GRV_Strength;
    OutputTexture[DTid.xy] = float4( result, 1.0f );
}
#else
//--------------------------------------------------------------------------------------
// Compute Shader - God Ray Zoom (Radial Blur) Pass
// Reads mask texture, applies radial blur toward sun center, writes to UAV
//--------------------------------------------------------------------------------------
cbuffer GodRayZoomConstantBuffer : register( b0 )
{
    float GR_Decay;
    float GR_Weight;
    float2 GR_Center;
    float GR_Density;
    float3 GR_ColorMod;
};
SamplerState SS_Linear : register( s0 );
Texture2D TX_Texture0 : register( t0 ); // Mask from pass 1
RWTexture2D<float4> OutputTexture : register( u0 );
float InterleavedGradientNoise( float2 uv )
{
    float3 magic = float3( 0.06711056f, 0.00583715f, 52.9829189f );
    return frac( magic.z * frac( dot( uv, magic.xy ) ) );
}
[numthreads(8, 8, 1)]
void CSMain( uint3 DTid : SV_DispatchThreadID )
{
    uint2 texSize;
    OutputTexture.GetDimensions( texSize.x, texSize.y );
    if ( DTid.x >= texSize.x || DTid.y >= texSize.y )
        return;
    float2 texcoord = ( float2( DTid.xy ) + 0.5f ) / float2( texSize );
    const int NUM_SAMPLES = 64;
    float2 center = GR_Center;
    float3 color = 0.0f;
    float illumDecay = 1.0f;
    float2 deltaTexCoord = texcoord - center;
    deltaTexCoord *= 1.0f / NUM_SAMPLES * GR_Density;
    float2 uv = texcoord;
    float jitter = InterleavedGradientNoise( float2( DTid.xy ) );
    uv -= deltaTexCoord * jitter;
    [unroll(64)]
    for ( int i = 0; i < NUM_SAMPLES; i++ )
    {
        uv -= deltaTexCoord;
        if ( uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f )
            continue;
        color += TX_Texture0.SampleLevel( SS_Linear, uv, 0 ).rgb * illumDecay * GR_Weight;
        illumDecay *= GR_Decay;
    }
    color /= NUM_SAMPLES;
    OutputTexture[DTid.xy] = float4( color * GR_ColorMod, 1.0f );
}
#endif
