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
