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
    float depth = GR_LoadSkyPreservingDepth( TX_CurrentDepth, uv, uint2( currentDepthWidth, currentDepthHeight ) );
    float currentIsSky = depth <= 0.0000001f ? 1.0f : 0.0f;
    float currentViewZ = currentIsSky < 0.5f ? GRV_TemporalViewZ( depth ) : 0.0f;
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
            float2 sampleUV = (float2( samplePixel ) + 0.5f) / float2( outputSize );
            float sampleDepth = GR_LoadSkyPreservingDepth( TX_CurrentDepth, sampleUV, uint2( currentDepthWidth, currentDepthHeight ) );
            float sampleIsSky = sampleDepth <= 0.0000001f ? 1.0f : 0.0f;
            float classMatch = 1.0f - abs( currentIsSky - sampleIsSky );
            if ( classMatch < 0.5f )
                continue;

            float depthSimilarity = 1.0f;
            if ( currentIsSky < 0.5f )
            {
                float sampleViewZ = GRV_TemporalViewZ( sampleDepth );
                float maxZDiff = max( 35.0f, currentViewZ * 0.08f );
                depthSimilarity = 1.0f - smoothstep( maxZDiff * 0.5f, maxZDiff * 1.8f, abs( currentViewZ - sampleViewZ ) );
            }

            float3 sampleValue = max( TX_CurrentVolumetric.Load( int3( samplePixel, 0 ) ).rgb, 0.0f );
            minCurrent = min( minCurrent, sampleValue );
            maxCurrent = max( maxCurrent, sampleValue );
            float spatialWeight = (x == 0 && y == 0) ? 2.2f : ((x == 0 || y == 0) ? 1.15f : 0.75f);
            float sampleWeight = spatialWeight * depthSimilarity;
            meanCurrent += sampleValue * sampleWeight;
            meanWeight += sampleWeight;
        }
    }
    meanCurrent = meanWeight > 0.0001f ? (meanCurrent / meanWeight) : current;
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
        valid *= 0.85f;
    }
    valid *= step( 0.0f, previousUV.x ) * step( previousUV.x, 1.0f );
    valid *= step( 0.0f, previousUV.y ) * step( previousUV.y, 1.0f );
    uint previousDepthWidth;
    uint previousDepthHeight;
    TX_PreviousDepth.GetDimensions( previousDepthWidth, previousDepthHeight );
    int2 previousDepthPixel = clamp( int2( saturate( previousUV ) * float2( previousDepthWidth, previousDepthHeight ) ), int2( 0, 0 ), int2( previousDepthWidth, previousDepthHeight ) - 1 );
    float previousDepth = TX_PreviousDepth.Load( int3( previousDepthPixel, 0 ) ).r;
    float previousIsSky = previousDepth <= 0.0000001f ? 1.0f : 0.0f;
    valid *= 1.0f - abs( currentIsSky - previousIsSky );
    if ( currentIsSky < 0.5f )
    {
        float previousViewZ = GRV_TemporalViewZ( previousDepth );
        float depthDifference = abs( currentViewZ - previousViewZ );
        float depthThreshold = max( 18.0f, currentViewZ * 0.025f );
        valid *= 1.0f - smoothstep( depthThreshold, depthThreshold * 3.0f, depthDifference );
    }
    float3 history = max( TX_PreviousVolumetric.SampleLevel( SS_TemporalClamp, saturate( previousUV ), 0 ).rgb, 0.0f );
    float3 clampMargin = max( (maxCurrent - minCurrent) * 0.22f, 0.0035f );
    history = clamp( history, minCurrent - clampMargin, maxCurrent + clampMargin );
    float currentDelta = length( current - meanCurrent );
    float localRange = length( maxCurrent - minCurrent );
    float localStability = 1.0f - smoothstep( 0.012f, max( localRange * 1.25f, 0.055f ), currentDelta );
    float historyWeight = saturate( GRV_HistoryWeight ) * valid * lerp( 0.55f, 1.0f, localStability );
    float3 filteredCurrent = lerp( current, meanCurrent, 0.65f );
    float3 resolved = lerp( filteredCurrent, history, historyWeight );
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
float CombineIGN( float2 uv )
{
    float3 magic = float3( 0.06711056f, 0.00583715f, 52.9829189f );
    return frac( magic.z * frac( dot( uv, magic.xy ) ) );
}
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
        if ( foundCompatible > 0.5f )
        {
            volumetric = bestVolumetric;
        }
        else if ( fullSky < 0.5f )
        {
            // Thin distant alpha-tested pine needles/twigs can fall inside sky-classified ds4 cells.
            // Smoothly bridge far foliage (~15-90m+) into the surrounding volumetric mist instead of dropping to 0.
            float farFoliageBlend = 1.0f - smoothstep( 0.0005f, 0.0035f, fullDepth );
            volumetric = max( TX_VolumetricGodRays.SampleLevel( SS_CombineClamp, fullUV, 0 ).rgb, 0.0f ) * farFoliageBlend;
        }
        else
        {
            volumetric = 0.0f;
        }
    }
    float3 radialContribution = max( TX_RadialGodRays.SampleLevel( SS_CombineClamp, fullUV, 0 ).rgb, 0.0f );
    const float volumetricContributionStrength = 0.76f;
    // Soften the 1-bit alpha-cutout transition along branch/leaf silhouettes against bright sky rays
    // so foreground alpha edges do not strobe between 0.0 and full radial glare, while solid interiors stay 0.0.
    int2 maxFullPixel = max( int2( outputSize ) - 1, int2( 0, 0 ) );
    float dL = TX_FullDepth.Load( int3( clamp( int2( DTid.xy ) + int2( -1,  0 ), int2( 0, 0 ), maxFullPixel ), 0 ) ).r;
    float dR = TX_FullDepth.Load( int3( clamp( int2( DTid.xy ) + int2(  1,  0 ), int2( 0, 0 ), maxFullPixel ), 0 ) ).r;
    float dU = TX_FullDepth.Load( int3( clamp( int2( DTid.xy ) + int2(  0, -1 ), int2( 0, 0 ), maxFullPixel ), 0 ) ).r;
    float dD = TX_FullDepth.Load( int3( clamp( int2( DTid.xy ) + int2(  0,  1 ), int2( 0, 0 ), maxFullPixel ), 0 ) ).r;
    float crossSkyAvg = 0.25f * (
        (dL <= 0.0000001f ? 1.0f : 0.0f) +
        (dR <= 0.0000001f ? 1.0f : 0.0f) +
        (dU <= 0.0000001f ? 1.0f : 0.0f) +
        (dD <= 0.0000001f ? 1.0f : 0.0f) );
    float skyEdgeSoftMask = (fullSky > 0.5f)
        ? lerp( 0.62f, 1.0f, crossSkyAvg )
        : (crossSkyAvg * 0.42f);
    float3 godRayOut = max( volumetric * volumetricContributionStrength + radialContribution * skyEdgeSoftMask * 0.54f, 0.0f );
    if ( max( godRayOut.r, max( godRayOut.g, godRayOut.b ) ) > 1.0e-4f )
    {
        float3 ditherNoise = float3(
            CombineIGN( float2( DTid.xy ) ),
            CombineIGN( float2( DTid.xy ) + float2( 13.0f, 37.0f ) ),
            CombineIGN( float2( DTid.xy ) + float2( 41.0f, 19.0f ) )
        ) * 2.0f - 1.0f;
        float3 valueForExponent = max( godRayOut, float3( 1.0e-4f, 1.0e-4f, 1.0e-4f ) );
        float3 quantum = exp2( floor( log2( valueForExponent ) ) - float3( 6.0f, 6.0f, 5.0f ) );
        godRayOut = max( godRayOut + ditherNoise * quantum * 0.5f, 0.0f );
    }
    OutputTexture[DTid.xy] = float4( godRayOut, 1.0f );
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
SamplerComparisonState SS_Shadow : register( s0 );
SamplerState SS_Clamp : register( s1 );
RWTexture2D<float4> OutputTexture : register( u0 );

