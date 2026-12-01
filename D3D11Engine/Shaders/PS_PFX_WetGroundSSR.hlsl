// Screen-space reflections for rain-wet ground.
#ifndef WG_PUDDLE_SSR_DEBUG
#define WG_PUDDLE_SSR_DEBUG 0
#endif

#include "DepthReconstruction.h"
#include "DS_Defines.h"
#include "AtmosphericScattering.h"
#include "SSR.h"

cbuffer WetGroundSSRConstantBuffer : register(b0)
{
    float4 WG_ProjParams;
    matrix WG_InvView;
    matrix WG_ViewProj;
    matrix WG_RainViewProj;

    float3 WG_CameraPosition;
    float WG_Wetness;

    float2 WG_InvResolution;
    float WG_Strength;
    float WG_Time;

    float WG_RainFXWeight;
    float3 WG_RainFogColor;
    float WG_RainFogDensity;
    float WG_FogRange;
    float WG_WetMaterialReflectionsStrength;
    float WG_ProceduralPuddlesStrength;
    float WG_PuddleReflectionsStrength;
    float WG_WetGroundRainImpactsStrength;
    float WG_PuddleAccumulation;
    float WG_ReflectionsEnabled;

    float3 WG_CubemapCaptureOrigin;
    float WG_CubemapCaptureRadius;

    float2 WG_JitterOffset;
    float WG_IsDetachedCamera;
    float WG_Padding0;
};

SamplerState SS_Linear : register(s0);
SamplerComparisonState SS_Comp : register(s1);
SamplerState SS_Cube : register(s2);
SamplerState SS_CubePoint : register(s3);
Texture2D TX_Scene : register(t0);
Texture2D TX_Depth : register(t1);
Texture2D TX_Normals : register(t2);
Texture2D TX_RainShadow : register(t3);
Texture2D TX_Distortion : register(t4);
Texture2D TX_WaterMask : register(t5);
Texture2D TX_Material : register(t6);
Texture2D TX_LowClouds : register(t7);
TextureCube TX_ReflectionCube : register(t8);
TextureCube TX_SkyCube : register(t9);
TextureCube TX_WorldDistCube : register(t10);

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float2 GetViewportSize()
{
    return 1.0f / max(WG_InvResolution, float2(1e-6f, 1e-6f));
}

int2 UVToPixel(float2 uv, float2 viewportSize)
{
    int2 maxPixel = max(int2(viewportSize) - int2(1, 1), int2(0, 0));
    return clamp(int2(saturate(uv) * viewportSize), int2(0, 0), maxPixel);
}

float LoadSceneDepthUV(float2 uv, float2 viewportSize)
{
    return TX_Depth.Load(int3(UVToPixel(uv, viewportSize), 0)).r;
}

float3 ReconstructVS(float depth, float2 uv)
{
    return ReconstructVSPositionFromDepthReverseZInfinite(depth, uv - WG_JitterOffset, WG_ProjParams.xy) * WG_ProjParams.z;
}


float3 ReconstructWorldPosition(float depth, float2 uv)
{
    float3 vsPosition = ReconstructVS(depth, uv);
    return mul(float4(vsPosition, 1.0f), WG_InvView).xyz;
}

float3 DecodeWorldNormalPixel(int2 pixel)
{
    float3 vsNormal = DecodeNormalGBuffer(TX_Normals.Load(int3(pixel, 0)).xy);
    return normalize(mul(float4(vsNormal, 0.0f), WG_InvView).xyz);
}

float3 DecodeWorldNormal(float2 uv)
{
    return DecodeWorldNormalPixel(UVToPixel(uv, GetViewportSize()));
}

bool TryLoadGroundSamplePosition(
    float2 sampleUV,
    float3 centerWSPosition,
    out float3 sampleWSPosition)
{
    float2 halfTexel = WG_InvResolution * 0.5f;
    if (any(sampleUV < halfTexel) || any(sampleUV > 1.0f - halfTexel))
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    int2 samplePixel = UVToPixel(sampleUV, GetViewportSize());
    float4 sampleMat = TX_Material.Load(int3(samplePixel, 0));
    // Reject dynamic actors (-2.5 < mat.x < -0.5) and grass/foliage (mat.x <= -2.5) so blades never punch holes in ground puddles.
    if (sampleMat.x < -0.5f)
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    float sampleDepth = TX_Depth.Load(int3(samplePixel, 0)).r;
    if (sampleDepth <= 1e-7f)
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    sampleWSPosition = ReconstructWorldPosition(sampleDepth, sampleUV);
    return true;
}

bool EvaluateWetGroundReceiverSample(
    float2 sampleUV,
    float3 centerWSPosition,
    float3 centerWSNormal,
    out float3 sampleWSPosition)
{
    if (!TryLoadGroundSamplePosition(sampleUV, centerWSPosition, sampleWSPosition))
        return false;

    float3 surfaceDelta = sampleWSPosition - centerWSPosition;
    float tangentDistance = length(
        surfaceDelta - centerWSNormal * dot(surfaceDelta, centerWSNormal));
    float planeDeviation = abs(dot(surfaceDelta, centerWSNormal));
    float cameraDistance = length(centerWSPosition - WG_CameraPosition);
    float planeTolerance = max(
        12.0f,
        max(tangentDistance * 0.22f, cameraDistance * 0.0015f));

    // Ignore G-buffer normalmap differences so bumped cobblestones remain coherent geometric planes.
    return planeDeviation <= planeTolerance;
}

float3 CalculateGeometricWorldNormal(
    float2 uv,
    float3 centerWSPosition,
    float3 centerWSNormal)
{
    float2 offset = WG_InvResolution * 3.0f;
    float2 uvLeft = uv - float2(offset.x, 0.0f);
    float2 uvRight = uv + float2(offset.x, 0.0f);
    float2 uvUp = uv - float2(0.0f, offset.y);
    float2 uvDown = uv + float2(0.0f, offset.y);

    float3 positionLeft = centerWSPosition;
    float3 positionRight = centerWSPosition;
    float3 positionUp = centerWSPosition;
    float3 positionDown = centerWSPosition;

    bool validLeft = EvaluateWetGroundReceiverSample(
        uvLeft, centerWSPosition, centerWSNormal, positionLeft);
    bool validRight = EvaluateWetGroundReceiverSample(
        uvRight, centerWSPosition, centerWSNormal, positionRight);
    bool validUp = EvaluateWetGroundReceiverSample(
        uvUp, centerWSPosition, centerWSNormal, positionUp);
    bool validDown = EvaluateWetGroundReceiverSample(
        uvDown, centerWSPosition, centerWSNormal, positionDown);

    float3 tangentX = float3(0.0f, 0.0f, 0.0f);
    float3 tangentY = float3(0.0f, 0.0f, 0.0f);

    if (validLeft && validRight)
        tangentX = positionRight - positionLeft;
    else if (validRight)
        tangentX = positionRight - centerWSPosition;
    else if (validLeft)
        tangentX = centerWSPosition - positionLeft;

    if (validUp && validDown)
        tangentY = positionDown - positionUp;
    else if (validDown)
        tangentY = positionDown - centerWSPosition;
    else if (validUp)
        tangentY = centerWSPosition - positionUp;

    if (dot(tangentX, tangentX) <= 1e-6f || dot(tangentY, tangentY) <= 1e-6f)
    {
        return centerWSNormal;
    }

    float3 geometricNormal = cross(tangentY, tangentX);
    if (dot(geometricNormal, geometricNormal) <= 1e-8f)
        return centerWSNormal;

    geometricNormal = normalize(geometricNormal);
    float3 viewRay = normalize(centerWSPosition - WG_CameraPosition);
    if (dot(geometricNormal, -viewRay) < 0.0f)
        geometricNormal = -geometricNormal;

    // If G-buffer normal disagrees because the visible surface is a downward-facing
    // ceiling/underside viewed from below, preserve the true downward normal rather than
    // falling back on upward normal-mapped cobblestones.
    float normalAgreement = dot(geometricNormal, centerWSNormal);
    if (centerWSNormal.y < -0.10f && normalAgreement < 0.35f && geometricNormal.y >= 0.20f)
        return centerWSNormal;

    return geometricNormal;
}

