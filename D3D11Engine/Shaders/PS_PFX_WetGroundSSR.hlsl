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
};

SamplerState SS_Linear : register(s0);
SamplerComparisonState SS_Comp : register(s1);
SamplerState SS_Cube : register(s2);
Texture2D TX_Scene : register(t0);
Texture2D TX_Depth : register(t1);
Texture2D TX_Normals : register(t2);
Texture2D TX_RainShadow : register(t3);
Texture2D TX_Distortion : register(t4);
Texture2D TX_WaterMask : register(t5);
Texture2D TX_Material : register(t6);
Texture2D TX_LowClouds : register(t7);
TextureCube TX_ReflectionCube : register(t8);
Texture2D<float> TX_PuddleDepthHierarchy : register(t9);

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float3 ReconstructVS(float depth, float2 uv)
{
    return ReconstructVSPositionFromDepthReverseZInfinite(depth, uv, WG_ProjParams.xy) * WG_ProjParams.z;
}


float3 ReconstructWorldPosition(float depth, float2 uv)
{
    float3 vsPosition = ReconstructVS(depth, uv);
    return mul(float4(vsPosition, 1.0f), WG_InvView).xyz;
}

float3 DecodeWorldNormal(float2 uv)
{
    float3 vsNormal = DecodeNormalGBuffer(TX_Normals.SampleLevel(SS_Linear, uv, 0).xy);
    return normalize(mul(float4(vsNormal, 0.0f), WG_InvView).xyz);
}

float3 DecodeWorldNormalPixel(int2 pixel)
{
    float3 vsNormal = DecodeNormalGBuffer(TX_Normals.Load(int3(pixel, 0)).xy);
    return normalize(mul(float4(vsNormal, 0.0f), WG_InvView).xyz);
}

bool EvaluateWetGroundReceiverSample(
    float2 sampleUV,
    float3 centerWSPosition,
    float3 centerWSNormal,
    out float3 sampleWSPosition)
{
    float2 halfTexel = WG_InvResolution * 0.5f;
    if (any(sampleUV < halfTexel) || any(sampleUV > 1.0f - halfTexel))
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    float sampleDepth = TX_Depth.SampleLevel(SS_Linear, sampleUV, 0).r;
    if (sampleDepth <= 1e-7f)
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    int2 samplePixel = clamp(int2(sampleUV * (1.0f / WG_InvResolution)),
        int2(0, 0), int2(1.0f / WG_InvResolution) - 1);
    if (TX_Material.Load(int3(samplePixel, 0)).w < 0.0f)
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    sampleWSPosition = ReconstructWorldPosition(sampleDepth, sampleUV);
    float3 sampleWSNormal = DecodeWorldNormal(sampleUV);
    float3 surfaceDelta = sampleWSPosition - centerWSPosition;
    float tangentDistance = length(
        surfaceDelta - centerWSNormal * dot(surfaceDelta, centerWSNormal));
    float planeDeviation = abs(dot(surfaceDelta, centerWSNormal));
    float cameraDistance = length(centerWSPosition - WG_CameraPosition);
    float planeTolerance = max(
        12.0f,
        max(tangentDistance * 0.22f, cameraDistance * 0.0015f));
    float normalAgreement = dot(centerWSNormal, sampleWSNormal);

    return planeDeviation <= planeTolerance && normalAgreement >= 0.35f;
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
    // ceiling/underside viewed from below, preserve the true camera-facing geometric normal
    // rather than falling back to an inverted upward normal.
    float normalAgreement = dot(geometricNormal, centerWSNormal);
    if (normalAgreement < 0.35f && geometricNormal.y >= 0.20f)
        return centerWSNormal;

    return geometricNormal;
}
float3 CalculatePuddleGeometricWorldNormal(
    float3 wsPosition,
    float3 fallbackGeometricNormal,
    out float geometryValidity)
{
    float3 tangentX = ddx(wsPosition);
    float3 tangentY = ddy(wsPosition);
    float tangentXLength = length(tangentX);
    float tangentYLength = length(tangentY);
    float cameraDistance = length(wsPosition - WG_CameraPosition);
    float maximumTangentLength = max(96.0f, cameraDistance * 0.040f);

    // If screen quad crosses an actor or object silhouette, ddx/ddy blows up across the depth step.
    // Fall back to the bilateral geometric normal instead of creating 2x2 pixel holes in the puddle.
    if (max(tangentXLength, tangentYLength) > maximumTangentLength || min(tangentXLength, tangentYLength) < 1e-5f)
    {
        geometryValidity = step(0.35f, fallbackGeometricNormal.y);
        return fallbackGeometricNormal;
    }

    float3 geometricNormal = cross(tangentY, tangentX);
    float geometricNormalLengthSq = dot(geometricNormal, geometricNormal);
    if (geometricNormalLengthSq <= 1e-8f)
    {
        geometryValidity = step(0.35f, fallbackGeometricNormal.y);
        return fallbackGeometricNormal;
    }

    geometryValidity = 1.0f;
    geometricNormal *= rsqrt(geometricNormalLengthSq);
    if (geometricNormal.y < 0.0f)
        geometricNormal = -geometricNormal;
    return geometricNormal;
}
bool EvaluatePuddleReceiverSample(
    float2 sampleUV,
    float3 centerWSPosition,
    float3 centerGeometricNormal,
    out float3 sampleWSPosition)
{
    float2 halfTexel = WG_InvResolution * 0.5f;
    if (any(sampleUV < halfTexel) || any(sampleUV > 1.0f - halfTexel))
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    int2 samplePixel = clamp(int2(sampleUV * (1.0f / WG_InvResolution)),
        int2(0, 0), int2(1.0f / WG_InvResolution) - 1);
    if (TX_Material.Load(int3(samplePixel, 0)).w < 0.0f)
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }

    float sampleDepth = TX_Depth.SampleLevel(SS_Linear, sampleUV, 0).r;
    if (sampleDepth <= 1e-7f)
    {
        sampleWSPosition = centerWSPosition;
        return false;
    }
    sampleWSPosition = ReconstructWorldPosition(sampleDepth, sampleUV);
    float3 surfaceDelta = sampleWSPosition - centerWSPosition;
    float tangentDistance = length(
        surfaceDelta - centerGeometricNormal * dot(surfaceDelta, centerGeometricNormal));
    float planeDeviation = abs(dot(surfaceDelta, centerGeometricNormal));
    float cameraDistance = length(centerWSPosition - WG_CameraPosition);
    float planeTolerance = max(
        8.0f,
        max(tangentDistance * 0.18f, cameraDistance * 0.0012f));
    return planeDeviation <= planeTolerance;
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

        int2 samplePixel = clamp(int2(sampleUV * (1.0f / WG_InvResolution)),
            int2(0, 0), int2(1.0f / WG_InvResolution) - 1);
        if (TX_Material.Load(int3(samplePixel, 0)).w < 0.0f)
            continue;

        float sampleDepth = TX_Depth.SampleLevel(SS_Linear, sampleUV, 0).r;
        if (sampleDepth <= 1e-7f)
            continue;

        float sampleMaterialStrength = saturate(TX_Material.SampleLevel(SS_Linear, sampleUV, 0).z);
        float materialWeight = 1.0f - saturate(abs(sampleMaterialStrength - centerMaterialStrength) * 8.0f);
        float3 sampleWSPosition = ReconstructWorldPosition(sampleDepth, sampleUV);
        float positionDifference = length(sampleWSPosition - centerWSPosition);
        float positionWeight = 1.0f - smoothstep(
            maximumPositionDifference * 0.35f,
            maximumPositionDifference,
            positionDifference);
        float3 sampleWSNormal = DecodeWorldNormal(sampleUV);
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
float GetRainExposure(float3 wsPosition)
{
    float4 shadowPosition = mul(float4(wsPosition, 1.0f), WG_RainViewProj);
    float2 shadowUV = shadowPosition.xy * float2(0.5f, -0.5f) + 0.5f;
    if (any(shadowUV < 0.0f) || any(shadowUV > 1.0f))
        return 0.0f;
    uint shadowWidth;
    uint shadowHeight;
    TX_RainShadow.GetDimensions(shadowWidth, shadowHeight);
    float2 shadowTexelSize = 1.0f / max(float2(shadowWidth, shadowHeight), 1.0f);
    float comparisonDepth = shadowPosition.z - 0.0001f;
    float exposure = TX_RainShadow.SampleCmpLevelZero(
        SS_Comp, shadowUV, comparisonDepth) * 0.40f;
    exposure += TX_RainShadow.SampleCmpLevelZero(
        SS_Comp, shadowUV + float2(shadowTexelSize.x, 0.0f), comparisonDepth) * 0.15f;
    exposure += TX_RainShadow.SampleCmpLevelZero(
        SS_Comp, shadowUV - float2(shadowTexelSize.x, 0.0f), comparisonDepth) * 0.15f;
    exposure += TX_RainShadow.SampleCmpLevelZero(
        SS_Comp, shadowUV + float2(0.0f, shadowTexelSize.y), comparisonDepth) * 0.15f;
    exposure += TX_RainShadow.SampleCmpLevelZero(
        SS_Comp, shadowUV - float2(0.0f, shadowTexelSize.y), comparisonDepth) * 0.15f;
    return saturate(exposure);
}
float GetRainExposure(float3 wsPosition, float3 wsNormal)
{
    if (wsNormal.y <= 0.15f)
        return 0.0f;
    return GetRainExposure(wsPosition);
}

