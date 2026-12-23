#include <AtmosphericScattering.h>
#include <FFFog.h>
#include <DS_Defines.h>
#include <SSR.h>

static const float DIST_SMALL_SPEED = -0.01f;
static const float DIST_SMALL_AMOUNT = 0.01f;
static const float DIST_SMALL_SCALE = 0.3f;
static const float DIST_BIG_SCALE = 0.1f;
static const float DIST_BIG_SPEED = -0.005f;

#define CleanRefraction(uv, screen_uv, depthRef) (lerp(uv, screen_uv, saturate(Input.vTexcoord2.x - depthRef)))

cbuffer RefractionInfo : register(b2)
{
    float4x4 RI_Projection;
    float2 RI_ViewportSize;
    float RI_Time;
    float RI_Pad1;
    float3 RI_CameraPosition;
    float RI_Pad2;
    float4x4 RI_ViewProj;
    float4x4 RI_InvViewProj;
};

cbuffer WaterMaterialInfo : register(b3)
{
    float WM_OceanClimate;
    float WM_DisableRainEffects;
    float WM_OceanWaterTintStrength;
    float WM_IsOceanWater;
    float3 WM_OceanWaterTint;
    float WM_IsWaterfall;
    float WM_CameraUnderwater;
    float WM_AnimateWater;
    float WM_ShoreFieldState;
    float WM_CoveragePass;
    float4 WM_ShoreFieldMapping;
};

cbuffer WaterDisplacementInfo : register(b4)
{
    // xy = world X/Z position, zw = horizontal X/Z velocity.
    float4 WD_Wakes[40];
    // x = strength, y = mode (0 swimming, 1 wading), z = speed, w = age.
    float4 WD_WakeParams[40];
    // x = event count, y = normal strength, z = maximum wave radius.
    float4 WD_Params;
};

cbuffer OceanInfo : register(b5)
{
    float4 OI_Tile;
    float  OI_Drift;
    float  OI_Texels;
    float  OI_Ready;
    float  OI_Pad;
};

float LinearizeWaterDepth(float d)
{
    if (d <= 0.000001f) return 1000000.0f;
    float q = d - RI_Projection._33;
    if (abs(q) <= 0.000001f) return 1000000.0f;
    return RI_Projection._43 / q;
}

SamplerState SS_Linear : register(s0);
SamplerState SS_Clamp : register(s1);
SamplerState SS_Cube : register(s2);
Texture2D TX_Diffuse : register(t0);
Texture2D TX_Depth : register(t2);
TextureCube TX_ReflectionCube : register(t3);
Texture2D TX_Distortion : register(t4);
Texture2D TX_Scene : register(t5);
Texture2D TX_LowClouds : register(t6);
Texture2D TX_MaterialClass : register(t7);
Texture2D TX_WaterCoverage : register(t8);
Texture2DArray<float4> TX_OceanDisp : register(t10);
Texture2DArray<float4> TX_OceanDeriv : register(t11);

#define OceanTile OI_Tile
#define OceanUnitsPerMetre 100.0f
#define OceanTexels OI_Texels
#define OceanFetchDisp(c, uv, lod) TX_OceanDisp.SampleLevel(SS_Linear, float3(uv, (float)(c)), lod)
#define OceanFetchDeriv(c, uv, lod) TX_OceanDeriv.SampleLevel(SS_Linear, float3(uv, (float)(c)), lod)
#include <include/OceanSurface.hlsl>

static const float WATER_DEEP_WATER_DEPTH = 100.0f;
static const float WATER_SHORE_RING_RADIUS = 75.0f;

float LoadWaterSceneDepth(float2 uv)
{
    int2 texSize = max(int2(RI_ViewportSize), int2(1, 1));
    int2 pixel = clamp(int2(saturate(uv) * float2(texSize)), int2(0, 0), texSize - int2(1, 1));
    return TX_Depth.Load(int3(pixel, 0)).r;
}

float SampleWaterObjectMask(float2 uv)
{
    // Material classes are discrete: filtering their signed marker creates
    // artificial object outlines at the water/actor boundary.
    uint matW = 1, matH = 1;
    TX_MaterialClass.GetDimensions(matW, matH);
    int2 texSize = max(int2((int)matW, (int)matH), int2(1, 1));
    int2 pixel = clamp(int2(saturate(uv) * float2(texSize)), int2(0, 0), texSize - int2(1, 1));
    return TX_MaterialClass.Load(int3(pixel, 0)).w < 0.0f ? 1.0f : 0.0f;
}

float SampleWaterNpcMask(float2 uv)
{
    uint matW = 1, matH = 1;
    TX_MaterialClass.GetDimensions(matW, matH);
    int2 texSize = max(int2((int)matW, (int)matH), int2(1, 1));
    int2 pixel = clamp(int2(saturate(uv) * float2(texSize)), int2(0, 0), texSize - int2(1, 1));
    float matX = TX_MaterialClass.Load(int3(pixel, 0)).x;
    return (matX < -0.5f && matX >= -2.0f) ? 1.0f : 0.0f;
}

float SampleWaterSkyOpen(float2 uv)
{
    float hasGeom = step(0.000001f, LoadWaterSceneDepth(uv));
    return 1.0f - hasGeom * (1.0f - SampleWaterNpcMask(uv));
}

float2 KeepWaterRefractionOffObjects(float2 candidateUV, float2 centerUV,
    float centerObjectMask, float centerSceneViewZ, float surfaceViewZ)
{
    // Only foreground objects may cause an outline. Submerged NPCs and VOBs
    // are behind the water surface and must remain available for refraction.
    if (centerObjectMask > 0.5f
        && centerSceneViewZ < surfaceViewZ - 1.0f)
        return centerUV;

    // Test the bilinear color footprint so no foreground object color is
    // pulled across its silhouette into an adjacent water pixel.
    uint matW = 1, matH = 1;
    TX_MaterialClass.GetDimensions(matW, matH);
    uint depthW = 1, depthH = 1;
    TX_Depth.GetDimensions(depthW, depthH);
    int2 matSize = max(int2((int)matW, (int)matH), int2(1, 1));
    int2 depthSize = max(int2((int)depthW, (int)depthH), int2(1, 1));
    float2 texel = saturate(candidateUV) * float2(matSize) - 0.5f;
    int2 basePixel = int2(floor(texel));
    int2 maxMatPixel = matSize - int2(1, 1);
    int2 maxDepthPixel = depthSize - int2(1, 1);
    float foregroundInFootprint = 0.0f;
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            int2 matPixel = clamp(basePixel + int2(x, y), int2(0, 0), maxMatPixel);
            int2 depthPixel = (matSize.x == depthSize.x && matSize.y == depthSize.y)
                ? matPixel
                : clamp(int2((float2(matPixel) + 0.5f) * (float2(depthSize) / float2(matSize))), int2(0, 0), maxDepthPixel);
            float objectPixel = TX_MaterialClass.Load(int3(matPixel, 0)).w < 0.0f
                ? 1.0f : 0.0f;
            float pixelDepth = LinearizeWaterDepth(
                TX_Depth.Load(int3(depthPixel, 0)).r);
            foregroundInFootprint = max(foregroundInFootprint,
                objectPixel * step(pixelDepth, surfaceViewZ - 1.0f));
        }
    }
    return lerp(candidateUV, centerUV, foregroundInFootprint);
}

float SampleWaterCoverage(float2 uv)
{
    return TX_WaterCoverage.SampleLevel(SS_Clamp, saturate(uv), 0).r;
}

float3 ReconstructWaterSceneWorldPosition(
    float2 uv,
    float rawDepth,
    out float valid)
{
    valid = step(0.000001f, rawDepth);
    float4 clipPosition = float4(
        uv.x * 2.0f - 1.0f,
        1.0f - uv.y * 2.0f,
        rawDepth,
        1.0f);
    float4 worldPosition = mul(clipPosition, RI_InvViewProj);
    valid *= step(0.0001f, abs(worldPosition.w));
    return worldPosition.xyz / max(worldPosition.w, 0.0001f);
}

float ComputeWorldWaterDepth(
    float2 uv,
    float rawDepth,
    float3 waterWorldPosition)
{
    float valid;
    float3 sceneWorldPosition = ReconstructWaterSceneWorldPosition(
        uv,
        rawDepth,
        valid);
    float worldDepth = max(waterWorldPosition.y - sceneWorldPosition.y, 0.0f);
    // No scene depth means open water or sky, not a shallow shoreline.
    return lerp(1000000.0f, worldDepth, valid);
}

float2 ProjectWaterWorldPoint(float3 worldPoint, out float valid)
{
    float4 clip = mul(float4(worldPoint, 1.0f), RI_ViewProj);
    valid = step(0.001f, clip.w);
    float2 uv = clip.xy / max(clip.w, 0.001f);
    uv = uv * float2(0.5f, -0.5f) + 0.5f;
    valid *= step(0.0f, uv.x) * step(uv.x, 1.0f)
        * step(0.0f, uv.y) * step(uv.y, 1.0f);
    return saturate(uv);
}

float EvaluateSmallWorldGeometryWaterException(
    float3 waterWorldPosition,
    float currentWorldWaterDepth,
    float centerObjectMask)
{
    // Use the world-space depth gap and the full probe ring to reject false shores.
    const float shallowCandidate = 1.0f - step(
        WATER_DEEP_WATER_DEPTH,
        currentWorldWaterDepth);
    const float2 ringDirections[8] = {
        float2( 1.0f,  0.0f),
        float2(-1.0f,  0.0f),
        float2( 0.0f,  1.0f),
        float2( 0.0f, -1.0f),
        float2( 0.70710678f,  0.70710678f),
        float2(-0.70710678f,  0.70710678f),
        float2( 0.70710678f, -0.70710678f),
        float2(-0.70710678f, -0.70710678f)
    };

    float waterProbeCount = 0.0f;
    float deepProbeCount = 0.0f;
    [unroll]
    for (int i = 0; i < 8; ++i)
    {
        float probeValid;
        float3 probeSurfaceWorldPosition = waterWorldPosition + float3(
            ringDirections[i].x * WATER_SHORE_RING_RADIUS,
            0.0f,
            ringDirections[i].y * WATER_SHORE_RING_RADIUS);
        float2 probeUV = ProjectWaterWorldPoint(
            probeSurfaceWorldPosition,
            probeValid);
        float probeWater = probeValid * step(0.5f, SampleWaterCoverage(probeUV));
        float probeRawDepth = LoadWaterSceneDepth(probeUV);
        float probeWorldWaterDepth = ComputeWorldWaterDepth(
            probeUV,
            probeRawDepth,
            probeSurfaceWorldPosition);
        float probeObject = SampleWaterObjectMask(probeUV);
        float probeDeep = step(
            WATER_DEEP_WATER_DEPTH,
            probeWorldWaterDepth);
        probeDeep = max(probeDeep, probeObject);

        waterProbeCount += probeWater;
        deepProbeCount += probeWater * probeDeep;
    }

    float completeWaterRing = step(7.5f, waterProbeCount);
    float completeDeepRing = step(7.5f, deepProbeCount);
    return (1.0f - centerObjectMask) * shallowCandidate
        * completeWaterRing * completeDeepRing;
}

void AccumulateSkyBackgroundSample(float2 uv, inout float3 sum, inout float w)
{
    if (any(uv < 0) || any(uv > 1)) return;
    if (LoadWaterSceneDepth(uv) > 0.000001f) return;
    sum += TX_Scene.SampleLevel(SS_Clamp, uv, 0).rgb;
    w += 1;
}

float3 ProjectCelestial(float3 direction)
{
    float3 worldPoint = RI_CameraPosition + normalize(direction) * 100000.0f;
    float4 p = mul(float4(worldPoint, 1), RI_ViewProj);
    float projectionValid = smoothstep(0.001f, 0.02f, p.w);
    p.xyz /= max(p.w, 0.001f);
    float2 uv = p.xy * float2(0.5f, -0.5f) + 0.5f;

    // Fade cloud samples near the viewport border.
    float2 viewportEdgeDistance = min(uv, 1.0f - uv);
    float viewportValid = smoothstep(
        -0.025f,
        0.025f,
        min(viewportEdgeDistance.x, viewportEdgeDistance.y));
    float valid = projectionValid * viewportValid;
    return float3(saturate(uv), valid);
}

float3 SampleSkyWithoutCelestialBodies(float2 uv, float3 ray, float3 fallback)
{
    float3 cur = TX_Scene.SampleLevel(SS_Clamp, uv, 0).rgb;
    float3 r = normalize(ray);
    // Fade celestial discs with engine visibility to avoid sunrise/moonrise pops.
    float sunDiscVisibility = smoothstep(0.0f, 0.08f, saturate(AC_SunVisibility));
    float moonDiscVisibility = smoothstep(0.0f, 0.08f, saturate(AC_MoonVisibility));
    // Restrict celestial cutout tightly to the solar/lunar disc core so surrounding light shafts and clouds remain in water reflections.
    float sm = smoothstep(0.9982f, 0.9994f, dot(r, normalize(AC_LightPos))) * sunDiscVisibility;
    float mm = smoothstep(0.9945f, 0.9988f, dot(r, normalize(AC_MoonPos))) * moonDiscVisibility;
    float3 sunP = ProjectCelestial(AC_LightPos.xyz);
    float3 moonP = ProjectCelestial(AC_MoonPos.xyz);
    float sunPixelDist = length((uv - sunP.xy) * RI_ViewportSize);
    float moonPixelDist = length((uv - moonP.xy) * RI_ViewportSize);
    float sunScreenMask = (1.0f - smoothstep(5.0f, 18.0f, sunPixelDist)) * sunP.z * sunDiscVisibility;
    float moonScreenMask = (1.0f - smoothstep(4.0f, 14.0f, moonPixelDist)) * moonP.z * moonDiscVisibility;
    sm = max(sm, sunScreenMask);
    mm = max(mm, moonScreenMask);
    float m = saturate(max(sm, mm));
    if (m <= 0.0001f) return cur;

    float2 p = 1.0f / RI_ViewportSize;
    float2 n = p * 20;
    float2 f = p * 42;
    float3 sum = 0;
    float w = 0;

    AccumulateSkyBackgroundSample(uv + float2(n.x, 0), sum, w);
    AccumulateSkyBackgroundSample(uv - float2(n.x, 0), sum, w);
    AccumulateSkyBackgroundSample(uv + float2(0, n.y), sum, w);
    AccumulateSkyBackgroundSample(uv - float2(0, n.y), sum, w);
    AccumulateSkyBackgroundSample(uv + f, sum, w);
    AccumulateSkyBackgroundSample(uv - f, sum, w);
    AccumulateSkyBackgroundSample(uv + float2(f.x, -f.y), sum, w);
    AccumulateSkyBackgroundSample(uv + float2(-f.x, f.y), sum, w);

    return lerp(cur, w > 0.5f ? sum / w : fallback, m);
}

// Atmosphaerischer horizontaler Nebelschleier (identisch zur Engine-PFX-Komposition am Horizont).
// Sorgt dafuer, dass der naechtliche Horizontalschleier und der 360-Grad-Regenschleier
// nahtlos in die Himmels- und Umgebungsreflexionen einfliessen.
float4 SampleValidSkyLowCloudsRaw(float2 uv)
{
    uint cloudW = 1, cloudH = 1;
    TX_LowClouds.GetDimensions(cloudW, cloudH);
    int2 cloudSize = max(int2((int)cloudW, (int)cloudH), int2(1, 1));
    int2 maxPixel = cloudSize - int2(1, 1);
    float2 cloudPos = saturate(uv) * float2(cloudSize) - 0.5f;
    int2 basePixel = int2(floor(cloudPos));
    float2 f = frac(cloudPos);

    float4 accum = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float weightSum = 0.0f;
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            int2 px = clamp(basePixel + int2(x, y), int2(0, 0), maxPixel);
            float4 s = TX_LowClouds.Load(int3(px, 0));
            if (s.a < 0.0f)
                continue;

            float w = (x == 0 ? (1.0f - f.x) : f.x) * (y == 0 ? (1.0f - f.y) : f.y);
            accum += s * w;
            weightSum += w;
        }
    }

    if (weightSum <= 0.0001f)
        return float4(0.0f, 0.0f, 0.0f, -1.0f);

    return accum / weightSum;
}

float4 SampleValidLowCloudLayer(float2 uv, float3 backgroundColor)
{
    float4 rawSample = SampleValidSkyLowCloudsRaw(uv);
    return (rawSample.a >= 0.0f)
        ? ResolveLowCloudLayer(rawSample, backgroundColor)
        : float4(0.0f, 0.0f, 0.0f, 0.0f);
}