float ApplyOrganicTransitionEdge(
    float edgeWeight,
    float centeredNoise,
    float amplitude,
    float lowThreshold,
    float highThreshold)
{
    float transitionBand = saturate(4.0f * edgeWeight * (1.0f - edgeWeight));
    return smoothstep(lowThreshold, highThreshold, edgeWeight + centeredNoise * amplitude * transitionBand);
}
float3 CalculateSmoothedWetGroundNormal(
    float2 uv,
    float3 centerWSPosition,
    float3 centerWSNormal,
    float centerMaterialStrength)
{
    float3 normalSum = centerWSNormal * 2.0f;
    float weightSum = 2.0f;
    float cameraDistance = length(centerWSPosition - WG_CameraPosition);
    float maximumPositionDifference = max(18.0f, cameraDistance * 0.0025f);
    float2 viewportSize = GetViewportSize();
    const float2 offsets[4] =
    {
        float2(1.0f, 0.0f),
        float2(-1.0f, 0.0f),
        float2(0.0f, 1.0f),
        float2(0.0f, -1.0f)
    };

    [unroll]
    for (int sampleIndex = 0; sampleIndex < 4; ++sampleIndex)
    {
        float2 sampleUV = uv + offsets[sampleIndex] * WG_InvResolution;
        if (any(sampleUV < 0.0f) || any(sampleUV > 1.0f))
            continue;

        int2 samplePixel = UVToPixel(sampleUV, viewportSize);
        float4 sampleMaterial = TX_Material.Load(int3(samplePixel, 0));
        if (sampleMaterial.w < 0.0f)
            continue;

        float sampleDepth = TX_Depth.Load(int3(samplePixel, 0)).r;
        if (sampleDepth <= 1e-7f)
            continue;

        float sampleMaterialStrength = saturate(sampleMaterial.z);
        float materialWeight = 1.0f - saturate(abs(sampleMaterialStrength - centerMaterialStrength) * 8.0f);
        float3 sampleWSPosition = ReconstructWorldPosition(sampleDepth, sampleUV);
        float positionDifference = length(sampleWSPosition - centerWSPosition);
        float positionWeight = 1.0f - smoothstep(
            maximumPositionDifference * 0.35f,
            maximumPositionDifference,
            positionDifference);
        float3 sampleWSNormal = DecodeWorldNormalPixel(samplePixel);
        float normalWeight = smoothstep(0.30f, 0.92f, saturate(dot(centerWSNormal, sampleWSNormal)));
        float upwardWeight = smoothstep(0.30f, 0.80f, sampleWSNormal.y);
        float sampleWeight = materialWeight * positionWeight * normalWeight * upwardWeight;

        normalSum += sampleWSNormal * sampleWeight;
        weightSum += sampleWeight;
    }

    float3 filteredNormal = normalize(normalSum / max(weightSum, 0.001f));
    float filterAmount = saturate((weightSum - 2.0f) * 0.28f);
    return normalize(lerp(centerWSNormal, filteredNormal, filterAmount));
}

float3 ApplyWetGroundRainHaze(float3 reflectedColor, float reflectedDepth, float2 reflectedUV)
{
    float rainAmount = saturate(max(WG_RainFXWeight, AC_RainFXWeight));
    if (rainAmount <= 0.001f || reflectedDepth <= 1e-7f || WG_RainFogDensity <= 0.0f)
        return reflectedColor;
    float3 reflectedWSPosition = ReconstructWorldPosition(reflectedDepth, reflectedUV);
    float reflectedDistance = length(reflectedWSPosition - WG_CameraPosition);
    float normalizedDistance = saturate(reflectedDistance / max(WG_FogRange, 1.0f));
    float exponentialFog = 1.0f - exp2(
        -max(WG_RainFogDensity, 0.0f) * reflectedDistance * 0.001442695f);
    float rangeFog = smoothstep(0.18f, 1.0f, normalizedDistance) * saturate(WG_RainFogDensity);
    float rainFogAmount = saturate(max(exponentialFog, rangeFog) * rainAmount);
    float limitedFogAmount = min(rainFogAmount, lerp(0.48f, 0.72f, normalizedDistance));
    return lerp(reflectedColor, WG_RainFogColor, limitedFogAmount);
}
float GetRainExposure(float3 wsPosition, float3 wsNormal)
{
    if (wsNormal.y <= 0.15f)
        return 0.0f;
    float4 shadowPosition = mul(float4(wsPosition, 1.0f), WG_RainViewProj);
    float2 shadowUV = shadowPosition.xy * float2(0.5f, -0.5f) + 0.5f;
    if (any(shadowUV < 0.0f) || any(shadowUV > 1.0f))
        return 0.0f;
    uint shadowWidth;
    uint shadowHeight;
    TX_RainShadow.GetDimensions(shadowWidth, shadowHeight);
    float2 shadowTexelSize = 1.0f / max(float2(shadowWidth, shadowHeight), 1.0f);
    // Scale depth bias by surface slope so offset taps (~1.32 texels = ~10.5cm) never self-shadow sloped roads.
    float ny = saturate(wsNormal.y);
    float slopeTan = sqrt(max(0.0f, 1.0f - ny * ny)) / max(ny, 0.35f);
    float depthBias = 0.00018f + min(slopeTan, 1.5f) * 0.00065f;
    float comparisonDepth = shadowPosition.z - depthBias;
    static const float2 rainOffsets[4] =
    {
        float2( 1.20f,  0.55f), float2(-1.20f, -0.55f),
        float2(-0.55f,  1.20f), float2( 0.55f, -1.20f)
    };
    float exposure = TX_RainShadow.SampleCmpLevelZero(SS_Comp, shadowUV, comparisonDepth) * 0.36f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        exposure += TX_RainShadow.SampleCmpLevelZero(
            SS_Comp, shadowUV + rainOffsets[i] * shadowTexelSize, comparisonDepth) * 0.16f;
    }
    return saturate(exposure);
}
float GetRainExposure(float3 wsPosition)
{
    return GetRainExposure(wsPosition, float3(0.0f, 1.0f, 0.0f));
}

float SampleWetSSRBlockMask(float2 pixelPosition)
{
    // Five clamped linear samples are sufficient for the water exclusion
    // edge and avoid nine integer texture loads for every fullscreen pixel.
    float2 uv = saturate(pixelPosition * WG_InvResolution);
    float2 texel = WG_InvResolution;
    float mask = TX_WaterMask.SampleLevel(SS_Linear, uv, 0).r;
    mask = max(mask, TX_WaterMask.SampleLevel(
        SS_Linear, saturate(uv + float2(texel.x, 0.0f)), 0).r);
    mask = max(mask, TX_WaterMask.SampleLevel(
        SS_Linear, saturate(uv - float2(texel.x, 0.0f)), 0).r);
    mask = max(mask, TX_WaterMask.SampleLevel(
        SS_Linear, saturate(uv + float2(0.0f, texel.y)), 0).r);
    mask = max(mask, TX_WaterMask.SampleLevel(
        SS_Linear, saturate(uv - float2(0.0f, texel.y)), 0).r);
    return mask;
}

float DecodeWetSSRBlock(float encodedMask)
{
    return saturate(encodedMask / 0.25f);
}

