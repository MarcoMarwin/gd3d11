//--------------------------------------------------------------------------------------
// PointLightShadows.h - Shared pointlight shadow and lighting helpers
//--------------------------------------------------------------------------------------
#ifndef POINT_LIGHT_SHADOWS_H
#define POINT_LIGHT_SHADOWS_H

#if !defined(__cplusplus)

static const int PLS_SHADOW_BLUR_COUNT = 8;
static const float2 PLS_SHADOW_BLUR_OFFSETS[PLS_SHADOW_BLUR_COUNT] = {
    float2( 0.076849f, -0.078216f),
    float2(-0.165415f,  0.370808f),
    float2(-0.551062f, -0.407284f),
    float2( 0.449733f, -0.518174f),
    float2( 0.347526f,  0.730303f),
    float2(-0.840654f,  0.134261f),
    float2( 0.896791f,  0.038446f),
    float2(-0.258169f, -0.912648f)
};

static const int PLS_FAR_PCF_COUNT = 4;
static const float2 PLS_FAR_PCF_OFFSETS[PLS_FAR_PCF_COUNT] = {
    float2(-0.5f, -0.5f),
    float2( 0.5f, -0.5f),
    float2(-0.5f,  0.5f),
    float2( 0.5f,  0.5f)
};

// Distant lights use a fixed PCF radius; nearby lights keep geometric PCSS.
static const float PLS_MAX_FAR_PCF_RADIUS = 0.040f;

float PLS_CalcBlinnPhongLighting( float3 N, float3 H )
{
    return saturate( dot( N, H ) );
}

float PLS_ComputeSpecMod( float3 diffuseColor )
{
    return pow( dot( float3( 0.333f, 0.333f, 0.333f ), diffuseColor ), 2 );
}

float PLS_ComputeRangeFalloff( float distance, float lightRange )
{
    float normalizedDist = saturate( 1.0f - (distance / lightRange) );
    return normalizedDist * (normalizedDist * 0.2f + 0.8f);
}

float PLS_ComputeBacklitVegetationMask(
    float3 diffuseColor,
    float alphaTestedMaterial,
    float twoSidedBacklitMaterial )
{
    float greenLeafMask = saturate( diffuseColor.g * 1.25f - diffuseColor.r * 0.45f - diffuseColor.b * 0.25f );
    float greenDominanceMask = saturate( (diffuseColor.g - max(diffuseColor.r, diffuseColor.b)) * 1.8f + 0.10f );
    // Include golden/straw wheat and warm dry foliage (high R & G, low B) while excluding stone, bark, and red surfaces.
    float warmYellowFloor = min( diffuseColor.r, diffuseColor.g );
    float blueSuppression = saturate( (warmYellowFloor - diffuseColor.b * 1.04f) * 3.4f );
    float greenToRedRatio = smoothstep( 0.52f, 0.76f, diffuseColor.g / max( diffuseColor.r, 0.05f ) );
    float strawBrightness = smoothstep( 0.14f, 0.34f, warmYellowFloor );
    float warmFoliageMask = blueSuppression * greenToRedRatio * strawBrightness * 0.95f;
    return alphaTestedMaterial * (1.0f - saturate(twoSidedBacklitMaterial))
        * max( max(greenLeafMask, greenDominanceMask), warmFoliageMask );
}

float PLS_ComputeThinBacklitNdl(
    float3 lightDirVS,
    float3 normalVS,
    float twoSidedBacklitMaterial )
{
    float front = saturate( dot( lightDirVS, normalVS ) );
    float back = saturate( dot( lightDirVS, -normalVS ) );
    float backBase = back * 0.34f;
    float backTransmission = back * back * 0.20f;
    float twoSided = saturate( max( front, backBase ) + backTransmission );
    return lerp( front, twoSided, saturate(twoSidedBacklitMaterial) );
}


float PLS_ComputeBacklitTransmissionWeight(
    float3 lightDirVS,
    float3 normalVS,
    float3 viewDirVS,
    float shadowGate,
    float vegetationBacklitMask,
    float twoSidedBacklitMaterial,
    float sssEnabled,
    float sssIntensity,
    float lightScale )
{
    float back = saturate( dot( lightDirVS, -normalVS ) );
    float rim = pow( 1.0f - saturate( abs( dot( normalVS, viewDirVS ) ) ), 2.0f );
    float viewBacklight = saturate( dot( lightDirVS, -viewDirVS ) );
    float wideScatter = pow( saturate( dot( lightDirVS, -viewDirVS ) * 0.5f + 0.5f ), 2.0f );
    float vegetationCore = pow( viewBacklight, 2.25f ) * lerp( 0.55f, 1.0f, max( back, rim * 0.75f ) )
        + rim * saturate( 0.28f + 0.72f * back ) * wideScatter * 0.24f;
    float exceptionCore = back * lerp( 0.22f, 0.72f, rim )
        + pow( viewBacklight, 2.5f ) * lerp( 0.25f, 0.80f, rim ) * 0.42f;
    float materialCore = vegetationCore * saturate(vegetationBacklitMask)
        + exceptionCore * saturate(twoSidedBacklitMaterial);
    return saturate(materialCore * saturate(shadowGate) * saturate(sssEnabled) * saturate(sssIntensity) * lightScale);
}