float3 ApplyHorizonAtmosphereVeil(float3 skyColor, float3 rayDir, float nightBlend, float rainBlend)
{
    float horizonUpward = smoothstep(-0.04f, 0.04f, rayDir.y);
    float horizonAngle = saturate(rayDir.y);
    float horizonBand = (1.0f - smoothstep(0.002f, 0.22f, horizonAngle)) * horizonUpward;
    horizonBand = horizonBand * horizonBand;

    float nightFogBrightness = lerp(1.0f, max(0.0f, AC_NightFogBrightness), saturate(AC_EnableNightAtmosphere));
    float3 nightFogTone = float3(0.048f, 0.072f, 0.108f) * nightFogBrightness;
    float3 dayRainTone = lerp(float3(0.18f, 0.20f, 0.22f), max(AC_LowCloudRainColor, 0.0f), 0.35f);
    float3 rainVeilTone = lerp(dayRainTone, nightFogTone * 0.75f, nightBlend);
    float3 veilColor = lerp(nightFogTone, rainVeilTone, rainBlend);

    // Der Schleier wirkt physikalisch korrekt NUR am Horizont (horizonBand) und legt sich
    // niemals als omnidirektionale, truebe Milchschicht ueber den gesamten Himmel oder steile Reflexionen.
    float veilOpacity = saturate(
        horizonBand * lerp(nightBlend * 0.78f, 0.45f, rainBlend));

    return lerp(skyColor, veilColor, veilOpacity);
}


float EvaluateCelestialGeometryTransmission(float3 celestialProj, float discRadiusPixels)
{
    if (celestialProj.z <= 0.001f)
        return 1.0f;

    float2 uv = celestialProj.xy;
    float2 r1 = (discRadiusPixels * 0.5f) / RI_ViewportSize;
    float2 r2 = discRadiusPixels / RI_ViewportSize;

    // 9-tap smooth sample: center, inner ring (4 diagonal taps), outer ring (4 compass taps).
    // In Gothic's depth buffer, sky is <= 0.000001f (far plane / clear depth),
    // whereas solid scene geometry (terrain, buildings, trees) has depth > 0.000001f.
    float sc = step(LoadWaterSceneDepth(uv), 0.000001f);
    float d0 = step(LoadWaterSceneDepth(uv + float2( r1.x,  r1.y)), 0.000001f);
    float d1 = step(LoadWaterSceneDepth(uv + float2(-r1.x,  r1.y)), 0.000001f);
    float d2 = step(LoadWaterSceneDepth(uv + float2( r1.x, -r1.y)), 0.000001f);
    float d3 = step(LoadWaterSceneDepth(uv + float2(-r1.x, -r1.y)), 0.000001f);
    float c0 = step(LoadWaterSceneDepth(uv + float2( r2.x, 0.0f)), 0.000001f);
    float c1 = step(LoadWaterSceneDepth(uv + float2(-r2.x, 0.0f)), 0.000001f);
    float c2 = step(LoadWaterSceneDepth(uv + float2(0.0f,  r2.y)), 0.000001f);
    float c3 = step(LoadWaterSceneDepth(uv + float2(0.0f, -r2.y)), 0.000001f);

    float skyCoverage = sc * 0.20f + (d0 + d1 + d2 + d3) * 0.10f + (c0 + c1 + c2 + c3) * 0.10f;

    // When the celestial body is fully on-screen (celestialProj.z == 1), skyCoverage applies directly.
    // Near viewport borders where celestialProj.z smoothly drops to 0, it transitions smoothly
    // to the off-screen default of 1.0 (unoccluded), preventing popping at screen edges.
    return lerp(1.0f, skyCoverage, celestialProj.z);
}

float WaterRainImpactHash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

void AccumulateWaterRainImpactLayer(
    float2 worldXZ, float time, float cellSize, float cycleRate, float density, float layerSeed,
    inout float2 rippleVector, inout float ringMask, inout float impactMask)
{
    // Water runs this code only on water geometry, but it still benefits from
    // the same inexpensive one-cell evaluation as the ground impact path.
    float2 cell = floor(worldXZ / cellSize);
    float seed = WaterRainImpactHash21(
        cell + float2(layerSeed, layerSeed * 1.731f));
    float cycleTime = time * cycleRate + seed;
    float cycleIndex = floor(cycleTime);
    float phase = frac(cycleTime);
    float2 cycleOffset = float2(
        cycleIndex * 19.19f + layerSeed * 2.173f,
        cycleIndex * 47.47f + layerSeed * 0.917f);
    float eventSeed = WaterRainImpactHash21(
        cell + cycleOffset + float2(13.17f, 47.53f));
    float eventMask = step(1.0f - density, eventSeed);
    [branch]
    if (eventMask <= 0.001f)
        return;

    float2 pointJitter = float2(
        WaterRainImpactHash21(
            cell + cycleOffset + float2(layerSeed + 5.31f, layerSeed + 19.73f)),
        WaterRainImpactHash21(
            cell + cycleOffset.yx + float2(layerSeed + 31.91f, layerSeed + 7.57f)));
    float2 impactPosition = (cell + 0.15f + pointJitter * 0.70f) * cellSize;
    float2 delta = worldXZ - impactPosition;
    float distanceToImpact = length(delta);
    float2 radialDirection = delta / max(distanceToImpact, 0.001f);

    float radiusVariation = lerp(
        0.82f, 1.12f,
        WaterRainImpactHash21(
            cell + cycleOffset + float2(layerSeed + 71.11f, layerSeed + 3.29f)));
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
    ringMask = max(
        ringMask, activePrimaryRing + activeSecondaryRing * 0.38f);
    impactMask = max(
        impactMask, activeCentralImpact);
}

float2 CalculateWaterRainNormalDistortion(
    float3 worldPosition, float rainAmount, float horizontalWaterMask, float waterTopSide, float waterViewDistance)
{
    float rainDistFade = 1.0f - smoothstep(1600.0f, 3200.0f, waterViewDistance);
    float ringVisibility = saturate(rainAmount) * saturate(horizontalWaterMask) * saturate(waterTopSide) * rainDistFade;
    if (ringVisibility <= 0.001f)
        return float2(0.0f, 0.0f);

    float animationTime = fmod(max(RI_Time, 0.0f), 256.0f);
    float impactDensity = rainAmount * lerp(0.58f, 1.0f, rainAmount);
    float2 impactRipple = float2(0.0f, 0.0f);
    float impactRing = 0.0f;
    float impactPulse = 0.0f;

    AccumulateWaterRainImpactLayer(
        worldPosition.xz, animationTime, 58.0f, 1.08f, impactDensity, 3.17f,
        impactRipple, impactRing, impactPulse);
    AccumulateWaterRainImpactLayer(
        worldPosition.xz, animationTime, 41.0f, 1.46f, impactDensity * 0.98f, 11.83f,
        impactRipple, impactRing, impactPulse);
    AccumulateWaterRainImpactLayer(
        worldPosition.xz, animationTime, 31.0f, 1.92f, impactDensity * 0.94f, 23.41f,
        impactRipple, impactRing, impactPulse);

    const float waterRainResponse = 3.40f;
    const float waterRingNormalStrength = 0.230f;
    float visibleRing = saturate(impactRing) * ringVisibility * waterRainResponse;
    float visibleImpact = saturate(impactPulse) * ringVisibility * waterRainResponse;
    float ringShapeStrength = saturate(
        visibleRing * 0.32f + visibleImpact * 0.18f);

    return impactRipple * ringVisibility * waterRainResponse * waterRingNormalStrength * (1.0f + ringShapeStrength);
}

float2 CalculateWaterActorDisplacement(
    float2 worldXZ,
    float horizontalWaterMask,
    out float wakeMask)
{
    wakeMask = 0.0f;
    if ( WD_Params.x <= 0.0f )
        return float2( 0.0f, 0.0f );

    float2 distortion = float2( 0.0f, 0.0f );
    float maxRadius = max( WD_Params.z, 320.0f );
    float maxRadiusSq = maxRadius * maxRadius;
    [loop]
    for ( int i = 0; i < 40; ++i )
    {
        if ( (float)i >= WD_Params.x )
            break;

        float2 delta = worldXZ - WD_Wakes[i].xy;
        float distSq = dot( delta, delta );
        if ( distSq > maxRadiusSq )
            continue;

        float strength = saturate( WD_WakeParams[i].x );
        float rawMode = WD_WakeParams[i].y;
        float speed = max( WD_WakeParams[i].z, 0.0f );
        float rawAge = WD_WakeParams[i].w;
        float distance = sqrt( max( distSq, 1e-6f ) );
        float radiusFade = 1.0f - smoothstep( maxRadius * 0.68f, maxRadius, distance );
        float2 radialDirection = delta / max( distance, 0.001f );

        if ( rawAge < -0.5f )
        {
            // Live bow & Kelvin wake anchored directly at the swimming/wading actor.
            float mode = saturate( rawMode ); // 0 = swim, 1 = wade
            float2 velocity = WD_Wakes[i].zw;
            float2 direction = velocity / max( speed, 0.001f );
            direction = lerp( float2( 0.0f, 1.0f ), direction, step( 0.01f, speed ) );
            float2 sideDirection = float2( -direction.y, direction.x );
            float longitudinal = dot( delta, direction );
            float lateral = dot( delta, sideDirection );
            float behind = -longitudinal;

            float moving = smoothstep( 0.015f, 0.11f, speed );
            float speedFactor = saturate( speed / 135.0f );
            float wakeLength = lerp( 120.0f, 235.0f, speedFactor ) * lerp( 1.0f, 0.80f, mode );
            float behindMask = smoothstep( -24.0f, 12.0f, behind );
            float lengthFade = 1.0f - smoothstep( wakeLength * 0.45f, wakeLength, behind );

            // Realistic ~19 degree Kelvin opening angle starting around shoulder width (~11 cm radius).
            float spread = 11.0f + max( behind, 0.0f ) * lerp( 0.34f, 0.25f, mode );
            float armWidth = lerp( 8.5f, 6.5f, moving ) + saturate( max( behind, 0.0f ) / 160.0f ) * 4.5f;
            float leftOffset = lateral - spread;
            float rightOffset = lateral + spread;
            float strokeMod = sin( RI_Time * 4.6f - behind * 0.025f ) * 0.18f * (1.0f - mode);
            float leftArm = exp2( -(leftOffset / armWidth) * (leftOffset / armWidth) ) * (1.0f + strokeMod);
            float rightArm = exp2( -(rightOffset / armWidth) * (rightOffset / armWidth) ) * (1.0f - strokeMod);
            float armField = leftArm + rightArm;
            float centerField = exp2( -(lateral / (armWidth * 1.45f)) * (lateral / (armWidth * 1.45f)) ) * 0.34f;
            float wakeField = armField + centerField;

            // Diverging echelon cusp waves radiating obliquely along the V arms.
            float cuspFreq = lerp( 0.145f, 0.115f, mode );
            float cuspPhase = (max( behind, 0.0f ) * 0.72f + abs( lateral ) * 0.69f) * cuspFreq - RI_Time * 4.4f;
            float cuspWave = sin( cuspPhase );
            float cuspDeriv = cos( cuspPhase ) * cuspFreq;
            float armGradientLateral =
                leftArm * (-2.0f * leftOffset / max( armWidth * armWidth, 0.001f ))
                + rightArm * (-2.0f * rightOffset / max( armWidth * armWidth, 0.001f ));
            float lateralSign = lateral >= 0.0f ? 1.0f : -1.0f;
            float lateralGradient = armGradientLateral * cuspWave + wakeField * cuspDeriv * 0.69f * lateralSign;
            float longitudinalGradient = -wakeField * cuspDeriv * 0.72f;
            float envelope = strength * radiusFade * behindMask * lengthFade * moving;
            distortion += (sideDirection * lateralGradient + direction * longitudinalGradient)
                * envelope * lerp( 1.95f, 1.70f, mode );

            // Rounded bow crest pushing ahead of the chest + turbulent center wake foam.
            float bowMask = exp2( -((distance - 15.0f) / 10.5f) * ((distance - 15.0f) / 10.5f) )
                * smoothstep( -6.0f, 14.0f, longitudinal ) * moving;
            distortion += radialDirection * bowMask * strength * radiusFade * 0.85f;

            // Gentle continuous treading-water ripples when hovering/turning in deep water.
            float treadRipple = exp2( -distance * 0.022f ) * sin( distance * 0.16f - RI_Time * 4.2f );
            distortion += radialDirection * treadRipple * (1.0f - moving) * (1.0f - mode) * strength * 0.28f;

            float localMask = saturate(
                wakeField * envelope * 1.15f
                + bowMask * strength * radiusFade * 0.80f
                + exp2( -distance * 0.028f ) * (1.0f - moving) * (1.0f - mode) * strength * 0.35f );
            wakeMask = max( wakeMask, localMask );
        }
        else
        {
            // Emitted Huygens ring pulses expanding smoothly along the curved swim/wade path.
            float age = max( rawAge, 0.0f );
            float isSplash = smoothstep( 1.2f, 1.8f, rawMode );
            float isWade = saturate( rawMode ) * (1.0f - isSplash);
            float lifetime = lerp( lerp( 3.2f, 2.6f, isWade ), 2.6f, isSplash );
            if ( age >= lifetime )
                continue;

            float lifeFade = 1.0f - smoothstep( lifetime * 0.45f, lifetime, age );
            float waveSpeed = lerp( lerp( 44.0f, 38.0f, isWade ), 62.0f, isSplash );
            float ringRadius = lerp( 12.0f, 18.0f, isSplash ) + age * waveSpeed;
            float bandWidth = lerp( 15.0f, 23.0f, saturate( age / 2.2f ) ) * lerp( 1.0f, 1.35f, isSplash );
            float rDiff = distance - ringRadius;
            float ringEnv = exp2( -(rDiff / bandWidth) * (rDiff / bandWidth) );
            float kFreq = lerp( 0.135f, 0.165f, isSplash );
            float rSin, rCos;
            sincos( rDiff * kFreq, rSin, rCos );
            float ringGrad = ringEnv * (rCos * kFreq - (2.0f * rDiff / max( bandWidth * bandWidth, 1.0f )) * rSin);
            float ringAmp = strength * lifeFade * radiusFade * lerp( lerp( 6.5f, 5.6f, isWade ), 10.5f, isSplash );
            distortion += radialDirection * ringGrad * ringAmp;

            float localRingMask = saturate( ringEnv * strength * lifeFade * radiusFade * lerp( 0.70f, 1.0f, isSplash ) );
            wakeMask = max( wakeMask, localRingMask );
        }
    }

    // Do not use the camera-side/top-side mask here. A swimming camera is
    // commonly below the surface, while the surface wake must remain visible
    // from that view. The geometric mask still keeps the effect off steep
    // waterfall faces.
    const float visibility = saturate( horizontalWaterMask );
    wakeMask *= visibility;
    // WD_Params.y remains the engine-provided master strength. The local
    // multiplier scales the gradient clearly against oceanNormalVerticalScale.
    return distortion * visibility * WD_Params.y * 2.25f;
}

static const float3 WATER_LUMA_WEIGHTS =
    float3(0.2126f, 0.7152f, 0.0722f);

float3 WaterLimitLuma(float3 c, float lumaLimit)
{
    return c * min(1.0f, lumaLimit / max(dot(c, WATER_LUMA_WEIGHTS), 0.0001f));
}

float3 PrepareWaterCubeColor(float3 rawCubeColor, float nightAmount)
{
    // Dynamic Sky Cubemap already provides physically correct day, dusk,
    // weather, and night sky radiance. We enforce only a subtle ambient floor
    // so reflections remain balanced and visible during deep night.
    float3 nightFloor = float3(0.003f, 0.006f, 0.015f);
    return max(rawCubeColor, nightFloor * nightAmount);
}

float ComputeWaterCelestialMask(
    float3 celestialPos,
    float celestialVisibility,
    float discRadiusPixels,
    float weatherVisibility,
    float glintBlock,
    float shoreVisibility,
    float rawSpot,
    float reflectedCloudTransmission)
{
    float baseVis = smoothstep(-0.04f, 0.08f, celestialPos.y)
        * smoothstep(0.0f, 0.08f, saturate(celestialVisibility))
        * weatherVisibility
        * (1.0f - glintBlock)
        * shoreVisibility;
    [branch]
    if (baseVis <= 0.001f || rawSpot <= 0.00005f)
        return 0.0f;

    float3 proj = ProjectCelestial(celestialPos);
    float cloudA = 0.0f;
    [branch]
    if (proj.z > 0.001f)
    {
        float3 bg = TX_Scene.SampleLevel(SS_Clamp, proj.xy, 0).rgb;
        cloudA = SampleValidLowCloudLayer(proj.xy, bg).a * proj.z;
    }
    float cloudTrans = min(1.0f - smoothstep(0.08f, 0.88f, cloudA), reflectedCloudTransmission);
    float geomTrans = EvaluateCelestialGeometryTransmission(proj, discRadiusPixels);
    return baseVis * cloudTrans * geomTrans;
}

//--------------------------------------------------------------------------------------
// Procedural Shore Foam (Brandungsschaum)
//--------------------------------------------------------------------------------------
static const float3 WATER_FOAM_ALBEDO = float3(0.92f, 0.95f, 0.97f);
static const float WATER_FOAM_BUMP = 2.4f;
static const float WATER_FOAM_FADE_DISTANCE = 11000.0f;