float PuddleHash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float PuddleValueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0f - 2.0f * f);

    float a = PuddleHash21(i);
    float b = PuddleHash21(i + float2(1.0f, 0.0f));
    float c = PuddleHash21(i + float2(0.0f, 1.0f));
    float d = PuddleHash21(i + float2(1.0f, 1.0f));

    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float CalculateRawPuddleShape(float2 worldXZ, float wetness, bool highDetail = true)
{
    // Subtle world-space domain warp breaks up uniform noise blobs into organic contours.
    float2 puddleWarp = float2(
        PuddleValueNoise(worldXZ * 0.0041f + float2(11.7f, 29.3f)),
        PuddleValueNoise(worldXZ * 0.0041f + float2(53.1f, 71.9f))) * 2.0f - 1.0f;
    float2 warpedXZ = worldXZ + puddleWarp * 105.0f;

    float broadNoise = PuddleValueNoise(warpedXZ * 0.00120f);
    float mediumNoise = PuddleValueNoise(warpedXZ * 0.00315f + float2(17.31f, 43.77f));
    float smallNoise = PuddleValueNoise(warpedXZ * 0.00560f + float2(61.19f, 8.53f));
    float shorelineMicro = PuddleValueNoise(warpedXZ * 0.01750f + float2(23.71f, 91.13f));
    float puddleField = broadNoise * 0.14f + mediumNoise * 0.46f + smallNoise * 0.30f + shorelineMicro * 0.10f;
    float threshold = 0.640f - saturate(wetness) * 0.035f;
    float shapeFeather = 0.070f;
    float puddleShape = smoothstep(
        threshold - shapeFeather,
        threshold + shapeFeather,
        puddleField);

    [branch]
    if (!highDetail)
    {
        float rareLargePuddle = smoothstep(0.82f, 0.985f, broadNoise) * 0.20f;
        return saturate(puddleShape * 0.76f + rareLargePuddle * (1.0f - puddleShape * 0.76f));
    }

    float breakupNoise = PuddleValueNoise(warpedXZ * 0.01450f + float2(93.41f, 27.19f));
    float puddleBreakup = smoothstep(0.16f, 0.80f, breakupNoise);
    float separatedPuddles = puddleShape * lerp(0.24f, 1.0f, puddleBreakup);

    float fillMediumNoise = PuddleValueNoise(
        warpedXZ * 0.00375f + float2(137.53f, 211.17f));
    float fillShapeNoise = PuddleValueNoise(
        warpedXZ * 0.00640f + float2(271.91f, 89.47f));
    float fillBreakupNoise = PuddleValueNoise(
        warpedXZ * 0.01260f + float2(43.13f, 317.29f));
    float fillField = fillMediumNoise * 0.56f + fillShapeNoise * 0.34f + shorelineMicro * 0.10f;
    float fillThreshold = 0.655f - saturate(wetness) * 0.025f;
    float fillPuddle = smoothstep(
        fillThreshold - 0.060f,
        fillThreshold + 0.075f,
        fillField);
    float fillBreakup = smoothstep(0.22f, 0.78f, fillBreakupNoise);
    fillPuddle *= lerp(0.28f, 0.82f, fillBreakup);
    float emptyAreaWeight = 1.0f - smoothstep(0.16f, 0.52f, separatedPuddles);
    float distributedFill = fillPuddle * emptyAreaWeight * 0.72f;

    float rareLargePuddle = smoothstep(0.82f, 0.985f, broadNoise) * 0.20f;
    float combinedPuddles = separatedPuddles + distributedFill * (1.0f - separatedPuddles);
    return saturate(combinedPuddles + rareLargePuddle * (1.0f - combinedPuddles));
}
float CalculatePuddleMask(float3 wsPosition, float wsNormalY, float wetness)
{
    float cameraDistance = length(wsPosition - WG_CameraPosition);
    // Smooth distance culling: puddles fade out completely between 20m and 35m
    float puddleDistanceFade = 1.0f - smoothstep(2000.0f, 3500.0f, cameraDistance);
    if (puddleDistanceFade <= 0.001f)
        return 0.0f;

    float2 worldXZ = wsPosition.xz;
    float centerShape = CalculateRawPuddleShape(worldXZ, wetness, true);

    float compactShape = smoothstep(0.090f, 0.590f, saturate(centerShape));
    float slopeFeather = lerp(0.012f, 0.022f, saturate(cameraDistance / 3500.0f));
    float puddleFlatness = smoothstep(
        0.952f - slopeFeather,
        0.992f,
        wsNormalY);
    float softSlopeFade = puddleFlatness * puddleFlatness * (3.0f - 2.0f * puddleFlatness);
    return saturate(compactShape * softSlopeFade * puddleDistanceFade);
}

void AccumulateRainImpactLayer(
    float2 worldXZ, float time, float cellSize, float cycleRate, float density, float layerSeed,
    inout float2 rippleVector, inout float ringMask, inout float impactMask)
{
    // One world cell per layer is sufficient for this deliberately subtle
    // effect. The former 3x3 neighborhood multiplied this full-screen pass
    // by nine without materially improving the visible impact pattern.
    float2 cell = floor(worldXZ / cellSize);
    float seed = PuddleHash21(cell + float2(layerSeed, layerSeed * 1.731f));
    float cycleTime = time * cycleRate + seed;
    float cycleIndex = floor(cycleTime);
    float phase = frac(cycleTime);
    float2 cycleOffset = float2(
        cycleIndex * 19.19f + layerSeed * 2.173f,
        cycleIndex * 47.47f + layerSeed * 0.917f);
    float eventSeed = PuddleHash21(cell + cycleOffset + float2(13.17f, 47.53f));
    float eventMask = step(1.0f - density, eventSeed);
    [branch]
    if (eventMask <= 0.001f)
        return;

    float2 pointJitter = float2(
        PuddleHash21(cell + cycleOffset + float2(layerSeed + 5.31f, layerSeed + 19.73f)),
        PuddleHash21(cell + cycleOffset.yx + float2(layerSeed + 31.91f, layerSeed + 7.57f)));
    float2 impactPosition = (cell + 0.15f + pointJitter * 0.70f) * cellSize;
    float2 delta = worldXZ - impactPosition;
    float distanceToImpact = length(delta);
    float2 radialDirection = delta / max(distanceToImpact, 0.001f);

    float radiusVariation = lerp(
        0.82f, 1.12f,
        PuddleHash21(cell + cycleOffset + float2(layerSeed + 71.11f, layerSeed + 3.29f)));
    float maximumRadius = cellSize * 0.42f * radiusVariation;

    float primaryRadius = phase * maximumRadius;
    float primaryWidth = lerp(1.40f, 3.40f, phase);
    float primaryDelta = (distanceToImpact - primaryRadius) / primaryWidth;
    float primaryRing = exp2(-primaryDelta * primaryDelta * 2.80f);
    primaryRing *= pow(saturate(1.0f - phase), 1.40f);

    float secondaryPhase = saturate((phase - 0.16f) / 0.84f);
    float secondaryRadius = secondaryPhase * maximumRadius * 0.68f;
    float secondaryWidth = lerp(1.25f, 3.10f, secondaryPhase);
    float secondaryDelta = (distanceToImpact - secondaryRadius) / secondaryWidth;
    float secondaryRing = exp2(-secondaryDelta * secondaryDelta * 2.60f);
    secondaryRing *= smoothstep(0.14f, 0.22f, phase);
    secondaryRing *= pow(saturate(1.0f - secondaryPhase), 1.65f);

    float impactRadius = lerp(3.20f, 1.60f, saturate(phase * 5.0f));
    float impactDelta = distanceToImpact / impactRadius;
    float centralImpact = exp2(-impactDelta * impactDelta * 2.40f);
    centralImpact *= exp2(-phase * 18.0f);

    float activePrimaryRing = primaryRing * eventMask;
    float activeSecondaryRing = secondaryRing * eventMask;
    float activeCentralImpact = centralImpact * eventMask;
    float signedRipple = activePrimaryRing - activeSecondaryRing * 0.42f;

    rippleVector += radialDirection * signedRipple;
    ringMask = max(ringMask, activePrimaryRing + activeSecondaryRing * 0.38f);
    impactMask = max(impactMask, activeCentralImpact);
}

void UpdateLowestTwo(float value, inout float min1, inout float min2)
{
    if (value < min1)
    {
        min2 = min1;
        min1 = value;
    }
    else if (value < min2)
    {
        min2 = value;
    }
}