// Adds a subtle sunlit golden tip and grazing sheen on daytime foliage (wheat ears, grass tips, leaves).
float3 PLS_ApplySunlitFoliageSheen(
    float3 litPixel,
    float3 diffuseColor,
    float3 viewNormal,
    float3 viewDir,
    float3 wsNormal,
    float3 lightColor,
    float shadow,
    float vegetationMask,
    float vertLighting,
    float sunHeight,
    float sunVisibility,
    float rainSkyVisibility,
    float sssIntensity,
    bool moonLightActive )
{
    if ( moonLightActive || vegetationMask <= 0.001f )
        return litPixel;

    float daylightWeight = saturate( (sunHeight - 0.04f) * 3.2f ) * saturate( sunVisibility ) * saturate( rainSkyVisibility );
    if ( daylightWeight <= 0.001f )
        return litPixel;

    float bladeLuma = dot( diffuseColor, float3( 0.30f, 0.55f, 0.15f ) );
    float tipExposure = smoothstep( 0.18f, 0.50f, bladeLuma ) * saturate( vertLighting * 1.45f );
    float shadowGate = smoothstep( 0.08f, 0.85f, shadow );
    float grazing = pow( 1.0f - saturate( abs( dot( viewNormal, viewDir ) ) ), 2.5f );
    float upwardBias = saturate( wsNormal.y * 0.45f + 0.55f );
    float intensityScale = clamp( sssIntensity, 0.50f, 1.35f );

    float3 warmTipTint = lightColor * float3( 1.08f, 0.95f, 0.76f );
    float sheenStrength = saturate( vegetationMask ) * daylightWeight * shadowGate * tipExposure
        * (0.055f + grazing * 0.145f) * upwardBias * intensityScale;

    return litPixel + diffuseColor * warmTipTint * sheenStrength;
}

