//--------------------------------------------------------------------------------------
// PostFX Low Clouds Composite
// Upsamples a premultiplied low-cloud layer and blends it over the full-resolution scene.
//--------------------------------------------------------------------------------------

#define ENABLE_LOW_CLOUDS 1
#include <AtmosphericScattering.h>
#include "DepthReconstruction.h"

cbuffer PFXBuffer : register( b0 )
{
    float4 HF_ProjParams;
    matrix HF_InvView;
    float3 HF_CameraPosition;
    float HF_FogHeight;
    float HF_HeightFalloff;
    float HF_GlobalDensity;
    float HF_WeightZNear;
    float HF_WeightZFar;
    float3 HF_FogColorMod;
    float HF_FogOverride;
    float2 HF_ProjAB;
    float2 HF_Pad3;
    float3 HF_RainFogColor;
    float HF_RainGlobalDensity;
    float HF_RainFogHeight;
    float HF_RainHeightFalloff;
    float HF_RainWeightZNear;
    float HF_RainWeightZFar;
};

SamplerState SS_Linear : register( s0 );
Texture2D TX_Backbuffer : register( t0 );
Texture2D TX_LowClouds : register( t1 );
Texture2D TX_LowCloudDepth : register( t2 );
Texture2D TX_FullDepth : register( t3 );
Texture2D TX_SkyLowClouds : register( t4 );

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float LoadLowCloudDepth( int2 cloudPixel, int2 cloudSize )
{
    cloudPixel = clamp(
        cloudPixel, int2( 0, 0 ), cloudSize - int2( 1, 1 ) );
    return TX_LowCloudDepth.Load( int3( cloudPixel, 0 ) ).r;
}

float4 SampleStableSkyLowClouds( float2 texcoord )
{
    uint cloudWidth;
    uint cloudHeight;
    TX_SkyLowClouds.GetDimensions( cloudWidth, cloudHeight );
    int2 cloudSize = max( int2( cloudWidth, cloudHeight ), int2( 1, 1 ) );
    float2 cloudPosition = texcoord * float2( cloudSize ) - 0.5f;
    int2 centerCloudPixel = int2( floor( cloudPosition + 0.5f ) );
    float4 filteredClouds = 0.0f;
    float totalWeight = 0.0f;
    [unroll]
    for ( int y = -1; y <= 1; ++y )
    {
        [unroll]
        for ( int x = -1; x <= 1; ++x )
        {
            int2 cloudPixel = clamp(
                centerCloudPixel + int2( x, y ),
                int2( 0, 0 ),
                cloudSize - int2( 1, 1 ) );
            float4 sampleClouds =
                TX_SkyLowClouds.Load( int3( cloudPixel, 0 ) );
            if ( sampleClouds.a < 0.0f )
            {
                continue;
            }
            float2 spatialDelta = float2( cloudPixel ) - cloudPosition;
            float spatialWeight = exp2(
                -dot( spatialDelta, spatialDelta ) * 0.55f );
            float alphaWeight = lerp(
                0.35f, 0.85f, saturate( sampleClouds.a * 2.0f ) );
            float weight = spatialWeight * alphaWeight;
            filteredClouds += sampleClouds * weight;
            totalWeight += weight;
        }
    }
    if ( totalWeight > 0.00001f )
    {
        return filteredClouds / totalWeight;
    }
    return float4( 0.0f, 0.0f, 0.0f, 0.0f );
}

float GetLowCloudDepthWeight( float targetDepth, float sourceDepth )
{
    const float skyDepthEpsilon = 0.00001f;
    bool targetIsSky = targetDepth < skyDepthEpsilon;
    bool sourceIsSky = sourceDepth < skyDepthEpsilon;
    if ( targetIsSky != sourceIsSky )
    {
        return 0.0f;
    }
    if ( targetIsSky )
    {
        return 1.0f;
    }

    float relativeDepthDelta = abs( targetDepth - sourceDepth )
        / max( max( targetDepth, sourceDepth ), skyDepthEpsilon );
    if ( relativeDepthDelta >= 0.18f )
    {
        return 0.0f;
    }
    return exp2( -relativeDepthDelta * 32.0f );
}