// PCG2D (Jarzynski & Olano) in [0, 1)
float2 WaterFoamHash(int2 cell)
{
    uint2 v = asuint(cell) * 1664525u + 1013904223u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    return float2(v >> 8u) * (1.0f / 16777216.0f);
}

float WaterFoamNoise(float2 p)
{
    float2 c = floor(p);
    float2 f = p - c;
    f = f * f * (3.0f - 2.0f * f);
    int2 i = int2(c);
    float a = WaterFoamHash(i).x;
    float b = WaterFoamHash(i + int2(1, 0)).x;
    float d = WaterFoamHash(i + int2(0, 1)).x;
    float e = WaterFoamHash(i + int2(1, 1)).x;
    return lerp(lerp(a, b, f.x), lerp(d, e, f.x), f.y);
}

// Bubble lace: cell ridges with gradient for bump relief
float WaterFoamLace(float2 p, float time, float width, out float2 grad)
{
    float2 c = floor(p);
    float2 f = p - c;
    int2 i = int2(c);
    float d1 = 8.0f;
    float d2 = 8.0f;
    float2 g1 = float2(0.0f, 0.0f);
    float2 g2 = float2(0.0f, 0.0f);
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            float2 h = WaterFoamHash(i + int2(x, y));
            float2 pt = float2(x, y) + 0.5f + 0.36f * sin(time * (0.7f + h.yx * 0.6f) + h * 6.2831853f) - f;
            float w = lerp(0.65f, 1.35f, h.x);
            float dist = dot(pt, pt) * w;
            bool nearest = dist < d1;
            bool second = dist < d2;
            d2 = nearest ? d1 : (second ? dist : d2);
            g2 = nearest ? g1 : (second ? pt * w : g2);
            d1 = nearest ? dist : d1;
            g1 = nearest ? pt * w : g1;
        }
    }
    float f1 = max(sqrt(d1), 0.0001f);
    float f2 = max(sqrt(d2), 0.0001f);
    float u = saturate((f2 - f1) / width);
    grad = -(6.0f * u * (1.0f - u) / width) * (g1 / f1 - g2 / f2);
    return 1.0f - u * u * (3.0f - 2.0f * u);
}

struct WaterFoamSample
{
    float  opacity;
    float  thickness;
    float2 slope;
    float  rim;
};

WaterFoamSample WaterFoamCover(float2 p, float amount, float time, float footprint, bool isOcean)
{
    WaterFoamSample foam = (WaterFoamSample)0;
    if (amount <= 0.001f) return foam;

    const float warpCell = 140.0f;
    const float coarseCell = 90.0f;
    const float mediumCell = 30.0f;
    const float fineCell = 11.0f;
    float coarseDetail = 1.0f - smoothstep(0.10f, 0.25f, footprint / coarseCell);
    float mediumDetail = 1.0f - smoothstep(0.10f, 0.25f, footprint / mediumCell);
    float fineDetail = 1.0f - smoothstep(0.10f, 0.25f, footprint / fineCell);

    float coarse = 0.4f;
    float medium = 0.4f;
    float fine = 0.4f;
    float2 coarseGrad = float2(0.0f, 0.0f);
    float2 mediumGrad = float2(0.0f, 0.0f);
    float2 fineGrad = float2(0.0f, 0.0f);
    [branch] if (coarseDetail > 0.001f)
    {
        float2 warp = float2(WaterFoamNoise(p / warpCell + 11.3f), WaterFoamNoise(p / warpCell + 31.7f)) * 0.8f;
        float width = lerp(0.22f, 0.52f, WaterFoamNoise(p / 300.0f - 7.1f));
        coarse = lerp(0.4f, WaterFoamLace(p / coarseCell + warp, time * 0.35f, width, coarseGrad), coarseDetail);
        coarseGrad *= coarseDetail / coarseCell;
    }
    [branch] if (mediumDetail > 0.001f)
    {
        medium = lerp(0.4f, WaterFoamLace(p / mediumCell + 17.3f, time * 0.7f, 0.40f, mediumGrad), mediumDetail);
        mediumGrad *= mediumDetail / mediumCell;
    }
    [branch] if (fineDetail > 0.001f)
    {
        fine = lerp(0.4f, WaterFoamLace(p / fineCell - 41.9f, time * 1.3f, 0.45f, fineGrad), fineDetail);
        fineGrad *= fineDetail / fineCell;
    }
    const float contrast = 1.15f;
    float pattern = saturate((coarse * 0.5f + medium * 0.32f + fine * 0.18f - 0.4f) * contrast + 0.4f) * 0.85f + 0.15f;
    float2 patternGrad = (coarseGrad * 0.5f + mediumGrad * 0.32f + fineGrad * 0.18f) * (contrast * 0.85f);
    float detail = coarseDetail * 0.5f + mediumDetail * 0.32f + fineDetail * 0.18f;

    float threshold = 1.0f - amount * 0.92f;
    float softness = lerp(0.45f, 0.08f, detail);
    float cover = smoothstep(threshold - softness, threshold + softness, pattern);
    foam.opacity = cover * lerp(0.35f, 0.65f, amount) * lerp(0.55f, 0.90f, detail);
    foam.thickness = saturate((pattern - threshold) * 2.5f);

    float shoulder = max(softness * 2.5f, 0.16f);
    float hu = saturate((pattern - threshold + shoulder) / (2.0f * shoulder));
    foam.slope = patternGrad * (6.0f * hu * (1.0f - hu) / (2.0f * shoulder) + 0.8f * cover);
    foam.rim = smoothstep(threshold - softness - 0.25f, threshold - softness, pattern) * (1.0f - cover) * detail * amount;
    return foam;
}

float WaterBandFoamAmount(float2 posXZ, float depth, float time, bool isOcean, float isolated)
{
    float residueDepth = 24.0f;
    float bandDepth    = 58.0f;
    float bandSpacing  = 75.0f;
    float bandRate     = 0.12f;

    float patches = WaterFoamNoise(posXZ / 450.0f + time * 0.010f);
    float stagger = WaterFoamNoise(posXZ / 1400.0f - time * 0.003f) * 1.5f;
    float clumps  = WaterFoamNoise(posXZ / 120.0f + float2(time * 0.018f, -time * 0.012f));

    // Dynamic wave swash bands - no static waterline, so rocks/piers never get a permanent bathtub ring
    float phase = frac(depth / bandSpacing + time * bandRate + stagger);
    float band = smoothstep(0.0f, 0.06f, phase) * (1.0f - smoothstep(0.06f, 0.38f, phase));
    band *= (1.0f - smoothstep(bandDepth * 0.35f, bandDepth, depth)) * lerp(0.30f, 0.85f, patches);

    // Natural trailing foam in the wake of the breaking wave crest
    float residue = (1.0f - smoothstep(0.0f, residueDepth, depth)) * lerp(0.15f, 0.40f, patches) * smoothstep(0.02f, 0.25f, phase);
    float swash = (residue + band) * lerp(0.60f, 1.20f, clumps) * (1.0f - isolated * 0.75f);

    // Smooth shoreline fadeout: dissolves foam seamlessly into shallow water before dry land,
    // eliminating any sharp, broken polygon intersection seams against terrain.
    float shoreEdgeFade = smoothstep(0.0f, 22.0f, depth);
    return saturate(swash) * shoreEdgeFade;
}

float WaterFoamRelief(float3 n, float3 lightDir)
{
    float bumped = saturate((dot(n, lightDir) + 0.6f) / 1.6f);
    float flat = max((lightDir.y + 0.6f) / 1.6f, 0.05f);
    return clamp(bumped / flat, 0.5f, 1.5f);
}

//--------------------------------------------------------------------------------------
// ShoreField sampling and coastal swell / surf calculations
//--------------------------------------------------------------------------------------
Texture2D TX_ShoreField : register(t9);

float4 WaterShoreField(float2 xz)
{
    float2 uv = (xz - WM_ShoreFieldMapping.xy) * WM_ShoreFieldMapping.zw;
    if (any(uv < 0.0f) || any(uv > 1.0f)) return float4(30000.0f, 5000.0f, 0.0f, 0.0f);
    float4 field = TX_ShoreField.SampleLevel(SS_Clamp, uv, 0);
    // Smooth border falloff: prevents hard rectangular cutoff at the world shorefield bounding box
    float2 edgeDist = min(uv, 1.0f - uv);
    float edgeFactor = saturate(min(edgeDist.x, edgeDist.y) * 25.0f); // 4% smooth edge margin
    field.x = lerp(30000.0f, field.x, edgeFactor);
    field.y = lerp(5000.0f, field.y, edgeFactor);
    field.zw *= edgeFactor;
    return field;
}

struct WaterShore
{
    float  distance;    // to the nearest shoreline in world units, negative under the beach
    float  depth;       // baked water depth
    float2 seaward;     // unit direction away from the shore
    float  coherence;   // 0 where two shores meet and the direction is ambiguous
};

WaterShore WaterReadShore(float2 xz)
{
    float4 field = WaterShoreField(xz);
    WaterShore shore;
    shore.distance = field.x;
    shore.depth = field.y;
    float len = length(field.zw);
    shore.seaward = len > 0.0001f ? field.zw / len : float2(0.0f, 0.0f);
    shore.coherence = saturate(len * 1.25f);
    return shore;
}

struct WaterSurf
{
    float  cycle;        // 0 as a crest passes, rising to 1 just before the next one
    float  age;          // seconds since the crest passed
    float  strength;     // this wave's size
    float  breaking;     // 1 in the surf zone, shoreward of where this wave breaks
    float  nearBreak;    // 1 just seaward of the break point, where the crest steepens
    float  carried;      // how far the bore has pushed the water shoreward, world units
    float  stretch;      // backwash stretch of the foam along the shore normal
    float2 swellSlope;   // gradient of the swell height, for the surface normal
};

WaterSurf WaterSurfAt(WaterShore shore, float2 xz, float time, bool isOcean)
{
    float wavelength = isOcean ? 900.0f : 260.0f;
    float period = isOcean ? 7.0f : 3.2f;
    // Phase falls toward the shore as time goes on, so crests run in; for ocean water, mix in a mild
    // open-sea wind bias (135 deg) so shore swells refract naturally instead of forming rigid rings.
    float2 oceanWindDir = float2(-0.70710678f, 0.70710678f);
    float refractedDistance = isOcean ? (shore.distance - dot(xz, oceanWindDir) * 0.28f) : shore.distance;
    float stagger = WaterFoamNoise(xz / 2600.0f + 3.1f) * 0.9f + WaterFoamNoise(xz / 700.0f - 5.7f) * 0.18f;
    float phase = refractedDistance / wavelength + time / period + stagger;
    float waveIndex = floor(phase);

    WaterSurf surf;
    surf.cycle = phase - waveIndex;
    surf.age = surf.cycle * period;
    float waveSet = 0.5f + 0.5f * sin(waveIndex * 1.3f);   // sets of bigger and smaller waves
    surf.strength = lerp(0.5f, 1.0f, saturate(WaterFoamHash(int2((int)waveIndex, 17)).x * 0.6f + waveSet * 0.4f));

    float breakDepth = (isOcean ? 170.0f : 28.0f) * lerp(0.75f, 1.15f, surf.strength);
    surf.breaking = 1.0f - smoothstep(breakDepth * 0.8f, breakDepth, shore.depth);
    surf.nearBreak = smoothstep(breakDepth * 1.65f, breakDepth, shore.depth) * (1.0f - surf.breaking);

    // The bore pushes the water up the shore quickly; the backwash drains it smoothly without coordinate distortion
    float push = smoothstep(0.0f, 0.28f, surf.cycle) - smoothstep(0.28f, 1.0f, surf.cycle);
    surf.carried = (isOcean ? 140.0f : 28.0f) * surf.strength * surf.breaking * push * shore.coherence;
    surf.stretch = 1.0f;

    // Swell: crest at cycle 0, a gentle back and a steep shoreward face. It grows in the shallows and flattens once
    // broken; its set modulation is smooth in the phase, so the slope has no seam where the wave index changes.
    float swellSet = 0.72f + 0.28f * sin(phase * 1.18f + 1.0f);
    // Stufenlos gerundeter Wellenkamm: Die steile Front rundet sich zum Kamm hin sanft ab,
    // der sanfte Ruecken schliesst tangential bei Steigung 0 an.
    // Dadurch entfaellt der Normalensprung an cycle=0 / 1 vollstaendig (kein harter dunkler Streifen).
    float faceWeight = smoothstep(0.82f, 0.95f, surf.cycle) * (1.0f - smoothstep(0.97f, 1.0f, surf.cycle));
    float backWeight = smoothstep(0.0f, 0.06f, surf.cycle) * saturate(1.0f - surf.cycle / 0.55f);
    float heightPerCycle = -2.0f * backWeight / 0.55f + 2.0f * faceWeight / 0.18f;
    // CRITICAL: Swell only grows in shallow water (< 700 units = 7m). On deep ocean, amplitude == 0!
    float amplitude = isOcean ? 22.0f * swellSet * smoothstep(700.0f, 180.0f, shore.depth) * (1.0f - 0.65f * surf.breaking) : 0.0f;
    float2 swellDir = isOcean ? normalize(shore.seaward - oceanWindDir * 0.28f) : shore.seaward;
    surf.swellSlope = swellDir * (amplitude * heightPerCycle / wavelength * shore.coherence);
    return surf;
}

// Foam amount driven by coastal surf: breaking bore, trail, and swash.
// The static waterline term is completely removed; foam smoothly fades out towards the dry shore edge
// (localDepth < 6 cm), so no narrow foam seam / bathtub ring is formed along the shore edge or around objects.
float WaterSurfFoamAmount(WaterShore shore, WaterSurf surf, float localDepth, float2 xz, float time, bool isOcean, out float aeration)
{
    // Blickwinkelstabile Wassertiefe: shore.depth ist der echte vertikale Weltkoordinaten-Abstand (X,Z)
    // zum Meeresboden, voellig unabhaengig von Kameraneigung oder Blickwinkel.
    // localDepth dient nur als Sicherheits-Fallback, falls shore.depth im offenen Ozean keinen Wert hat.
    float effectiveDepth = (shore.depth < 4000.0f) ? shore.depth : localDepth;

    float breakDepth = (isOcean ? 170.0f : 28.0f) * lerp(0.75f, 1.15f, surf.strength);
    float foamBreaking = 1.0f - smoothstep(breakDepth * 0.8f, breakDepth, effectiveDepth);
    float foamNearBreak = smoothstep(breakDepth * 1.65f, breakDepth, effectiveDepth) * (1.0f - foamBreaking);

    // Organische Schaumfront: Frontlinie mit multi-skalarem Rauschen modulieren, damit natuerliche
    // Schaumzungen und Buchten entstehen und keine mathematisch schnurgerade Abrisskante im Bild steht.
    float frontNoise = (WaterFoamNoise(xz / 240.0f + float2(time * 0.025f, -time * 0.018f)) - 0.5f) * 0.038f
                     + (WaterFoamNoise(xz / 80.0f  - float2(time * 0.040f,  time * 0.030f)) - 0.5f) * 0.016f;
    float frontCycle = surf.cycle + frontNoise * foamBreaking;

    // Weiche, stufenlose Uebergangszone an der Vorderkante:
    // Breiter als 1 Pixel, damit keine Treppung (Aliasing) entsteht.
    float front = smoothstep(0.0f, 0.060f, frontCycle);
    float leadingFeather = smoothstep(0.0f, 0.038f, frontCycle);

    float seamSoftening = smoothstep(0.0f, 0.40f, shore.coherence);
    float bore = front * exp(-surf.age / (isOcean ? 1.4f : 0.9f)) * foamBreaking * surf.strength * lerp(0.40f, 1.0f, seamSoftening);
    float trail = front * exp(-surf.age / (isOcean ? 3.5f : 1.4f)) * foamBreaking * surf.strength * 0.62f;

    // Organische Schaumkrone auf den Wellenkaemmen (nearBreak):
    // Zyklische Kamm-Distanz (0.0 am Scheitelpunkt, stufenlos auslaufend ueber Vorder- und Rueckseite).
    // Dadurch wird der Phasensprung an cycle=0/1 stufenlos ueberbrueckt (keine harte Schnittlinie).
    float crestNoise = (WaterFoamNoise(xz / 180.0f + float2(time * 0.020f, -time * 0.015f)) - 0.5f) * 0.025f
                     + (WaterFoamNoise(xz / 60.0f  - float2(time * 0.035f,  time * 0.025f)) - 0.5f) * 0.012f;
    float crestDist = min(surf.cycle, 1.0f - surf.cycle) + crestNoise;
    float cap = smoothstep(0.065f, 0.010f, crestDist) * foamNearBreak * surf.strength * 0.60f;

    float patches = WaterFoamNoise(xz / 520.0f + time * 0.012f);
    float clumps  = WaterFoamNoise(xz / 140.0f + float2(time * 0.020f, -time * 0.015f));

    // Dynamic wave swash that runs up the beach with breaking waves
    float swash = exp(-surf.age / (isOcean ? 2.0f : 1.6f)) * surf.strength * foamBreaking;

    // Blickwinkelstabiler Uferauslauf: shore.distance ist der echte 2D-Weltabstand (cm) zur Strandlinie,
    // kombiniert mit dem Subpixel-Mesh-Schutz (localDepth < 14 cm) gegen harte 3D-Polygon-Schnittkanten.
    float meshEdgeCutProtection = smoothstep(0.0f, 14.0f, localDepth);
    float shoreEdgeFade = smoothstep(0.0f, 35.0f, shore.distance) * meshEdgeCutProtection;

    // Residue foam in shallows: combines persistent shallow foam near any shore with wave swash
    float persistentResidue = (1.0f - smoothstep(0.0f, isOcean ? 75.0f : 25.0f, effectiveDepth)) * lerp(0.20f, 0.45f, patches);
    float residue = persistentResidue * (0.40f + 0.60f * swash);

    // Foam drifting outside the surf zone in loose lines along the shore
    float drift = 0.0f;
    [branch] if (isOcean && shore.distance < 2600.0f)
    {
        float2 lines = xz + shore.seaward * (shore.distance * 2.0f);
        drift = saturate((WaterFoamNoise(lines / 380.0f + float2(time * 0.01f, 0.0f)) - 0.58f) * 3.0f)
              * 0.30f * smoothstep(2600.0f, 600.0f, shore.distance) * (1.0f - foamBreaking) * shore.coherence;
    }

    aeration = saturate(bore * 1.2f + trail * 0.6f) * leadingFeather;
    float loose = (trail + residue + cap + drift) * lerp(0.65f, 1.25f, clumps);
    return saturate(bore * leadingFeather + loose) * shoreEdgeFade;
}

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float2 vTexcoord2 : TEXCOORD1;
    float4 vDiffuse : TEXCOORD2;
    float3 vNormalWS : TEXCOORD4;
    float3 vWorldPosition : TEXCOORD5;
    float4 vPosition : SV_POSITION;
};