bool SamplePuddleRingContinuity(
    float2 sampleUV,
    float3 wsPosition,
    float3 geometricNormal,
    float cameraDistance,
    float minDevTolerance,
    float distToleranceScale,
    float minEndOffset,
    out float3 outSamplePos,
    out float continuity)
{
    outSamplePos = wsPosition;
    continuity = 1.0f;
    if (!TryLoadGroundSamplePosition(sampleUV, wsPosition, outSamplePos))
        return false;

    float2 viewportSize = 1.0f / max(WG_InvResolution, float2(1e-6f, 1e-6f));
    int2 samplePixel = clamp(int2(sampleUV * viewportSize), int2(0, 0), max(int2(viewportSize) - 1, int2(0, 0)));
    float3 sampleNormal = DecodeWorldNormalPixel(samplePixel);

    float3 delta = outSamplePos - wsPosition;
    float tangentDistance = length(delta - geometricNormal * dot(delta, geometricNormal));
    float planeDeviation = abs(dot(delta, geometricNormal));
    float heightSlope = abs(delta.y) / max(length(delta.xz), 4.0f);
    float failStart = max(minDevTolerance, tangentDistance * 0.06f) + cameraDistance * distToleranceScale;
    float failEnd = max(failStart * 1.95f, tangentDistance * 0.14f + minEndOffset);
    float normalSlopeCont = smoothstep(0.78f, 0.90f, sampleNormal.y);
    continuity = (1.0f - smoothstep(failStart, failEnd, planeDeviation))
        * (1.0f - smoothstep(0.13f, 0.24f, heightSlope))
        * normalSlopeCont;
    return true;
}

void CalculatePuddleSurfaceContinuity(
    float2 uv,
    float3 wsPosition,
    float3 geometricNormal,
    float cameraDistance,
    out float surfaceSupport,
    out float boundaryMask)
{
    // Project a generous world-scaled search buffer (~40-105 cm) into screen UVs so Gothic 2
    // polygon creases fade puddles out well before the visible terrain fold.
    float outerPixels = clamp(24000.0f / max(cameraDistance, 120.0f), 22.0f, 168.0f);
    float innerPixels = clamp(outerPixels * 0.48f, 10.0f, 76.0f);
    float2 outerOffset = WG_InvResolution * outerPixels;
    float2 innerOffset = WG_InvResolution * innerPixels;

    static const float2 directions[8] =
    {
        float2( 1.0f,  0.0f),
        float2(-1.0f,  0.0f),
        float2( 0.0f,  1.0f),
        float2( 0.0f, -1.0f),
        float2( 0.70710678f,  0.70710678f),
        float2(-0.70710678f,  0.70710678f),
        float2( 0.70710678f, -0.70710678f),
        float2(-0.70710678f, -0.70710678f)
    };

    float slopeEligibility = smoothstep(0.955f, 0.994f, geometricNormal.y);
    float innerMin1 = 1.0f;
    float innerMin2 = 1.0f;
    float outerMin1 = 1.0f;
    float outerMin2 = 1.0f;
    float innerSum = 0.0f;
    float innerCount = 0.0f;

    [unroll]
    for (int sampleIndex = 0; sampleIndex < 8; ++sampleIndex)
    {
        float3 innerPos = wsPosition;
        float innerCont = 1.0f;
        bool hasInner = SamplePuddleRingContinuity(
            uv + directions[sampleIndex] * innerOffset,
            wsPosition, geometricNormal, cameraDistance, 1.5f, 0.00045f, 1.8f, innerPos, innerCont);
        if (hasInner)
        {
            innerSum += innerCont;
            innerCount += 1.0f;
            UpdateLowestTwo(innerCont, innerMin1, innerMin2);
        }

        float3 outerPos = wsPosition;
        float outerCont = 1.0f;
        bool hasOuter = SamplePuddleRingContinuity(
            uv + directions[sampleIndex] * outerOffset,
            wsPosition, geometricNormal, cameraDistance, 1.8f, 0.00055f, 2.2f, outerPos, outerCont);
        if (hasOuter)
        {
            if (hasInner)
            {
                // Measure pure segment slope between inner and outer samples so abrupt embankment
                // creases fade cleanly across the outer buffer before reaching the seam.
                float3 segmentDelta = outerPos - innerPos;
                float segmentSlope = abs(segmentDelta.y) / max(length(segmentDelta.xz), 3.0f);
                outerCont *= 1.0f - smoothstep(0.13f, 0.23f, segmentSlope);
            }
            UpdateLowestTwo(outerCont, outerMin1, outerMin2);
        }
    }

    // Track the two lowest directions so straight or diagonal polygon creases fade
    // completely to zero before the seam while ignoring single-pixel noise outliers.
    float innerEdge = innerMin1 * 0.45f + innerMin2 * 0.55f;
    float outerEdge = outerMin1 * 0.45f + outerMin2 * 0.55f;

    surfaceSupport = (innerCount > 0.5f) ? saturate(innerSum / innerCount) : 1.0f;
    float outerFade = smoothstep(0.10f, 0.96f, outerEdge);
    outerFade *= lerp(0.55f, 1.0f, outerFade);
    float innerFade = smoothstep(0.12f, 0.94f, innerEdge);
    boundaryMask = saturate(slopeEligibility * outerFade * innerFade);
}

// Calculate micro-cavity contact occlusion directly underneath hovering actor feet
// and dynamic objects (2 to 10 cm above ground). Prevents tearing and anchors the character
// naturally to the ground with subtle contact shadow.
float CalculateFootCavityOcclusion(float3 wsPosition, float3 geometricWSNormal)
{
    if (geometricWSNormal.y < 0.60f)
        return 0.0f;

    float2 viewportSize = 1.0f / max(WG_InvResolution, float2(1e-6f, 1e-6f));
    float totalOcclusion = 0.0f;
    float3 upVector = normalize(float3(0.0f, 1.0f, 0.0f) + geometricWSNormal * 0.35f);

    // Probe 1: 4.5 cm clearance (tight hover gap directly under boot sole)
    float3 probePos1 = wsPosition + upVector * 4.5f;
    float2 uv1;
    float clipW1;
    if (SSRCore_ProjectWorldToUV(probePos1, WG_ViewProj, uv1, clipW1))
    {
        if (all(uv1 >= 0.001f) && all(uv1 <= 0.999f))
        {
            int2 pixel1 = clamp(int2(uv1 * viewportSize), int2(0, 0), int2(viewportSize) - 1);
            float4 mat1 = TX_Material.Load(int3(pixel1, 0));
            if (mat1.x < -0.5f && mat1.x > -2.5f) // ONLY actor feet/boots, NEVER grass (mat.x <= -2.5f) or static world/VOBs (mat.x >= 0.0f)
            {
                float sceneZ1 = SSRCore_LoadSceneZ(TX_Depth, uv1, viewportSize, WG_ProjParams.z, WG_ProjParams.w);
                float depthDiff1 = abs(clipW1 - sceneZ1);
                if (depthDiff1 < 22.0f)
                {
                    totalOcclusion = max(totalOcclusion, saturate(1.0f - depthDiff1 / 22.0f));
                }
            }
        }
    }

    // Probe 2: 9.0 cm clearance (instep / ankle zone)
    float3 probePos2 = wsPosition + upVector * 9.0f;
    float2 uv2;
    float clipW2;
    if (SSRCore_ProjectWorldToUV(probePos2, WG_ViewProj, uv2, clipW2))
    {
        if (all(uv2 >= 0.001f) && all(uv2 <= 0.999f))
        {
            int2 pixel2 = clamp(int2(uv2 * viewportSize), int2(0, 0), int2(viewportSize) - 1);
            float4 mat2 = TX_Material.Load(int3(pixel2, 0));
            if (mat2.x < -0.5f && mat2.x > -2.5f) // ONLY actor feet/boots, NEVER grass (mat.x <= -2.5f) or static world/VOBs (mat.x >= 0.0f)
            {
                float sceneZ2 = SSRCore_LoadSceneZ(TX_Depth, uv2, viewportSize, WG_ProjParams.z, WG_ProjParams.w);
                float depthDiff2 = abs(clipW2 - sceneZ2);
                if (depthDiff2 < 25.0f)
                {
                    totalOcclusion = max(totalOcclusion, saturate(1.0f - depthDiff2 / 25.0f) * 0.85f);
                }
            }
        }
    }

    return saturate(totalOcclusion);
}