float4 ComputeRefinedLowClouds( float2 texcoord, float depth )
{
    float3 viewPosition = ReconstructVSPositionFromDepthReverseZInfinite(
        depth, texcoord, HF_ProjParams.xy );
    float3 worldPosition = mul( float4( viewPosition, 1.0f ), HF_InvView ).xyz;
    float cameraDistance = length( worldPosition - HF_CameraPosition );
    float cloudDistanceScale = max( 0.45f, AC_LowCloudDistanceScale );
    if ( cameraDistance <= 15000.0f * cloudDistanceScale )
    {
        return float4( 0.0f, 0.0f, 0.0f, 0.0f );
    }
    float worldFogCloudVisibility = 1.0f - smoothstep( 0.08f, 0.55f, saturate( HF_FogOverride ) );
    if ( worldFogCloudVisibility <= 0.001f )
    {
        return float4( 0.0f, 0.0f, 0.0f, 0.0f );
    }
    float horizonSkyBlend = smoothstep( 50000.0f * cloudDistanceScale, 82000.0f * cloudDistanceScale, cameraDistance );
    float nightTimeBlend = smoothstep( 0.0f, 1.0f, saturate( -AC_LightPos.y * 4.0f ) )
        * saturate( AC_EnableNightAtmosphere );
    float sunWeight = saturate( AC_SunVisibility )
        * smoothstep( 0.04f, 0.42f, AC_LightPos.y );
    float4 clouds = ComputeWorldLowCloudVolumeWithSteps(
        HF_CameraPosition, worldPosition, cameraDistance, horizonSkyBlend,
        HF_FogHeight, HF_FogColorMod, nightTimeBlend, 12 );
    float nightFogBrightness = lerp( 1.0f, max( 0.0f, AC_NightFogBrightness ),
        saturate( AC_EnableNightAtmosphere ) );
    float3 nightRainVeilColor = float3( 0.12f, 0.18f, 0.27f )
        * nightFogBrightness / 2.5f;
    float compositeOvercast = max( saturate( AC_RainFXWeight ), saturate( AC_CloudOvercastWeight - 0.30f ) / 0.70f );
    float rainVeil = compositeOvercast
        * lerp( 0.045f, 0.30f, nightTimeBlend );
    float veilDistance = SmootherStep01( saturate(
        ( cameraDistance - 3500.0f ) / 52000.0f ) );
    float veilAmount = rainVeil * lerp( 0.45f, 1.0f, horizonSkyBlend ) * veilDistance;
    clouds.rgb = lerp( clouds.rgb, nightRainVeilColor, veilAmount );
    clouds.a *= 1.0f - veilAmount * 0.34f;
    float originalCloudAlpha = saturate( clouds.a ) * worldFogCloudVisibility;
    float3 viewDir = normalize( worldPosition - HF_CameraPosition );
    float3 transmittedSunColor = lerp(
        float3( 1.00f, 0.72f, 0.42f ),
        float3( 1.00f, 0.92f, 0.74f ),
        saturate( AC_LightPos.y * 2.5f ) );
    float broadSunMask = smoothstep( 0.82f, 0.97f,
        dot( viewDir, normalize( lerp(
            float3( -0.25f, 0.72f, 0.18f ), AC_LightPos,
            saturate( abs( AC_LightPos.y ) + 0.12f ) ) ) ) )
        * sunWeight * max( 0.0f, AC_LowCloudSunLight );
    float broadBodyDensity = smoothstep( 0.14f, 0.46f, originalCloudAlpha )
        * ( 1.0f - smoothstep( 0.72f, 0.95f, originalCloudAlpha ) );
    float thinEdgeDensity = smoothstep( 0.05f, 0.22f, originalCloudAlpha )
        * ( 1.0f - smoothstep( 0.30f, 0.50f, originalCloudAlpha ) );
    clouds.rgb += transmittedSunColor * broadSunMask
        * ( broadBodyDensity * 0.10f + thinEdgeDensity * 0.06f );
    return float4( clouds.rgb * originalCloudAlpha, originalCloudAlpha );
}