float GRV_Noise( uint2 p )
{
    float2 temporalCoord = float2( p ) + float( GRV_FrameIndex & 63u ) * 5.588238f;
    return frac( 52.9829189f * frac( dot( temporalCoord, float2( 0.06711056f, 0.00583715f ) ) ) );
}

float GRV_HenyeyGreenstein( float cosTheta, float g )
{
    float g2 = g * g;
    float denom = max( 1.0f + g2 - 2.0f * g * cosTheta, 0.001f );
    return (1.0f - g2) / (4.0f * 3.14159265f * pow( denom, 1.5f ));
}

float GRV_Density( float3 worldPos, float distanceToCamera, float fogHeight, float falloff, float density, float nearDistance, float farDistance )
{
    float heightDensity = exp( -max( worldPos.y - fogHeight, 0.0f ) * max( falloff, 0.000001f ) );
    float distanceWeight = saturate( (distanceToCamera - nearDistance) / max( farDistance - nearDistance, 1.0f ) );
    return max( density, 0.0f ) * heightDensity * distanceWeight;
}

float GRV_ShadowVisibility( float3 worldPos, float shadowBias )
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
            return TX_ShadowmapArray.SampleCmpLevelZero( SS_Shadow, float3( uv, cascade ), shadowPosition.z - shadowBias );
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
    uint depthWidth;
    uint depthHeight;
    TX_Depth.GetDimensions( depthWidth, depthHeight );
    float depth = GR_LoadSkyPreservingDepth( TX_Depth, uv, uint2( depthWidth, depthHeight ) );
    bool isSkyPixel = depth <= 0.0000001f;
    float3 viewPosition = !isSkyPixel
        ? ReconstructVSPositionFromDepthReverseZInfinite( depth, uv, GRV_ProjParams.xy )
        : normalize( ReconstructVSPositionFromDepthReverseZInfinite( 1.0f, uv, GRV_ProjParams.xy ) ) * GRV_MaxDistance;
    float viewDistance = min( length( viewPosition ), GRV_MaxDistance );
    float3 viewDirectionWS = normalize( mul( float4( normalize( viewPosition ), 0.0f ), GRV_InvView ).xyz );
    // Keep at least 36 steps even on medium foreground scenes so narrow tree/roof shadows do not flicker.
    float distanceFactor = saturate( (viewDistance - 800.0f) / 5200.0f );
    uint sampleCount = (uint)clamp( round( lerp( 36.0f, 64.0f, distanceFactor ) ), 36.0f, 64.0f );
    float jitter = GRV_Noise( DTid.xy );
    float transmittance = 1.0f;
    float scattering = 0.0f;
    float totalExtinction = 0.0f;
    float litExtinction = 0.0f;
    float cosTheta = dot( viewDirectionWS, normalize( GRV_LightDirectionWS ) );
    // Three-lobe Mie scattering: crisp forward sunbeams along shadow edges without washing out off-axis courtyard air.
    float skyDiscFactor = lerp( 0.55f, 1.0f, smoothstep( 0.84f, 0.98f, cosTheta ) );
    float broadPhase = GRV_HenyeyGreenstein( cosTheta, 0.46f ) * (isSkyPixel ? 0.26f : 0.30f);
    float midShaftPhase = GRV_HenyeyGreenstein( cosTheta, 0.74f ) * 1.40f * (isSkyPixel ? 0.62f * skyDiscFactor : 1.0f);
    float coreShaftPhase = GRV_HenyeyGreenstein( cosTheta, 0.87f ) * 0.52f * (isSkyPixel ? skyDiscFactor : 1.0f);
    float forwardPhase = broadPhase * 0.06f + midShaftPhase * 0.46f + coreShaftPhase * 0.48f;
    float fogOverride = saturate( GRV_FogOverride );
    float effectiveNear = lerp( min( GRV_WeightZNear, 220.0f ), GRV_WeightZNear, fogOverride );
    float effectiveFar = lerp( min( GRV_WeightZFar, 3000.0f ), GRV_WeightZFar, fogOverride );
    float effectiveDensity = lerp( max( GRV_GlobalDensity, 0.000095f ), GRV_GlobalDensity, fogOverride );
    float flatSunBias = lerp( 0.0013f, 0.0005f, saturate( GRV_LightDirectionWS.y / 0.20f ) );
    float invSampleCount = rcp( max( float( sampleCount ), 1.0f ) );
    float tPrev = 0.0f;
    float boundaryScattering = 0.0f;
    float boundaryTransmittance = 1.0f;
    [loop]
    for ( uint sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex )
    {
        float s1 = float( sampleIndex + 1 ) * invSampleCount;
        float tCurr = (s1 * lerp( 1.0f, sqrt( s1 ), 0.65f )) * viewDistance;
        float localStepLength = max( tCurr - tPrev, 1.0f );
        float distanceToCamera = lerp( tPrev, tCurr, 0.20f + jitter * 0.65f );
        tPrev = tCurr;
        float3 worldPosition = GRV_CameraPosition + viewDirectionWS * distanceToCamera;
        float worldDensity = GRV_Density( worldPosition, distanceToCamera, GRV_FogHeight, GRV_HeightFalloff, effectiveDensity, effectiveNear, effectiveFar );
        float rainDensity = GRV_Density( worldPosition, distanceToCamera, GRV_RainFogHeight, GRV_RainHeightFalloff, GRV_RainGlobalDensity, GRV_RainWeightZNear, GRV_RainWeightZFar );
        float mediumDensity = lerp( worldDensity, rainDensity, saturate( GRV_RainWeight ) );
        float extinction = mediumDensity * localStepLength;
        float sampleTransmittance = exp( -extinction );
        float visibility = GRV_ShadowVisibility( worldPosition, flatSunBias );
        float sampleScattering = transmittance * (1.0f - sampleTransmittance);
        scattering += sampleScattering * visibility;
        totalExtinction += sampleScattering;
        litExtinction += sampleScattering * saturate( visibility );
        transmittance *= sampleTransmittance;

        // Track focused crepuscular density across shadow-sunlight breaks (2-24 m)
        // so wall/archway sunbeams look crisp without turning sunlit courtyards hazy.
        float boundaryStepWeight = saturate( (distanceToCamera - 180.0f) / 550.0f ) * (1.0f - smoothstep( 1300.0f, 2600.0f, distanceToCamera ));
        float boundarySampleT = exp( -0.00034f * boundaryStepWeight * localStepLength );
        boundaryScattering += boundaryTransmittance * (1.0f - boundarySampleT) * visibility;
        boundaryTransmittance *= boundarySampleT;
        if ( transmittance < 0.01f )
            break;
    }
    float3 lightColor = max( GRV_LightColor.rgb, 0.0f );
    float daylightElev = saturate( (GRV_LightDirectionWS.y - 0.06f) / 0.45f );
    float litFraction = litExtinction / max( totalExtinction, 0.00001f );
    // Keep Tyndall shafts focused along sharp shadow-to-sun borders without fogging open sunlit areas.
    float shaftContrastMask = smoothstep( 0.08f, 0.28f, litFraction ) * (1.0f - smoothstep( 0.56f, 0.82f, litFraction ));
    float obliqueAngleMask = (1.0f - smoothstep( 0.45f, 0.85f, cosTheta )) * smoothstep( -0.10f, 0.35f, cosTheta );
    float obliqueShaftContribution = (!isSkyPixel ? 1.0f : 0.0f) * obliqueAngleMask * shaftContrastMask * boundaryScattering * lerp( 0.36f, 0.18f, daylightElev );
    float3 goldenWarmTint = lerp( float3( 1.14f, 0.86f, 0.54f ), float3( 1.04f, 0.96f, 0.82f ), daylightElev );
    // GRV_SunVisibility (C++) and PS_PFX_Composition already apply the smooth sunrise/sunset horizon fade.
    float horizonGate = step( 0.0001f, GRV_LightDirectionWS.y );
    float combinedShaftLight = scattering * forwardPhase + obliqueShaftContribution;
    float3 result = combinedShaftLight * lightColor * goldenWarmTint * GRV_SunVisibility * GRV_Strength * horizonGate;
    result *= rcp( 1.0f + result * 0.55f );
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
    float3 godRayOut = max( color * GR_ColorMod, 0.0f );
    if ( max( godRayOut.r, max( godRayOut.g, godRayOut.b ) ) > 1.0e-4f )
    {
        float3 ditherNoise = float3(
            InterleavedGradientNoise( float2( DTid.xy ) ),
            InterleavedGradientNoise( float2( DTid.xy ) + float2( 13.0f, 37.0f ) ),
            InterleavedGradientNoise( float2( DTid.xy ) + float2( 41.0f, 19.0f ) )
        ) * 2.0f - 1.0f;
        float3 valueForExponent = max( godRayOut, float3( 1.0e-4f, 1.0e-4f, 1.0e-4f ) );
        float3 quantum = exp2( floor( log2( valueForExponent ) ) - float3( 6.0f, 6.0f, 5.0f ) );
        godRayOut = max( godRayOut + ditherNoise * quantum * 0.5f, 0.0f );
    }
    OutputTexture[DTid.xy] = float4( godRayOut, 1.0f );
}
#endif