struct PS_OUTPUT
{
    float4 color : SV_TARGET0;
    float waterMask : SV_TARGET1;
    float fsr3ReactiveMask : SV_TARGET2;
};

PS_OUTPUT PSMain(PS_INPUT Input)
{
    PS_OUTPUT o;

    // The Z-prepass writes coverage and returns before sampling scene resources.
    if (WM_CoveragePass > 0.5f)
    {
        o.color = 1.0f;
        o.waterMask = 1.0f;
        o.fsr3ReactiveMask = 1.0f;
        return o;
    }

    float2 screenUV = Input.vPosition.xy / RI_ViewportSize;
    // Reuse the GBuffer object exclusion for both water paths.
    float centerObjectMask = SampleWaterObjectMask(screenUV);
    float surfaceViewZ = Input.vTexcoord2.x;
    float rawCenterDepth = LoadWaterSceneDepth(screenUV);
    float centerWorldWaterDepth = ComputeWorldWaterDepth(
        screenUV,
        rawCenterDepth,
        Input.vWorldPosition);
    float sceneViewZ = LinearizeWaterDepth(rawCenterDepth);
    float viewRayScale = clamp(abs(Input.vTexcoord2.y) / max(abs(surfaceViewZ), 1), 1, 8);
    float waterThickness = clamp(max(sceneViewZ - surfaceViewZ, 0) * viewRayScale, 0, 6000);
    float shoreD = max(fwidth(waterThickness), 1);
    float waterWorldFootprint = max(fwidth(Input.vWorldPosition.x), fwidth(Input.vWorldPosition.z));
    float shoreEnd = clamp(max(65.0f, shoreD * 1.25f), 65, 160);
    float shoreVisibility = SmootherStep01(saturate((waterThickness - 1) / max(shoreEnd - 1, 1)));

    float3 viewDirection = normalize(Input.vWorldPosition - RI_CameraPosition);
    float waterViewDistance = abs(Input.vTexcoord2.y);
    // Cubemap protection decreasing steadily from 100% at 0m to 0% at 250m (25000 units),
    // with one shared transition for Oceanwater and Legacy water.
    float farEnvironmentFallbackBlend = SmootherStep01(saturate(
        waterViewDistance / 25000.0f));
    float cameraBelowSurface = step(0.5f, WM_CameraUnderwater) * step(0.5f, WM_IsOceanWater);
    float waterTopSide = 1.0f - cameraBelowSurface;
    float waterRainTopSide = 1.0f - step(0.5f, WM_CameraUnderwater);
    float ssrEnabled = step(0.5f, AC_EnableSSR);
    float rainAmount = saturate(AC_RainFXWeight) * (1 - step(0.5f, WM_DisableRainEffects));
    float nightAmount = saturate((-AC_LightPos.y + 0.12f) * 2.2f);
    float ssrStrength = max(0, AC_SSRStrength) * ssrEnabled;
    float cubeStrength = lerp(0.34f, max(0.30f, saturate(ssrStrength * 0.82f)), ssrEnabled) * waterTopSide;

    float waterfallSurfaceMask = step(0.5f, WM_IsWaterfall);
    float steepWaterSsrFactor = 1.0f - waterfallSurfaceMask;

    float waterReflectionSuppress = lerp(0.12f, 1.0f, steepWaterSsrFactor);
    ssrStrength *= lerp(0.45f, 1.0f, steepWaterSsrFactor);
    cubeStrength *= lerp(0.70f, 1.0f, steepWaterSsrFactor);
    // Legacy water keeps the global reflection response. Ocean water applies
    // its own response inside the ocean branch below.
    float waterReflectionStrength = max(cubeStrength, ssrStrength);

    float waterGeometryUp = abs(normalize(Input.vNormalWS).y);
    const float waterRainRingOffCos = 0.93969262f;
    const float waterRainRingFullCos = 0.98480775f;
    float horizontalWaterRainMask = smoothstep(
        waterRainRingOffCos,
        waterRainRingFullCos,
        waterGeometryUp) * (1.0f - waterfallSurfaceMask);

    float liquidRainAmount = min(rainAmount, saturate(AC_Pad12)) * step(0.001f, AC_SceneWettness);
    float2 waterRainNormalDistortion = CalculateWaterRainNormalDistortion(
        Input.vWorldPosition,
        liquidRainAmount,
        horizontalWaterRainMask,
        waterRainTopSide,
        waterViewDistance);
    float actorWakeMask = 0.0f;
    // This shader is already executing for a water-surface pixel. Reusing the
    // rain ring's near-horizontal normal gate here can discard the actor wake
    // on ocean meshes whose geometric normal is intentionally animated or
    // only approximately vertical. Keep the wake on the visible water
    // surface; its camera-side visibility is handled independently below.
    float2 actorWakeDistortion = CalculateWaterActorDisplacement(
        Input.vWorldPosition.xz,
        steepWaterSsrFactor,
        actorWakeMask);
    // Preserve the wake in both Cubemap and SSR composition. Night remains
    // restrained, but no longer suppresses the normal disturbance.
    waterRainNormalDistortion += actorWakeDistortion
        * lerp( 1.0f, 0.94f, nightAmount );

    bool ssrActive = ssrStrength > 0.0001f;

    float2 wtBase = Input.vWorldPosition.xz / 1000.0f;
    const float oceanMask = step(0.5f, WM_IsOceanWater);
    // Slope-driven river flow for legacy inland water (e.g. Valley of Mines main river):
    // advects distortion downhill along the mesh gradient without rotating world-space UVs.
    float3 legacyGeomNormalWS = normalize(Input.vNormalWS);
    float2 riverSlopeXZ = legacyGeomNormalWS.xz;
    float riverSlopeLen = length(riverSlopeXZ);
    float riverSlopeFactor = smoothstep(0.03f, 0.22f, riverSlopeLen) * (1.0f - waterfallSurfaceMask) * (1.0f - oceanMask) * step(0.5f, WM_AnimateWater);
    float2 riverFlowDir = riverSlopeLen > 0.001f ? (riverSlopeXZ / riverSlopeLen) : float2(0.0f, 1.0f);
    float2 riverFlowWorldOffset = riverFlowDir * (RI_Time * lerp(120.0f, 260.0f, riverSlopeFactor));
    // Ocean water uses a stable world-space orientation; other types keep their mapping.
    float2 oceanCoordinates = float2(wtBase.y, -wtBase.x);
    float2 distortionCoordinates = lerp(wtBase, oceanCoordinates, oceanMask);
    float distortionTime = RI_Time * lerp(1.0f, -1.0f, oceanMask);
    float3 ds = TX_Distortion.Sample(SS_Linear, distortionCoordinates * DIST_SMALL_SCALE + distortionTime * DIST_SMALL_SPEED).xyz * 2 - 1;
    ds += TX_Distortion.Sample(SS_Linear, distortionCoordinates * float2(-1, 0.7f) * DIST_SMALL_SCALE + distortionTime * DIST_SMALL_SPEED * 2).xyz * 2 - 1;
    ds *= 0.5f;
    float3 db = TX_Distortion.Sample(SS_Linear, distortionCoordinates * DIST_BIG_SCALE + distortionTime * DIST_BIG_SPEED).xyz * 2 - 1;
    db += TX_Distortion.Sample(SS_Linear, distortionCoordinates * float2(-1, 0.7f) * DIST_BIG_SCALE + distortionTime * DIST_BIG_SPEED * 1.2f).xyz * 2 - 1;
    db *= 0.5f;
    [branch] if (riverSlopeFactor > 0.005f)
    {
        float2 wtFlowBase = (Input.vWorldPosition.xz - riverFlowWorldOffset) / 1000.0f;
        float3 dsFlow = TX_Distortion.Sample(SS_Linear, wtFlowBase * (DIST_SMALL_SCALE * 1.15f)).xyz * 2 - 1;
        dsFlow += TX_Distortion.Sample(SS_Linear, wtFlowBase * (DIST_SMALL_SCALE * 1.65f) - riverFlowDir * (RI_Time * 0.015f) + float2(0.37f, 0.61f)).xyz * 2 - 1;
        dsFlow *= 0.5f;
        float3 dbFlow = TX_Distortion.Sample(SS_Linear, wtFlowBase * (DIST_BIG_SCALE * 1.10f)).xyz * 2 - 1;
        ds = lerp(ds, dsFlow, riverSlopeFactor * 0.85f);
        db = lerp(db, dbFlow, riverSlopeFactor * 0.75f);
    }

    // Calm the high-frequency normal field with distance. Ocean water needs a
    // stronger far-field smoothing than small inland surfaces, otherwise the
    // repeated distortion texture turns into a noisy, stippled pattern.
    float farScale = lerp(1.0f, 0.58f, SmootherStep01(saturate((waterViewDistance - 14000.0f) / 38000.0f)));
    float oceanDistanceFade = SmootherStep01(saturate((waterViewDistance - 6500.0f) / 30000.0f));
    // Standard ocean is calmer in the middle and far field.
    float oceanFarLimit = 0.24f;
    float oceanFarScale = lerp(1.0f, oceanFarLimit, oceanDistanceFade);
    farScale = lerp(farScale, oceanFarScale, oceanMask);
    float waveScale = farScale * lerp(1.0f, 1.08f, rainAmount);
    // Suppress the repeated high-frequency normal pattern with distance across all
    // ocean surfaces. This removes the dark pepper-like reflection pattern and aligns
    // ADDONWORLD wave behavior 1:1 with standard ocean water.
    float oceanDetailDistance = SmootherStep01(saturate(
        (waterViewDistance - 2200.0f) / 18500.0f));
    float smallWaveScale = waveScale * lerp(
        1.0f,
        0.08f,
        oceanMask * oceanDetailDistance);
    float bigWaveScale = waveScale * lerp(
        1.0f,
        0.46f,
        oceanMask * oceanDetailDistance);
    float standardOceanNormalFlatten = oceanMask * oceanDetailDistance;
    float oceanNormalVerticalScale = lerp(10.0f, 18.0f, standardOceanNormalFlatten);
    float refrFade = SmootherStep01(saturate((waterThickness - 12) / 98));
    float oceanRefractionEdgeFade = smoothstep(0.0f, 0.060f, 1.0f - screenUV.y);
    float refractionEdgeFade = lerp(1.0f, oceanRefractionEdgeFade, step(0.5f, WM_IsOceanWater) * waterTopSide);
    float2 distUV = saturate(screenUV
        + ((ds.xy * smallWaveScale + db.xy * bigWaveScale) * DIST_SMALL_AMOUNT
            + actorWakeDistortion * 0.011f) * shoreVisibility * refrFade * refractionEdgeFade);
    float3 diffuse = TX_Diffuse.Sample(
        SS_Linear,
        Input.vTexcoord + ds.xy * DIST_SMALL_AMOUNT * 0.5f * smallWaveScale).rgb;

    float rawDepth = LoadWaterSceneDepth(distUV);
    float depth = LinearizeWaterDepth(rawDepth);
    distUV = saturate(CleanRefraction(distUV, screenUV, depth));
    distUV = KeepWaterRefractionOffObjects(
        distUV, screenUV, centerObjectMask, sceneViewZ, surfaceViewZ);
    rawDepth = LoadWaterSceneDepth(distUV);
    depth = LinearizeWaterDepth(rawDepth);

    float refrValid = step(0.000001f, rawDepth);
    float3 wf = normalize(
        float3(
            db.x * bigWaveScale + waterRainNormalDistortion.x,
            db.z * oceanNormalVerticalScale,
            db.y * bigWaveScale + waterRainNormalDistortion.y));
    float3 ws = normalize(
        float3(
            ds.x * smallWaveScale + waterRainNormalDistortion.x,
            ds.z * oceanNormalVerticalScale,
            ds.y * smallWaveScale + waterRainNormalDistortion.y));

    // Shore surf from the baked ShoreField; its swell tilts the surface in shallow water
    WaterShore coast = (WaterShore)0;
    coast.distance = 30000.0f;
    coast.depth = 5000.0f;
    WaterSurf surf = (WaterSurf)0;
    surf.stretch = 1.0f;
    bool fieldOn = WM_ShoreFieldState > 0.5f;
    bool isOcean = WM_IsOceanWater > 0.5f;
    float3 swell = 0.0f;
    [branch] if (fieldOn && waterTopSide > 0.5f)
    {
        coast = WaterReadShore(Input.vWorldPosition.xz);
        surf = WaterSurfAt(coast, Input.vWorldPosition.xz, RI_Time, isOcean);
        float swellDistanceFade = 1.0f - smoothstep(4500.0f, 9500.0f, waterViewDistance);
        float flatness = smoothstep(0.64278761f, 0.77714596f, abs(normalize(Input.vNormalWS).y));
        swell = float3(-surf.swellSlope.x, 0.0f, -surf.swellSlope.y) * (flatness * swellDistanceFade * (1.0f - riverSlopeFactor));
        wf = normalize(wf / max(wf.y, 0.2f) + swell);
        ws = normalize(ws / max(ws.y, 0.2f) + swell);
    }
    // Compute world-space pixel footprint outside dynamic branch (matches Kirides) so grazing angles pick proper mips.
    float2 oceanFootprintXZ = abs(ddx(Input.vWorldPosition.xz)) + abs(ddy(Input.vWorldPosition.xz));
    float oceanFootprintM = max(max(oceanFootprintXZ.x, oceanFootprintXZ.y) / OceanUnitsPerMetre, 0.02f);
    // Blend FFT ocean waves in open water smoothly into our ShoreField coast surf
    [branch] if (isOcean && OI_Ready > 0.5f && waterTopSide > 0.5f)
    {
        float2 oceanWeights = OceanShoreWeights(coast.depth, coast.distance);
        if (oceanWeights.x > 0.001f || oceanWeights.y > 0.001f)
        {
            OceanSurfaceSample oceanSample = OceanEvaluate(Input.vWorldPosition.xz, oceanFootprintM, oceanWeights, OI_Drift);
            float flatness = smoothstep(0.64278761f, 0.77714596f, abs(normalize(Input.vNormalWS).y));
            float oceanBlend = saturate(max(oceanWeights.x, oceanWeights.y * 0.85f)) * flatness;
            // Stronger, clearly readable wave amplitude up close, keeping natural swell visible in the distance
            // while still protecting against sub-pixel shimmer at grazing angles and coarse FSR 3 footprints.
            float distanceCalm = lerp(1.0f, 0.72f, smoothstep(8000.0f, 35000.0f, waterViewDistance));
            float grazingCalm = lerp(0.58f, 1.0f, smoothstep(0.02f, 0.22f, abs(viewDirection.y)));
            float footprintCalm = 1.0f / (1.0f + max(oceanFootprintM - 0.04f, 0.0f) * 0.65f);
            float stormCloud = saturate((AC_CloudOvercastWeight - 0.30f) / 0.60f) * (1.0f - saturate(AC_SnowWeight));
            float stormBoost = saturate(max(AC_LiquidRainWeight, stormCloud * 0.45f));
            float oceanSlopeGain = lerp(1.80f, 2.05f, stormBoost) * distanceCalm * grazingCalm * footprintCalm;
            float3 fftNormal = normalize(float3(
                -oceanSample.slope.x * oceanSlopeGain + waterRainNormalDistortion.x,
                1.0f,
                -oceanSample.slope.y * oceanSlopeGain + waterRainNormalDistortion.y));
            float3 fftWithSwell = normalize(fftNormal / max(fftNormal.y, 0.25f) + swell);
            wf = normalize(lerp(wf, fftWithSwell, oceanBlend));
            ws = normalize(lerp(ws, fftWithSwell, oceanBlend * 0.80f));
        }
    }
    float3 sceneClean = TX_Scene.Sample(SS_Clamp, screenUV).rgb;
    float3 sceneRefr = TX_Scene.Sample(SS_Clamp, distUV).rgb;
    float ndv = saturate(dot(-viewDirection, wf));
    float reflectFresnel = pow(1.0f - ndv, 3.0f);
    float3 reflRay = reflect(viewDirection, wf);
    float3 reflVec = normalize(float3(reflRay.x, max(reflRay.y, 0.002f), reflRay.z));
    float3 skyNormal = normalize(lerp(wf, float3(0, 1, 0), .46f));
    float3 skyDir = reflect(viewDirection, skyNormal);
    float hemi = max(
        smoothstep(-0.06f, 0.14f, reflRay.y),
        smoothstep(-0.02f, 0.12f, skyDir.y)) * waterTopSide;

    // Blend wave normals into the reflection ray without extra samples.
    float normalSmooth = 0.34f + 0.18f * SmootherStep01(saturate((waterViewDistance - 1500.0f) / 12000.0f));
    // Broad ocean reflections read more naturally than sharp repetitions of
    // the same normal map, especially toward the horizon.
    float oceanDistanceSmoothAmount = 0.21f;
    float oceanDistanceSmooth = oceanDistanceSmoothAmount
        * SmootherStep01(saturate((waterViewDistance - 3500.0f) / 24000.0f));
    normalSmooth = saturate(normalSmooth + oceanMask * oceanDistanceSmooth);
    float3 geoDir = reflect(viewDirection, normalize(lerp(wf, float3(0, 1, 0), normalSmooth)));
    float3 rawCube = max(TX_ReflectionCube.Sample(SS_Cube, reflVec).rgb, 0);
    float3 cube = PrepareWaterCubeColor(rawCube, nightAmount);
    // Use the prepared cubemap for unstable grazing rays.
    float lowLightReflectionAmount = saturate(max(
        nightAmount,
        saturate((0.28f - AC_LightPos.y) * 2.8f)));
    float grazingFallbackAmount = saturate(
        ssrEnabled * lowLightReflectionAmount * smoothstep(0.12f, 0.78f, reflectFresnel));
    float cubeOnlyReflectionAmount = saturate(
        lerp(0.35f, 1.0f, reflectFresnel) * 0.5f * reflectFresnel)
        * waterReflectionSuppress;
    float3 cubeOnlyReflectionColor = cube * lerp(1.0f, diffuse, 0.6f);
    // Oceanwater should retain broad sky color instead of copying every small
    // diffuse-texture contrast into the reflection. Legacy keeps its original
    // response below.
    float3 oceanCubeOnlyReflectionColor = cube * lerp(1.0f, diffuse, 0.28f);
    // Das Fallback nutzt bei Tag und Nacht die dynamische Himmels-Cubemap (cube).
    // Bei Regen bleibt die Wolkenzeichnung und der Kontrast der Cubemap voll erhalten,
    // statt durch flaechigen Grauschlamm oder leuchtendes Zyan trueb und milchig zu wirken.
    float oceanWeatherCalm = saturate(max(rainAmount, GetRainCloudTransitionWeight() * 0.75f));
    float3 dayRain = cube * lerp(1.0f, 0.80f, oceanWeatherCalm);
    float3 clearNight = cube;
    float nightFogBrightness = lerp(1.0f, max(0.0f, AC_NightFogBrightness), saturate(AC_EnableNightAtmosphere));
    float3 nightFogTone = float3(0.048f, 0.072f, 0.108f) * nightFogBrightness;
    float3 oceanNightRainFallback = cube * lerp(1.0f, 0.92f, rainAmount);

    float3 rainNight =
    WM_IsOceanWater > 0.5f
        ? oceanNightRainFallback
        : float3(0.014f, 0.020f, 0.032f);
    float3 fallback = lerp(lerp(cube, dayRain, rainAmount), lerp(clearNight, rainNight, rainAmount), nightAmount);
    fallback = ApplyHorizonAtmosphereVeil(fallback, skyDir, nightAmount, rainAmount);

    float skyHorizonFade = smoothstep(-0.01f, 0.045f, skyDir.y) * waterTopSide * ssrEnabled;
    float skyOccluded = 0.0f;
    float2 skyUV = screenUV;
    float skyOnScreenWeight = 0.0f;
    float farSkyUnoccluded = 1.0f;

    [branch]
    if (skyHorizonFade > 0.001f)
    {
        // Check foreground/midground terrain occlusion along the reflected sky ray.
        float3 skyPos = Input.vWorldPosition;
        float skyStepSize = 180.0f;

        [unroll]
        for (int k = 0; k < 14; k++)
        {
            skyPos += skyDir * skyStepSize;
            skyStepSize *= 1.42f;
            float4 q = mul(float4(skyPos, 1.0f), RI_ViewProj);
            if (q.w <= 0.001f)
                break;
            q.xyz /= q.w;
            float2 u = q.xy * float2(0.5f, -0.5f) + 0.5f;
            if (any(u < 0.0f) || any(u > 1.0f) || q.z < 0.0f || q.z > 1.0f)
                break;

            float rawSceneDepth = LoadWaterSceneDepth(u);
            if (rawSceneDepth <= 0.000001f)
                break;

            // Foreground NPCs / player standing in water must not block sky reflections
            // around their silhouette and create a dark halo on the water surface.
            if (SampleWaterNpcMask(u) > 0.5f)
                continue;

            float sceneDepth = abs(LinearizeWaterDepth(rawSceneDepth));
            float depthDiff = q.w - sceneDepth;
            if (sceneDepth >= surfaceViewZ - 350.0f && depthDiff > 40.0f)
            {
                skyOccluded = 1.0f;
                break;
            }
        }

        // Project the sky ray smoothly at far sky distance so shallow ocean wave slopes
        // never snap on discrete raymarch step boundaries or finite-range cutoffs.
        float3 farSkyPos = RI_CameraPosition + skyDir * 100000.0f;
        float4 qFar = mul(float4(farSkyPos, 1.0f), RI_ViewProj);
        if (qFar.w > 0.001f)
        {
            float2 farNdc = qFar.xy / qFar.w;
            float farZ = qFar.z / qFar.w;
            float2 farUV = farNdc * float2(0.5f, -0.5f) + 0.5f;
            if (farZ >= 0.0f && farZ <= 1.0f && all(farUV >= 0.0f) && all(farUV <= 1.0f))
            {
                skyUV = farUV;
                float2 edgeDist = min(farUV, 1.0f - farUV);
                skyOnScreenWeight = smoothstep(0.0f, 0.05f, min(edgeDist.x, edgeDist.y));
                float2 farProbeOffset = 2.5f / max(RI_ViewportSize, float2(1.0f, 1.0f));
                float farSkySum =
                    SampleWaterSkyOpen(farUV) * 0.40f
                    + SampleWaterSkyOpen(saturate(farUV + float2( farProbeOffset.x,  farProbeOffset.y))) * 0.15f
                    + SampleWaterSkyOpen(saturate(farUV + float2(-farProbeOffset.x,  farProbeOffset.y))) * 0.15f
                    + SampleWaterSkyOpen(saturate(farUV + float2( farProbeOffset.x, -farProbeOffset.y))) * 0.15f
                    + SampleWaterSkyOpen(saturate(farUV + float2(-farProbeOffset.x, -farProbeOffset.y))) * 0.15f;
                farSkyUnoccluded = farSkySum;
                skyOccluded = max(skyOccluded, (1.0f - farSkySum) * smoothstep(0.04f, 0.18f, skyDir.y));
            }
        }
    }

    float skyClearPath = (1.0f - skyOccluded) * skyHorizonFade;
    float skyValid = skyClearPath * skyOnScreenWeight * farSkyUnoccluded;
    float skyOffscreenValid = skyClearPath * (1.0f - skyOnScreenWeight * farSkyUnoccluded);

    static const float2 cloudOffsets[5] = {
        float2( 0.0f,  0.0f),
        float2( 1.0f,  0.0f),
        float2(-1.0f,  0.0f),
        float2( 0.0f,  1.0f),
        float2( 0.0f, -1.0f)
    };
    static const float cloudWeights[5] = {
        0.36f,
        0.16f, 0.16f, 0.16f, 0.16f
    };

    float3 liveSky = fallback;
    float4 rawClouds = float4(0.0f, 0.0f, 0.0f, 0.0f);
    bool hasValidClouds = false;
    [branch]
    if (skyValid > 0.001f)
    {
        liveSky = ApplyHorizonAtmosphereVeil(
            SampleSkyWithoutCelestialBodies(
                skyUV,
                skyDir,
                fallback),
            skyDir,
            nightAmount,
            rainAmount);
        // Softly compress bright HDR sky/light-shaft spikes in water reflections.
        float liveSkyLuma = dot(max(liveSky, 0.0f), WATER_LUMA_WEIGHTS);
        if (liveSkyLuma > 1.10f)
        {
            float compressedLuma = 1.10f + (liveSkyLuma - 1.10f) / (1.0f + (liveSkyLuma - 1.10f) * 1.40f);
            liveSky *= compressedLuma / liveSkyLuma;
        }

        // Sky-only 5-tap filter skips geometry taps before loading LowClouds so
        // below-horizon terrain never wastes cloud fetches or contaminates reflections.
        float2 cloudOffset = 3.5f / max(RI_ViewportSize, float2(1.0f, 1.0f));
        float4 cloudAccum = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float cloudWeightSum = 0.0f;
        [unroll]
        for (int c = 0; c < 5; ++c)
        {
            float2 tapUV = saturate(skyUV + cloudOffsets[c] * cloudOffset);
            if (LoadWaterSceneDepth(tapUV) <= 0.000001f)
            {
                float4 tapClouds = SampleValidSkyLowCloudsRaw(tapUV);
                if (tapClouds.a >= 0.0f)
                {
                    float w = cloudWeights[c];
                    cloudAccum += max(tapClouds, 0.0f) * w;
                    cloudWeightSum += w;
                }
            }
        }
        if (cloudWeightSum > 0.001f)
        {
            rawClouds = cloudAccum / cloudWeightSum;
            hasValidClouds = true;
        }
    }
    float4 clouds = (skyValid > 0.001f && hasValidClouds)
        ? ResolveLowCloudLayer(rawClouds, liveSky)
        : float4(0.0f, 0.0f, 0.0f, 0.0f);

    float3 liveSkyReflection = max(liveSky * (1.0f - clouds.a) + clouds.rgb, 0.0f);

    float skyMarchWeight = skyValid;
    float3 skyReflection = lerp(fallback, liveSkyReflection, skyMarchWeight);

    float isUpwardSkyRay = smoothstep(-0.04f, 0.24f, geoDir.y);
    // Real screen-space sky is valid anywhere (near and far) if the marched ray hit the sky (skyValid > 0).
    // Off-screen sky fallback (e.g. when camera tilts down towards open water) is allowed whenever
    // the ray stepped into the sky un-occluded by foreground geometry.
    // On ocean water (outdoors), off-screen sky is always available; on legacy water (caves/sewers),
    // it remains gated by farEnvironmentFallbackBlend.
    float offscreenSkyAllowed = skyOffscreenValid * (1.0f - skyOccluded) * lerp(farEnvironmentFallbackBlend, 1.0f, step(0.5f, WM_IsOceanWater));
    float skyAllowed = saturate(skyValid + offscreenSkyAllowed);
    float skyWeight = skyAllowed * hemi * ssrEnabled;

    float3 geometryMissFallback = sceneRefr;
    float nearMissProtection = max(1.0f - farEnvironmentFallbackBlend, skyOccluded);
    float3 openWaterMissFallback = lerp(fallback, geometryMissFallback, nearMissProtection);
    float3 geoColor = lerp(geometryMissFallback, skyReflection, isUpwardSkyRay * skyAllowed);
    float3 geoWorld = Input.vWorldPosition;
    float geoValid = 0.0f;
    float ssrConfidence = 0.0f;
    SSRTraceResult trace = SSRCore_MissResult();

    [branch]
    if (ssrActive)
    {
        float waterSsrDistScale = 1.0f - smoothstep(15000.0f, 60000.0f, waterViewDistance);
        int adaptiveWaterSsrSteps = int(round(lerp(10.0f, 24.0f, waterSsrDistScale)));
        int adaptiveWaterRefineSteps = (waterViewDistance < 25000.0f) ? 5 : 3;
        trace = SSRCore_TraceWorldRayEx(
            TX_Depth, TX_MaterialClass,
            Input.vWorldPosition, geoDir, RI_ViewProj, RI_ViewportSize,
            RI_Projection._43, RI_Projection._33,
            70000.0f, adaptiveWaterSsrSteps, adaptiveWaterRefineSteps, 2.0f, 48.0f, 0.001f, 0.0f, true);

        if (trace.hit > 0.5f && trace.confidence > 0.0f)
        {
            geoValid = 1.0f;
            geoColor = TX_Scene.SampleLevel(SS_Clamp, trace.hitUV, 0).rgb;
            geoWorld = Input.vWorldPosition + geoDir * max(trace.rayDistance, 0.0f);
            ssrConfidence = saturate(trace.confidence);
        }
        else if (trace.edgeOcclusionWeight > 0.001f)
        {
            // Geometry miss where ray went behind foreground occluder (bridge, pier, dock, cliff)
            // Extrude the edge color of that occluding geometry instead of leaking bright sky cubemap.
            float edgeDepth = LoadWaterSceneDepth(trace.edgeHitUV);
            float3 edgeColor = (edgeDepth > 0.000001f) ? TX_Scene.SampleLevel(SS_Clamp, trace.edgeHitUV, 0).rgb : geometryMissFallback;
            float edgeFade = saturate(trace.edgeOcclusionWeight * 1.5f);
            geoColor = lerp(geometryMissFallback, edgeColor, edgeFade);
        }
        else
        {
            // Continuous transition between open-water miss fallback and upward sky reflection across gentle waves.
            geoColor = lerp(openWaterMissFallback, skyReflection, isUpwardSkyRay * skyAllowed);
        }
    }

    float3 processedReflection = max(geoColor, 0.0f);
    float rainVis = 1.0f;
    if (geoValid > .5f)
    {
        // Da TX_Scene vor dem Wasserpass via RenderPostFXComposition bereits den vollstaendigen
        // echten Regennebel und Hoehendunst enthaelt, besitzt die gespiegelte Geometrie (Inseln, Klippen)
        // bereits die exakte, natuerlich dunkle Silhouette. Ein kuenstliches Uebermalen mit einem
        // zweiten Regenschleier entfaellt, wodurch helle und truebe Reflexionen bei Regen verhindert werden.

        // Subtile Tag-Streuung bei klarem Wetter
        processedReflection = lerp(
            processedReflection,
            ApplyAtmosphericScatteringGround(geoWorld, processedReflection),
            (1.0f - rainAmount) * (1.0f - nightAmount) * 0.45f);

        float fog = rainAmount * smoothstep(
            5000.0f,
            22000.0f,
            length(geoWorld - AC_WorldCameraPos));
        rainVis = (1.0f - fog) * (1.0f - fog);
    }

    // Keep the legacy color response; use shared SSR for hit position and confidence.
    const float3 reflectionLumaWeights = WATER_LUMA_WEIGHTS;
    float processedLuma = dot(processedReflection, reflectionLumaWeights);
    processedReflection /= (1.0f + max(0.0f, processedLuma - 6.0f) * .12f);
    processedLuma = dot(processedReflection, reflectionLumaWeights);

    // Increase reflected geometry contrast while keeping night restrained.
    float reflectionContrast = lerp(1.10f, 1.05f, nightAmount);
    processedReflection = max(
        lerp(processedLuma.xxx, processedReflection, reflectionContrast),
        0.0f);
    processedLuma = dot(processedReflection, reflectionLumaWeights);

    // Limit bright daytime highlights without lifting darker structure.
    float daylightReflectionControl = 1.0f - nightAmount;
    float daylightHighlightStart = 0.62f;
    float daylightHighlightExcess = max(
        processedLuma - daylightHighlightStart,
        0.0f);
    float compressedDaylightLuma =
        daylightHighlightStart
        + daylightHighlightExcess
        / (1.0f + daylightHighlightExcess * 1.65f);
    float daylightHighlightScale = min(
        1.0f,
        compressedDaylightLuma / max(processedLuma, 0.0001f));
    processedReflection *= lerp(
        1.0f,
        daylightHighlightScale,
        daylightReflectionControl);
    processedLuma = dot(processedReflection, reflectionLumaWeights);

    float skyConf = saturate(skyWeight * lerp(.90f, .80f, rainAmount) * isUpwardSkyRay);
    float3 skyBack = lerp(fallback, skyReflection, skyConf);

    // Attenuate bright sky cubemap fallback towards water bed when SSR misses near geometry:
    if (ssrActive && geoValid < 0.5f)
    {
        float waterEdgeOcclusion = saturate(trace.edgeOcclusionWeight * 1.6f);
        float nearProtection = max(1.0f - farEnvironmentFallbackBlend, skyOccluded);
        float flatGeometryMiss = (1.0f - isUpwardSkyRay) * nearProtection;
        float nearGeometryMiss = nearProtection * (1.0f - skyAllowed);
        float geometryMissAttenuation = max(waterEdgeOcclusion, max(flatGeometryMiss, nearGeometryMiss));
        skyBack = lerp(skyBack, geometryMissFallback, geometryMissAttenuation * 0.90f);
    }
    float nightCubeDim = lerp(1.0f, 0.14f, grazingFallbackAmount);
    ssrConfidence = geoValid * ssrConfidence;

    float geometryBlocked = max(geoValid, saturate(ssrConfidence * 1.45f));
    float edgeBlocked = saturate(trace.edgeOcclusionWeight * 1.6f);
    float skyPathBlocked = saturate(skyOccluded + (1.0f - skyAllowed));
    float downwardRay = 1.0f - smoothstep(-0.02f, 0.08f, geoDir.y);
    float glintBlock = saturate(geometryBlocked + edgeBlocked + skyPathBlocked + downwardRay);
    float reflectedCloudTransmission = 1.0f - smoothstep(0.08f, 0.88f, saturate(clouds.a));

    float3 finalColor;
    float maskOut;

    if (WM_IsOceanWater > .5f)
    {
        // Clean Oceanwater path. The Legacy branch below remains unchanged.
        float oceanClimate = saturate(WM_OceanClimate);
        float oceanThickness = clamp(
            max(depth - surfaceViewZ, 0.0f) * viewRayScale,
            0.0f,
            6000.0f);
        float oceanDerivative = max(fwidth(oceanThickness), 1.0f);
        float oceanShoreWidth = clamp(
            max(80.0f, oceanDerivative * 1.35f),
            80.0f,
            220.0f);
        float oceanShore = SmootherStep01(saturate(
            (oceanThickness - 2.0f) / max(oceanShoreWidth - 2.0f, 1.0f)));

        // Restore the V0 object/deep-water shoreline protection. Objects and
        // isolated depth discontinuities must not collapse Oceanwater into the
        // soft-shore path, otherwise the surface opens and exposes the floor.
        float oceanSmallWorldGeometryException = 0.0f;
        [branch]
        if (centerWorldWaterDepth < WATER_DEEP_WATER_DEPTH
            && centerObjectMask < 0.5f)
        {
            oceanSmallWorldGeometryException =
                EvaluateSmallWorldGeometryWaterException(
                    Input.vWorldPosition,
                    centerWorldWaterDepth,
                    centerObjectMask);
        }
        float oceanDeepWaterException = step(
            WATER_DEEP_WATER_DEPTH,
            centerWorldWaterDepth);
        float oceanShoreException = max(
            max(centerObjectMask, oceanSmallWorldGeometryException),
            oceanDeepWaterException);
        oceanShore = lerp(oceanShore, 1.0f, oceanShoreException);

        // Baltic standard water is cool, blue-green and moderately turbid.
        // ADDONWORLD uses a warm, clear tropical emerald-turquoise profile.
        float3 oceanAbsorption = lerp(
            float3(0.00260f, 0.00142f, 0.00100f),
            float3(0.00215f, 0.00092f, 0.00072f),
            oceanClimate);
        float3 oceanScatterDay = lerp(
            float3(0.056f, 0.104f, 0.108f),
            float3(0.038f, 0.158f, 0.136f),
            oceanClimate);
        // In rain, the water body retains a deep, moody oceanic slate-teal profile
        // instead of collapsing into a chalky, muddy grey soup.
        float3 oceanScatterRain = lerp(
            float3(0.028f, 0.058f, 0.072f),
            float3(0.022f, 0.078f, 0.082f),
            oceanClimate);
        float3 oceanScatterNight = lerp(
            float3(0.006f, 0.014f, 0.027f),
            float3(0.006f, 0.018f, 0.029f),
            oceanClimate);
        float3 oceanScatter = lerp(
            lerp(oceanScatterDay, oceanScatterRain, rainAmount),
            oceanScatterNight,
            nightAmount);
        // Preserve the established V0 underwater optical-depth formula 1:1.
        float underThick = clamp(abs(depth - surfaceViewZ) * .35f, 0, 1400);
        float optical = lerp(oceanThickness, underThick, cameraBelowSurface);
        float3 oceanTransmission = exp(-oceanAbsorption * optical);
        float3 oceanVolume = sceneRefr * oceanTransmission
            + oceanScatter * (1.0f - oceanTransmission);
        oceanVolume = lerp(sceneClean, oceanVolume, oceanShore);

        // Preserve the established V0 underwater sky/geometry selection 1:1.
        // When the underwater effect is active and no scene depth blocks the
        // view, the complete rendered sky remains visible through the surface,
        // including clouds, sun and moon contained in TX_Scene/TX_LowClouds.
        float underSky = cameraBelowSurface * (1 - refrValid);
        float3 underComposedSky = sceneRefr;
        [branch]
        if (underSky > 0.001f)
        {
            float4 underClouds = SampleValidLowCloudLayer(distUV, sceneRefr);
            underComposedSky = sceneRefr * (1 - underClouds.a) + underClouds.rgb;
            oceanVolume = lerp(oceanVolume, underComposedSky, underSky);
        }
        float underGeometry = cameraBelowSurface * refrValid;
        oceanVolume = lerp(
            oceanVolume,
            lerp(sceneRefr, oceanVolume, .32f),
            underGeometry);

        // Use the same stable SSR inputs as Legacy water. Geometry confidence
        // is permissive nearby and fades only in the extreme distance.
        float oceanNearConfidence = smoothstep(0.045f, 0.30f, geoValid * ssrConfidence);
        float oceanGeometryDistanceFade = 1.0f - SmootherStep01(saturate(
            (waterViewDistance - 50000.0f) / 25000.0f));
        float oceanGeometryCoverage = oceanNearConfidence
            * oceanGeometryDistanceFade
            * waterReflectionSuppress
            * ssrEnabled;

        // Preserve V0 behavior nearby: valid geometry and live sky may reflect,
        // but a missing screen-space source does not immediately inject the
        // cubemap fallback where nearby boats or docks should remain occluded.
        float oceanSkyAvailability = saturate(skyWeight);

        float oceanSkyWeight = (1.0f - oceanGeometryCoverage)
            * oceanSkyAvailability;
        float oceanUncoveredWeight = 1.0f - saturate(
            oceanGeometryCoverage + oceanSkyWeight);
        float oceanCubeFallbackWeight = oceanUncoveredWeight
            * farEnvironmentFallbackBlend;
        float oceanEnvironmentWeight = oceanSkyWeight
            + oceanCubeFallbackWeight;
        float oceanFarSkyAssist = SmootherStep01(saturate(
            (waterViewDistance - 23000.0f) / 26000.0f))
            * smoothstep(0.12f, 0.68f, reflectFresnel)
            * waterTopSide
            * ssrEnabled;
        oceanSkyWeight = saturate(oceanSkyWeight
            + oceanCubeFallbackWeight * oceanFarSkyAssist
                * oceanSkyAvailability);
        oceanCubeFallbackWeight = max(
            0.0f,
            oceanEnvironmentWeight - oceanSkyWeight);

        float oceanReflectionCoverage = saturate(
            oceanGeometryCoverage
            + oceanSkyWeight
            + oceanCubeFallbackWeight);
        float3 oceanAdaptiveFallbackColor = lerp(
            oceanCubeOnlyReflectionColor,
            fallback,
            saturate(nightAmount + rainAmount * 0.7f));
        float3 oceanReflectionNumerator =
            processedReflection * oceanGeometryCoverage
            + skyReflection * oceanSkyWeight
            + oceanAdaptiveFallbackColor * oceanCubeFallbackWeight;
        float3 oceanReflection = oceanReflectionNumerator
            / max(oceanReflectionCoverage, 0.0001f);
        // Slightly desaturate and water-tint geometry reflections in standard
        // ocean water while preserving natural readability across all ocean surfaces.
        float oceanReflectionLuma = dot(oceanReflection, reflectionLumaWeights);
        oceanReflection = lerp(
            oceanReflection,
            lerp(oceanReflectionLuma.xxx, oceanReflection, 0.76f)
                * float3(0.95f, 1.00f, 1.02f),
            oceanGeometryCoverage * 0.36f);
        float oceanGeometryReadability = oceanGeometryCoverage
            * (1.0f - nightAmount * 0.5f);
        oceanReflection *= lerp(1.0f, 1.08f, oceanGeometryReadability);

        // Fresnel controls strength, while confidence controls only coverage.
        // Smooth sky selection prevents contour bands where wave slopes cross horizon grazing angles.
        float oceanSkySelected = smoothstep(0.0f, 0.35f, oceanSkyAvailability) * (1.0f - oceanGeometryCoverage);
        float oceanRainFresnelLift = saturate(max(rainAmount, GetRainCloudTransitionWeight() * 0.65f)) * (1.0f - nightAmount);
        float oceanBaseFresnel = lerp(
            lerp(0.035f, 0.075f, oceanRainFresnelLift),
            0.94f,
            SmootherStep01(saturate(reflectFresnel)));
        float oceanFresnel = lerp(oceanBaseFresnel, max(oceanBaseFresnel, 0.085f), oceanSkySelected);

        // Nacht-Reflexionsboden fuer Geometrietreffer: Dezent kalibriert (0.20f .. 0.85f),
        // sodass Klippen/Baeume nachts nicht komplett in Schwarz verschwinden, aber dunkle Silhouetten
        // natuerlich dunkel bleiben und niemals als hellgrauer Spiegel blenden.
        float oceanGeometryNightFresnel = lerp(
            oceanBaseFresnel,
            lerp(0.20f, 0.85f, SmootherStep01(saturate(reflectFresnel))),
            nightAmount);
        // Bei Tag und Nacht folgt die Reflexionsstaerke der natuerlichen physikalischen Fresnel-Kurve.
        // Nachts verhindert der kalibrierte Nachtboden das Absaufen von Geometrie.
        // Kuenstliche Mindestreflexions-Klammern bei Tagregen entfallen, sodass das Meer seine tiefe,
        // natuerliche Ozeanfarbe behaelt, nicht zur grauen Suppe wird und an Booten nahtlos anschliesst.
        float effectiveOceanFresnel = lerp(oceanFresnel, oceanGeometryNightFresnel, oceanGeometryCoverage);

        // Fresnel and the water angle control total reflection energy.
        // Coverage above only chooses geometry versus environment color.
        float oceanReflectionAmount = saturate(
            effectiveOceanFresnel
            * max(ssrStrength, 0.0f)
            * oceanShore
            * waterTopSide);
        // Keep more volumetric body in the middle distance and restrain only
        // the extreme live-sky handoff near the horizon.
        float standardMidDistance = SmootherStep01(saturate((waterViewDistance - 5500.0f) / 15000.0f))
            * (1.0f - oceanFarSkyAssist);
        oceanReflectionAmount *= lerp(1.0f, 0.94f, standardMidDistance);
        oceanReflectionAmount *= lerp(
            1.0f,
            0.92f,
            oceanFarSkyAssist);

        float3 oceanSsrFinalColor = lerp(
            oceanVolume,
            oceanReflection,
            oceanReflectionAmount * oceanReflectionCoverage);

        // When F11 Water Reflections is disabled, use the same night-aware
        // cubemap path as Legacy water: cap luminance, desaturate at night and
        // reduce reflection strength while preserving Fresnel and wave angle.
        float oceanCubeFresnelLift = lerp(
            1.16f,
            1.34f,
            SmootherStep01(saturate(reflectFresnel)));
        float oceanCubeOnlyAmount = saturate(
            cubeOnlyReflectionAmount * oceanCubeFresnelLift)
            * oceanShore
            * hemi;
        float3 oceanCubeOnlyColor = lerp(
            oceanVolume,
            oceanCubeOnlyReflectionColor,
            oceanCubeOnlyAmount);
        finalColor = lerp(
            oceanCubeOnlyColor,
            oceanSsrFinalColor,
            ssrEnabled);

        // Both reflection modes converge gently toward the available sky at
        // grazing angles. This reduces the dark horizon seam without changing
        // the mid/near water body or fabricating local object reflections.
        float oceanHorizonFresnel = SmootherStep01(saturate(
            (reflectFresnel - 0.18f) / 0.72f));
        float oceanHorizonDistance = SmootherStep01(saturate(
            (waterViewDistance - 8500.0f) / 28000.0f));
        float oceanHorizonBlend = oceanHorizonFresnel
            * oceanHorizonDistance
            * oceanShore
            * waterTopSide
            * lerp(1.0f, 0.45f, nightAmount)
            * lerp(0.34f, 0.22f, rainAmount);
        float3 oceanHorizonColor = lerp(fallback, skyReflection, skyConf);
        float oceanFinalLuma = max(dot(finalColor, reflectionLumaWeights), 0.0001f);
        float oceanHorizonLuma = max(dot(oceanHorizonColor, reflectionLumaWeights), 0.0001f);
        float oceanHorizonLimit = oceanFinalLuma * 1.55f + 0.035f;
        oceanHorizonColor *= min(1.0f, oceanHorizonLimit / oceanHorizonLuma);
        finalColor = lerp(finalColor, oceanHorizonColor, oceanHorizonBlend);

        float3 smallRefl = reflect(-viewDirection, ws);
        float weather = GetRainSkyVisibility();
        float sunSpot = pow(
            saturate(dot(smallRefl, -AC_LightPos.xyz)),
            500.0f) * 0.5f;
        sunSpot *= ComputeWaterCelestialMask(
            AC_LightPos.xyz,
            AC_SunVisibility,
            12.0f,
            weather,
            glintBlock,
            1.0f,
            sunSpot,
            reflectedCloudTransmission);
        float oceanFallbackGlintDim = lerp(
            1.0f,
            0.25f,
            saturate((1.0f - oceanGeometryCoverage) * grazingFallbackAmount));
        float glintControl = waterReflectionStrength * oceanShore * oceanFallbackGlintDim;
        float3 sunGlint = lerp(float3(1.2, .6, .2), float3(5, 5, 5), AC_LightPos.y)
            * sunSpot * glintControl * 0.82f;
        float sunGlintLuma = dot(sunGlint, WATER_LUMA_WEIGHTS);
        if (sunGlintLuma > 1.5f)
        {
            sunGlint *= (1.5f + (sunGlintLuma - 1.5f) / (1.0f + (sunGlintLuma - 1.5f))) / sunGlintLuma;
        }
        finalColor += sunGlint;
        float3 moonDir = normalize(-AC_MoonPos.xyz);
        float moonSpot = pow(
            saturate(dot(smallRefl, moonDir)),
            420.0f) * 0.15f;
        moonSpot *= ComputeWaterCelestialMask(
            AC_MoonPos.xyz,
            AC_MoonVisibility,
            10.0f,
            weather,
            glintBlock,
            1.0f,
            moonSpot,
            reflectedCloudTransmission);
        float3 moonGlint = float3(.60f, .70f, 1.00f) * moonSpot * glintControl;
        float moonGlintLuma = dot(moonGlint, WATER_LUMA_WEIGHTS);
        if (moonGlintLuma > 1.0f)
        {
            moonGlint *= (1.0f + (moonGlintLuma - 1.0f) / (1.0f + (moonGlintLuma - 1.0f))) / moonGlintLuma;
        }
        finalColor += moonGlint;
        // Preserve regional tint without changing luminance, avoiding harsh neon
        // discoloration in Addonworld by harmonizing post-tint to natural levels.
        float3 effectiveOceanWaterTint = lerp(
            WM_OceanWaterTint,
            float3(0.86f, 1.10f, 1.03f),
            oceanClimate);
        float effectiveOceanTintStrength = lerp(
            saturate(WM_OceanWaterTintStrength),
            0.18f,
            oceanClimate);
        float tintStrength = effectiveOceanTintStrength
            * oceanShore
            * (1.0f - rainAmount * 0.55f)
            * (1.0f - nightAmount * 0.80f);
        float3 tintedOcean = finalColor * effectiveOceanWaterTint;
        float baseLuma = max(dot(finalColor, reflectionLumaWeights), 0.0001f);
        float tintLuma = max(dot(tintedOcean, reflectionLumaWeights), 0.0001f);
        tintedOcean *= baseLuma / tintLuma;
        finalColor = lerp(finalColor, tintedOcean, tintStrength);

        // Keep the V0 underwater sky result authoritative after the new V3 SSR
        // and tint composition. Above-water rendering is unchanged.
        finalColor = lerp(finalColor, underComposedSky, underSky);

        maskOut = lerp(
            0.25f * oceanShore,
            1.0f,
            step(0.5f, WM_DisableRainEffects));
    }
    else
    {
        float legacyShallowDepth = saturate(max(sceneViewZ - surfaceViewZ, 0.0f) * 0.01f);
        float legacyEdgeRefrFade = lerp(smoothstep(0.0f, 10.0f, max(sceneViewZ - surfaceViewZ, 0.0f) * viewRayScale), 1.0f, waterfallSurfaceMask);
        float legacyRefrScale = lerp(1.18f, 1.52f, riverSlopeFactor) * legacyEdgeRefrFade;
        float2 legacyDistUV = saturate(screenUV + (ds.xy * DIST_SMALL_AMOUNT + db.xy * DIST_SMALL_AMOUNT) * legacyRefrScale + actorWakeDistortion * 0.011f);
        float legacyRawDepthRefracted = LoadWaterSceneDepth(legacyDistUV);
        float legacyDepthRefracted = LinearizeWaterDepth(legacyRawDepthRefracted);
        legacyDistUV = saturate(CleanRefraction(legacyDistUV, screenUV, legacyDepthRefracted));
        legacyRawDepthRefracted = LoadWaterSceneDepth(legacyDistUV);
        legacyDepthRefracted = LinearizeWaterDepth(legacyRawDepthRefracted);

        // Reject local depth collapses around partially submerged leaves.
        float legacyRefractedThickness = max(
            legacyDepthRefracted - surfaceViewZ,
            0.0f) * viewRayScale;
        float legacyCenterThickness = max(
            sceneViewZ - surfaceViewZ,
            0.0f) * viewRayScale;
        float legacyDepthCollapse = smoothstep(
            20.0f,
            95.0f,
            legacyCenterThickness - legacyRefractedThickness);
        legacyDepthCollapse *= 1.0f - smoothstep(
            0.0f,
            26.0f,
            legacyRefractedThickness);
        float2 legacyStableDistUV = lerp(
            legacyDistUV,
            screenUV,
            legacyDepthCollapse);
        legacyDistUV = KeepWaterRefractionOffObjects(
            legacyStableDistUV, screenUV, centerObjectMask,
            sceneViewZ, surfaceViewZ);
        legacyRawDepthRefracted = LoadWaterSceneDepth(legacyDistUV);
        legacyDepthRefracted = LinearizeWaterDepth(legacyRawDepthRefracted);
        // Continuous waterfall flow along mesh UVs:
        float2 wfFlowUV = Input.vTexcoord * float2(1.2f, 0.8f) + float2(0.0f, -RI_Time * 0.35f);
        float2 wfFlowDist = (TX_Distortion.Sample(SS_Linear, wfFlowUV).xy * 2.0f - 1.0f) * 0.020f;
        float2 legacyDiffuseUV = Input.vTexcoord + lerp(ds.xy * DIST_SMALL_AMOUNT * 0.5f, wfFlowDist, waterfallSurfaceMask);
        float3 legacyDiffuse = TX_Diffuse.Sample(SS_Linear, legacyDiffuseUV).rgb;
        legacyDiffuse = ApplyAtmosphericScatteringGround(Input.vWorldPosition, legacyDiffuse);
        float legacyDiffuseLuma = dot(legacyDiffuse, WATER_LUMA_WEIGHTS);
        float3 legacyDiffuseRain = lerp(legacyDiffuseLuma.xxx, legacyDiffuse, 0.52f)
            * float3(0.84f, 0.89f, 0.96f);
        legacyDiffuse = lerp(
            legacyDiffuse,
            legacyDiffuseRain,
            rainAmount * (1.0f - waterfallSurfaceMask) * (1.0f - nightAmount * 0.65f));
        float legacyNormalVertical = lerp(10.0f, 7.5f, riverSlopeFactor);
        float3 legacyWavesFres = normalize(
            float3(
                db.x + waterRainNormalDistortion.x,
                db.z * legacyNormalVertical,
                db.y + waterRainNormalDistortion.y));
        float3 legacyWavesSmall = normalize(
            float3(
                ds.x + waterRainNormalDistortion.x,
                ds.z * legacyNormalVertical,
                ds.y + waterRainNormalDistortion.y));
        float legacyFresnel = min(0.5f, saturate(pow(1.0f - saturate(dot(-viewDirection, legacyWavesFres)), 10.0f)));
        float3 legacyScene = TX_Scene.Sample(SS_Clamp, legacyDistUV).rgb;
        float legacyVolumeValid = step(0.000001f, legacyRawDepthRefracted);
        float legacyGeometricDepth = clamp(max(legacyDepthRefracted - surfaceViewZ, 0.0f) * viewRayScale, 0.0f, 6000.0f);
        float legacyVolumeInfluence = SmootherStep01(saturate((legacyGeometricDepth - 18.0f) / 180.0f)) * legacyVolumeValid;
        float legacyOpticalDepth = min(1400.0f, 1400.0f * (1.0f - exp(-legacyGeometricDepth / 1400.0f)));
        float3 legacyAbsorption = lerp(
            float3(0.0020f, 0.00115f, 0.00165f),
            float3(0.0022f, 0.00165f, 0.00150f),
            rainAmount * 0.65f);
        float3 legacyTransmittance = exp(-legacyAbsorption * legacyOpticalDepth);
        float3 legacyScatterBase = lerp(
            float3(0.050f, 0.080f, 0.060f),
            float3(0.032f, 0.044f, 0.048f),
            rainAmount);
        float3 legacyScatter = ApplyAtmosphericScatteringGround(Input.vWorldPosition, legacyScatterBase);
        float3 legacyVolume = legacyScene * legacyTransmittance + legacyScatter * (1.0f - legacyTransmittance);
        legacyScene = lerp(legacyScene, legacyVolume, legacyVolumeInfluence);
        float3 legacySceneClean = TX_Scene.Sample(SS_Clamp, lerp(legacyDistUV, screenUV, pow(1.0f - legacyShallowDepth, 20.0f))).rgb;

        // Harmonize waterfall diffuse color with surrounding legacy river water (subtle tint without heavy green cast):
        float3 riverScatter = float3(legacyScatter.r, legacyScatter.g * 0.82f, legacyScatter.b * 1.05f);
        float3 riverWaterNorm = riverScatter * rsqrt(max(dot(riverScatter, riverScatter), 1e-6f));
        float3 riverWaterTone = lerp(float3(1.0f, 1.0f, 1.0f), riverWaterNorm * 1.15f, 0.50f);
        float3 tintedWaterfallDiffuse = lerp(legacyDiffuse, legacyDiffuse * riverWaterTone, 0.16f);
        legacyDiffuse = lerp(legacyDiffuse, tintedWaterfallDiffuse, waterfallSurfaceMask);
        float waterfallSnow = saturate(AC_SnowWeight);
        float waterfallOvercast = smoothstep(0.0f, 1.0f, saturate(max(max(rainAmount, waterfallSnow), GetRainCloudTransitionWeight())));
        float waterfallDiffuseLuma = dot(legacyDiffuse, WATER_LUMA_WEIGHTS);
        float3 waterfallWeatherTarget = lerp(waterfallDiffuseLuma.xxx, legacyDiffuse, 0.34f)
            * lerp(float3(0.50f, 0.53f, 0.56f), float3(0.56f, 0.59f, 0.63f), waterfallSnow);
        legacyDiffuse = lerp(
            legacyDiffuse,
            waterfallWeatherTarget,
            waterfallSurfaceMask * waterfallOvercast * (1.0f - nightAmount * 0.65f));

        legacyScene = lerp(legacyScene, legacyDiffuse, 0.73f * max(pow(legacyFresnel, 8.0f), 0.5f));
        float legacySsrFresnel = lerp(0.55f, 0.80f, saturate(pow(1.0f - saturate(dot(-viewDirection, legacyWavesFres)), 2.0f)));
        // Legacy reflections use live sky and stable scene geometry; avoid unstable hits.
        float legacyStableGeometryConfidence = smoothstep(
            0.22f,
            0.72f,
            ssrConfidence);
        // Marched sky at full strength; off-screen sky scaled by Fresnel so steep views keep showing the lake bed
        float legacyLiveCoverage = lerp(legacyFresnel, 1.0f, skyMarchWeight) * (skyValid * hemi);
        float legacyFarSkyCoverage = offscreenSkyAllowed * hemi * ssrEnabled;
        float legacySkyAvailability = saturate(max(legacyLiveCoverage, legacyFarSkyCoverage));

        float legacyReflectionCoverage = max(
            legacySkyAvailability,
            legacyStableGeometryConfidence);
        float legacySsrBlend = saturate(
            legacyReflectionCoverage *
            legacySsrFresnel *
            ssrStrength *
            0.86f *
            lerp(0.93f, 1.08f, nightAmount) *
            rainVis *
            waterReflectionSuppress);
        float3 legacyColor = lerp(legacyScene, legacySceneClean, pow(saturate(Input.vTexcoord2.y / 35000.0f), 4.0f));
        float legacySceneLuma = max(dot(legacySceneClean, WATER_LUMA_WEIGHTS), 0.001f);
        float3 legacySceneChroma = legacySceneClean / legacySceneLuma;
        float legacyColorLuma = max(dot(legacyColor, WATER_LUMA_WEIGHTS), 0.001f);
        float3 legacyColorWithSceneHue = legacySceneChroma * legacyColorLuma;
        // Limit the scene-hue mix to the established per-channel range.
        float3 legacyHueDeviationLimit = max(
            abs(legacyColor) * 0.35f,
            float3(0.005f, 0.005f, 0.005f));
        legacyColorWithSceneHue = clamp(
            legacyColorWithSceneHue,
            legacyColor - legacyHueDeviationLimit,
            legacyColor + legacyHueDeviationLimit);
        float legacySubmergedColorMask = step(0.000001f, legacyRawDepthRefracted);
        // Apply the horizontal correction here; steep water applies it after composition.
        legacyColor = lerp(
            legacyColor,
            legacyColorWithSceneHue,
            legacySubmergedColorMask * steepWaterSsrFactor * 0.42f);
        float cleanLegacyDepthRefracted = legacyDepthRefracted;
        float legacyWaterThickness = clamp(
            max(cleanLegacyDepthRefracted - surfaceViewZ, 0.0f) * viewRayScale,
            0.0f,
            6000.0f);
        legacyWaterThickness = lerp(
            legacyWaterThickness,
            clamp(legacyCenterThickness, 0.0f, 6000.0f),
            legacyDepthCollapse);
        float legacyShoreDerivative = max(fwidth(legacyWaterThickness), 1.0f);
        float legacyShoreFadeEnd = clamp(max(65.0f, legacyShoreDerivative * 1.25f), 65.0f, 160.0f);
        float legacyShoreVisibility = SmootherStep01(saturate((legacyWaterThickness - 1.0f) / max(legacyShoreFadeEnd - 1.0f, 1.0f)));
        // On vertical sheets, depth measures wall distance; keep it out of shoreline detection.
        legacyShoreVisibility = lerp(
            legacyShoreVisibility,
            1.0f,
            waterfallSurfaceMask);
        // Use conservative thickness for color and widen the transition on sloped banks.
        float legacyCenterShoreThickness = clamp(legacyCenterThickness, 0.0f, 6000.0f);
        float legacyShoreColorThickness = min(legacyWaterThickness, legacyCenterShoreThickness);
        float legacyShoreColorDerivative = max(fwidth(legacyShoreColorThickness), 1.0f);
        float legacyShoreColorStart = max(22.0f, legacyShoreColorDerivative * 0.18f);
        float legacyShoreColorEnd = clamp(max(260.0f, legacyShoreColorDerivative * 2.85f), 260.0f, 520.0f);
        float legacyShoreColor = SmootherStep01(saturate((legacyShoreColorThickness - legacyShoreColorStart) / max(legacyShoreColorEnd - legacyShoreColorStart, 1.0f)));
        legacyShoreColor = lerp(
            legacyShoreColor,
            1.0f,
            waterfallSurfaceMask);
        // Apply the same shoreline exceptions as Ocean water.
        float legacySmallWorldGeometryException = 0.0f;
        [branch]
        if (centerWorldWaterDepth < WATER_DEEP_WATER_DEPTH
            && centerObjectMask < 0.5f)
        {
            legacySmallWorldGeometryException =
                EvaluateSmallWorldGeometryWaterException(
                    Input.vWorldPosition,
                    centerWorldWaterDepth,
                    centerObjectMask);
        }
        float legacyDeepWaterException = step(
            WATER_DEEP_WATER_DEPTH,
            centerWorldWaterDepth);
        float legacyShoreException = max(
            max(centerObjectMask, legacySmallWorldGeometryException),
            legacyDeepWaterException);
        legacyShoreVisibility = lerp(
            legacyShoreVisibility,
            1.0f,
            legacyShoreException);
        legacyShoreColor = lerp(
            legacyShoreColor,
            1.0f,
            legacyShoreException);
        // Fade legacy reflections and glints broadly; restore volume color deeper in the shore interval.
        float3 legacyNightRelativeColor = lerp(
            legacyColor,
            legacyColor * saturate(sceneClean * 1.10f + 0.34f),
            nightAmount);
        // Use depth for volume and shore transitions, keeping the surface layer in deeper water.
        legacyColor = lerp(
            legacySceneClean,
            legacyNightRelativeColor,
            legacyShoreColor);
        float3 legacyReflectVectorSmall = reflect(-viewDirection, legacyWavesSmall);
        float weatherLightVisibility = GetRainSkyVisibility();
        float sunSpot = pow(saturate(dot(legacyReflectVectorSmall, -AC_LightPos.xyz)), 500.0f) * 0.5f;
        sunSpot *= ComputeWaterCelestialMask(
            AC_LightPos.xyz,
            AC_SunVisibility,
            12.0f,
            weatherLightVisibility,
            glintBlock,
            legacyShoreVisibility,
            sunSpot,
            reflectedCloudTransmission);
        float3 legacySunGlint = lerp(float3(1.2f, 0.6f, 0.2f), float3(5.0f, 5.0f, 5.0f), AC_LightPos.y) * sunSpot;
        float legacySunLuma = dot(legacySunGlint, WATER_LUMA_WEIGHTS);
        if (legacySunLuma > 1.5f)
        {
            legacySunGlint *= (1.5f + (legacySunLuma - 1.5f) / (1.0f + (legacySunLuma - 1.5f))) / legacySunLuma;
        }
        legacyColor += legacySunGlint;
        float moonSpot = pow(saturate(dot(legacyReflectVectorSmall, normalize(-AC_MoonPos.xyz))), 360.0f) * 0.22f;
        moonSpot *= ComputeWaterCelestialMask(
            AC_MoonPos.xyz,
            AC_MoonVisibility,
            10.0f,
            weatherLightVisibility,
            glintBlock,
            legacyShoreVisibility,
            moonSpot,
            reflectedCloudTransmission);
        float3 legacyMoonGlint = float3(0.667f, 0.759f, 1.15f) * moonSpot;
        float legacyMoonLuma = dot(legacyMoonGlint, WATER_LUMA_WEIGHTS);
        if (legacyMoonLuma > 1.0f)
        {
            legacyMoonGlint *= (1.0f + (legacyMoonLuma - 1.0f) / (1.0f + (legacyMoonLuma - 1.0f))) / legacyMoonLuma;
        }
        legacyColor += legacyMoonGlint;
        // Increase reflected color separation without raising average luminance.
        float legacySkyAvailable =
            (1.0f - legacyStableGeometryConfidence)
            * legacySkyAvailability;
        // Suppress cubemap fallback in the near field, matching Ocean water behavior.
        // Valid screen-space geometry and live sky reflect nearby; cubemap takes over only in the far field.
        float legacyCubeFallback =
            (1.0f - saturate(
                legacyStableGeometryConfidence + legacySkyAvailable))
            * farEnvironmentFallbackBlend;
        float legacyBaseLuma = max(dot(
            legacyColor,
            WATER_LUMA_WEIGHTS), .0001f);
        float legacyCubeLumaLimit =
            legacyBaseLuma * lerp(1.30f, 1.12f, nightAmount)
            + lerp(.015f, .004f, nightAmount);
        float3 legacyLimitedCube =
            WaterLimitLuma(fallback, legacyCubeLumaLimit);
        float legacyLimitedCubeLuma = dot(
            legacyLimitedCube,
            WATER_LUMA_WEIGHTS);
        float3 legacyDesaturatedCube = lerp(
            legacyLimitedCubeLuma.xxx,
            legacyLimitedCube,
            .38f) * nightCubeDim;
        float legacyCubeStructureWeight = lerp(
            .28f,
            .72f,
            1.0f - ssrEnabled);
        float3 legacyHybridFallback = lerp(
            legacyColor,
            legacyDesaturatedCube,
            legacyCubeStructureWeight);
        float3 legacySceneReflection =
            processedReflection * legacyStableGeometryConfidence
            + skyReflection * legacySkyAvailable
            + legacyHybridFallback * legacyCubeFallback;
        float legacyReflectionLuma = dot(
            legacySceneReflection,
            WATER_LUMA_WEIGHTS);
        float legacyDefinitionStrength =
            legacyStableGeometryConfidence *
            lerp(0.10f, 0.06f, nightAmount);
        float3 legacyDefinedReflection = max(
            lerp(
                legacyReflectionLuma.xxx,
                legacySceneReflection,
                1.0f + legacyDefinitionStrength),
            0.0f);
        float3 legacyNearSsrFinalColor = lerp(
            legacyColor,
            legacyDefinedReflection,
            legacySsrBlend * legacyShoreVisibility);
        float legacyFarGeometryWeight = legacyStableGeometryConfidence
            * ssrEnabled;
        float legacyFarSkyWeight = (1.0f - legacyFarGeometryWeight)
            * legacySkyAvailability;
        float legacyFarUncoveredWeight = 1.0f - saturate(
            legacyFarGeometryWeight + legacyFarSkyWeight);
        float legacyFarCubeWeight = legacyFarUncoveredWeight
            * farEnvironmentFallbackBlend;
        float legacyFarCoverage = saturate(
            legacyFarGeometryWeight
            + legacyFarSkyWeight
            + legacyFarCubeWeight);
        float3 legacyFarReflection = (
            processedReflection * legacyFarGeometryWeight
            + skyReflection * legacyFarSkyWeight
            + cubeOnlyReflectionColor * legacyFarCubeWeight)
            / max(legacyFarCoverage, 0.0001f);
        float legacyFarReflectionAmount = saturate(
            legacySsrFresnel
            * ssrStrength
            * 0.86f
            * rainVis
            * waterReflectionSuppress
            * legacyShoreVisibility);
        float3 legacyFarSsrFinalColor = lerp(
            legacyColor,
            legacyFarReflection,
            legacyFarReflectionAmount * legacyFarCoverage);
        float3 legacySsrFinalColor = lerp(
            legacyNearSsrFinalColor,
            legacyFarSsrFinalColor,
            farEnvironmentFallbackBlend);
        float legacyCubeOnlyAmount = cubeOnlyReflectionAmount
            * legacyShoreVisibility
            * hemi;
        float3 legacyCubeOnlyColor = lerp(
            legacyColor,
            cubeOnlyReflectionColor,
            legacyCubeOnlyAmount);
        float3 legacyFinalColor = lerp(legacyCubeOnlyColor, legacySsrFinalColor, ssrEnabled);

        // Apply the bounded scene-hue transfer after reflection and fallback composition.
        float legacyWaterfallColorLuma = max(dot(
            legacyFinalColor,
            WATER_LUMA_WEIGHTS), 0.001f);
        float3 legacyWaterfallColorWithSceneHue =
            legacySceneChroma * legacyWaterfallColorLuma;
        float3 legacyWaterfallHueDeviationLimit = max(
            abs(legacyFinalColor) * 0.35f,
            float3(0.005f, 0.005f, 0.005f));
        legacyWaterfallColorWithSceneHue = clamp(
            legacyWaterfallColorWithSceneHue,
            legacyFinalColor - legacyWaterfallHueDeviationLimit,
            legacyFinalColor + legacyWaterfallHueDeviationLimit);
        legacyFinalColor = lerp(
            legacyFinalColor,
            legacyWaterfallColorWithSceneHue,
            // Limit steep-water transfer when the sampled wall changes sides.
            legacySubmergedColorMask * waterfallSurfaceMask * 0.14f);

        // Match the proven Oceanwater underwater sky behavior for Legacy water.
        // When the camera is underwater and no geometry blocks the refracted
        // view, preserve the rendered sky and resolve the dynamic low-cloud
        // layer instead of leaving only the static underwater surface color.
        float legacyCameraBelowSurface = step(0.5f, WM_CameraUnderwater);
        float legacyUnderwaterSky = legacyCameraBelowSurface
            * (1.0f - legacyVolumeValid);
        [branch]
        if (legacyUnderwaterSky > 0.001f)
        {
            float4 legacyUnderClouds = SampleValidLowCloudLayer(legacyDistUV, legacyScene);
            float3 legacyUnderComposedSky =
                legacyScene * (1.0f - legacyUnderClouds.a)
                + legacyUnderClouds.rgb;
            legacyFinalColor = lerp(
                legacyFinalColor,
                legacyUnderComposedSky,
                legacyUnderwaterSky);
        }

        // High-detail lace foam on sloped river rapids (shares WaterFoamCover with ocean surf, gated by WM_AnimateWater)
        float rapidsFade = (1.0f - smoothstep(2800.0f, 6500.0f, waterViewDistance)) * smoothstep(0.0f, 14.0f, legacyWaterThickness);
        [branch] if (riverSlopeFactor > 0.02f && waterTopSide > 0.5f && rapidsFade > 0.001f)
        {
            float2 rapidsPosXZ = Input.vWorldPosition.xz - riverFlowWorldOffset + ds.xy * 12.0f;
            float rapidsPatchMask = WaterFoamNoise(rapidsPosXZ / 380.0f + 7.3f);
            float rapidsAmount = riverSlopeFactor * smoothstep(0.28f, 0.78f, rapidsPatchMask) * 0.58f * rapidsFade;
            [branch] if (rapidsAmount > 0.005f)
            {
                WaterFoamSample rapidsFoam = WaterFoamCover(rapidsPosXZ, rapidsAmount, RI_Time, waterWorldFootprint, false);
                float3 rapidsNormal = normalize(float3(-rapidsFoam.slope.x * WATER_FOAM_BUMP, 1.0f, -rapidsFoam.slope.y * WATER_FOAM_BUMP));
                float3 sunDir = normalize(AC_LightPos.xyz);
                float rapidsRelief = lerp(WaterFoamRelief(rapidsNormal, sunDir), WaterFoamRelief(rapidsNormal, -sunDir), nightAmount);
                rapidsRelief = lerp(1.0f, rapidsRelief, lerp(0.9f, 0.35f, rainAmount));
                float3 riverHue = min(legacyFinalColor / max(dot(legacyFinalColor, WATER_LUMA_WEIGHTS), 0.02f), 2.0f);
                float3 rapidsBody = lerp(lerp(1.0f, riverHue, 0.35f) * 0.80f, lerp(1.0f, riverHue, 0.12f), rapidsFoam.thickness);
                float rapidsSnow = saturate(AC_SnowWeight);
                float rapidsOvercast = smoothstep(0.0f, 1.0f, saturate(max(max(rainAmount, rapidsSnow), GetRainCloudTransitionWeight())));
                float3 rapidsSunTint = lerp(float3(1.0f, 0.80f, 0.62f), float3(1.0f, 1.0f, 1.0f), max(saturate(AC_LightPos.y * 3.0f), rapidsOvercast));
                float3 dayRapids = ApplyAtmosphericScatteringGround(Input.vWorldPosition, WATER_FOAM_ALBEDO * rapidsSunTint * lerp(0.58f, 1.0f, saturate(AC_LightPos.y * 2.0f)));
                float3 rapidsOvercastTint = lerp(float3(0.52f, 0.54f, 0.56f), float3(0.60f, 0.63f, 0.67f), rapidsSnow);
                dayRapids = lerp(dayRapids, dot(dayRapids, WATER_LUMA_WEIGHTS).xxx * rapidsOvercastTint, rapidsOvercast);
                float3 nightRapids = WATER_FOAM_ALBEDO * (float3(0.035f, 0.045f, 0.07f) + cube * 0.12f);
                float3 rapidsLight = lerp(dayRapids, nightRapids, nightAmount);
                float rapidsSparkle = pow(saturate(dot(reflect(viewDirection, rapidsNormal), sunDir)), 60.0f) * 0.18f * saturate(AC_LightPos.y * 3.0f) * rapidsFoam.thickness * (1.0f - rapidsOvercast);
                float3 rapidsColor = rapidsLight * rapidsRelief * rapidsBody + rapidsSparkle;

                legacyFinalColor *= 1.0f - rapidsFoam.rim * 0.12f * rapidsFade;
                legacyFinalColor = lerp(legacyFinalColor, rapidsColor, rapidsFoam.opacity * rapidsFade);
            }
        }

        finalColor = legacyFinalColor;
        maskOut = lerp(0.25f, 1.0f, step(0.5f, WM_DisableRainEffects));
    }

    // Procedural shore foam (Brandungsschaum), coupled directly to Animate Water and Ocean Water
    [branch] if (WM_AnimateWater > 0.5f && WM_IsOceanWater > 0.5f && waterTopSide > 0.5f)
    {
        // Foam physically only forms on horizontal water surfaces:
        // Submerged objects (rays, fish, seabed rocks) must NOT suppress surface foam.
        // Foreground actors sticking out of the water are restored cleanly at the end of PSMain.
        float legacyBeachFactor = fieldOn ? 1.0f : (1.0f - smoothstep(10.0f, 38.0f, shoreD));
        float foamFade = (1.0f - smoothstep(WATER_FOAM_FADE_DISTANCE * 0.55f, WATER_FOAM_FADE_DISTANCE, waterViewDistance))
            * smoothstep(0.60f, 0.78f, waterGeometryUp) * legacyBeachFactor;

        // Physical per-pixel water depth from the GBuffer depth buffer:
        // Follows the real irregular terrain smoothly without coarse grid drop-offs or premature cutoffs.
        float localDepth = (centerWorldWaterDepth > 0.001f && centerWorldWaterDepth < 5000.0f) ? centerWorldWaterDepth : min(waterThickness, 5000.0f);

        // Smooth distance and depth falloff for procedural foam; no hard boolean cliff cuts
        bool nearShore = fieldOn ? (coast.distance < 3200.0f || coast.depth < 280.0f || localDepth < 240.0f) : (localDepth < 65.0f);
        [branch] if (foamFade > 0.001f && nearShore)
        {
            float footprint = waterWorldFootprint;
            float2 foamXZ = Input.vWorldPosition.xz + ds.xy * 14.0f;
            float foamAmount = 0.0f;
            float aeration = 0.0f;
            [branch] if (fieldOn)
            {
                foamAmount = WaterSurfFoamAmount(coast, surf, localDepth, Input.vWorldPosition.xz, RI_Time, true, aeration);
                // Uniform foam advection: foam moves with the wave wash without artificial coordinate stretching into needle stripes
                foamXZ += coast.seaward * surf.carried;

                // Seamless blend into universal shallow water foam beyond the surf zone or in localized shallows
                // Blickwinkelstabile Steuerung ueber weltraumbezogene Kuestenfeld-Werte (coast.depth / coast.distance):
                float stableCoastDepth = (coast.depth < 4000.0f) ? coast.depth : localDepth;
                if (stableCoastDepth < 65.0f || coast.distance > 1800.0f)
                {
                    float bandFoam = WaterBandFoamAmount(Input.vWorldPosition.xz, stableCoastDepth, RI_Time, true, 0.0f);
                    float cornerWeight = 1.0f - smoothstep(0.05f, 0.50f, coast.coherence);
                    float shallowWeight = 1.0f - smoothstep(12.0f, 65.0f, stableCoastDepth);
                    float distanceWeight = smoothstep(1800.0f, 2600.0f, coast.distance);
                    float blend = max(max(shallowWeight * 0.75f, cornerWeight), distanceWeight);
                    foamAmount = max(foamAmount, lerp(foamAmount, bandFoam, blend));
                }
            }
            else
            {
                foamAmount = WaterBandFoamAmount(Input.vWorldPosition.xz, localDepth, RI_Time, true, 0.0f);
            }

            [branch] if (foamAmount > 0.005f)
            {
                WaterFoamSample foam = WaterFoamCover(foamXZ, foamAmount, RI_Time, footprint, true);
                float3 foamNormal = normalize(float3(-foam.slope.x * WATER_FOAM_BUMP, 1.0f, -foam.slope.y * WATER_FOAM_BUMP));
                float3 sunDir = normalize(AC_LightPos.xyz);
                float relief = lerp(WaterFoamRelief(foamNormal, sunDir), WaterFoamRelief(foamNormal, -sunDir), nightAmount);
                relief = lerp(1.0f, relief, lerp(0.9f, 0.35f, rainAmount));
                float3 waterHue = min(finalColor / max(dot(finalColor, WATER_LUMA_WEIGHTS), 0.02f), 2.0f);
                float3 body = lerp(lerp(1.0f, waterHue, 0.35f) * 0.80f, lerp(1.0f, waterHue, 0.12f), foam.thickness);
                float foamSnow = saturate(AC_SnowWeight);
                float foamOvercast = smoothstep(0.0f, 1.0f, saturate(max(max(rainAmount, foamSnow), GetRainCloudTransitionWeight())));
                float3 sunTint = lerp(float3(1.0f, 0.80f, 0.62f), float3(1.0f, 1.0f, 1.0f), max(saturate(AC_LightPos.y * 3.0f), foamOvercast));
                float3 dayFoam = ApplyAtmosphericScatteringGround(Input.vWorldPosition, WATER_FOAM_ALBEDO * sunTint * lerp(0.58f, 1.0f, saturate(AC_LightPos.y * 2.0f)));
                float3 foamOvercastTint = lerp(float3(0.52f, 0.54f, 0.56f), float3(0.60f, 0.63f, 0.67f), foamSnow);
                dayFoam = lerp(dayFoam, dot(dayFoam, WATER_LUMA_WEIGHTS).xxx * foamOvercastTint, foamOvercast);
                float3 nightFoam = WATER_FOAM_ALBEDO * (float3(0.035f, 0.045f, 0.07f) + cube * 0.12f);
                float3 foamLight = lerp(dayFoam, nightFoam, nightAmount);
                float sparkle = pow(saturate(dot(reflect(viewDirection, foamNormal), sunDir)), 60.0f) * 0.20f * saturate(AC_LightPos.y * 3.0f) * foam.thickness * (1.0f - foamOvercast);
                float3 foamColor = foamLight * relief * body + sparkle;

                // Blickwinkelstabiler Ufer-Fadeout mit 3D-Polygon-Schnittkantenschutz:
                // An der exakten geometrischen Schnittlinie des Wasser-Meshes mit dem Strand-Mesh ist
                // waterThickness immer exakt 0.0. Durch smoothstep(0.0f, 14.0f, waterThickness) blendet
                // der Schaum auf den letzten Zentimetern stufenlos auf 0 ab, bevor das 3D-Dreieck des Wassers
                // endet. Zusammen mit coast.distance verhindert das jeden harten Polygon-Abriss am Sand.
                float meshCutProtection = smoothstep(0.0f, 14.0f, waterThickness);
                float shoreEdgeFade = (fieldOn ? smoothstep(0.0f, 35.0f, coast.distance) : 1.0f) * meshCutProtection;

                // Water churned up behind the bores turns milky before any foam sits on it
                float3 milky = lerp(finalColor, foamLight * lerp(1.0f, waterHue, 0.5f) * 0.8f, 0.5f);
                finalColor = lerp(finalColor, milky, aeration * 0.32f * foamFade * shoreEdgeFade);
                finalColor *= 1.0f - foam.rim * 0.14f * foamFade * shoreEdgeFade;
                finalColor = lerp(finalColor, foamColor, foam.opacity * foamFade * shoreEdgeFade);
            }
        }
    }

    // Ripples must not emit light. They should only perturb the existing water
    // normal/reflection, especially at night where additive highlights look
    // like a bright painted V on top of the surface.
    // Give the normal-based wake a restrained local contrast cue. This is
    // multiplicative, so the wake follows current water lighting instead of
    // becoming an emissive painted trail.
    float wakeContrast = actorWakeMask * lerp( 0.045f, 0.020f, nightAmount );
    finalColor *= 1.0f + wakeContrast;
    // A foreground actor/VOB must retain its original scene pixel. Do not
    // paint water, reflections or a water mask over its silhouette.
    float foregroundObjectMask = centerObjectMask
        * step(sceneViewZ, surfaceViewZ - 1.0f);
    finalColor = lerp(finalColor, sceneClean, foregroundObjectMask);
    o.color = float4(max(finalColor, 0), 1);
    o.waterMask = maskOut * (1.0f - foregroundObjectMask);
    o.fsr3ReactiveMask = max(0.14f, actorWakeMask * 0.72f)
        * (1.0f - foregroundObjectMask);
    return o;
}