// =========================================================================
// PUDDLE OFFSCREEN FALLBACK: GEOMETRY-ONLY WORLD CUBEMAP + LIVE SKY CUBEMAP
// =========================================================================
float3 SamplePuddleWorldCubemap(float3 rayDirection, float3 wsPosition)
{
    float3 P_rel = wsPosition - WG_CubemapCaptureOrigin;

    // Distance-aware 3D parallax intersection against TX_WorldDistCube (radial distance from capture origin).
    // Aligns cubemap geometry vertically and horizontally with true SSR hit positions for nearby roofs/walls
    // as well as distant cliffs/towers (and remains safe when TX_WorldDistCube is unbound).
    static const float distSteps[12] = {
        60.0f, 110.0f, 190.0f, 330.0f, 570.0f, 980.0f,
        1680.0f, 2880.0f, 4950.0f, 8500.0f, 14600.0f, 25000.0f
    };

    float tHit = 25000.0f;
    float tPrev = 0.0f;
    float rPrev = length(P_rel);
    bool prevInFront = false;

    [loop]
    for (int stepIdx = 0; stepIdx < 12; ++stepIdx)
    {
        float tCurr = distSteps[stepIdx];
        float3 Q = P_rel + rayDirection * tCurr;
        float rCurr = length(Q);
        float3 dirQ = Q / max(rCurr, 1e-4f);
        // Face 3 (-Y) of the world cubemap is never rendered; skip downward samples so crossing Q.y = 0 cannot snap to false hits.
        if (dirQ.y <= 0.02f)
        {
            prevInFront = false;
            tPrev = tCurr;
            rPrev = rCurr;
            continue;
        }
        float dCurr = TX_WorldDistCube.SampleLevel(SS_CubePoint, dirQ, 0.0f).r;

        float stepGap = tCurr - tPrev;
        float maxCrossingGap = (stepIdx == 0) ? 200.0f : max(400.0f, stepGap * 1.25f + 250.0f);
        bool crossedSurface = (dCurr > 1.0f)
            && (rCurr >= dCurr)
            && (rPrev < dCurr || (stepIdx == 0 && (rCurr - dCurr) < 200.0f))
            && ((rCurr - dCurr) < maxCrossingGap);
        bool exitedToSky = prevInFront && (dCurr <= 1.0f);

        if (crossedSurface || exitedToSky)
        {
            float tLo = tPrev;
            float tHi = tCurr;
            bool localHit = crossedSurface;
            float bestHitT = tCurr;

            [unroll]
            for (int b = 0; b < 4; ++b)
            {
                float tMid = 0.5f * (tLo + tHi);
                float3 qMid = P_rel + rayDirection * tMid;
                float rMid = length(qMid);
                float3 dirMid = qMid / max(rMid, 1e-4f);
                if (dirMid.y <= 0.02f)
                {
                    tLo = tMid;
                    continue;
                }
                float dMid = TX_WorldDistCube.SampleLevel(SS_CubePoint, dirMid, 0.0f).r;

                if (dMid <= 1.0f)
                {
                    tHi = tMid;
                }
                else if (rMid >= dMid)
                {
                    localHit = true;
                    bestHitT = tMid;
                    tHi = tMid;
                }
                else
                {
                    tLo = tMid;
                }
            }

            if (localHit)
            {
                tHit = bestHitT;
                break;
            }
        }

        prevInFront = (dCurr > 1.0f) && (rCurr < dCurr);
        tPrev = tCurr;
        rPrev = rCurr;
    }

    float3 cubeRayDir = normalize(P_rel + rayDirection * tHit);
    // Clamp grazing rays slightly above the unrendered -Y equator so TX_ReflectionCube never samples Face 3 void texels.
    if (cubeRayDir.y < 0.025f)
    {
        cubeRayDir = normalize(float3(cubeRayDir.x, 0.025f, cubeRayDir.z));
    }

    float rainWeight = saturate(WG_RainFXWeight);

    // 9-tap off-axis filtered sample on mip-smoothed 128x128 geometry cube + live sky cube composition.
    // TX_ReflectionCube stores premultiplied geometry (rgb * alpha, alpha) over (0,0,0,0) sky void,
    // so unpremultiplying the weighted sum eliminates dark bilinear/mip fringes at geometry silhouettes
    // while hiding the coarse 128x128 cubemap texel grid on close puddles.
    float3 upAxis = abs(cubeRayDir.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 cubeTangent = normalize(cross(upAxis, cubeRayDir));
    float3 cubeBitangent = cross(cubeRayDir, cubeTangent);
    float blurSpread = lerp(0.036f, 0.052f, rainWeight);
    float geomMipLevel = lerp(1.65f, 2.05f, rainWeight);

    static const float2 cubeTapOffsets[9] = {
        float2( 0.000f,  0.000f),
        float2( 0.520f,  0.340f),
        float2(-0.520f, -0.340f),
        float2(-0.340f,  0.520f),
        float2( 0.340f, -0.520f),
        float2( 0.920f, -0.380f),
        float2(-0.920f,  0.380f),
        float2( 0.380f,  0.920f),
        float2(-0.380f, -0.920f)
    };
    static const float sampleWeights[9] = {
        0.22f,
        0.115f, 0.115f, 0.115f, 0.115f,
        0.080f, 0.080f, 0.080f, 0.080f
    };

    float puddleOriginDist = length(P_rel);
    float hitOriginDist = length(P_rel + rayDirection * tHit);
    bool allowOverhangFilter = (WG_IsDetachedCamera < 0.5f) && (puddleOriginDist > 180.0f);
    float3 geomPremulSum = 0.0f;
    float geomAlphaSum = 0.0f;
    float validWeightSum = 0.0f;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        float3 tapDir = normalize(cubeRayDir
            + (cubeTangent * cubeTapOffsets[i].x + cubeBitangent * cubeTapOffsets[i].y) * blurSpread);
        tapDir = normalize(float3(tapDir.x, max(tapDir.y, 0.018f), tapDir.z));

        if (allowOverhangFilter)
        {
            float geomDist = TX_WorldDistCube.SampleLevel(SS_CubePoint, tapDir, 0.0f).r;
            // Skip close overhang geometry (<3.4m) directly around the player over outside puddles.
            if (geomDist > 1.0f && geomDist < min(puddleOriginDist - 25.0f, 340.0f) && geomDist < hitOriginDist * 0.55f)
                continue;
        }

        float4 geomSample = TX_ReflectionCube.SampleLevel(SS_Cube, tapDir, geomMipLevel);
        float sampleAlpha = saturate(geomSample.a);
        geomPremulSum += max(geomSample.rgb, 0.0f) * sampleWeights[i];
        geomAlphaSum += sampleAlpha * sampleWeights[i];
        validWeightSum += sampleWeights[i];
    }

    float3 geomColor = geomAlphaSum > 1e-4f ? (geomPremulSum / geomAlphaSum) : 0.0f;
    float normalizedGeomAlpha = validWeightSum > 1e-4f ? (geomAlphaSum / validWeightSum) : 0.0f;
    float geomCoverage = smoothstep(0.04f, 0.78f, normalizedGeomAlpha);
    // Smoothly fade grazing horizon geometry taps into sky reflection to avoid discrete cubemap row banding on sloped roads.
    geomCoverage *= smoothstep(0.025f, 0.080f, cubeRayDir.y);

    float skyMipLevel = lerp(1.35f, 1.65f, rainWeight);
    float3 skyCubeColor = max(TX_SkyCube.SampleLevel(SS_Cube, cubeRayDir, skyMipLevel).rgb, 0.0f);

    // Compress intense post-rain blue sky luminance and smoothly attenuate from horizon upward
    // so crisp sky stays naturally blue without jarring high-contrast seams at geometry edges.
    float skyLuma = dot(skyCubeColor, float3(0.2126f, 0.7152f, 0.0722f));
    skyCubeColor /= (1.0f + max(0.0f, skyLuma - 0.52f) * 0.52f);

    float skyHemisphere = smoothstep(0.0f, 0.35f, cubeRayDir.y);
    float skyDimming = lerp(lerp(0.90f, 0.96f, rainWeight), lerp(0.58f, 0.66f, rainWeight), skyHemisphere);
    float3 rawCubeReflection = lerp(skyCubeColor * skyDimming, geomColor, geomCoverage);

    // Water turbidity & ground mist veil:
    float turbidityAmount = lerp(0.16f, 0.24f, rainWeight);
    float nightAmount = GetAmbientNightWeight();
    float3 hazeColor = WG_RainFogColor * lerp(0.32f, 0.175f, nightAmount);
    float3 cubeColor = lerp(
        rawCubeReflection,
        max(rawCubeReflection * 0.70f, hazeColor),
        turbidityAmount);

    // Post-rain gentle desaturation as wind/drops settle:
    float cubeLuma = dot(cubeColor, float3(0.2126f, 0.7152f, 0.0722f));
    float postRainSaturation = lerp(0.68f, 1.0f, rainWeight);
    cubeColor = lerp(float3(cubeLuma, cubeLuma, cubeLuma), cubeColor, postRainSaturation);

    if (nightAmount > 0.001f)
    {
        float nightLuma = dot(cubeColor, float3(0.2126f, 0.7152f, 0.0722f));
        cubeColor = lerp(cubeColor, float3(nightLuma, nightLuma, nightLuma), nightAmount * 0.25f);

        float3 balancedNightCooling = lerp(float3(1.0f, 1.0f, 1.0f), float3(0.78f, 0.88f, 1.05f), nightAmount);
        cubeColor *= balancedNightCooling;

        float3 nightVeilHaze = float3(0.045f, 0.052f, 0.065f);
        float nightHazeAmount = nightAmount * lerp(0.28f, 0.18f, rainWeight);
        cubeColor = lerp(cubeColor, max(cubeColor * 0.85f, nightVeilHaze), nightHazeAmount);

        float targetDimming = lerp(0.45f, 0.68f, rainWeight);
        float nightDimming = lerp(1.0f, targetDimming, nightAmount);
        cubeColor *= nightDimming;
    }

    return cubeColor;
}