float3 PLS_ApplyRainVegetationWetness(
    float3 litColor,
    float3 viewNormal,
    float3 viewDir,
    float3 wsNormal,
    float vegetationMask,
    float rainWeight,
    float lightPosY,
    float skyExposure )
{
    float rainStrength = smoothstep( 0.04f, 0.75f, saturate( rainWeight ) );
    float vegWet = saturate( vegetationMask ) * rainStrength;
    if ( vegWet <= 0.001f )
        return litColor;

    // Porosity darkening & slight saturation boost keep bright grass cohesive with soaked earth.
    float luma = dot( litColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
    float daylightWeight = saturate( (lightPosY + 0.08f) * 3.5f );
    float darkenAmount = lerp( 0.08f, 0.18f, daylightWeight ) * vegWet;
    float3 wetColor = lerp( float3( luma, luma, luma ), litColor, 1.0f + vegWet * 0.14f );
    wetColor *= lerp( float3( 1.0f, 1.0f, 1.0f ), float3( 0.94f, 1.0f, 1.04f ), vegWet * 0.45f );
    wetColor *= (1.0f - darkenAmount);

    // Subtle cool overcast sky sheen at grazing blade angles, strictly attenuated at night and in deep cover.
    float grazing = 1.0f - saturate( abs( dot( viewNormal, viewDir ) ) );
    float wetFresnel = grazing * grazing * grazing;
    float skyFacing = saturate( wsNormal.y * 0.45f + 0.55f );
    float3 rainSkyTint = float3( 0.46f, 0.52f, 0.60f );
    float sheenIntensity = 0.075f * daylightWeight * skyFacing * saturate( skyExposure ) * vegWet;
    wetColor += rainSkyTint * (wetFresnel * sheenIntensity);

    return wetColor;
}

float PLS_SnowHash21( float2 p )
{
    p = frac( p * float2( 123.34f, 456.21f ) );
    p += dot( p, p + 45.32f );
    return frac( p.x * p.y );
}

float PLS_SnowValueNoise( float2 p )
{
    float2 i = floor( p );
    float2 f = frac( p );
    f = f * f * (3.0f - 2.0f * f);
    float a = PLS_SnowHash21( i );
    float b = PLS_SnowHash21( i + float2( 1.0f, 0.0f ) );
    float c = PLS_SnowHash21( i + float2( 0.0f, 1.0f ) );
    float d = PLS_SnowHash21( i + float2( 1.0f, 1.0f ) );
    return lerp( lerp( a, b, f.x ), lerp( c, d, f.x ), f.y );
}

float PLS_SampleRainSkyExposure(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    float3 wsPosition,
    float vertLighting )
{
    float4 rainClip = mul( float4( wsPosition, 1.0f ), rainViewProj );
    rainClip.xyz /= rainClip.www;
    float2 rainUV = rainClip.xy * float2( 0.5f, -0.5f ) + float2( 0.5f, 0.5f );
    float rainEdgeDist = min( min( rainUV.x, 1.0f - rainUV.x ), min( rainUV.y, 1.0f - rainUV.y ) );
    float inRainMap = smoothstep( 0.015f, 0.085f, rainEdgeDist ) * step( 0.0f, rainClip.z ) * step( rainClip.z, 1.0f );
    float shadowExposure = rainShadowmap.SampleCmpLevelZero( compSampler, saturate( rainUV ), rainClip.z - 0.0012f );
    float ambientSkyGate = smoothstep( 0.06f, 0.24f, vertLighting );
    return lerp( 1.0f, shadowExposure, inRainMap ) * ambientSkyGate;
}

float3 PLS_ApplyWinterSnowCover(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    float3 wsPosition,
    float3 wsNormal,
    float3 diffuseColor,
    float snowAccumulation,
    float vertLighting,
    float vegetationMask,
    float twoSidedBacklitMaterial,
    float npcMaterial,
    out float outSnowCover )
{
    outSnowCover = 0.0f;
    float snowWeight = saturate( snowAccumulation );
    if ( snowWeight <= 0.001f || npcMaterial > 0.5f )
        return diffuseColor;

    // Exclude roofs, porches, doorways and deep indoor rooms using the rain occlusion depth map + ambient gate.
    float skyExposure = PLS_SampleRainSkyExposure( rainShadowmap, compSampler, rainViewProj, wsPosition, vertLighting );
    if ( skyExposure <= 0.001f )
        return diffuseColor;

    float luma = dot( diffuseColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
    float grassGreenness = saturate( (diffuseColor.g - diffuseColor.b * 0.92f) * 3.0f )
                         * saturate( (diffuseColor.g - diffuseColor.r * 0.78f) * 3.2f );
    float foliageFactor = max( saturate( vegetationMask ), saturate( twoSidedBacklitMaterial ) * 0.85f );

    // Frosted winter cooling on foliage cards and grassy ground decals so bright summer greens blend into winter terrain.
    float frostWeight = saturate( snowWeight * 1.35f ) * skyExposure;
    float vegCoolMask = max( foliageFactor, grassGreenness * saturate( wsNormal.y ) * 0.75f ) * frostWeight;
    float3 frostedColor = lerp( float3( luma, luma, luma ) * float3( 0.88f, 0.93f, 1.00f ),
                                diffuseColor * float3( 0.86f, 0.92f, 0.96f ), 0.55f );
    float3 baseDiffuse = lerp( diffuseColor, frostedColor, vegCoolMask * 0.62f );

    // Upward terrain/roofs plus upper clusters and leafy tips of bushes and grass tufts catch snow organically.
    float slopeUp = smoothstep( 0.16f, 0.78f, wsNormal.y );
    float tipMask = lerp( 0.36f, 1.0f, smoothstep( 0.06f, 0.40f, luma ) );
    float leafSnowCatch = foliageFactor * smoothstep( -0.15f, 0.65f, wsNormal.y ) * tipMask;
    float surfaceUpward = max( slopeUp, leafSnowCatch * 0.92f );
    if ( surfaceUpward <= 0.001f )
        return baseDiffuse;

    // 3D world-space wind-drift & micro-grain breakup so stairs, hills and cobbles vary naturally.
    float2 driftCoord = wsPosition.xz + float2( wsPosition.y * 0.45f, -wsPosition.y * 0.35f );
    float macroNoise = PLS_SnowValueNoise( driftCoord * 0.0020f );
    float midNoise   = PLS_SnowValueNoise( driftCoord * 0.0110f + 17.3f );
    float microGrain = PLS_SnowValueNoise( wsPosition.xz * 0.0520f + 41.7f );
    float driftPattern = macroNoise * 0.52f + midNoise * 0.32f + microGrain * 0.16f;

    // Preserve cobblestone seams, bark cracks and grass tufts underneath thin/medium snow.
    float surfaceRelief = saturate( luma * 1.45f );
    float creviceBias = (1.0f - surfaceRelief) * 0.14f;
    float vegSettlingBias = max( foliageFactor * 0.09f, grassGreenness * saturate( wsNormal.y ) * 0.11f );
    float snowOrder = surfaceUpward * 0.56f + driftPattern * 0.33f + creviceBias + vegSettlingBias;
    float threshold = lerp( 1.02f, 0.13f, snowWeight );

    float rawCover = smoothstep( threshold - 0.17f, threshold + 0.17f, snowOrder )
                   * smoothstep( 0.0f, 0.10f, snowWeight )
                   * saturate( surfaceUpward * 1.55f );

    // Let raised cobble caps & grass tips subtly break through until deep blanket builds up.
    float reliefRetention = lerp( 0.80f, 0.94f, snowWeight ) * lerp( 0.88f, 1.0f, surfaceRelief * (1.0f - snowWeight * 0.65f) );
    float snowCover = saturate( rawCover * reliefRetention ) * skyExposure;

    // Subtle damp fringe right before snow grains stick solidly on stone and soil.
    float fringe = saturate( snowCover * (1.0f - snowCover) * 4.0f ) * (1.0f - foliageFactor * 0.5f);
    baseDiffuse *= (1.0f - fringe * 0.14f);

    // Subtle snow-grain relief shading + cool blue-white powder albedo.
    float grainShade = lerp( 0.91f, 1.04f, midNoise * 0.45f + microGrain * 0.55f );
    float reliefTint = lerp( 0.92f, 1.0f, lerp( surfaceRelief, 1.0f, snowCover ) );
    float3 snowAlbedo = float3( 0.76f, 0.81f, 0.89f ) * grainShade * reliefTint;
    outSnowCover = snowCover;
    return lerp( baseDiffuse, snowAlbedo, snowCover );
}

float3 PLS_ApplySnowSparkle(
    float3 litPixel,
    float3 wsPosition,
    float viewDistance,
    float3 V,
    float3 normalVS,
    float snowCover,
    float directLightVisibility,
    float3 lightColor )
{
    if ( snowCover <= 0.25f || directLightVisibility <= 0.02f )
        return litPixel;

    // Fine crystalline glints on nearby sunlit snow grains, fading smoothly with distance to prevent aliasing.
    float distFade = 1.0f - smoothstep( 450.0f, 1400.0f, viewDistance );
    float cellHash = PLS_SnowHash21( floor( wsPosition.xz * 0.42f + wsPosition.y * 0.22f ) );
    float glintThreshold = smoothstep( 0.984f, 0.999f, cellHash );
    float viewFacing = pow( saturate( dot( normalVS, V ) ), 0.6f );
    float glint = glintThreshold * smoothstep( 0.25f, 0.75f, snowCover ) * directLightVisibility * viewFacing * distFade;
    return litPixel + lightColor * (glint * 0.26f);
}

float3 PLS_ApplySurfaceFootprints(
    Texture2D footprintTrackMap,
    SamplerState linearSampler,
    float3 trackOriginAndSize,
    float trackEnabled,
    float3 wsPosition,
    float3 wsNormal,
    float3 currentAlbedo,
    float3 preSnowDiffuse,
    float snowCover,
    float softSurfaceType,
    float npcMaterial,
    out float outFootprintShadow )
{
    outFootprintShadow = 1.0f;
    if ( trackEnabled < 0.5f || npcMaterial > 0.5f || wsNormal.y < 0.45f )
        return currentAlbedo;

    float dynamicMask = smoothstep( 0.08f, 0.40f, snowCover );
    float staticSnowMask = softSurfaceType > 1.5f ? 1.0f : 0.0f;
    float sandMask = (softSurfaceType > 0.5f && softSurfaceType < 1.5f) ? 1.0f : 0.0f;
    float anyTrackSurface = max( dynamicMask, max( staticSnowMask, sandMask ) );
    if ( anyTrackSurface <= 0.001f )
        return currentAlbedo;

    float2 trackUV = (wsPosition.xz - trackOriginAndSize.xy) / max( trackOriginAndSize.z, 1.0f );
    float edgeDist = min( min( trackUV.x, 1.0f - trackUV.x ), min( trackUV.y, 1.0f - trackUV.y ) );
    float edgeFade = smoothstep( 0.01f, 0.05f, edgeDist );
    if ( edgeFade <= 0.001f )
        return currentAlbedo;

    float2 trackRG = footprintTrackMap.SampleLevel( linearSampler, saturate( trackUV ), 0 ).rg;
    int2 trackPixel = clamp( int2( trackUV * 512.0f ), int2( 0, 0 ), int2( 511, 511 ) );
    float encodedY = footprintTrackMap.Load( int3( trackPixel, 0 ) ).b;
    if ( encodedY < 50.0f )
        return currentAlbedo;

    float stampY = (encodedY - 2000.0f) * 100.0f;
    float heightMatch = 1.0f - smoothstep( 38.0f, 95.0f, abs( wsPosition.y - stampY ) );
    float slopeMask = smoothstep( 0.45f, 0.78f, wsNormal.y );

    float footprintDepth = saturate( trackRG.r ) * heightMatch * slopeMask * edgeFade * anyTrackSurface;
    float footprintRim = saturate( trackRG.g ) * heightMatch * slopeMask * edgeFade * anyTrackSurface;
    if ( footprintDepth <= 0.002f && footprintRim <= 0.002f )
        return currentAlbedo;

    outFootprintShadow = lerp( 1.0f, 0.58f, footprintDepth );

    // Dynamic snow: expose compressed darker ground + cool shaded snow trough + pushed rim.
    float3 dynAlbedo = lerp( currentAlbedo, preSnowDiffuse * float3( 0.78f, 0.82f, 0.88f ), footprintDepth * 0.68f );
    dynAlbedo *= lerp( float3( 1.0f, 1.0f, 1.0f ), float3( 0.66f, 0.72f, 0.82f ), footprintDepth );
    dynAlbedo += float3( 0.05f, 0.06f, 0.08f ) * footprintRim * (1.0f - footprintDepth);

    // Static snow texture: cool compressed trough + slight light rim.
    float3 staticSnowAlbedo = currentAlbedo * lerp( float3( 1.0f, 1.0f, 1.0f ), float3( 0.56f, 0.62f, 0.74f ), footprintDepth );
    staticSnowAlbedo += float3( 0.05f, 0.06f, 0.08f ) * footprintRim * (1.0f - footprintDepth);

    // Sand texture: warmer, dampened darker trough + subtle sand ridge.
    float3 sandAlbedo = currentAlbedo * lerp( float3( 1.0f, 1.0f, 1.0f ), float3( 0.62f, 0.58f, 0.51f ), footprintDepth * 0.88f );
    sandAlbedo *= (1.0f + footprintRim * 0.07f * (1.0f - footprintDepth));

    float snowBlend = saturate( max( dynamicMask, staticSnowMask ) );
    float sandWeight = sandMask * (1.0f - snowBlend);
    float3 result = currentAlbedo;
    result = lerp( result, sandAlbedo, sandWeight );
    result = lerp( result, lerp( staticSnowAlbedo, dynAlbedo, dynamicMask ), snowBlend );
    return result;
}

void PLS_ApplyWetPointLightSurface(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    float3 wsPosition,
    float3 wsNormal,
    float vertLighting,
    float sceneWetness,
    float ssrStrength,
    float snowCover,
    float twoSidedBacklitMaterial,
    float npcMaterial,
    inout float3 diffuseColor,
    inout float specIntensity,
    inout float specPower )
{
    float wetInput = saturate( sceneWetness ) * saturate( ssrStrength ) * saturate( 1.0f - snowCover );
    if ( wetInput <= 0.002f || npcMaterial > 0.5f || twoSidedBacklitMaterial > 0.5f || wsNormal.y < 0.25f )
        return;

    float skyExposure = PLS_SampleRainSkyExposure( rainShadowmap, compSampler, rainViewProj, wsPosition, vertLighting );
    float upward = smoothstep( 0.25f, 0.85f, wsNormal.y );
    float wetFactor = wetInput * skyExposure * upward;
    if ( wetFactor <= 0.002f )
        return;

    // Porous darkening and sharper wet-film sheen for torches/campfires on rain-soaked ground.
    diffuseColor *= lerp( 1.0f, 0.62f, wetFactor );
    specIntensity = lerp( specIntensity, max( specIntensity, 0.42f ), wetFactor );
    specPower = lerp( specPower, 96.0f, wetFactor );
}

void PLS_PrepareDeferredPointLightSurface(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    Texture2D footprintTrackMap,
    SamplerState linearSampler,
    float3 footprintOriginAndSize,
    float footprintEnabled,
    float snowAccumulation,
    float sceneWetness,
    float3 wsPosition,
    float3 wsNormal,
    float vertLighting,
    float vegetationMask,
    float twoSidedBacklitMaterial,
    float npcMaterial,
    float gb3Z,
    inout float3 diffuseColor,
    inout float specIntensity,
    inout float specPower,
    out float outFootprintShadow )
{
    outFootprintShadow = 1.0f;
    float softSurfaceType = gb3Z < -2.5f ? 2.0f : (gb3Z < -0.5f ? 1.0f : 0.0f);
    float ssrStrength = gb3Z < -2.5f ? saturate( -gb3Z - 3.0f )
        : (gb3Z < -0.5f ? saturate( -gb3Z - 1.0f ) : saturate( gb3Z ));

    float3 preSnowDiffuse = diffuseColor;
    float snowCover = 0.0f;
    diffuseColor = PLS_ApplyWinterSnowCover(
        rainShadowmap, compSampler, rainViewProj,
        wsPosition, wsNormal, preSnowDiffuse, snowAccumulation,
        vertLighting, vegetationMask, twoSidedBacklitMaterial, npcMaterial, snowCover );
    diffuseColor = PLS_ApplySurfaceFootprints(
        footprintTrackMap, linearSampler,
        footprintOriginAndSize, footprintEnabled,
        wsPosition, wsNormal, diffuseColor, preSnowDiffuse,
        snowCover, softSurfaceType, npcMaterial, outFootprintShadow );
    specIntensity = lerp( specIntensity, 0.22f, snowCover );
    specPower = lerp( specPower, 28.0f, snowCover );

    PLS_ApplyWetPointLightSurface(
        rainShadowmap, compSampler, rainViewProj,
        wsPosition, wsNormal, vertLighting, sceneWetness,
        ssrStrength, snowCover, max( twoSidedBacklitMaterial, vegetationMask ), npcMaterial,
        diffuseColor, specIntensity, specPower );
}

float PLS_ComputePointLightNdl(
    float3 lightDirVS,
    float3 normalVS,
    float3 lightPosWorld,
    float3 wsPosition,
    float3 wsNormal )
{
    float ndl = saturate( dot( lightDirVS, normalVS ) );

    // Give upward-facing surfaces a small wrap when the light is near the floor.
    float floorMask = smoothstep( 0.58f, 0.86f, wsNormal.y );
    float nearFloorLight = 1.0f - smoothstep( 18.0f, 120.0f, abs( lightPosWorld.y - wsPosition.y ) );
    float floorWrap = floorMask * nearFloorLight * 0.34f;
    return max( ndl, floorWrap );
}

float PLS_ApplyShadowDistanceFade( float finalShadow, float normalizedDist )
{
    // Fade mostly lit samples while preserving strong occlusion.
    float shadowFade = smoothstep( 0.65f, 0.95f, normalizedDist );
    float fadeWeight = shadowFade * smoothstep( 0.45f, 0.90f, finalShadow );
    return lerp( finalShadow, 1.0f, fadeWeight );
}

float PLS_ComputePointLightNdlBacklit(
    float3 lightDirVS,
    float3 normalVS,
    float3 lightPosWorld,
    float3 wsPosition,
    float3 wsNormal,
    float twoSidedBacklitMaterial,
    float sssEnabled )
{
    float ndl = PLS_ComputePointLightNdl( lightDirVS, normalVS, lightPosWorld, wsPosition, wsNormal );
    float thinNdl = PLS_ComputeThinBacklitNdl( lightDirVS, normalVS, twoSidedBacklitMaterial * saturate(sssEnabled) );
    return max( ndl, thinNdl );
}

float3 PLS_ComputePointLightLighting(
    float3 diffuseColor,
    float3 lightColor,
    float ndl,
    float falloff,
    float spec,
    float specIntensity,
    float specPower,
    float specMod )
{
    float3 specBare = pow( spec, specPower ) * specIntensity * lightColor * falloff;
    float3 specColored = lerp( specBare, specBare * diffuseColor, specMod );

    float3 color = saturate( falloff * ndl * lightColor );
    return color * diffuseColor + specColored;
}

float3 PLS_ComputePointLightLightingBacklit(
    float3 diffuseColor,
    float3 lightColor,
    float ndl,
    float falloff,
    float spec,
    float specIntensity,
    float specPower,
    float specMod,
    float3 lightDirVS,
    float3 normalVS,
    float3 viewDirVS,
    float vegetationBacklitMask,
    float twoSidedBacklitMaterial,
    float sssEnabled,
    float sssIntensity,
    float lightScale )
{
    float3 lighting = PLS_ComputePointLightLighting(
        diffuseColor, lightColor, ndl, falloff, spec, specIntensity, specPower, specMod );
    float transmission = PLS_ComputeBacklitTransmissionWeight(
        lightDirVS, normalVS, viewDirVS, 1.0f, vegetationBacklitMask,
        twoSidedBacklitMaterial, sssEnabled, sssIntensity, lightScale );
    float3 transmissionLighting = diffuseColor * lightColor * falloff * transmission;
    float3 additiveLighting = lighting + transmissionLighting;
    float3 boundedExceptionLighting = max(lighting, transmissionLighting);
    return lerp(additiveLighting, boundedExceptionLighting, saturate(twoSidedBacklitMaterial));
}

void PLS_PrepareShadowSampling(
    float3 wsPosition,
    float3 N, 
    float3 lightPosWorld,
    float lightRange,
    float shadowSoftness,
    out float3 dir,
    out float compareDistance,
    out float fixedBias,
    out float fixedBlurScale,
    out float3 right,
    out float3 up,
    out float sinA,
    out float cosA )
{
    float3 toPixelOriginal = wsPosition - lightPosWorld;
    float distOriginal = length( toPixelOriginal );
    float safeDistOriginal = max( distOriginal, 1.0e-4f );
    float3 L = toPixelOriginal / safeDistOriginal;

    // Slope-scaled receiver offset used by the original banding-free PCSS path.
    float nDotL = saturate( dot( N, -L ) );
    float slopeScale = 1.0f - nDotL;
    float normalOffsetScale = distOriginal * 0.02f * (slopeScale + 0.1f);
    float3 biasedWsPosition = wsPosition + N * normalOffsetScale;

    float3 toPixel = biasedWsPosition - lightPosWorld;
    float distance = length( toPixel );
    dir = distance > 1.0e-4f ? toPixel / distance : float3( 0.0f, 1.0f, 0.0f );

    float zFar = max( lightRange * 2.0f, 1.0e-4f );
    compareDistance = distance / zFar;
    float distance01 = saturate( compareDistance );
    float depthCurve = distance01 * distance01;

    fixedBias = lerp( 0.002f, 0.008f, depthCurve );

    // ShadowSoftness represents the angular radius of the point-light source.
    // The actual filter radius is derived from blocker/receiver separation below.
    float sourceAngularRadius = lerp( 0.006f, 0.018f, distance01 );
    // A negative value is an internal quality marker for distant lights. Its
    // magnitude remains the user-selected softness; only the sampling method
    // changes from PCSS to the cheaper stable PCF path below.
    fixedBlurScale = sourceAngularRadius * clamp( abs( shadowSoftness ), 0.0f, 4.0f );

    up = abs( dir.y ) < 0.999f ? float3( 0, 1, 0 ) : float3( 1, 0, 0 );
    right = normalize( cross( up, dir ) );
    up = cross( dir, right );

    sinA = 0.0f;
    cosA = 1.0f;
}

float PLS_SampleShadowCube(
    TextureCube shadowCube,
    SamplerState linearSampler,
    SamplerComparisonState samplerState,
    float3 wsPosition,
    float3 N, 
    float3 lightPosWorld,
    float lightRange,
    float shadowSoftness,
    int shadowFilterMode )
{
    float3 dir;
    float compareDistance;
    float fixedBias;
    float fixedBlurScale;
    float3 right;
    float3 up;
    float sinA;
    float cosA;

    PLS_PrepareShadowSampling(
        wsPosition, N, lightPosWorld, lightRange, shadowSoftness,
        dir, compareDistance, fixedBias, fixedBlurScale,
        right, up, sinA, cosA );

    // Negative softness selects the cheap distant-light fallback.
    int effectiveFilterMode = shadowFilterMode;
    if ( shadowSoftness < -0.01f )
        effectiveFilterMode = 0;

    if ( effectiveFilterMode <= 0 )
    {
        float farShadow = 0.0f;
        float filterRadius = min(
            fixedBlurScale * 0.70f, PLS_MAX_FAR_PCF_RADIUS );
        [unroll] for ( int i = 0; i < PLS_FAR_PCF_COUNT; ++i )
        {
            float2 kernel = PLS_FAR_PCF_OFFSETS[i];
            float3 sampleDir = normalize(
                dir + (right * kernel.x + up * kernel.y) * filterRadius );
            farShadow += shadowCube.SampleCmpLevelZero(
                samplerState, sampleDir, compareDistance - fixedBias );
        }
        float normalizedDist = saturate( length( wsPosition - lightPosWorld ) / lightRange );
        return PLS_ApplyShadowDistanceFade(
            farShadow / PLS_FAR_PCF_COUNT, normalizedDist );
    }

    if ( effectiveFilterMode == 1 )
    {
        float mediumShadow = 0.0f;
        float filterRadius = min( fixedBlurScale, PLS_MAX_FAR_PCF_RADIUS );
        [unroll] for ( int i = 0; i < PLS_SHADOW_BLUR_COUNT; ++i )
        {
            float2 kernel = PLS_SHADOW_BLUR_OFFSETS[i];
            float3 sampleDir = normalize(
                dir + (right * kernel.x + up * kernel.y) * filterRadius );
            mediumShadow += shadowCube.SampleCmpLevelZero(
                samplerState, sampleDir, compareDistance - fixedBias );
        }
        float normalizedDist = saturate( length( wsPosition - lightPosWorld ) / lightRange );
        return PLS_ApplyShadowDistanceFade(
            mediumShadow / PLS_SHADOW_BLUR_COUNT, normalizedDist );
    }

    if ( shadowSoftness <= 0.01f )
    {

        float hardShadow = shadowCube.SampleCmpLevelZero(
            samplerState, dir, compareDistance - fixedBias );
        float normalizedDist = saturate( length( wsPosition - lightPosWorld ) / lightRange );
        return PLS_ApplyShadowDistanceFade( hardShadow, normalizedDist );
    }

    float receiverDepth = compareDistance - fixedBias;
    float blockerDepthSum = 0.0f;
    float blockerCount = 0.0f;
    float centerBlockerDepth = shadowCube.SampleLevel( linearSampler, dir, 0.0f ).r;
    if ( centerBlockerDepth < receiverDepth )
    {
        blockerDepthSum = centerBlockerDepth;
        blockerCount = 1.0f;
    }
    float searchRadius = max( fixedBlurScale * 0.35f, 0.001f );
    [unroll] for ( int blockerIndex = 0; blockerIndex < 4; blockerIndex++ )
    {
        float2 kernel = PLS_SHADOW_BLUR_OFFSETS[blockerIndex * 2];
        float3 searchDir = normalize( dir + (right * kernel.x + up * kernel.y) * searchRadius );
        float blockerDepth = shadowCube.SampleLevel( linearSampler, searchDir, 0.0f ).r;
        if ( blockerDepth < receiverDepth )
        {
            blockerDepthSum += blockerDepth;
            blockerCount += 1.0f;
        }
    }

    // No occluder in the source footprint: preserve the unshadowed light exactly.
    if ( blockerCount <= 0.001f )
        return 1.0f;

    float averageBlockerDepth = blockerDepthSum / blockerCount;
    float separation = max( receiverDepth - averageBlockerDepth, 0.0f );
    float penumbraRatio = separation / max( averageBlockerDepth, 0.02f );
    // At close blocker/receiver distances the former fixed 0.001 floor masked
    // changes from the F11 softness control. Scale only that sub-texel floor
    // with the selected source size; softness 1.0 (2.0 after the established
    // CPU mapping) receives a restrained near-edge footprint to suppress the
    // visible 128px cubemap staircase. This remains far below the former broad
    // forced penumbra and therefore preserves the geometric PCSS shape.
    float minimumFilterRadius = 0.0030f * clamp( shadowSoftness, 0.0f, 4.0f );
    float filterRadius = clamp(
        fixedBlurScale * penumbraRatio, minimumFilterRadius, fixedBlurScale );

    float shd = 0;
    [unroll] for ( int i = 0; i < PLS_SHADOW_BLUR_COUNT; i++ )
    {
        float2 kernel = PLS_SHADOW_BLUR_OFFSETS[i];
        float2 rotatedKernel = float2( kernel.x * cosA - kernel.y * sinA, kernel.x * sinA + kernel.y * cosA );
        float3 perturbedDir = normalize( dir + (right * rotatedKernel.x + up * rotatedKernel.y) * filterRadius );

        shd += shadowCube.SampleCmpLevelZero(
            samplerState, perturbedDir, compareDistance - fixedBias );
    }

    float finalShadow = shd / PLS_SHADOW_BLUR_COUNT;
    float blockerWeight = saturate( blockerCount * 0.5f );
    finalShadow = lerp( 1.0f, finalShadow, blockerWeight );

    // Shadow Distance Fading
    // Calculate how far we are through the light's actual range (0.0 to 1.0)
    float distanceToLight = length(wsPosition - lightPosWorld);
    float normalizedDist = saturate(distanceToLight / lightRange);
    
    return PLS_ApplyShadowDistanceFade( finalShadow, normalizedDist );
}

float PLS_SampleShadowCubeArray(
    TextureCubeArray shadowCubeArray,
    SamplerState linearSampler,
    SamplerComparisonState samplerState,
    float3 wsPosition,
    float3 N, 
    float3 lightPosWorld,
    float lightRange,
    int cubeIndex,
    float shadowSoftness,
    int shadowFilterMode )
{
    float3 dir;
    float compareDistance;
    float fixedBias;
    float fixedBlurScale;
    float3 right;
    float3 up;
    float sinA;
    float cosA;

    PLS_PrepareShadowSampling(
        wsPosition, N, lightPosWorld, lightRange, shadowSoftness,
        dir, compareDistance, fixedBias, fixedBlurScale,
        right, up, sinA, cosA );

    int effectiveFilterMode = shadowFilterMode;
    if ( shadowSoftness < -0.01f )
        effectiveFilterMode = 0;

    if ( effectiveFilterMode <= 0 )
    {
        float farShadow = 0.0f;
        float filterRadius = min(
            fixedBlurScale * 0.70f, PLS_MAX_FAR_PCF_RADIUS );
        [unroll] for ( int i = 0; i < PLS_FAR_PCF_COUNT; ++i )
        {
            float2 kernel = PLS_FAR_PCF_OFFSETS[i];
            float3 sampleDir = normalize(
                dir + (right * kernel.x + up * kernel.y) * filterRadius );
            float4 sampleCoord = float4( sampleDir, (float)cubeIndex );
            farShadow += shadowCubeArray.SampleCmpLevelZero(
                samplerState, sampleCoord, compareDistance - fixedBias );
        }
        float normalizedDist = saturate( length( wsPosition - lightPosWorld ) / lightRange );
        return PLS_ApplyShadowDistanceFade(
            farShadow / PLS_FAR_PCF_COUNT, normalizedDist );
    }

    if ( effectiveFilterMode == 1 )
    {
        float mediumShadow = 0.0f;
        float filterRadius = min( fixedBlurScale, PLS_MAX_FAR_PCF_RADIUS );
        [unroll] for ( int i = 0; i < PLS_SHADOW_BLUR_COUNT; ++i )
        {
            float2 kernel = PLS_SHADOW_BLUR_OFFSETS[i];
            float3 sampleDir = normalize(
                dir + (right * kernel.x + up * kernel.y) * filterRadius );
            float4 sampleCoord = float4( sampleDir, (float)cubeIndex );
            mediumShadow += shadowCubeArray.SampleCmpLevelZero(
                samplerState, sampleCoord, compareDistance - fixedBias );
        }
        float normalizedDist = saturate( length( wsPosition - lightPosWorld ) / lightRange );
        return PLS_ApplyShadowDistanceFade(
            mediumShadow / PLS_SHADOW_BLUR_COUNT, normalizedDist );
    }

    if ( shadowSoftness <= 0.01f )
    {

        float4 sampleCoord = float4( dir, (float)cubeIndex );
        float hardShadow = shadowCubeArray.SampleCmpLevelZero(
            samplerState, sampleCoord, compareDistance - fixedBias );
        float normalizedDist = saturate( length( wsPosition - lightPosWorld ) / lightRange );
        return PLS_ApplyShadowDistanceFade( hardShadow, normalizedDist );
    }

    float receiverDepth = compareDistance - fixedBias;
    float blockerDepthSum = 0.0f;
    float blockerCount = 0.0f;
    float4 centerCoord = float4( dir, (float)cubeIndex );
    float centerBlockerDepth = shadowCubeArray.SampleLevel( linearSampler, centerCoord, 0.0f ).r;
    if ( centerBlockerDepth < receiverDepth )
    {
        blockerDepthSum = centerBlockerDepth;
        blockerCount = 1.0f;
    }
    float searchRadius = max( fixedBlurScale * 0.35f, 0.001f );
    [unroll] for ( int blockerIndex = 0; blockerIndex < 4; blockerIndex++ )
    {
        float2 kernel = PLS_SHADOW_BLUR_OFFSETS[blockerIndex * 2];
        float3 searchDir = normalize( dir + (right * kernel.x + up * kernel.y) * searchRadius );
        float4 searchCoord = float4( searchDir, (float)cubeIndex );
        float blockerDepth = shadowCubeArray.SampleLevel( linearSampler, searchCoord, 0.0f ).r;
        if ( blockerDepth < receiverDepth )
        {
            blockerDepthSum += blockerDepth;
            blockerCount += 1.0f;
        }
    }

    if ( blockerCount <= 0.001f )
        return 1.0f;

    float averageBlockerDepth = blockerDepthSum / blockerCount;
    float separation = max( receiverDepth - averageBlockerDepth, 0.0f );
    float penumbraRatio = separation / max( averageBlockerDepth, 0.02f );
    float minimumFilterRadius = 0.0030f * clamp( shadowSoftness, 0.0f, 4.0f );
    float filterRadius = clamp(
        fixedBlurScale * penumbraRatio, minimumFilterRadius, fixedBlurScale );

    float shd = 0;
    [unroll] for ( int i = 0; i < PLS_SHADOW_BLUR_COUNT; i++ )
    {
        float2 kernel = PLS_SHADOW_BLUR_OFFSETS[i];
        float2 rotatedKernel = float2( kernel.x * cosA - kernel.y * sinA, kernel.x * sinA + kernel.y * cosA );
        float3 perturbedDir = normalize( dir + (right * rotatedKernel.x + up * rotatedKernel.y) * filterRadius );
        float4 sampleCoord = float4( perturbedDir, (float)cubeIndex );

        shd += shadowCubeArray.SampleCmpLevelZero(
            samplerState, sampleCoord, compareDistance - fixedBias );
    }

    float finalShadow = shd / PLS_SHADOW_BLUR_COUNT;
    float blockerWeight = saturate( blockerCount * 0.5f );
    finalShadow = lerp( 1.0f, finalShadow, blockerWeight );

    // Shadow Distance Fading
    float distanceToLight = length(wsPosition - lightPosWorld);
    float normalizedDist = saturate(distanceToLight / lightRange);
    
    return PLS_ApplyShadowDistanceFade( finalShadow, normalizedDist );
}

#endif // !defined(__cplusplus)

#endif // POINT_LIGHT_SHADOWS_H