float ComputeRefinedSkyLowCloudAlpha( float2 texcoord )
{
    float3 viewPosition = ReconstructVSPositionFromDepthReverseZInfinite(
        0.0f, texcoord, HF_ProjParams.xy );
    float3 worldPosition = mul( float4( viewPosition, 1.0f ), HF_InvView ).xyz;
    float cameraDistance = length( worldPosition - HF_CameraPosition );
    float nightTimeBlend = smoothstep( 0.0f, 1.0f, saturate( -AC_LightPos.y * 4.0f ) )
        * saturate( AC_EnableNightAtmosphere );
    float4 refinedClouds = ComputeWorldLowCloudVolumeWithSteps(
        HF_CameraPosition, worldPosition, cameraDistance, 1.0f,
        HF_FogHeight, HF_FogColorMod, nightTimeBlend, 4 );
    return refinedClouds.a;
}

float4 SampleDepthAwareLowClouds(
    float2 texcoord, float4 pixelPosition )
{
    uint cloudWidth;
    uint cloudHeight;
    uint depthWidth;
    uint depthHeight;
    TX_LowClouds.GetDimensions( cloudWidth, cloudHeight );
    TX_FullDepth.GetDimensions( depthWidth, depthHeight );
    int2 cloudSize = max( int2( cloudWidth, cloudHeight ), int2( 1, 1 ) );
    int2 depthSize = max( int2( depthWidth, depthHeight ), int2( 1, 1 ) );
    int2 targetPixel = clamp( int2( pixelPosition.xy ),
        int2( 0, 0 ), depthSize - int2( 1, 1 ) );
    float targetDepth = TX_FullDepth.Load( int3( targetPixel, 0 ) ).r;
    const float skyDepthEpsilon = 0.00001f;
    if ( targetDepth < skyDepthEpsilon )
    {
        float4 skyClouds = SampleStableSkyLowClouds( texcoord );
        float3 skyViewPosition = ReconstructVSPositionFromDepthReverseZInfinite(
            0.0f, texcoord, HF_ProjParams.xy );
        float3 skyWorldPosition = mul( float4( skyViewPosition, 1.0f ), HF_InvView ).xyz;
        float3 skyRayDir = normalize( skyWorldPosition - HF_CameraPosition );
        float horizonWeight = 1.0f - smoothstep( 0.015f, 0.18f, abs( skyRayDir.y ) );
        float transitionWeight = smoothstep( 0.001f, 0.04f, skyClouds.a )
            * ( 1.0f - smoothstep( 0.02f, 0.75f, skyClouds.a ) );
        float refineWeight = horizonWeight * transitionWeight;
        if ( refineWeight > 0.01f )
        {
            float sampledAlpha = saturate( skyClouds.a );
            float refinedAlpha = saturate( ComputeRefinedSkyLowCloudAlpha( texcoord ) );
            float colorScale = sampledAlpha > 0.00001f
                ? lerp( 1.0f, refinedAlpha / sampledAlpha, refineWeight )
                : 0.0f;
            skyClouds.rgb *= colorScale;
            skyClouds.a = lerp( sampledAlpha, refinedAlpha, refineWeight );
        }
        return skyClouds;
    }
    float2 cloudPosition = texcoord * float2( cloudSize ) - 0.5f;
    int2 baseCloudPixel = int2( floor( cloudPosition ) );
    float2 cloudFraction = frac( cloudPosition );
    float4 filteredClouds = 0.0f;
    float totalWeight = 0.0f;
    [unroll]
    for ( int y = 0; y < 2; ++y )
    {
        [unroll]
        for ( int x = 0; x < 2; ++x )
        {
            int2 cloudPixel = clamp( baseCloudPixel + int2( x, y ),
                int2( 0, 0 ), cloudSize - int2( 1, 1 ) );
            float spatialWeight =
                (x == 0 ? 1.0f - cloudFraction.x : cloudFraction.x)
                * (y == 0 ? 1.0f - cloudFraction.y : cloudFraction.y);
            float sourceDepth = LoadLowCloudDepth( cloudPixel, cloudSize );
            float weight = spatialWeight
                * GetLowCloudDepthWeight( targetDepth, sourceDepth );
            filteredClouds += TX_LowClouds.Load( int3( cloudPixel, 0 ) ) * weight;
            totalWeight += weight;
        }
    }
    const float refinementStartWeight = 0.45f;
    const float confidentFootprintWeight = 0.60f;
    if ( totalWeight >= confidentFootprintWeight )
    {
        return filteredClouds / totalWeight;
    }
    float4 refinedClouds = ComputeRefinedLowClouds( texcoord, targetDepth );
    if ( totalWeight <= refinementStartWeight )
    {
        return refinedClouds;
    }
    float4 localClouds = filteredClouds / confidentFootprintWeight;
    float localTrust = smoothstep(
        refinementStartWeight, confidentFootprintWeight, totalWeight );
    return lerp( refinedClouds, localClouds, localTrust );
}

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    float4 scene = TX_Backbuffer.Sample( SS_Linear, Input.vTexcoord );
    float4 clouds = SampleDepthAwareLowClouds(
        Input.vTexcoord, Input.vPosition );

    clouds = ResolveLowCloudLayer( clouds, scene.rgb );
    float effectiveCloudAlpha = saturate( clouds.a );

    // Add subtle warm forward-scattering glow through clouds around the sun using world-space ray alignment
    // (isotropic regardless of aspect ratio/FOV and immune to screen-space projection mismatches), without
    // punching an artificial opacity hole into the cloud deck.
    float3 viewRay = ReconstructVSPositionFromDepthReverseZInfinite(
        0.0f, Input.vTexcoord, HF_ProjParams.xy );
    float3 worldRay = mul( float4( viewRay, 1.0f ), HF_InvView ).xyz - HF_CameraPosition;
    float3 rayDir = normalize( worldRay );
    float3 sunDir = normalize( lerp(
        float3( -0.25f, 0.72f, 0.18f ),
        AC_LightPos,
        saturate( abs( AC_LightPos.y ) + 0.12f ) ) );
    float sunVisibility =
        saturate( AC_SunVisibility )
        * smoothstep( 0.02f, 0.35f, AC_LightPos.y );
    float cloudCoronaOcclusion = max( saturate( AC_RainFXWeight ), saturate( AC_CloudOvercastWeight - 0.30f ) / 0.70f );
    float drySunPreservationFade = 1.0f - smoothstep( 0.01f, 0.32f, cloudCoronaOcclusion );
    float sunCoronaMask =
        smoothstep( 0.94f, 0.996f, dot( rayDir, sunDir ) )
        * sunVisibility
        * drySunPreservationFade;
    float backlitEdgeWeight = effectiveCloudAlpha * ( 1.0f - smoothstep( 0.70f, 0.96f, effectiveCloudAlpha ) * 0.65f );
    float3 warmCloudGlow = lerp( float3( 1.00f, 0.78f, 0.48f ), float3( 1.00f, 0.94f, 0.80f ), saturate( AC_LightPos.y * 2.5f ) );
    float3 finalCloudRgb = clouds.rgb;
    finalCloudRgb += warmCloudGlow * ( backlitEdgeWeight * sunCoronaMask * 0.18f * max( 0.0f, AC_LowCloudSunLight ) );
    scene.rgb =
        scene.rgb * ( 1.0f - effectiveCloudAlpha )
        + finalCloudRgb;
    return scene;
}