// =========================================================================
// SCREEN-SPACE REFLECTION (SSR) NUR FÜR NASSES BODENMATERIAL / STEINE
// =========================================================================
struct WetMaterialReflectionTrace
{
    float3 Color;
    float Weight;
};
static const int WETGROUND_MATERIAL_SSR_TRACE_STEPS = 16;

WetMaterialReflectionTrace TraceWetMaterialSSR(
    float activeMask,
    int maxTraceSteps,
    float3 wsPosition,
    float3 reflectionNormal,
    float3 viewRay,
    float3 surfaceColor,
    float hitRoughness)
{
    WetMaterialReflectionTrace result;
    result.Color = surfaceColor;
    result.Weight = 0.0f;
    if (activeMask <= 0.001f || maxTraceSteps <= 0)
        return result;

    float3 rayDirection = normalize(reflect(viewRay, reflectionNormal));
    if (rayDirection.y <= 0.015f)
        return result;

    float2 viewportSize = GetViewportSize();
    float traceRoughness = saturate(hitRoughness);
    float maxTraceDistance = lerp(3000.0f, 1800.0f, traceRoughness);
    float traceThickness = lerp(22.0f, 36.0f, traceRoughness);

    SSRTraceResult trace = SSRCore_TraceWorldRay(
        TX_Depth,
        wsPosition + reflectionNormal * 4.0f,
        rayDirection,
        WG_ViewProj,
        viewportSize,
        WG_ProjParams.z,
        WG_ProjParams.w,
        maxTraceDistance,
        maxTraceSteps,
        4,
        6.0f,
        traceThickness,
        0.060f,
        0.0f);

    if (trace.hit > 0.5f)
    {
        float2 reflectedUV = trace.hitUV;
        int2 reflectedPixel = UVToPixel(reflectedUV, viewportSize);
        float reflectedWetSSRBlock = DecodeWetSSRBlock(SampleWetSSRBlockMask(reflectedPixel));
        if (reflectedWetSSRBlock <= 0.001f)
        {
            float3 directReflection = TX_Scene.SampleLevel(SS_Linear, reflectedUV, 0).rgb;
            float reflectedDepth = LoadSceneDepthUV(reflectedUV, viewportSize);
            float3 screenSpaceReflection = ApplyWetGroundRainHaze(
                directReflection,
                reflectedDepth,
                reflectedUV);
            result.Color = screenSpaceReflection;
            result.Weight = saturate(trace.confidence);
        }
    }

    return result;
}

// =========================================================================
// SCREEN-SPACE REFLECTION (SSR) FÜR PFÜTZEN (QUADRATISCHES SSR + CUBEMAP)
// =========================================================================
struct PuddleReflectionResult
{
    float3 Color;
    float Weight;
};

static const int PUDDLE_SSR_TRACE_STEPS = 24;

// Filter a valid puddle hit without pulling alpha-cutout or actor colors
// across its silhouette. Antialiases reflected geometry and vegetation edges.
float3 SamplePuddleHitColor(float2 uv, float2 viewportSize)
{
    int2 centerPixel = UVToPixel(uv, viewportSize);
    float centerDepth = SSRCore_LoadSceneZ(TX_Depth, uv, viewportSize, WG_ProjParams.z, WG_ProjParams.w);
    float centerClass = TX_Material.Load(int3(centerPixel, 0)).w;
    float centerIsObject = centerClass < 0.0f ? 1.0f : 0.0f;

    float2 texel = 1.0f / viewportSize;
    const float2 offsets[4] = {
        float2(1.0f, 0.0f), float2(-1.0f, 0.0f),
        float2(0.0f, 1.0f), float2(0.0f, -1.0f)
    };

    float3 sum = TX_Scene.SampleLevel(SS_Linear, uv, 0).rgb * 2.0f;
    float totalWeight = 2.0f;

    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        float2 tapUV = uv + offsets[i] * texel * 1.25f;
        if (any(tapUV < 0.0f) || any(tapUV > 1.0f)) continue;

        int2 tapPixel = UVToPixel(tapUV, viewportSize);
        float tapDepth = SSRCore_LoadSceneZ(TX_Depth, tapUV, viewportSize, WG_ProjParams.z, WG_ProjParams.w);
        float tapClass = TX_Material.Load(int3(tapPixel, 0)).w;
        float tapIsObject = tapClass < 0.0f ? 1.0f : 0.0f;

        float depthDelta = abs(tapDepth - centerDepth);
        float maxDepthDelta = max(6.0f, centerDepth * 0.010f);

        float classMatch = 1.0f - abs(centerIsObject - tapIsObject);
        float depthWeight = 1.0f - smoothstep(maxDepthDelta * 0.5f, maxDepthDelta, depthDelta);
        float tapWeight = classMatch * depthWeight;

        if (tapWeight > 0.01f)
        {
            sum += TX_Scene.SampleLevel(SS_Linear, tapUV, 0).rgb * tapWeight;
            totalWeight += tapWeight;
        }
    }

    return sum / totalWeight;
}

PuddleReflectionResult TracePuddleSSR(
    float3 wsPosition,
    float3 reflectionNormal,
    float3 rayDirection,
    float receiverCameraDist,
    float2 viewportSize)
{
    PuddleReflectionResult result;

    // 1. Parallax-corrected geometry cubemap composited live over sky cubemap:
    float3 cubemapColor = SamplePuddleWorldCubemap(rayDirection, wsPosition);
    float baseCubemapWeight = smoothstep(0.010f, 0.080f, rayDirection.y);
    result.Color = cubemapColor;
    result.Weight = baseCubemapWeight;

    // 2. Quadratic-steppped linear SSR on native depth (24 steps + 4 bisection refinements):
    SSRTraceResult trace = SSRCore_TraceWorldRay(
        TX_Depth,
        wsPosition + reflectionNormal * 3.5f,
        rayDirection,
        WG_ViewProj,
        viewportSize,
        WG_ProjParams.z,
        WG_ProjParams.w,
        3500.0f,
        PUDDLE_SSR_TRACE_STEPS,
        4,
        4.0f,
        32.0f,
        0.120f,
        0.0f,
        true);

    if (trace.hit > 0.5f)
    {
        int2 hitPixel = UVToPixel(trace.hitUV, viewportSize);
        float hitDepth = TX_Depth.Load(int3(hitPixel, 0)).r;
        if (hitDepth > 1e-7f)
        {
            float3 hitWS = ReconstructWorldPosition(hitDepth, trace.hitUV);
            float alongRay = dot(hitWS - wsPosition, rayDirection);
            float hitHeightAbovePuddle = dot(hitWS - wsPosition, reflectionNormal);

            // Reject ground self-hits on the puddle plane itself:
            if (alongRay <= 4.0f && abs(hitHeightAbovePuddle) < 2.0f)
            {
                return result;
            }

            if (DecodeWetSSRBlock(SampleWetSSRBlockMask(hitPixel)) <= 0.001f)
            {
                float3 hitColor = SamplePuddleHitColor(trace.hitUV, viewportSize);
                hitColor = ApplyWetGroundRainHaze(hitColor, hitDepth, trace.hitUV);

                float smoothConfidence = smoothstep(0.04f, 0.96f, saturate(trace.confidence));

                result.Color = lerp(cubemapColor, hitColor, smoothConfidence);
                result.Weight = lerp(baseCubemapWeight, 1.0f, smoothConfidence);
            }
        }
    }

    return result;
}