float EvaluatePuddleEligibilitySample(
    float2 sampleUV,
    float3 centerWSPosition,
    float3 centerGeometricNormal,
    out float sampleValidity)
{
    float3 sampleWSPosition = centerWSPosition;
    bool validReceiverSample = EvaluatePuddleReceiverSample(
        sampleUV, centerWSPosition, centerGeometricNormal, sampleWSPosition);

    if (!validReceiverSample)
    {
        sampleValidity = 0.0f;
        return 0.0f;
    }

    sampleValidity = 1.0f;
    float3 surfaceDelta = sampleWSPosition - centerWSPosition;
    float tangentDistance = length(
        surfaceDelta - centerGeometricNormal * dot(surfaceDelta, centerGeometricNormal));
    float planeDeviation = abs(dot(surfaceDelta, centerGeometricNormal));
    float planeTolerance = max(8.0f, tangentDistance * 0.14f);

    float continuityEligibility =
        1.0f - smoothstep(planeTolerance, planeTolerance * 3.0f, planeDeviation);
    float slopeEligibility = smoothstep(0.88f, 0.985f, centerGeometricNormal.y);

    return saturate(slopeEligibility * continuityEligibility);
}

float CalculatePuddleBoundaryMask(
    float2 uv,
    float3 wsPosition,
    float3 geometricNormal)
{
    float cameraDistance = length(wsPosition - WG_CameraPosition);
    float samplePixels = clamp(11.0f + cameraDistance * 0.00045f, 11.0f, 22.0f);
    float2 sampleOffset = WG_InvResolution * samplePixels;
    const float2 directions[4] =
    {
        float2(1.0f, 0.0f),
        float2(-1.0f, 0.0f),
        float2(0.0f, 1.0f),
        float2(0.0f, -1.0f)
    };

    float centerSlope = smoothstep(0.88f, 0.985f, geometricNormal.y);
    float eligibilitySum = centerSlope * 2.0f;
    float validitySum = 2.0f;

    [unroll]
    for (int sampleIndex = 0; sampleIndex < 4; ++sampleIndex)
    {
        float sampleValidity = 0.0f;
        float sampleEligibility = EvaluatePuddleEligibilitySample(
            uv + directions[sampleIndex] * sampleOffset,
            wsPosition,
            geometricNormal,
            sampleValidity);
        eligibilitySum += sampleEligibility * sampleValidity;
        validitySum += sampleValidity;
    }

    float neighborhoodEligibility = eligibilitySum / max(validitySum, 1.0f);
    float boundaryFeather = max(0.035f, fwidth(neighborhoodEligibility) * 2.5f);

    return smoothstep(
        0.34f - boundaryFeather,
        0.82f + boundaryFeather,
        neighborhoodEligibility);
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
    float broadNoise = PuddleValueNoise(worldXZ * 0.00120f);
    float mediumNoise = PuddleValueNoise(worldXZ * 0.00315f + float2(17.31f, 43.77f));
    float smallNoise = PuddleValueNoise(worldXZ * 0.00485f + float2(61.19f, 8.53f));
    float puddleField = broadNoise * 0.14f + mediumNoise * 0.50f + smallNoise * 0.36f;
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

    float breakupNoise = PuddleValueNoise(worldXZ * 0.01350f + float2(93.41f, 27.19f));
    float puddleBreakup = smoothstep(0.16f, 0.80f, breakupNoise);
    float separatedPuddles = puddleShape * lerp(0.24f, 1.0f, puddleBreakup);

    float fillMediumNoise = PuddleValueNoise(
        worldXZ * 0.00375f + float2(137.53f, 211.17f));
    float fillShapeNoise = PuddleValueNoise(
        worldXZ * 0.00610f + float2(271.91f, 89.47f));
    float fillBreakupNoise = PuddleValueNoise(
        worldXZ * 0.01180f + float2(43.13f, 317.29f));
    float fillField = fillMediumNoise * 0.62f + fillShapeNoise * 0.38f;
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
    // Smooth distance culling: puddles fade out completely between 15m and 30m
    float puddleDistanceFade = 1.0f - smoothstep(1500.0f, 3000.0f, cameraDistance);
    if (puddleDistanceFade <= 0.001f)
        return 0.0f;

    float filterRadius = clamp(22.0f + cameraDistance * 0.0014f, 22.0f, 48.0f);
    float2 worldXZ = wsPosition.xz;
    float lodFactor = smoothstep(950.0f, 2400.0f, cameraDistance);
    bool highDetail = lodFactor < 0.98f;

    float centerShape = CalculateRawPuddleShape(worldXZ, wetness, highDetail);
    float filteredShape = centerShape;

    [branch]
    if (lodFactor < 0.95f)
    {
        float axialShape = 0.0f;
        axialShape += CalculateRawPuddleShape(worldXZ + float2(filterRadius, 0.0f), wetness, false);
        axialShape += CalculateRawPuddleShape(worldXZ - float2(filterRadius, 0.0f), wetness, false);
        axialShape += CalculateRawPuddleShape(worldXZ + float2(0.0f, filterRadius), wetness, false);
        axialShape += CalculateRawPuddleShape(worldXZ - float2(0.0f, filterRadius), wetness, false);
        float multiTapShape = (centerShape * 4.0f + axialShape) * 0.125f;
        filteredShape = lerp(multiTapShape, centerShape, lodFactor);
    }

    float compactShape = smoothstep(0.090f, 0.590f, saturate(filteredShape));
    float slopeFeather = max(0.024f, fwidth(wsNormalY) * 3.0f);
    float puddleFlatness = smoothstep(
        0.885f - slopeFeather,
        0.992f + slopeFeather,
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

float EvaluatePuddleSurfaceSupport(
    float3 wsPosition,
    float3 geometricNormal,
    float2 sampleUV,
    out float sampleValidity)
{
    float3 sampleWSPosition = wsPosition;
    bool validReceiverSample = EvaluatePuddleReceiverSample(
        sampleUV, wsPosition, geometricNormal, sampleWSPosition);

    if (!validReceiverSample)
    {
        sampleValidity = 0.0f;
        return 0.0f;
    }

    sampleValidity = 1.0f;
    float3 surfaceDelta = sampleWSPosition - wsPosition;
    float tangentDistance = length(
        surfaceDelta - geometricNormal * dot(surfaceDelta, geometricNormal));
    float planeDeviation = abs(dot(surfaceDelta, geometricNormal));
    float planeTolerance = max(
        8.0f, tangentDistance * 0.18f);

    return 1.0f - smoothstep(
        planeTolerance, planeTolerance * 3.25f, planeDeviation);
}

float CalculatePuddleSurfaceSupport(
    float3 wsPosition,
    float3 wsNormal,
    float2 uv)
{
    float2 supportOffset = WG_InvResolution * 18.0f;
    const float2 directions[4] =
    {
        float2(1.0f, 0.0f),
        float2(-1.0f, 0.0f),
        float2(0.0f, 1.0f),
        float2(0.0f, -1.0f)
    };

    float supportSum = 1.0f;
    float validitySum = 1.0f;

    [unroll]
    for (int sampleIndex = 0; sampleIndex < 4; ++sampleIndex)
    {
        float sampleValidity = 0.0f;
        float sampleSupport = EvaluatePuddleSurfaceSupport(
            wsPosition,
            wsNormal,
            uv + directions[sampleIndex] * supportOffset,
            sampleValidity);
        supportSum += sampleSupport * sampleValidity;
        validitySum += sampleValidity;
    }

    float support = supportSum / max(validitySum, 1.0f);
    float supportFeather = max(
        0.045f, fwidth(support) * 2.0f);

    return smoothstep(
        0.10f - supportFeather, 0.88f + supportFeather, support);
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
            float matW1 = TX_Material.Load(int3(pixel1, 0)).w;
            if (matW1 < 0.0f)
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
            float matW2 = TX_Material.Load(int3(pixel2, 0)).w;
            if (matW2 < 0.0f)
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

float3 GetCubemapCaptureCenter(float2 viewportSize)
{
    float3 camPos = WG_CameraPosition;
    float3 camForward = normalize(WG_InvView[2].xyz);

    // In 3rd-person view, the hero occupies the center screen area.
    // Use a 2D 9-point elliptical probe cluster covering chest, head, hips, shoulders, and legs.
    // This reliably captures the hero even in side profile, walking, or idle animation.
    const float2 probeUVs[9] = {
        float2(0.50f, 0.50f), // Chest center
        float2(0.50f, 0.44f), // Upper chest / neck
        float2(0.50f, 0.58f), // Pelvis / hips
        float2(0.48f, 0.50f), // Torso left
        float2(0.52f, 0.50f), // Torso right
        float2(0.47f, 0.45f), // Shoulder left
        float2(0.53f, 0.45f), // Shoulder right
        float2(0.50f, 0.65f), // Legs
        float2(0.50f, 0.38f)  // Head
    };

    float closestHeroDist = 999999.0f;
    float3 detectedHeroPos = float3(0.0f, 0.0f, 0.0f);
    bool foundHero = false;

    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        int2 probePixel = clamp(int2(probeUVs[i] * viewportSize), int2(0, 0), int2(viewportSize) - 1);
        float matW = TX_Material.Load(int3(probePixel, 0)).w;
        if (matW < 0.0f)
        {
            float probeDepth = TX_Depth.SampleLevel(SS_Linear, probeUVs[i], 0).r;
            if (probeDepth > 1e-7f)
            {
                float3 probeWS = ReconstructWorldPosition(probeDepth, probeUVs[i]);
                float dist = length(probeWS - camPos);
                // In 3rd-person view, hero distance is between 75cm and 550cm from camera.
                // Exclude distant background NPCs (>550cm) and near-plane geometry (<75cm).
                if (dist >= 75.0f && dist <= 550.0f && dist < closestHeroDist)
                {
                    closestHeroDist = dist;
                    detectedHeroPos = probeWS;
                    foundHero = true;
                }
            }
        }
    }

    if (foundHero)
    {
        // Anchor horizontally on the camera forward ray at detected hero distance,
        // using the detected vertical elevation. This eliminates surface wobble from
        // body animations while staying locked to the true hero position in world space.
        float3 playerAnchor = camPos + camForward * closestHeroDist;
        playerAnchor.y = detectedHeroPos.y;
        return playerAnchor;
    }

    // Continuous 3rd-person fallback: If hero is temporarily obscured or at an extreme angle,
    // fall back to the expected 3rd-person hero distance (320 units along camera forward).
    // This stays within ~15cm of the true hero position, completely avoiding the catastrophic
    // 350cm jump that would occur if falling back to camPos.
    return camPos + camForward * 320.0f;
}

// =========================================================================
// PUDDLE OFFSCREEN FALLBACK: ORIGINAL WORLD CUBEMAP WITH PARALLAX
// Pfützen spiegeln die reale 3D-Umgebung über die bodennahe Geometrie-Cubemap
// mit spielerverankerter Kugel-Proxy-Parallaxe.
// =========================================================================
float3 SamplePuddleWorldCubemap(float3 rayDirection, float3 wsPosition, float receiverDist, float2 viewportSize)
{
    // Parallax correction using player-anchored capture origin:
    // Uses the exact world coordinates where the cubemap was captured (WG_CubemapCaptureOrigin).
    // The GPU shader parallax continuously glides the reflection across every pixel and frame in 60+ FPS,
    // completely eliminating popping and jumps when walking across the world.
    float3 cubemapOrigin = (WG_CubemapCaptureRadius > 100.0f)
        ? WG_CubemapCaptureOrigin
        : GetCubemapCaptureCenter(viewportSize);
    float3 P_rel = wsPosition - cubemapOrigin;
    float proxyRadius = max(length(P_rel) + 2500.0f, max(WG_CubemapCaptureRadius, 8500.0f));
    float b = dot(P_rel, rayDirection);
    float c = dot(P_rel, P_rel) - proxyRadius * proxyRadius;
    float d = max(b * b - c, 0.0f);
    float tProxy = max(-b + sqrt(d), 0.0f);
    float3 parallaxHitPos = P_rel + rayDirection * tProxy;

    // For world scenery (towers, houses, castle walls, mountains), clamp vertical pitch so the
    // major axis is guaranteed to be horizontal (X or Z). In DirectX cubemaps, if |Y| > max(|X|, |Z|),
    // the GPU switches to Face 2 (+Y zenith ceiling), which projects scenery rotated 90 degrees sideways!
    // Clamping geometryRayDir.y to <= 0.96 * max(|X|, |Z|) mathematically guarantees that scenery is
    // always sampled from the 4 upright cylinder faces (0, 1, 4, 5), completely eliminating any
    // jumping, 90-degree sideways rotation, or mirroring during 360-degree camera rotation.
    float maxHorizComp = max(abs(parallaxHitPos.x), abs(parallaxHitPos.z));
    float3 geometryRayDir = parallaxHitPos;
    if (maxHorizComp > 1e-4f)
    {
        geometryRayDir.y = clamp(geometryRayDir.y, maxHorizComp * 0.02f, maxHorizComp * 0.96f);
    }

    // Parallax distance fading (10m to 20m):
    // In the near-field (0-10m), player-anchored parallax eliminates camera-hero displacement.
    // Beyond 10m to 20m, parallax smoothly blends to the pure optical rayDirection.
    // This ensures a seamless handover from near-field parallax to far-field scenery.
    float parallaxDistFade = 1.0f - smoothstep(1000.0f, 2000.0f, receiverDist);
    float3 normalizedParallaxDir = normalize(geometryRayDir);
    float3 blendedRayDir = normalize(lerp(rayDirection, normalizedParallaxDir, parallaxDistFade));

    // Steile Himmelsstrahlen gehen sanft in den Zenit über:
    float skyZenithBlend = smoothstep(0.70f, 0.96f, rayDirection.y);
    float3 cubeRayDir = normalize(lerp(blendedRayDir, rayDirection, skyZenithBlend));

    float rainWeight = saturate(WG_RainFXWeight);

    // 1. Nebulöser Streukegel (Multi-Tap Cone Filtering):
    // Verhindert, dass die 64x64-Auflösung nach dem Regen als grobes Pixelraster auffällt.
    // 5-Punkt-Fächerstrahl verschmilzt benachbarte Texel zu einer seidig-weichen, diffusen Wasserspiegelung:
    float3 helperUp = abs(cubeRayDir.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 tangentX = normalize(cross(cubeRayDir, helperUp));
    float3 tangentY = cross(tangentX, cubeRayDir);

    // Streukegel:
    // Bei Regen (~0.016 rad) für natürliche Brechung der Tropfenwellen.
    // Nach dem Regen (~0.038 rad): Die ruhige Pfütze wird stufenlos weichgezeichnet:
    float blurSpread = lerp(0.038f, 0.016f, rainWeight);

    float3 sampleCenter = TX_ReflectionCube.SampleLevel(SS_Cube, cubeRayDir, 0).rgb;
    float3 sampleR1 = TX_ReflectionCube.SampleLevel(SS_Cube, normalize(cubeRayDir + tangentX * blurSpread), 0).rgb;
    float3 sampleR2 = TX_ReflectionCube.SampleLevel(SS_Cube, normalize(cubeRayDir - tangentX * blurSpread), 0).rgb;
    float3 sampleR3 = TX_ReflectionCube.SampleLevel(SS_Cube, normalize(cubeRayDir + tangentY * blurSpread), 0).rgb;
    float3 sampleR4 = TX_ReflectionCube.SampleLevel(SS_Cube, normalize(cubeRayDir - tangentY * blurSpread), 0).rgb;

    float3 rawCubeReflection = max(
        sampleCenter * 0.36f + (sampleR1 + sampleR2 + sampleR3 + sampleR4) * 0.16f,
        0.0f);

    // 2. Wassertrübung & atmosphärischer Bodendunst (Nebulöser Schleier):
    // Pfützen enthalten Bodensedimente und Schwebeteilchen; ein Mindestschleier bricht harte Kanten:
    float turbidityAmount = lerp(0.24f, 0.32f, rainWeight);
    float3 hazeColor = lerp(WG_RainFogColor * 0.50f, float3(0.08f, 0.10f, 0.13f), 0.35f);
    float3 cubeColor = lerp(
        rawCubeReflection,
        max(rawCubeReflection * 0.70f, hazeColor),
        turbidityAmount);

    // 3. Farbsättigung: Bei Regen volle Sättigung (100%).
    // Nach dem Regen (WG_RainFXWeight sinkt gegen 0) dezent entsättigen:
    float cubeLuma = dot(cubeColor, float3(0.2126f, 0.7152f, 0.0722f));
    float postRainSaturation = lerp(0.68f, 1.0f, rainWeight);
    cubeColor = lerp(float3(cubeLuma, cubeLuma, cubeLuma), cubeColor, postRainSaturation);

    // 4. Nachtdarstellung der Geometrie-Cubemap (kühler, atmosphärisch abgestimmt auf Gothic-Renderer):
    // Bei Nacht muss die Cubemap die kühle, bläuliche Nachtbeleuchtung (Mondlicht) der Welt widerspiegeln:
    float nightWeight = GetAmbientNightWeight();
    if (nightWeight > 0.001f)
    {
        // Kühle Nachtton-Transformation (Renderer-Standard: R 0.50, G 0.65, B 1.00):
        // Eliminiert warme Gelb-/Brauntöne der Welttexturen in der Cubemap:
        cubeColor = ApplyAmbientNightTint(cubeColor, nightWeight * 0.85f);

        // Kühle Farbbalance: Dämpft Rot/Grün und akzentuiert das kühle Gothic-Mondlicht (Blau/Cyan):
        float3 nightCoolingFilter = lerp(float3(1.0f, 1.0f, 1.0f), float3(0.68f, 0.82f, 1.12f), nightWeight);
        cubeColor *= nightCoolingFilter;

        // Nächtliche Dunstfarbe (abgestimmt auf Renderer nightRainVeilColor: 0.12, 0.18, 0.27):
        // Bei Regen subtiler Dunst (0.20), nach dem Regen geheimnisvoller Bodendunst (0.35):
        float3 nightVeilHaze = float3(0.045f, 0.065f, 0.100f);
        float nightHazeAmount = nightWeight * lerp(0.35f, 0.20f, rainWeight);
        cubeColor = lerp(cubeColor, max(cubeColor * 0.85f, nightVeilHaze), nightHazeAmount);

        // Wetterabhängige Nachtabdunklung:
        // - Während es regnet (rainWeight -> 1, rainclouds.dds aktiv): Wolkendecke leuchtet diffus
        //   und erzeugt in Pfützen klaren Kontrast gegen dunkle Gebäude-/Baum-Silhouetten (0.85).
        // - Nach dem Regen (rainWeight -> 0, Wolkendecke verzieht sich): Der Nachthimmel ist sehr dunkel;
        //   Pfützen kehren nahtlos zum tiefen, dunklen Nacht-Look zurück (0.50), passend zum dunklen Gothic-Himmel.
        float targetDimming = lerp(0.50f, 0.85f, rainWeight);
        float nightDimming = lerp(1.0f, targetDimming, nightWeight);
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

    float2 viewportSize = 1.0f / max(WG_InvResolution, float2(1e-6f, 1e-6f));
    float traceRoughness = saturate(hitRoughness);
    float maxTraceDistance = lerp(3000.0f, 1800.0f, traceRoughness);
    float traceThickness = lerp(22.0f, 36.0f, traceRoughness);

    uint hierarchyWidth = 0, hierarchyHeight = 0, mipCount = 0;
    TX_PuddleDepthHierarchy.GetDimensions(0, hierarchyWidth, hierarchyHeight, mipCount);
    if (hierarchyWidth > 0 && hierarchyHeight > 0 && mipCount > 0)
    {
        SSRHierarchicalTraceResult hTrace = SSRCore_TraceHierarchicalRay(
            TX_PuddleDepthHierarchy, TX_Depth,
            wsPosition + reflectionNormal * 4.0f,
            rayDirection,
            WG_ViewProj,
            viewportSize,
            WG_ProjParams.z,
            WG_ProjParams.w,
            min(maxTraceSteps * 2, 32),
            6.0f,
            traceThickness,
            0.060f);

        if (hTrace.status == SSR_TRACE_GEOMETRY && hTrace.hit > 0.5f)
        {
            float2 reflectedUV = hTrace.hitUV;
            int2 reflectedPixel = clamp(int2(reflectedUV * viewportSize), int2(0, 0), int2(viewportSize) - 1);
            float reflectedWetSSRBlock = DecodeWetSSRBlock(SampleWetSSRBlockMask(reflectedPixel));
            if (reflectedWetSSRBlock <= 0.001f)
            {
                float3 directReflection = TX_Scene.SampleLevel(SS_Linear, reflectedUV, 0).rgb;
                float reflectedDepth = TX_Depth.SampleLevel(SS_Linear, reflectedUV, 0).r;
                float3 screenSpaceReflection = ApplyWetGroundRainHaze(
                    directReflection, reflectedDepth, reflectedUV);
                result.Color = screenSpaceReflection;
                result.Weight = hTrace.confidence * hTrace.confidence;
            }
        }
    }
    else
    {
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
            5,
            6.0f,
            traceThickness,
            0.060f,
            0.0f);

        if (trace.hit > 0.5f)
        {
            float2 reflectedUV = trace.hitUV;
            int2 reflectedPixel = clamp(int2(reflectedUV * viewportSize), int2(0, 0), int2(viewportSize) - 1);
            float reflectedWetSSRBlock = DecodeWetSSRBlock(SampleWetSSRBlockMask(reflectedPixel));
            if (reflectedWetSSRBlock <= 0.001f)
            {
                float3 directReflection = TX_Scene.SampleLevel(SS_Linear, reflectedUV, 0).rgb;
                float reflectedDepth = TX_Depth.SampleLevel(SS_Linear, reflectedUV, 0).r;
                float3 screenSpaceReflection = ApplyWetGroundRainHaze(
                    directReflection,
                    reflectedDepth,
                    reflectedUV);
                result.Color = screenSpaceReflection;
                result.Weight = trace.confidence * trace.confidence;
            }
        }
    }

    return result;
}

// Puddle-only hierarchical traversal. Raw reverse-Z bounds are conservative:
// a block is skipped only when empty or when the entire ray interval is in front.
// Potential intersections and foreground occluders are always resolved at mip 0.
static const uint PUDDLE_TRACE_MISS = 0;
static const uint PUDDLE_TRACE_GEOMETRY = 1;
static const uint PUDDLE_TRACE_OFFSCREEN = 2;
static const uint PUDDLE_TRACE_SKY = 3;
static const uint PUDDLE_TRACE_UNKNOWN = 4;
static const uint PUDDLE_TRACE_OCCLUDED = 5;
struct PuddleRayResult
{
    float hit;
    float2 hitUV;
    float confidence;
    float offscreenWeight;
    uint status;
};

PuddleRayResult TracePuddleClassifiedRay(
    Texture2D depthTexture, float3 originWS, float3 directionWS,
    float4x4 viewProj, float2 viewportSize,
    float projectionZ, float projectionW,
    int workBudget, float startBias, float thickness, float edgeFadeWidth)
{
    PuddleRayResult result;
    result.hit = 0.0f;
    result.hitUV = float2(0.0f, 0.0f);
    result.confidence = 0.0f;
    result.offscreenWeight = 0.0f;
    result.status = PUDDLE_TRACE_UNKNOWN;

    uint hierarchyWidth = 0, hierarchyHeight = 0, mipCount = 0;
    TX_PuddleDepthHierarchy.GetDimensions(0, hierarchyWidth, hierarchyHeight, mipCount);
    if (hierarchyWidth == 0 || hierarchyHeight == 0 || mipCount == 0 || workBudget <= 0)
    {
        // Safe fallback if depth hierarchy is absent: run linear trace
        SSRTraceResult linearTrace = SSRCore_TraceWorldRay(
            depthTexture, originWS, directionWS,
            viewProj, viewportSize, projectionZ, projectionW,
            3000.0f, 24, 4, startBias, thickness, edgeFadeWidth);
        if (linearTrace.hit > 0.5f)
        {
            result.hit = 1.0f;
            result.hitUV = linearTrace.hitUV;
            result.confidence = linearTrace.confidence;
            result.status = PUDDLE_TRACE_GEOMETRY;
        }
        else
        {
            result.status = PUDDLE_TRACE_OFFSCREEN;
            result.offscreenWeight = 1.0f;
        }
        return result;
    }

    SSRHierarchicalTraceResult h = SSRCore_TraceHierarchicalRay(
        TX_PuddleDepthHierarchy, depthTexture, originWS, directionWS,
        viewProj, viewportSize, projectionZ, projectionW,
        workBudget, startBias, thickness, edgeFadeWidth);

    result.hit = h.hit;
    result.hitUV = h.hitUV;
    result.confidence = h.confidence;
    result.offscreenWeight = h.offscreenWeight;

    if (h.status == SSR_TRACE_GEOMETRY) result.status = PUDDLE_TRACE_GEOMETRY;
    else if (h.status == SSR_TRACE_SKY) result.status = PUDDLE_TRACE_SKY;
    else if (h.status == SSR_TRACE_OFFSCREEN) result.status = PUDDLE_TRACE_OFFSCREEN;
    else if (h.status == SSR_TRACE_OCCLUDED) result.status = PUDDLE_TRACE_OCCLUDED;
    else if (h.status == SSR_TRACE_MISS) result.status = PUDDLE_TRACE_MISS;
    else result.status = PUDDLE_TRACE_UNKNOWN;

    return result;
}

struct PuddleGeometrySSRTrace
{
    float3 Color;
    float Weight;
    float OffscreenWeight;
    uint Status;
};
static const int PUDDLE_SSR_NEAR_WORK_BUDGET = 80;
static const int PUDDLE_SSR_FAR_WORK_BUDGET = 56;

PuddleGeometrySSRTrace TracePuddleGeometrySSR(
    float3 wsPosition, float3 reflectionNormal, float3 viewRay, float pixelFootprint, int workBudget)
{
    PuddleGeometrySSRTrace result;
    result.Color = float3(0.0f, 0.0f, 0.0f);
    result.Weight = 0.0f;
    result.OffscreenWeight = 0.0f;
    result.Status = PUDDLE_TRACE_UNKNOWN;

    float3 rayDirection = normalize(reflect(viewRay, reflectionNormal));
    float2 viewportSize = 1.0f / max(WG_InvResolution, float2(1e-6f, 1e-6f));
    float receiverCameraDist = length(wsPosition - WG_CameraPosition);
    float3 heroPos = GetCubemapCaptureCenter(viewportSize);
    float horizDistReceiver = length(wsPosition.xz - heroPos.xz);

    // -------------------------------------------------------------------------
    // TIER 1: Hi-Z Hierarchical Raymarching for World Geometry (Buildings, Terrain, Roofs, Sky)
    // Pure, unmodified Hi-Z depth-pyramid raymarching for all world geometry.
    // -------------------------------------------------------------------------
    float3 origin = wsPosition + reflectionNormal * 1.5f;
    PuddleRayResult worldTrace = TracePuddleClassifiedRay(
        TX_Depth, origin, rayDirection, WG_ViewProj, viewportSize,
        WG_ProjParams.z, WG_ProjParams.w,
        workBudget, 2.0f, 140.0f, 0.060f);

    result.OffscreenWeight = worldTrace.offscreenWeight;
    result.Status = worldTrace.status;

    if (worldTrace.status == PUDDLE_TRACE_SKY)
    {
        result.Color = TX_Scene.SampleLevel(SS_Linear, worldTrace.hitUV, 0).rgb;
        result.Weight = saturate(worldTrace.confidence);
        return result;
    }

    if (worldTrace.hit > 0.5f)
    {
        int2 worldPixel = clamp(int2(worldTrace.hitUV * viewportSize), int2(0, 0), int2(viewportSize) - 1);
        if (DecodeWetSSRBlock(SampleWetSSRBlockMask(worldPixel)) <= 0.001f)
        {
            float worldDepth = TX_Depth.Load(int3(worldPixel, 0)).r;
            if (worldDepth > 1e-7f)
            {
                float3 hitWS = ReconstructWorldPosition(worldDepth, worldTrace.hitUV);
                float horizDistHit = length(hitWS.xz - heroPos.xz);

                // Reject 3rd-person hero self-reflection directly under player boots
                bool isHeroSelfBootHit = (horizDistReceiver < 90.0f && horizDistHit < 90.0f && abs(wsPosition.y - heroPos.y) < 220.0f);

                if (!isHeroSelfBootHit)
                {
                    float3 hitOffset = hitWS - origin;
                    float alongRay = dot(hitOffset, rayDirection);
                    float perpendicularError = length(hitOffset - rayDirection * alongRay);
                    float hitHeightAbovePuddle = dot(hitWS - wsPosition, reflectionNormal);

                    // Only reject true ground self-hits within 3cm if flat on the puddle plane
                    bool isSelfPuddlePlaneHit = (alongRay <= 3.0f && abs(hitHeightAbovePuddle) < 1.5f);
                    float tolerance = max(90.0f, min(pixelFootprint * 4.0f, 180.0f));

                    if (!isSelfPuddlePlaneHit && perpendicularError <= tolerance)
                    {
                        float3 hitColor = TX_Scene.SampleLevel(SS_Linear, worldTrace.hitUV, 0).rgb;
                        result.Color = ApplyWetGroundRainHaze(hitColor, worldDepth, worldTrace.hitUV);
                        float contactFade = smoothstep(0.5f, 4.0f, alongRay);
                        result.Weight = saturate(worldTrace.confidence) * contactFade;
                        return result; // World geometry Hi-Z reflection successfully resolved!
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // TIER 2: Build 256 Linear World Raymarching for NPCs & Characters
    // If Hi-Z missed or was occluded, trace characters using Build 256 3D world raymarch.
    // -------------------------------------------------------------------------
    if (receiverCameraDist < 3000.0f)
    {
        float objMaxDistance = lerp(2200.0f, 1400.0f, saturate(receiverCameraDist / 3000.0f));
        int objSteps = (receiverCameraDist < 1200.0f) ? 18 : 12;

        SSRTraceResult objTrace = SSRCore_TraceWorldRay(
            TX_Depth,
            wsPosition + reflectionNormal * 4.0f,
            rayDirection,
            WG_ViewProj,
            viewportSize,
            WG_ProjParams.z,
            WG_ProjParams.w,
            objMaxDistance,
            objSteps,
            4,
            6.0f,
            32.0f,
            0.10f,
            0.0f);

        if (objTrace.hit > 0.5f)
        {
            int2 objPixel = clamp(int2(objTrace.hitUV * viewportSize), int2(0, 0), int2(viewportSize) - 1);
            float objDepth = TX_Depth.Load(int3(objPixel, 0)).r;
            if (objDepth > 1e-7f)
            {
                float3 objHitWS = ReconstructWorldPosition(objDepth, objTrace.hitUV);
                float horizDistHit = length(objHitWS.xz - heroPos.xz);
                bool isHeroSelfHit = (horizDistReceiver < 90.0f && horizDistHit < 90.0f && abs(wsPosition.y - heroPos.y) < 220.0f);

                if (!isHeroSelfHit)
                {
                    float topEdgeFade = smoothstep(0.040f, 0.160f, objTrace.hitUV.y);
                    if (topEdgeFade > 0.001f && DecodeWetSSRBlock(SampleWetSSRBlockMask(objPixel)) <= 0.001f)
                    {
                        float3 objDirectColor = TX_Scene.SampleLevel(SS_Linear, objTrace.hitUV, 0).rgb;
                        result.Color = ApplyWetGroundRainHaze(objDirectColor, objDepth, objTrace.hitUV);
                        result.Weight = saturate(objTrace.confidence * topEdgeFade);
                        result.Status = PUDDLE_TRACE_GEOMETRY;
                        return result;
                    }
                }
            }
        }
    }

    return result;
}

float4 PSMain(PS_INPUT input) : SV_TARGET
{
    float2 uv = input.vTexcoord;
    float3 sceneColor = TX_Scene.SampleLevel(SS_Linear, uv, 0).rgb;
    float wetSSRVisibility = 1.0f - DecodeWetSSRBlock(SampleWetSSRBlockMask(input.vPosition.xy));

    int2 receiverPixel = clamp(int2(input.vPosition.xy), int2(0, 0),
        int2(1.0f / WG_InvResolution) - 1);
    float depth = TX_Depth.Load(int3(receiverPixel, 0)).r;
    if (depth <= 1e-7f || WG_Wetness <= 0.001f)
        return float4(sceneColor, 1.0f);
    if (wetSSRVisibility <= 0.001f)
        return float4(sceneColor, 1.0f);

    // Spielfigur- und NPC-Pixel duerfen NIEMALS modifiziert werden:
    // Sofortiger Early-Out fuer alle Pixel der Figuren (verhindert schwarze Punkte und Flecken an Raendern):
    if (TX_Material.Load(int3(receiverPixel, 0)).w < 0.0f)
        return float4(sceneColor, 1.0f);

    float3 wsPosition = ReconstructWorldPosition(depth, uv);
    float pixelCameraDist = length(wsPosition - WG_CameraPosition);
    float3 sourceWSNormal = DecodeWorldNormalPixel(receiverPixel);

    float materialWetGroundSSRStrength = saturate(
        TX_Material.SampleLevel(SS_Linear, uv, 0).z);
    float materialWetGroundEligibility = step(0.0001f, materialWetGroundSSRStrength);
    float reflectionsEnabled = step(0.5f, WG_ReflectionsEnabled) * step(0.001f, WG_Strength);

    float3 geometricWSNormal = CalculateGeometricWorldNormal(
        uv, wsPosition, sourceWSNormal);

    float puddleGeometryValidity = 0.0f;
    float3 puddleGeometricWSNormal = float3(0.0f, 1.0f, 0.0f);

    float3 wsNormal = CalculateSmoothedWetGroundNormal(
        uv,
        wsPosition,
        sourceWSNormal,
        materialWetGroundSSRStrength);

    // Strictly reject ceilings, roof undersides, canopies and downward-facing overhangs:
    bool isCeilingOrOverhang = (geometricWSNormal.y < 0.35f || sourceWSNormal.y < 0.35f);

    float upwardMask = isCeilingOrOverhang ? 0.0f :
        (smoothstep(0.42f, 0.85f, sourceWSNormal.y) * smoothstep(0.38f, 0.82f, geometricWSNormal.y));
    float rainExposure = isCeilingOrOverhang ? 0.0f : GetRainExposure(wsPosition, geometricWSNormal);
    float wetness = saturate(WG_Wetness);
    float puddleAccumulation = smoothstep( 0.18f, 0.95f, saturate(WG_PuddleAccumulation));
    float commonWetMask = upwardMask * rainExposure * wetness * wetSSRVisibility;
    float materialWetStrength = materialWetGroundSSRStrength * lerp(0.72f, 1.0f, wetness);
    float materialWetMask = commonWetMask * materialWetStrength
        * max(WG_WetMaterialReflectionsStrength, 0.0f)
        * reflectionsEnabled;

    float puddleMask = 0.0f;
    [branch]
    if (!isCeilingOrOverhang && pixelCameraDist < 5000.0f && WG_ProceduralPuddlesStrength > 0.001f && puddleAccumulation > 0.001f)
    {
        puddleGeometricWSNormal = CalculatePuddleGeometricWorldNormal(
            wsPosition, geometricWSNormal, puddleGeometryValidity);
        puddleMask = CalculatePuddleMask(
            wsPosition, puddleGeometricWSNormal.y, puddleAccumulation);
        float puddleSurfaceSupport = CalculatePuddleSurfaceSupport(
            wsPosition, puddleGeometricWSNormal, uv);
        float puddleBoundaryMask = CalculatePuddleBoundaryMask(
            uv, wsPosition, puddleGeometricWSNormal);
        float puddleSupportFade = lerp(0.82f, 1.0f, smoothstep(0.05f, 0.95f, puddleSurfaceSupport));
        puddleMask = saturate(puddleMask * puddleSupportFade
            * puddleBoundaryMask
            * materialWetGroundEligibility
            * puddleGeometryValidity
            * saturate(WG_ProceduralPuddlesStrength));
    }
    float puddleRainExposure = smoothstep(0.10f, 0.72f, rainExposure);
    float puddleWetMask = saturate(
        puddleAccumulation * wetSSRVisibility * puddleMask * puddleRainExposure * 1.12f);
    float wetMask = saturate(materialWetMask + puddleWetMask * (1.0f - materialWetMask));
    float rainAmount = saturate(WG_RainFXWeight);
    float rainImpactDistFade = 1.0f - smoothstep(1500.0f, 3000.0f, pixelCameraDist);
    float rainImpactBaseMask = commonWetMask * materialWetGroundEligibility;
    float rainImpactVisibility = isCeilingOrOverhang ? 0.0f :
        (saturate(rainImpactBaseMask + puddleWetMask * (1.0f - rainImpactBaseMask))
        * rainAmount * smoothstep(0.05f, 0.45f, WG_Wetness) * rainImpactDistFade);
    if (max(wetMask, rainImpactVisibility) <= 0.01f)
        return float4(sceneColor, 1.0f);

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
    float puddleTransitionMask = smoothstep(0.002f, 0.42f, puddleWetMask);
    float puddleInteriorMask = smoothstep(0.12f, 0.88f, puddleWetMask);
    float slopeWaterFeather = max(0.018f, fwidth(puddleGeometricWSNormal.y) * 2.5f);
    float slopeWaterFade = smoothstep(
        0.955f - slopeWaterFeather, 0.992f + slopeWaterFeather, puddleGeometricWSNormal.y)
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

    // Physical wet surface darkening: water naturally darkens the porous ground underneath
    float puddleBasePresence = saturate(
        puddleWaterMask * lerp(0.62f, 1.0f, puddleBodyMask));
    float puddleBaseBlend = puddleBasePresence
        * lerp(0.14f, 0.24f, puddleBodyMask);
    surfaceColor = lerp(
        surfaceColor,
        surfaceColor * 0.78f,
        puddleBaseBlend);

    // Foot micro-cavity contact occlusion:
    // Gothic characters lack IK and hover 2 to 5 cm above ground without a sole in the G-buffer.
    // Detect hovering actor feet directly above the ground receiver and anchor them with natural
    // cavity contact shadow instead of tearing or pulling distant background through the hover gap.
    float footCavityPresence = CalculateFootCavityOcclusion(wsPosition, geometricWSNormal);
    surfaceColor = lerp(surfaceColor, surfaceColor * 0.65f, footCavityPresence * 0.75f);

    float materialMicrostructure = lerp(0.115f, 0.045f, puddleMask);
    float2 baseNormalDistortion = float2(staticDistortion.x * 0.55f, staticDistortion.y * 0.85f);
    float3 materialWetNormal = normalize(
        wsNormal + float3(baseNormalDistortion.x, 0.0f, baseNormalDistortion.y) * materialMicrostructure);
    float3 puddlePlaneNormal = normalize(
        lerp(puddleGeometricWSNormal, float3(0.0f, 1.0f, 0.0f), 0.78f));
    float ringNormalStrength = lerp(0.085f, 0.145f, puddleMask);
    float ringShapeStrength = saturate(
        ringVisibility * lerp(0.38f, 0.32f, puddleMask) +
        centralImpactVisibility * lerp(0.42f, 0.18f, puddleMask));
    float2 rainNormalDistortion = rippleDistortion * ringNormalStrength * (1.0f + ringShapeStrength);

    // Organische Oberflächenspannung nach dem Regen:
    // Auch wenn keine Tropfen mehr fallen, bleibt eine hauchzarte Mikro-Wellung auf der Pfütze,
    // damit das Wasser nicht wie eine tote, starre Fotoplatte wirkt:
    float postRainWaveTime = animationTime * 0.45f;
    float2 microTensionDistortion = float2(
        sin(wetUV.x * 52.0f + postRainWaveTime) * 0.55f + cos(wetUV.y * 41.0f - postRainWaveTime * 0.70f) * 0.45f,
        cos(wetUV.x * 43.0f - postRainWaveTime * 0.80f) * 0.50f + sin(wetUV.y * 57.0f + postRainWaveTime) * 0.50f
    ) * 0.0040f * lerp(1.0f, 0.25f, rainAmount);

    float3 puddleWetNormal = normalize(
        puddlePlaneNormal + float3(rainNormalDistortion.x + microTensionDistortion.x, 0.0f, rainNormalDistortion.y + microTensionDistortion.y));
    float puddleTraceMask = saturate(puddleWetMask * slopeWaterFade);
    // Pfützen sind spiegelglattes Wasser und dürfen absolut KEINE raue Boden-SSR-Streuung aufweisen:
    float materialTraceMask = (puddleTraceMask > 0.01f || puddleMask > 0.01f) ? 0.0f :
        saturate(materialWetMask) * (1.0f - smoothstep(0.70f, 0.98f, footCavityPresence));
    float3 composedColor = surfaceColor;
    float materialReflectionBlend = 0.0f;
    [branch]
    if (reflectionsEnabled > 0.001f && materialTraceMask > 0.001f)
    {
        float materialSsrDistWeight = 1.0f - smoothstep(1500.0f, 3000.0f, pixelCameraDist);
        int adaptiveMaterialSteps = (materialSsrDistWeight <= 0.001f) ? 0 : int(round(lerp(0.0f, float(WETGROUND_MATERIAL_SSR_TRACE_STEPS), materialSsrDistWeight)));
        WetMaterialReflectionTrace materialReflection = TraceWetMaterialSSR(
            materialTraceMask,
            adaptiveMaterialSteps,
            wsPosition,
            materialWetNormal,
            viewRay,
            surfaceColor,
            0.82f);
        float materialFresnelBase = pow(
            1.0f - saturate(dot(-viewRay, materialWetNormal)), 3.0f);
        float materialFresnel = lerp(0.085f, 0.28f, materialFresnelBase);
        materialReflectionBlend = saturate(
            materialWetMask * materialReflection.Weight
            * materialFresnel * WG_Strength * 2.60f)
            * (1.0f - footCavityPresence * 0.95f);
        composedColor = lerp(
            composedColor,
            materialReflection.Color,
            materialReflectionBlend);
    }
    float puddlePixelFootprint = length(ddx(wsPosition)) + length(ddy(wsPosition));
    float puddleReflectionBlend = 0.0f;
    [branch]
    if (puddleTraceMask > 0.001f && reflectionsEnabled > 0.001f
        && WG_PuddleReflectionsStrength > 0.0f)
    {
        float3 rayDirection = normalize(reflect(viewRay, puddleWetNormal));
        if (rayDirection.y > 0.010f)
        {
            // No reflection is the wet underlying surface, not black water.
            float3 puddleReflectedColor = surfaceColor;
            float puddleSourceWeight = 0.0f;
            if (reflectionsEnabled > 0.001f)
            {
                float puddleDistanceLOD = smoothstep(950.0f, 2400.0f, pixelCameraDist);
                int adaptivePuddleWorkBudget = int(round(lerp(
                    float(PUDDLE_SSR_NEAR_WORK_BUDGET), float(PUDDLE_SSR_FAR_WORK_BUDGET), puddleDistanceLOD)));
                PuddleGeometrySSRTrace puddleSSR = TracePuddleGeometrySSR(
                    wsPosition, puddleWetNormal, viewRay, puddlePixelFootprint, adaptivePuddleWorkBudget);
#if WG_PUDDLE_SSR_DEBUG
                float3 debugColor = float3(0.1f, 0.1f, 0.1f);
                if (puddleSSR.Status == PUDDLE_TRACE_GEOMETRY) debugColor = float3(0.0f, 1.0f, 0.0f);
                if (puddleSSR.Status == PUDDLE_TRACE_OFFSCREEN) debugColor = float3(0.0f, 0.4f, 1.0f);
                if (puddleSSR.Status == PUDDLE_TRACE_SKY) debugColor = float3(0.0f, 1.0f, 1.0f);
                if (puddleSSR.Status == PUDDLE_TRACE_UNKNOWN) debugColor = float3(1.0f, 0.0f, 1.0f);
                if (puddleSSR.Status == PUDDLE_TRACE_OCCLUDED) debugColor = float3(1.0f, 0.4f, 0.0f);
                return float4(debugColor, 1.0f);
#endif
                float3 cubemapColor = SamplePuddleWorldCubemap(
                    rayDirection, wsPosition, pixelCameraDist, 1.0f / WG_InvResolution);

                if (puddleSSR.Weight > 0.001f)
                {
                    // Clean bilinear SSR geometry reflection on top of smooth cubemap:
                    puddleReflectedColor = lerp(cubemapColor, puddleSSR.Color, saturate(puddleSSR.Weight));
                    puddleSourceWeight = 1.0f;
                }
                else
                {
                    // Flawless environment cubemap fallback everywhere else (no holes, no stripes):
                    puddleReflectedColor = cubemapColor;
                    puddleSourceWeight = 1.0f;
                }
            }

            float3 groundLumaWeights = float3(0.2126f, 0.7152f, 0.0722f);
            float puddleReflectionLuma = dot(
                puddleReflectedColor, groundLumaWeights);

            // Highlight compression for intense HDR reflections
            float puddleHighlightCompression =
                max(0.0f, puddleReflectionLuma - 0.50f)
                * lerp(0.22f, 0.40f, puddleMask);
            puddleReflectedColor *= rcp(1.0f + puddleHighlightCompression);
            puddleReflectedColor *= rcp(
                1.0f + max(0.0f, puddleReflectionLuma - 0.86f) * 0.82f);

            // Physical water reflection composition:
            // Clear rainwater reflects the dynamic 3D world cubemap neutrally,
            // while the underlying wet ground (surfaceColor) naturally shows through based on Fresnel.
            float puddleFresnelBase = pow(
                1.0f - saturate(dot(-viewRay, puddleWetNormal)), 3.0f);
            float puddleFresnel = max(puddleFresnelBase, 0.14f);

            puddleReflectionBlend = saturate(
                puddleWetMask * slopeWaterFade
                * lerp(0.11f, 0.22f, puddleFresnel) * WG_Strength * 4.10f
                * max(WG_PuddleReflectionsStrength, 0.0f)) * puddleSourceWeight;

            composedColor = lerp(
                composedColor,
                puddleReflectedColor,
                puddleReflectionBlend);
        }
    }

    return float4(composedColor, 1.0f);
}