struct PS_OUTPUT
{
    float4 color : SV_TARGET0;
    float4 reactiveMask : SV_TARGET1;
};

PS_OUTPUT MakeWetGroundOutput(float3 color, float reactive)
{
    PS_OUTPUT output;
    output.color = float4(color, 1.0f);
    output.reactiveMask = float4(reactive, reactive, reactive, reactive);
    return output;
}

PS_OUTPUT PSMain(PS_INPUT input)
{
    float2 uv = input.vTexcoord;
    float3 sceneColor = TX_Scene.SampleLevel(SS_Linear, uv, 0).rgb;
    float2 viewportSize = GetViewportSize();
    int2 receiverPixel = clamp(int2(input.vPosition.xy), int2(0, 0),
        max(int2(viewportSize) - 1, int2(0, 0)));

    float depth = TX_Depth.Load(int3(receiverPixel, 0)).r;
    if (depth <= 1e-7f || WG_Wetness <= 0.001f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    // Early-out actors/NPCs/VOBs and non-wet materials before neighbor or shadow taps.
    float4 centerMaterial = TX_Material.Load(int3(receiverPixel, 0));
    if (centerMaterial.w < 0.0f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float materialWetGroundSSRStrength = saturate(centerMaterial.z);
    if (materialWetGroundSSRStrength <= 0.0001f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float3 sourceWSNormal = DecodeWorldNormalPixel(receiverPixel);
    if (sourceWSNormal.y < 0.35f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float wetSSRVisibility = 1.0f - DecodeWetSSRBlock(SampleWetSSRBlockMask(input.vPosition.xy));
    if (wetSSRVisibility <= 0.001f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float3 wsPosition = ReconstructWorldPosition(depth, uv);
    float pixelCameraDist = length(wsPosition - WG_CameraPosition);

    float3 geometricWSNormal = CalculateGeometricWorldNormal(
        uv, wsPosition, sourceWSNormal);
    if (geometricWSNormal.y < 0.35f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float rainExposure = GetRainExposure(wsPosition, geometricWSNormal);
    if (rainExposure <= 0.001f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float reflectionsEnabled = step(0.5f, WG_ReflectionsEnabled) * step(0.001f, WG_Strength);
    float upwardMask = smoothstep(0.42f, 0.85f, sourceWSNormal.y)
        * smoothstep(0.38f, 0.82f, geometricWSNormal.y);
    float wetness = saturate(WG_Wetness);
    float puddleAccumulation = smoothstep(0.18f, 0.95f, saturate(WG_PuddleAccumulation));
    float commonWetMask = upwardMask * rainExposure * wetness * wetSSRVisibility;

    // Remap authored material wetness curve so typical stone/wood/dock values remain visible.
    float effectiveMaterialWetStrength = saturate(pow(materialWetGroundSSRStrength, 0.45f));
    float materialWetStrength = effectiveMaterialWetStrength * lerp(0.75f, 1.0f, wetness);
    float materialWetMask = commonWetMask * materialWetStrength
        * max(WG_WetMaterialReflectionsStrength, 0.0f)
        * reflectionsEnabled;

    float3 puddleGeometricWSNormal = geometricWSNormal;
    float puddleGeometryValidity = step(0.35f, geometricWSNormal.y);
    float puddleEdgeNoise = 0.0f;
    float puddleMask = 0.0f;
    [branch]
    if (pixelCameraDist < 3500.0f && WG_ProceduralPuddlesStrength > 0.001f && puddleAccumulation > 0.001f)
    {
        float rawPuddleMask = CalculatePuddleMask(
            wsPosition, puddleGeometricWSNormal.y, puddleAccumulation);
        if (rawPuddleMask > 0.001f)
        {
            float puddleSurfaceSupport = 0.0f;
            float puddleBoundaryMask = 0.0f;
            CalculatePuddleSurfaceContinuity(
                uv,
                wsPosition,
                puddleGeometricWSNormal,
                pixelCameraDist,
                puddleSurfaceSupport,
                puddleBoundaryMask);
            puddleEdgeNoise = PuddleValueNoise(wsPosition.xz * 0.0185f + float2(19.3f, 67.1f)) - 0.5f;
            float organicBoundary = ApplyOrganicTransitionEdge(
                puddleBoundaryMask, puddleEdgeNoise, 0.42f, 0.14f, 0.86f);
            float puddleSupportFade = smoothstep(0.04f, 0.92f, puddleSurfaceSupport);
            puddleMask = saturate(rawPuddleMask
                * puddleSupportFade
                * organicBoundary
                * puddleGeometryValidity
                * saturate(WG_ProceduralPuddlesStrength));
        }
    }

    float puddleRainExposure = (puddleMask > 0.001f)
        ? ApplyOrganicTransitionEdge(rainExposure, puddleEdgeNoise, 0.36f, 0.16f, 0.80f)
        : 0.0f;
    float puddleWetMask = saturate(
        puddleAccumulation * wetSSRVisibility * puddleMask * puddleRainExposure * 1.12f);
    float wetMask = saturate(materialWetMask + puddleWetMask * (1.0f - materialWetMask));
    float rainAmount = saturate(WG_RainFXWeight);
    float rainImpactDistFade = 1.0f - smoothstep(1500.0f, 3000.0f, pixelCameraDist);
    float rainImpactBaseMask = commonWetMask;
    float rainImpactVisibility = saturate(rainImpactBaseMask + puddleWetMask * (1.0f - rainImpactBaseMask))
        * rainAmount * smoothstep(0.05f, 0.45f, WG_Wetness) * rainImpactDistFade;
    if (max(wetMask, rainImpactVisibility) <= 0.01f)
        return MakeWetGroundOutput(sceneColor, 0.0f);

    float2 wetUV = wsPosition.xz / 1100.0f;
    float animationTime = fmod(max(WG_Time, 0.0f), 256.0f);
    float2 distortionAUV = frac(wetUV);
    float2 distortionBUV = frac(wetUV * 0.63f + float2(0.137f, 0.421f));
    float2 distortionA = TX_Distortion.SampleLevel(SS_Linear, distortionAUV, 0).xy * 2.0f - 1.0f;
    float2 distortionB = TX_Distortion.SampleLevel(SS_Linear, distortionBUV, 0).xy * 2.0f - 1.0f;
    float2 staticDistortion = distortionA + distortionB * 0.65f;
    float rainSurfaceResponse = lerp(1.10f, 2.20f, puddleMask);
    float impactDensity = rainAmount * lerp(0.64f, 1.0f, rainAmount);
    float2 impactRipple = float2(0.0f, 0.0f);
    float impactRing = 0.0f;
    float impactPulse = 0.0f;

    if (rainImpactVisibility > 0.015f)
    {
        AccumulateRainImpactLayer(
            wsPosition.xz, animationTime, 58.0f, 1.08f, impactDensity, 3.17f,
            impactRipple, impactRing, impactPulse);
        AccumulateRainImpactLayer(
            wsPosition.xz, animationTime, 41.0f, 1.46f, impactDensity * 0.98f, 11.83f,
            impactRipple, impactRing, impactPulse);
        AccumulateRainImpactLayer(
            wsPosition.xz, animationTime, 31.0f, 1.92f, impactDensity * 0.94f, 23.41f,
            impactRipple, impactRing, impactPulse);
    }
    float wetGroundRainImpactsStrength = max(WG_WetGroundRainImpactsStrength, 0.0f);
    float2 rippleDistortion = impactRipple * rainImpactVisibility * rainSurfaceResponse * wetGroundRainImpactsStrength;
    float ringVisibility = saturate(impactRing) * rainImpactVisibility * rainSurfaceResponse * wetGroundRainImpactsStrength;
    float centralImpactVisibility = saturate(impactPulse) * rainImpactVisibility * rainSurfaceResponse * wetGroundRainImpactsStrength;
    float3 viewRay = normalize(wsPosition - WG_CameraPosition);
    float puddleTransitionMask = smoothstep(0.015f, 0.52f, puddleWetMask);
    float puddleInteriorMask = smoothstep(0.14f, 0.90f, puddleWetMask);
    float slopeWaterFeather = lerp(0.014f, 0.024f, saturate(pixelCameraDist / 3500.0f));
    float slopeWaterFade = smoothstep(
        0.955f - slopeWaterFeather, 0.994f, puddleGeometricWSNormal.y)
        * puddleGeometryValidity;
    slopeWaterFade = slopeWaterFade * slopeWaterFade * (3.0f - 2.0f * slopeWaterFade);
    float puddleWaterMask = puddleTransitionMask * slopeWaterFade;
    float puddleBodyMask = puddleInteriorMask * slopeWaterFade;

    float solidGroundImpactMask = (1.0f - smoothstep(0.12f, 0.72f, puddleMask)) * centralImpactVisibility;
    float3 surfaceColor = sceneColor;
    float rainImpactNightAmount = GetAmbientNightWeight();
    float rainImpactBrightness = lerp(1.0f, 0.40f, rainImpactNightAmount);
    float3 boundedImpactLift = max(1.0f - saturate(surfaceColor), 0.0f)
        * float3(0.075f, 0.085f, 0.095f)
        * rainImpactBrightness;
    surfaceColor += boundedImpactLift * saturate(solidGroundImpactMask);

    // Deep water puddle darkening:
    float puddleBasePresence = saturate(
        puddleWaterMask * lerp(0.62f, 1.0f, puddleBodyMask));
    float puddleBaseBlend = puddleBasePresence
        * lerp(0.14f, 0.24f, puddleBodyMask);
    surfaceColor = lerp(
        surfaceColor,
        surfaceColor * 0.78f,
        puddleBaseBlend);

    // Foot micro-cavity contact occlusion within 25m:
    float footCavityPresence = (pixelCameraDist < 2500.0f)
        ? CalculateFootCavityOcclusion(wsPosition, geometricWSNormal)
        : 0.0f;
    surfaceColor = lerp(surfaceColor, surfaceColor * 0.65f, footCavityPresence * 0.75f);

    float ringNormalStrength = lerp(0.085f, 0.145f, puddleMask);
    float ringShapeStrength = saturate(
        ringVisibility * lerp(0.38f, 0.32f, puddleMask) +
        centralImpactVisibility * lerp(0.42f, 0.18f, puddleMask));
    float2 rainNormalDistortion = rippleDistortion * ringNormalStrength * (1.0f + ringShapeStrength);

    float3 puddlePlaneNormal = normalize(
        lerp(puddleGeometricWSNormal, float3(0.0f, 1.0f, 0.0f), 0.93f));

    // Subtle organic surface tension micro-undulation after rainfall ends:
    float postRainWaveTime = animationTime * 0.45f;
    float2 microTensionDistortion = float2(
        sin(wetUV.x * 52.0f + postRainWaveTime) * 0.55f + cos(wetUV.y * 41.0f - postRainWaveTime * 0.70f) * 0.45f,
        cos(wetUV.x * 43.0f - postRainWaveTime * 0.80f) * 0.50f + sin(wetUV.y * 57.0f + postRainWaveTime) * 0.50f
    ) * 0.0040f * lerp(1.0f, 0.25f, rainAmount);

    float3 puddleWetNormal = normalize(
        puddlePlaneNormal + float3(rainNormalDistortion.x + microTensionDistortion.x, 0.0f, rainNormalDistortion.y + microTensionDistortion.y));
    float puddleTraceMask = saturate(puddleWetMask * slopeWaterFade);
    float materialTraceMask = (puddleTraceMask > 0.01f || puddleMask > 0.01f) ? 0.0f :
        saturate(materialWetMask) * (1.0f - smoothstep(0.70f, 0.98f, footCavityPresence));
    float3 composedColor = surfaceColor;
    [branch]
    if (reflectionsEnabled > 0.001f && materialTraceMask > 0.001f && pixelCameraDist < 3000.0f)
    {
        float materialSsrDistWeight = 1.0f - smoothstep(1500.0f, 3000.0f, pixelCameraDist);
        int adaptiveMaterialSteps = int(round(lerp(0.0f, float(WETGROUND_MATERIAL_SSR_TRACE_STEPS), materialSsrDistWeight)));
        if (adaptiveMaterialSteps > 0)
        {
            float3 wsNormal = CalculateSmoothedWetGroundNormal(
                uv,
                wsPosition,
                sourceWSNormal,
                materialWetGroundSSRStrength);
            float materialMicrostructure = lerp(0.115f, 0.045f, puddleMask);
            float2 baseNormalDistortion = float2(staticDistortion.x * 0.55f, staticDistortion.y * 0.85f);
            float3 materialWetNormal = normalize(
                wsNormal + float3(
                    baseNormalDistortion.x * materialMicrostructure + rainNormalDistortion.x,
                    0.0f,
                    baseNormalDistortion.y * materialMicrostructure + rainNormalDistortion.y));
            WetMaterialReflectionTrace materialReflection = TraceWetMaterialSSR(
                materialTraceMask,
                adaptiveMaterialSteps,
                wsPosition,
                materialWetNormal,
                viewRay,
                surfaceColor,
                0.82f);
            float materialFresnelBase = pow(
                1.0f - saturate(dot(-viewRay, materialWetNormal)), 2.0f);
            float materialFresnel = lerp(0.14f, 0.38f, materialFresnelBase);
            float materialReflectionBlend = saturate(
                materialWetMask * materialReflection.Weight
                * materialFresnel * WG_Strength * 3.00f)
                * (1.0f - footCavityPresence * 0.95f);
            composedColor = lerp(
                composedColor,
                materialReflection.Color,
                materialReflectionBlend);
        }
    }

    [branch]
    if (puddleTraceMask > 0.001f && reflectionsEnabled > 0.001f
        && WG_PuddleReflectionsStrength > 0.0f)
    {
        float3 rayDirection = normalize(reflect(viewRay, puddleWetNormal));
        if (rayDirection.y > 0.010f)
        {
            PuddleReflectionResult puddleSSR = TracePuddleSSR(
                wsPosition, puddleWetNormal, rayDirection, pixelCameraDist, viewportSize);
            float3 puddleReflectedColor = puddleSSR.Color;
            float puddleSourceWeight = puddleSSR.Weight;

            float3 groundLumaWeights = float3(0.2126f, 0.7152f, 0.0722f);
            float puddleReflectionLuma = dot(
                puddleReflectedColor, groundLumaWeights);

            // Highlight compression for intense HDR reflections
            float puddleHighlightCompression =
                max(0.0f, puddleReflectionLuma - 0.50f)
                * lerp(0.22f, 0.40f, puddleMask);
            puddleReflectedColor /= (1.0f + puddleHighlightCompression);
            puddleReflectedColor /= (
                1.0f + max(0.0f, puddleReflectionLuma - 0.86f) * 0.82f);

            float puddleFresnelBase = pow(
                1.0f - saturate(dot(-viewRay, puddleWetNormal)), 3.0f);
            float puddleFresnel = max(puddleFresnelBase, 0.04f);

            float puddleReflectionBlend = saturate(
                puddleWetMask * slopeWaterFade
                * lerp(0.065f, 0.22f, puddleFresnel) * WG_Strength * 4.10f
                * max(WG_PuddleReflectionsStrength, 0.0f)) * puddleSourceWeight
                * (1.0f - footCavityPresence * 0.90f);

            composedColor = lerp(
                composedColor,
                puddleReflectedColor,
                puddleReflectionBlend);
        }
    }

    float impactReactive = saturate(
        max(ringVisibility * 1.50f, centralImpactVisibility * 1.75f)
        + length(rainNormalDistortion) * 1.35f
        + (puddleMask > 0.01f ? rainAmount * 0.25f : 0.0f));
    return MakeWetGroundOutput(composedColor, impactReactive);
}