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

float2 PLS_SnowHash22( float2 p )
{
    float3 p3 = frac( float3( p.xyx ) * float3( 0.1031f, 0.1030f, 0.0973f ) );
    p3 += dot( p3, p3.yzx + 33.33f );
    return frac( (p3.xx + p3.yz) * p3.zy ) * 2.0f - 1.0f;
}

float PLS_SnowValueNoise( float2 p )
{
    // 2D Simplex Noise (triangular lattice): eliminates square-grid dots and axis-aligned stripes.
    const float K1 = 0.366025404f;
    const float K2 = 0.211324865f;
    float2 i = floor( p + (p.x + p.y) * K1 );
    float2 a = p - i + (i.x + i.y) * K2;
    float m = step( a.y, a.x );
    float2 o = float2( m, 1.0f - m );
    float2 b = a - o + K2;
    float2 c = a - 1.0f + 2.0f * K2;
    float3 h = max( 0.5f - float3( dot( a, a ), dot( b, b ), dot( c, c ) ), 0.0f );
    float3 h2 = h * h;
    float3 h4 = h2 * h2;
    float3 n = h4 * float3(
        dot( a, PLS_SnowHash22( i ) ),
        dot( b, PLS_SnowHash22( i + o ) ),
        dot( c, PLS_SnowHash22( i + 1.0f ) ) );
    return saturate( dot( n, float3( 70.0f, 70.0f, 70.0f ) ) * 0.5f + 0.5f );
}

static const float2 PLS_RAIN_OUTER_4[4] = {
    float2( -0.94201624f, -0.39906216f ), float2(  0.94558609f, -0.76890725f ),
    float2( -0.91588581f,  0.45771432f ), float2(  0.97484398f,  0.75648379f )
};

Texture2D TX_RainShadowmapFar : register( t22 );

float PLS_SampleRainSkyExposureFar(
    SamplerComparisonState compSampler,
    float3 wsPosition )
{
    if ( AC_RainFarParams.x <= 0.5f )
        return 1.0f;

    float4 farClip = mul( float4( wsPosition, 1.0f ), AC_RainViewProjFar );
    farClip.xyz /= farClip.www;
    float2 farUV = farClip.xy * float2( 0.5f, -0.5f ) + float2( 0.5f, 0.5f );
    float farEdgeDist = min( min( farUV.x, 1.0f - farUV.x ), min( farUV.y, 1.0f - farUV.y ) );
    float inFarMap = smoothstep( 0.015f, 0.085f, farEdgeDist ) * step( 0.0f, farClip.z ) * step( farClip.z, 1.0f );
    if ( inFarMap <= 0.001f )
        return 1.0f;

    float farSx = length( float3( AC_RainViewProjFar._11, AC_RainViewProjFar._21, AC_RainViewProjFar._31 ) );
    float farSy = length( float3( AC_RainViewProjFar._12, AC_RainViewProjFar._22, AC_RainViewProjFar._32 ) );
    float farSz = length( float3( AC_RainViewProjFar._13, AC_RainViewProjFar._23, AC_RainViewProjFar._33 ) );
    float farZRef = farClip.z - (0.00025f + 160.0f * farSz);
    float2 farOffset = float2( farSx, farSy ) * 64.0f;

    float farSum = TX_RainShadowmapFar.SampleCmpLevelZero( compSampler, saturate( farUV ), farZRef );
    farSum += TX_RainShadowmapFar.SampleCmpLevelZero( compSampler, saturate( farUV + float2(  farOffset.x,  farOffset.y ) ), farZRef );
    farSum += TX_RainShadowmapFar.SampleCmpLevelZero( compSampler, saturate( farUV + float2( -farOffset.x,  farOffset.y ) ), farZRef );
    farSum += TX_RainShadowmapFar.SampleCmpLevelZero( compSampler, saturate( farUV + float2(  farOffset.x, -farOffset.y ) ), farZRef );
    farSum += TX_RainShadowmapFar.SampleCmpLevelZero( compSampler, saturate( farUV + float2( -farOffset.x, -farOffset.y ) ), farZRef );
    return lerp( 1.0f, saturate( farSum * 0.20f ), inFarMap );
}

float PLS_SampleRainSkyExposureCore(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    float3 wsPosition,
    float ambientSkyGate,
    bool fastMode )
{
    float4 rainClip = mul( float4( wsPosition, 1.0f ), rainViewProj );
    rainClip.xyz /= rainClip.www;
    float2 rainUV = rainClip.xy * float2( 0.5f, -0.5f ) + float2( 0.5f, 0.5f );
    float rainEdgeDist = min( min( rainUV.x, 1.0f - rainUV.x ), min( rainUV.y, 1.0f - rainUV.y ) );
    float inRainMap = smoothstep( 0.015f, 0.085f, rainEdgeDist ) * step( 0.0f, rainClip.z ) * step( rainClip.z, 1.0f );
    float farExposure = (inRainMap < 0.999f) ? PLS_SampleRainSkyExposureFar( compSampler, wsPosition ) : 1.0f;
    if ( inRainMap <= 0.001f )
        return farExposure * ambientSkyGate;

    float sx = length( float3( rainViewProj._11, rainViewProj._21, rainViewProj._31 ) );
    float sy = length( float3( rainViewProj._12, rainViewProj._22, rainViewProj._32 ) );
    float sz = length( float3( rainViewProj._13, rainViewProj._23, rainViewProj._33 ) );

    // Gentle UV offset breaks up the 8 cm RainShadowmap grid cleanly
    // without swirls or blurring roof and tree snow edges too broadly.
    float warpU = (PLS_SnowValueNoise( wsPosition.xz * 0.028f + float2( 11.7f, 29.3f ) ) - 0.5f) * 9.0f;
    float warpV = (PLS_SnowValueNoise( wsPosition.xz * 0.028f + float2( 67.3f, 5.1f ) ) - 0.5f) * 9.0f;
    float2 warpedRainUV = rainUV + float2( warpU * sx, warpV * sy );

    float2 innerRadiusUV = float2( sx, sy ) * (fastMode ? 52.0f : 26.0f);
    float zRef = rainClip.z - (0.00015f + 95.0f * sz);

    float sum = rainShadowmap.SampleCmpLevelZero( compSampler, saturate( warpedRainUV ), zRef ) * 1.25f;
    float weight = 1.25f;

    static const float2 kInnerCross[4] = {
        float2(  0.7071f,  0.7071f ), float2( -0.7071f,  0.7071f ),
        float2( -0.7071f, -0.7071f ), float2(  0.7071f, -0.7071f )
    };
    const float wInner = 0.85f;
    [unroll]
    for ( int j = 0; j < 4; ++j )
    {
        sum += wInner * rainShadowmap.SampleCmpLevelZero( compSampler, saturate( warpedRainUV + kInnerCross[j] * innerRadiusUV ), zRef );
        weight += wInner;
    }

    if ( !fastMode )
    {
        float2 outerRadiusUV = float2( sx, sy ) * 68.0f;
        const float wOuter = 0.50f;
        [unroll]
        for ( int i = 0; i < 4; ++i )
        {
            sum += wOuter * rainShadowmap.SampleCmpLevelZero( compSampler, saturate( warpedRainUV + PLS_RAIN_OUTER_4[i] * outerRadiusUV ), zRef );
            weight += wOuter;
        }
    }

    float shadowExposure = saturate( sum / weight );
    return lerp( farExposure, shadowExposure, inRainMap ) * ambientSkyGate;
}

float PLS_SampleRainSkyExposure(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    float3 wsPosition,
    float vertLighting )
{
    float ambientSkyGate = smoothstep( 0.02f, 0.14f, vertLighting );
    if ( ambientSkyGate <= 0.001f )
        return 0.0f;
    return PLS_SampleRainSkyExposureCore( rainShadowmap, compSampler, rainViewProj, wsPosition, ambientSkyGate, false );
}

float PLS_SampleRainSkyExposureFast(
    Texture2D rainShadowmap,
    SamplerComparisonState compSampler,
    matrix rainViewProj,
    float3 wsPosition,
    float vertLighting )
{
    float ambientSkyGate = smoothstep( 0.02f, 0.14f, vertLighting );
    if ( ambientSkyGate <= 0.001f )
        return 0.0f;
    return PLS_SampleRainSkyExposureCore( rainShadowmap, compSampler, rainViewProj, wsPosition, ambientSkyGate, true );
}

float PLS_GetWaterSurfaceSnowFactor(
    Texture2D waterSurfaceMap,
    float4 waterSurfaceMapping,
    float3 wsPosition )
{
    if ( waterSurfaceMapping.z <= 0.0f || waterSurfaceMapping.w <= 0.0f )
        return 1.0f;
    float2 uv = (wsPosition.xz - waterSurfaceMapping.xy) * waterSurfaceMapping.zw;
    if ( uv.x < 0.0f || uv.y < 0.0f || uv.x >= 1.0f || uv.y >= 1.0f )
        return 1.0f;
    uint w = 1, h = 1;
    waterSurfaceMap.GetDimensions( w, h );
    int2 texSize = max( int2( (int)w, (int)h ), int2( 1, 1 ) );
    float2 texelCoord = uv * float2( texSize ) - 0.5f;
    int2 baseTexel = int2( floor( texelCoord ) );
    float2 f = frac( texelCoord );
    int2 maxTexel = texSize - int2( 1, 1 );

    float w00 = (1.0f - f.x) * (1.0f - f.y);
    float w10 = f.x * (1.0f - f.y);
    float w01 = (1.0f - f.x) * f.y;
    float w11 = f.x * f.y;

    float y00 = waterSurfaceMap.Load( int3( clamp( baseTexel,                  int2( 0, 0 ), maxTexel ), 0 ) ).r;
    float y10 = waterSurfaceMap.Load( int3( clamp( baseTexel + int2( 1, 0 ), int2( 0, 0 ), maxTexel ), 0 ) ).r;
    float y01 = waterSurfaceMap.Load( int3( clamp( baseTexel + int2( 0, 1 ), int2( 0, 0 ), maxTexel ), 0 ) ).r;
    float y11 = waterSurfaceMap.Load( int3( clamp( baseTexel + int2( 1, 1 ), int2( 0, 0 ), maxTexel ), 0 ) ).r;

    float sumY = 0.0f;
    float sumW = 0.0f;
    if ( y00 > -1.0e8f ) { sumY += y00 * w00; sumW += w00; }
    if ( y10 > -1.0e8f ) { sumY += y10 * w10; sumW += w10; }
    if ( y01 > -1.0e8f ) { sumY += y01 * w01; sumW += w01; }
    if ( y11 > -1.0e8f ) { sumY += y11 * w11; sumW += w11; }
    if ( sumW <= 1.0e-5f )
        return 1.0f;

    float waterY = sumY / sumW;
    float heightAboveWater = wsPosition.y - waterY;
    float edgeCoverage = smoothstep( 0.0f, 0.35f, sumW );
    if ( heightAboveWater <= -4.0f )
        return lerp( 1.0f, 0.0f, edgeCoverage );
    if ( heightAboveWater >= 34.0f )
        return 1.0f;

    // Soft shoreline splash/wave fade with subtle organic breakup so snow meets waves naturally.
    float shoreNoise = (PLS_SnowValueNoise( wsPosition.xz * 0.045f + float2( 17.3f, 41.9f ) ) - 0.5f) * 10.0f;
    float waterSnow = smoothstep( 2.0f, 24.0f, heightAboveWater + shoreNoise );
    return lerp( 1.0f, waterSnow, edgeCoverage );
}

float3 PLS_ApplyWinterSnowCoverWithExposure(
    float rawExposure,
    float3 wsPosition,
    float3 wsNormal,
    float3 diffuseColor,
    float snowAccumulation,
    float vertLighting,
    float vegetationMask,
    float twoSidedBacklitMaterial,
    float npcMaterial,
    out float outSnowCover,
    float npcSnowCover = 0.0f,
    float grassBaseProximity = 0.0f )
{
    outSnowCover = 0.0f;

    // NPCs & Monsters: figure-stable snow dusting on upper surfaces, anchored to texture detail and wsNormal.y
    // (no wsNormal.xz or world-position terms that swim when turning or walking).
    if ( npcMaterial > 0.5f )
    {
        float actorSnow = saturate( npcSnowCover );
        if ( actorSnow <= 0.004f || wsNormal.y < 0.28f )
            return diffuseColor;

        float topCatch = smoothstep( 0.30f, 0.78f, wsNormal.y );
        if ( topCatch <= 0.001f )
            return diffuseColor;

        float luma = dot( diffuseColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
        // Protect faces/hands while allowing hair on the top of the head (wsNormal.y >= 0.75) to catch snow.
        float skinChroma = smoothstep( 0.08f, 0.24f, diffuseColor.r - diffuseColor.b ) * smoothstep( 0.18f, 0.40f, luma );
        skinChroma *= (1.0f - smoothstep( 0.62f, 0.85f, wsNormal.y ));
        float catchMaterial = 1.0f - skinChroma * 0.92f;

        float microGrain = PLS_SnowValueNoise( diffuseColor.rg * 19.0f + float2( diffuseColor.b * 9.5f, luma * 11.5f ) );
        float flakeSpeck = PLS_SnowValueNoise( diffuseColor.rg * 54.0f + float2( luma * 23.5f, diffuseColor.b * 17.5f ) );
        float creviceCatch = smoothstep( 0.72f, 0.12f, luma );
        float snowOrder = topCatch * 0.32f + creviceCatch * 0.12f + microGrain * 0.34f + flakeSpeck * 0.22f;

        // Start showing light flecks early while keeping max coverage (~40-50% of top surfaces) unchanged.
        float threshold = lerp( 0.85f, 0.68f, actorSnow );
        float snowPatch = smoothstep( threshold - 0.035f, threshold + 0.035f, snowOrder );

        float npcCover = snowPatch * lerp( 0.50f, 0.76f, creviceCatch ) * catchMaterial;
        float3 npcSnowAlbedo = float3( 0.89f, 0.91f, 0.93f ) * lerp( 0.93f, 1.02f, topCatch );
        outSnowCover = npcCover;
        return lerp( diffuseColor, npcSnowAlbedo, npcCover );
    }

    float snowWeight = saturate( snowAccumulation );
    if ( snowWeight <= 0.001f || rawExposure <= 0.001f )
        return diffuseColor;

    float foliageFactor = max( saturate( vegetationMask ), saturate( twoSidedBacklitMaterial ) * 0.92f );
    float grassGreenness = saturate( (diffuseColor.g - diffuseColor.b * 0.92f) * 3.0f )
                         * saturate( (diffuseColor.g - diffuseColor.r * 0.78f) * 3.2f );

    // World-space multi-scale wind drift & crisp 4-12 cm snow-grain shading
    float2 driftCoord = wsPosition.xz + float2( wsPosition.y * 0.45f, -wsPosition.y * 0.35f );
    float macroNoise   = PLS_SnowValueNoise( driftCoord * 0.0042f );
    float midNoise     = PLS_SnowValueNoise( driftCoord * 0.0175f + 17.3f );
    float fineClump    = PLS_SnowValueNoise( driftCoord * 0.0620f + 73.1f );
    float crystalMicro = PLS_SnowValueNoise( wsPosition.xz * 0.2100f + float2( wsPosition.y * 0.15f, 119.3f ) );
    float2 duneCoord = float2(
        dot( wsPosition.xz, float2( 0.86f, 0.51f ) ),
        dot( wsPosition.xz, float2( -0.51f, 0.86f ) ) ) * 0.0095f + wsPosition.y * 0.008f;
    float duneWave = PLS_SnowValueNoise( duneCoord + 9.1f );
    float macroDrift = macroNoise * 0.44f + midNoise * 0.32f + duneWave * 0.24f;
    float fineGrain = fineClump * 0.58f + crystalMicro * 0.42f;
    float luma = dot( diffuseColor, float3( 0.2126f, 0.7152f, 0.0722f ) );

    // Feather snow edges crisply around roofs & trees with 5-16 cm world-space powder grain,
    // without cutting against underlying texture luma.
    float edgeBand = smoothstep( 0.05f, 0.50f, rawExposure ) * (1.0f - smoothstep( 0.50f, 0.95f, rawExposure ));
    float windFeather = (macroDrift - 0.5f) * 0.16f + (fineGrain - 0.5f) * 0.34f;
    float skyExposure = smoothstep( 0.04f, 0.92f, saturate( rawExposure + windFeather * edgeBand ) );
    if ( skyExposure <= 0.001f )
        return diffuseColor;

    // Winter frost cooling across ALL vegetation (grass decals, bushes, ferns, and golden grain/reeds):
    // cools green foliage AND desaturates golden wheat/reeds toward pale frosted winter straw.
    float frostWeight = saturate( snowWeight * 1.15f ) * skyExposure;
    float vegCoolMask = max( foliageFactor, grassGreenness * saturate( wsNormal.y * 0.65f + 0.35f ) * 0.80f ) * frostWeight;
    float3 coldDesat = float3( luma, luma, luma ) * float3( 0.94f, 0.96f, 0.99f );
    float3 frostedColor = lerp( coldDesat, diffuseColor * float3( 0.90f, 0.93f, 0.96f ), 0.48f );
    float3 baseDiffuse = lerp( diffuseColor, frostedColor, vegCoolMask * 0.68f );

    // Organic snow tongues extending from horizontal ledges onto beveled cliff/roof transitions while keeping vertical walls clean.
    float ledgeGate = smoothstep( 0.06f, 0.18f, wsNormal.y );
    float tongueNoise = (macroNoise - 0.5f) * 0.28f + (midNoise - 0.5f) * 0.20f + (fineClump - 0.5f) * 0.12f;
    float slopeWarp = tongueNoise * ledgeGate;
    float slopeUp = smoothstep( 0.20f, 0.78f, wsNormal.y + slopeWarp ) * ledgeGate;
    float tipMask = lerp( 0.36f, 1.0f, smoothstep( 0.06f, 0.40f, luma ) );

    bool isGrassFoliage = twoSidedBacklitMaterial > 0.5f;
    float baseProx = saturate( grassBaseProximity );

    // Grass & crops: keep mid-blades frosted green/straw rather than solid grey snow; only near-flat
    // leaves catch mid-blade snow, while the lower root collar rises high enough above embedded terrain
    // and upper tips get frosted snow caps.
    float flatGrassCatch = smoothstep( 0.34f, 0.74f, wsNormal.y + slopeWarp * 0.5f ) * foliageFactor * lerp( 0.45f, 1.0f, tipMask );
    float surfaceUpward = isGrassFoliage ? flatGrassCatch : slopeUp;

    // Grounded snow collar reaching above embedded decal bases (~0..25 cm) where grass meets terrain snow.
    float baseSnowStrength = saturate( foliageFactor * 1.15f );
    float baseCollarGate = baseSnowStrength * smoothstep( 0.38f, 0.64f, baseProx );
    float collarNoise = (fineClump - 0.5f) * 0.14f + (midNoise - 0.5f) * 0.10f;
    float grassBaseSnow = baseSnowStrength
                        * smoothstep( 0.40f, 0.78f, baseProx + collarNoise )
                        * smoothstep( 0.06f, 0.36f, snowWeight )
                        * skyExposure;
    grassBaseSnow = max( grassBaseSnow, baseCollarGate * smoothstep( 0.25f, 0.70f, snowWeight ) * skyExposure * 0.95f );

    // Snow-dusted upper tips on grass/wheat (~25+ cm) without blanketing the frosted mid-blade.
    float grassTipZone = isGrassFoliage ? smoothstep( 0.42f, 0.10f, baseProx ) : 0.0f;
    float tipNoise = fineClump * 0.52f + crystalMicro * 0.48f + (macroDrift - 0.5f) * 0.20f;
    float grassTipSnow = isGrassFoliage
                       ? baseSnowStrength * grassTipZone
                         * smoothstep( 0.16f, 0.52f, tipMask )
                         * smoothstep( 0.36f, 0.78f, tipNoise )
                         * smoothstep( 0.14f, 0.62f, snowWeight )
                         * skyExposure * 0.88f
                       : 0.0f;

    if ( surfaceUpward <= 0.001f && grassBaseSnow <= 0.001f && grassTipSnow <= 0.001f )
        return baseDiffuse;

    // Gentle relief bias + wide feather prevent sharp luma contour rings in partial transitions.
    float driftPattern = macroDrift * 0.52f + fineGrain * 0.48f;
    float grainShade = lerp( 0.89f, 1.05f, duneWave * 0.28f + midNoise * 0.22f + fineClump * 0.26f + crystalMicro * 0.24f );
    float surfaceRelief = saturate( luma * 1.35f );
    float creviceBias = (1.0f - surfaceRelief) * 0.09f;
    float vegSettlingBias = isGrassFoliage
        ? 0.0f
        : max( foliageFactor * 0.11f, grassGreenness * saturate( wsNormal.y * 0.6f + 0.4f ) * 0.09f );
    float snowOrder = surfaceUpward * 0.52f + driftPattern * 0.38f + creviceBias + vegSettlingBias;
    float localSnowWeight = snowWeight * saturate( skyExposure * 1.08f );
    float snowBuildCurve = pow( localSnowWeight, 1.05f );
    float threshold = lerp( 0.94f, 0.14f, snowBuildCurve );

    float rawCover = smoothstep( threshold - 0.23f, threshold + 0.23f, snowOrder )
                   * smoothstep( 0.0f, 0.10f, localSnowWeight )
                   * saturate( surfaceUpward * 1.40f );

    // Early fine snow crystal specks visible right as snowfall starts, before a full snow layer forms.
    float speckGrain = PLS_SnowValueNoise( wsPosition.xz * 0.34f + float2( 31.7f, 89.2f ) );
    float speckPeak = crystalMicro * speckGrain + (fineClump - 0.5f) * 0.14f + creviceBias * 0.45f;
    float speckStart = smoothstep( 0.006f, 0.065f, localSnowWeight );
    float speckThresh = lerp( 0.68f, 0.30f, saturate( localSnowWeight * 3.2f ) );
    float earlySpecks = smoothstep( speckThresh, speckThresh + 0.16f, speckPeak )
                      * speckStart * (isGrassFoliage ? grassTipZone : slopeUp) * skyExposure * 0.68f;

    float foliageRetention = isGrassFoliage ? 0.82f : 1.0f;
    float reliefRetention = lerp( 0.80f, 0.94f, snowWeight )
                          * lerp( 0.90f, 1.0f, surfaceRelief * (1.0f - snowWeight * 0.65f) )
                          * foliageRetention;
    float snowCover = saturate( rawCover * reliefRetention ) * skyExposure;
    snowCover = max( max( snowCover, earlySpecks ), max( grassBaseSnow, grassTipSnow ) );

    // Subtle damp fringe right before snow grains stick solidly on stone and soil.
    float fringe = saturate( snowCover * (1.0f - snowCover) * 4.0f ) * (1.0f - foliageFactor * 0.5f);
    baseDiffuse *= (1.0f - fringe * 0.14f);

    // Sculpted wind-dune & snow-grain relief shading + cool powder albedo matching landed flakes.
    float reliefTint = lerp( 0.90f, 1.0f, lerp( surfaceRelief, 1.0f, snowCover * 0.82f ) );
    float driftWave0 = sin( wsPosition.x * 0.0285f + wsPosition.z * 0.0115f );
    float driftWave1 = sin( wsPosition.x * 0.114f - wsPosition.z * 0.068f + driftWave0 * 1.4f );
    float windDriftShade = 1.0f + (driftWave0 * 0.035f + driftWave1 * 0.018f) * smoothstep( 0.35f, 0.90f, snowCover ) * (1.0f - foliageFactor);
    float3 snowAlbedo = float3( 0.81f, 0.83f, 0.85f ) * grainShade * reliefTint * windDriftShade;
    outSnowCover = snowCover;
    return lerp( baseDiffuse, snowAlbedo, snowCover );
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
    out float outSnowCover,
    float npcSnowCover = 0.0f,
    float grassBaseProximity = 0.0f )
{
    outSnowCover = 0.0f;
    if ( npcMaterial > 0.5f )
    {
        return PLS_ApplyWinterSnowCoverWithExposure(
            1.0f, wsPosition, wsNormal, diffuseColor, snowAccumulation,
            vertLighting, vegetationMask, twoSidedBacklitMaterial, npcMaterial, outSnowCover, npcSnowCover, grassBaseProximity );
    }

    float snowWeight = saturate( snowAccumulation );
    if ( snowWeight <= 0.001f )
        return diffuseColor;

    float foliageFactor = max( saturate( vegetationMask ), saturate( twoSidedBacklitMaterial ) * 0.92f );
    if ( wsNormal.y < -0.18f && foliageFactor <= 0.01f )
        return diffuseColor;

    float rawExposure = PLS_SampleRainSkyExposure( rainShadowmap, compSampler, rainViewProj, wsPosition, vertLighting );
    if ( rawExposure <= 0.001f )
        return diffuseColor;

    return PLS_ApplyWinterSnowCoverWithExposure(
        rawExposure, wsPosition, wsNormal, diffuseColor, snowWeight,
        vertLighting, vegetationMask, twoSidedBacklitMaterial, npcMaterial, outSnowCover, npcSnowCover, grassBaseProximity );
}

void PLS_ApplyNpcWetness(
    float npcWetness,
    float snowCover,
    inout float3 diffuseColor,
    inout float specIntensity,
    inout float specPower,
    float3 wsNormal = float3( 0.0f, 1.0f, 0.0f ) )
{
    float wet = saturate( npcWetness ) * saturate( 1.0f - snowCover * 1.15f );
    if ( wet <= 0.004f )
        return;

    float luma = dot( diffuseColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
    float skinChroma = saturate( (diffuseColor.r - diffuseColor.b) * 4.2f ) * smoothstep( 0.14f, 0.36f, luma );
    float clothOrArmorMask = 1.0f - skinChroma * 0.65f;
    float topCatch = smoothstep( -0.20f, 0.72f, wsNormal.y );

    // Soaked cloth, leather & fur darken with water absorption and gain subtle saturation,
    // while keeping bare skin tone natural instead of muddy grey.
    float darkenFactor = lerp( 0.90f, 0.76f, topCatch );
    float3 saturatedWet = lerp( float3( luma, luma, luma ), diffuseColor, 1.0f + wet * 0.10f * clothOrArmorMask );
    diffuseColor = saturatedWet * lerp( 1.0f, darkenFactor, wet * clothOrArmorMask );
    specIntensity = lerp( specIntensity, max( specIntensity, lerp( 0.32f, 0.56f, topCatch ) ), wet * (1.0f - skinChroma * 0.45f) );
    specPower = lerp( specPower, lerp( 58.0f, 96.0f, topCatch ), wet );
}

float3 PLS_ApplyNpcRainSheen(
    float3 litColor,
    float3 baseDiffuse,
    float3 viewNormal,
    float3 viewDir,
    float3 wsNormal,
    float3 wsViewDir,
    float3 wsPosition,
    float npcMaterial,
    float npcWetness,
    float snowCover,
    float3 lightColor,
    float lightPosY,
    float vertLighting )
{
    float wet = saturate( npcWetness ) * saturate( 1.0f - snowCover * 1.25f );
    if ( npcMaterial <= 0.5f || wet <= 0.004f )
        return litColor;

    // Grazing Fresnel for a thin water film (~IOR 1.33) gated by upward sky reflection so
    // shoulders, hood/head and upper arm folds catch cool rain sky light without plastic outlines.
    float ndv = saturate( abs( dot( viewNormal, viewDir ) ) );
    float fresnel = pow( 1.0f - ndv, 3.2f );
    float3 reflWS = reflect( -wsViewDir, wsNormal );
    float skyReflectUp = smoothstep( -0.08f, 0.52f, reflWS.y );
    float topCatch = smoothstep( -0.15f, 0.68f, wsNormal.y );

    float baseLuma = dot( baseDiffuse, float3( 0.2126f, 0.7152f, 0.0722f ) );
    float skinChroma = saturate( (baseDiffuse.r - baseDiffuse.b) * 4.2f ) * smoothstep( 0.14f, 0.36f, baseLuma );
    float materialMask = 1.0f - skinChroma * 0.62f;

    float foldBreakup = lerp( 0.65f, 1.15f, PLS_SnowValueNoise( wsNormal.xz * 8.5f + wsPosition.xz * 0.065f ) );
    float daylightWeight = smoothstep( -0.06f, 0.18f, lightPosY );
    float sceneAmbientGate = smoothstep( 0.06f, 0.52f, vertLighting );
    float litBaseLuma = dot( max( litColor, 0.0f ), float3( 0.2126f, 0.7152f, 0.0722f ) );
    float ambientBrightness = saturate( max( litBaseLuma * 1.65f, dot( lightColor, float3( 0.2126f, 0.7152f, 0.0722f ) ) * 0.35f ) );

    float3 overcastSkyTint = lerp( float3( 0.12f, 0.16f, 0.24f ), float3( 0.44f, 0.50f, 0.58f ), daylightWeight );
    float sheenWeight = wet * fresnel * skyReflectUp * lerp( 0.32f, 1.0f, topCatch )
                      * materialMask * foldBreakup * sceneAmbientGate * ambientBrightness * lerp( 0.18f, 1.0f, daylightWeight );

    return litColor + overcastSkyTint * (sheenWeight * 0.24f);
}

float3 PLS_GetSnowLightingNormalVS(
    float3 wsPosition,
    float3 normalVS,
    matrix viewMatrix,
    float snowCover )
{
    if ( snowCover <= 0.02f )
        return normalVS;

    float2 p0 = wsPosition.xz * 0.018f;
    float2 p1 = wsPosition.xz * 0.055f + 13.7f;
    float nc = PLS_SnowValueNoise( p0 ) + 0.45f * PLS_SnowValueNoise( p1 );
    float nx = PLS_SnowValueNoise( p0 + float2( 0.14f, 0.0f ) ) + 0.45f * PLS_SnowValueNoise( p1 + float2( 0.35f, 0.0f ) );
    float nz = PLS_SnowValueNoise( p0 + float2( 0.0f, 0.14f ) ) + 0.45f * PLS_SnowValueNoise( p1 + float2( 0.0f, 0.35f ) );
    float3 driftPerturbWS = float3( nc - nx, 0.0f, nc - nz ) * (0.28f * snowCover);
    float3 driftPerturbVS = mul( float4( driftPerturbWS, 0.0f ), viewMatrix ).xyz;
    return normalize( normalVS + driftPerturbVS );
}

float PLS_GetGrassSnowCollarMask(
    float snowCover,
    float twoSidedBacklitMaterial,
    float grassBaseProximity )
{
    float collarZone = smoothstep( 0.40f, 0.78f, saturate( grassBaseProximity ) );
    return saturate( twoSidedBacklitMaterial ) * collarZone * smoothstep( 0.15f, 0.85f, snowCover );
}

float3 PLS_GetGrassSnowLightingNormalVS(
    float3 wsPosition,
    float3 normalVS,
    matrix viewMatrix,
    float snowCover,
    float grassSnowCollarMask )
{
    if ( grassSnowCollarMask > 0.001f )
    {
        float3 upNormalVS = normalize( mul( float4( 0.0f, 1.0f, 0.0f, 0.0f ), viewMatrix ).xyz );
        normalVS = normalize( lerp( normalVS, upNormalVS, grassSnowCollarMask * 0.92f ) );
    }
    return PLS_GetSnowLightingNormalVS( wsPosition, normalVS, viewMatrix, snowCover );
}

float PLS_ComputeSnowDirectNdl(
    float3 mainLightDir,
    float3 snowNormalVS,
    float frontDirect,
    float snowCover )
{
    if ( snowCover <= 0.01f )
        return frontDirect;

    // Snow subsurface light wrap blurs flat polygon crease transitions under low sun/moon light.
    float rawNdl = dot( mainLightDir, snowNormalVS );
    float wrappedNdl = saturate( (rawNdl + 0.28f) / 1.28f );
    return lerp( frontDirect, wrappedNdl, snowCover * 0.68f );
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

    // Fine crystalline glints on nearby sunlit snow grains using jittered round points (no square grid cells).
    float distFade = 1.0f - smoothstep( 450.0f, 1400.0f, viewDistance );
    float2 sparkleCoord = wsPosition.xz * 0.75f + float2( wsPosition.y * 0.31f, -wsPosition.y * 0.27f );
    float2 cellId = floor( sparkleCoord );
    float2 cellFrac = frac( sparkleCoord );
    float2 jitter = PLS_SnowHash22( cellId );
    float2 crystalCenter = float2( 0.5f, 0.5f ) + jitter * 0.36f;
    float crystalDot = 1.0f - smoothstep( 0.0f, 0.24f, length( cellFrac - crystalCenter ) );
    float cellRand = dot( jitter, float2( 0.37f, 0.63f ) ) * 0.5f + 0.5f;
    float glintThreshold = smoothstep( 0.86f, 0.98f, cellRand ) * crystalDot;
    float viewFacing = pow( saturate( dot( normalVS, V ) ), 0.6f );
    float glint = glintThreshold * smoothstep( 0.25f, 0.75f, snowCover ) * directLightVisibility * viewFacing * distFade;
    return litPixel + lightColor * (glint * 0.26f);
}

float3 PLS_ApplySurfaceFootprintsWithNormal(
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
    out float outFootprintShadow,
    out float3 outNormalPerturbWS,
    float3 wsViewDir = float3( 0.0f, 1.0f, 0.0f ) )
{
    outFootprintShadow = 1.0f;
    outNormalPerturbWS = float3( 0.0f, 0.0f, 0.0f );
    if ( trackEnabled < 0.5f || npcMaterial > 0.5f || wsNormal.y < 0.35f )
        return currentAlbedo;

    float dynamicMask = smoothstep( 0.08f, 0.40f, snowCover );
    float groundSoftDepth = saturate( softSurfaceType );
    float anyTrackSurface = max( dynamicMask, groundSoftDepth );
    if ( anyTrackSurface <= 0.001f )
        return currentAlbedo;

    float2 trackUV = (wsPosition.xz - trackOriginAndSize.xy) / max( trackOriginAndSize.z, 1.0f );
    float edgeDist = min( min( trackUV.x, 1.0f - trackUV.x ), min( trackUV.y, 1.0f - trackUV.y ) );
    float edgeFade = smoothstep( 0.01f, 0.05f, edgeDist );
    if ( edgeFade <= 0.001f )
        return currentAlbedo;

    // Fast single-tap rejection: >98% of terrain sits outside individual prints.
    float2 trackRG0 = footprintTrackMap.SampleLevel( linearSampler, saturate( trackUV ), 0 ).rg;
    if ( max( trackRG0.r, trackRG0.g ) <= 0.002f )
        return currentAlbedo;

    // 2-step view-ray parallax height shift gives genuine 3D trough depth and far-wall visibility.
    float2 parallaxDirUV = wsViewDir.xz / max( abs( wsViewDir.y ), 0.42f );
    float h0 = trackRG0.g * 0.35f - trackRG0.r;
    float2 uvStep1 = saturate( trackUV + parallaxDirUV * (h0 * 0.0026f) );
    float2 trackRG1 = footprintTrackMap.SampleLevel( linearSampler, uvStep1, 0 ).rg;
    float hMid = 0.5f * (h0 + (trackRG1.g * 0.35f - trackRG1.r));
    float2 sampleUV = saturate( trackUV + parallaxDirUV * (hMid * 0.0026f) );
    float2 trackRG = footprintTrackMap.SampleLevel( linearSampler, sampleUV, 0 ).rg;

    uint trackWidth = 2048;
    uint trackHeight = 2048;
    footprintTrackMap.GetDimensions( trackWidth, trackHeight );
    float2 trackDims = max( float2( (float)trackWidth, (float)trackHeight ), float2( 1.0f, 1.0f ) );
    float2 bilinearCoord = sampleUV * trackDims - 0.5f;
    int2 basePixel = int2( floor( bilinearCoord ) );
    int2 maxPixel = int2( trackWidth - 1u, trackHeight - 1u );
    int2 p00 = clamp( basePixel, int2( 0, 0 ), maxPixel );
    int2 p10 = clamp( basePixel + int2( 1, 0 ), int2( 0, 0 ), maxPixel );
    int2 p01 = clamp( basePixel + int2( 0, 1 ), int2( 0, 0 ), maxPixel );
    int2 p11 = clamp( basePixel + int2( 1, 1 ), int2( 0, 0 ), maxPixel );
    float encodedY = max(
        max( footprintTrackMap.Load( int3( p00, 0 ) ).b, footprintTrackMap.Load( int3( p10, 0 ) ).b ),
        max( footprintTrackMap.Load( int3( p01, 0 ) ).b, footprintTrackMap.Load( int3( p11, 0 ) ).b ) );
    if ( encodedY < 20.0f )
        return currentAlbedo;

    float stampY = (encodedY - 400.0f) * 100.0f;
    float heightMatch = 1.0f - smoothstep( 65.0f, 130.0f, abs( wsPosition.y - stampY ) );
    float slopeMask = smoothstep( 0.35f, 0.70f, wsNormal.y );

    float spatialGate = heightMatch * slopeMask * edgeFade;
    float reliefWeight = anyTrackSurface > 0.001f ? pow( saturate( anyTrackSurface ), 0.55f ) : 0.0f;
    float reliefGate = spatialGate * reliefWeight;
    float gate = spatialGate * anyTrackSurface;
    float footprintDepth = saturate( trackRG.r ) * gate;
    float footprintRim = saturate( trackRG.g ) * reliefGate;
    if ( footprintDepth <= 0.002f && footprintRim <= 0.002f )
        return currentAlbedo;

    // Smooth 4-tap bilinear cross gradient (~3cm span at 2cm/texel) for wave-like sculpted bevel normals.
    const float2 gradStep = 1.5f / trackDims;
    float2 rgL = footprintTrackMap.SampleLevel( linearSampler, saturate( sampleUV - float2( gradStep.x, 0.0f ) ), 0 ).rg;
    float2 rgR = footprintTrackMap.SampleLevel( linearSampler, saturate( sampleUV + float2( gradStep.x, 0.0f ) ), 0 ).rg;
    float2 rgD = footprintTrackMap.SampleLevel( linearSampler, saturate( sampleUV - float2( 0.0f, gradStep.y ) ), 0 ).rg;
    float2 rgU = footprintTrackMap.SampleLevel( linearSampler, saturate( sampleUV + float2( 0.0f, gradStep.y ) ), 0 ).rg;

    float hL = rgL.g * 0.50f - rgL.r * 1.15f;
    float hR = rgR.g * 0.50f - rgR.r * 1.15f;
    float hD = rgD.g * 0.50f - rgD.r * 1.15f;
    float hU = rgU.g * 0.50f - rgU.r * 1.15f;
    float2 fpGrad = float2( hL - hR, hD - hU );
    outNormalPerturbWS = float3( fpGrad.x, 0.0f, fpGrad.y ) * (lerp( 1.05f, 0.65f, dynamicMask ) * reliefGate);

    float wallSlope = saturate( length( fpGrad ) * 0.95f ) * reliefGate;
    // Gentle sky/cavity shadow along indented walls without turning white snow black in direct sun.
    outFootprintShadow = lerp( 1.0f, 0.94f, saturate( footprintDepth * 0.55f + wallSlope * 0.45f ) );

    // Compressed ground only peeks faintly through very thin frost/initial snow; deeper snow stays snow-white
    // with cool icy-blue ambient shading in the trough and subtle sunlit crest lift on the displaced rim.
    float thinSnowGroundLeak = (1.0f - smoothstep( 0.08f, 0.38f, snowCover )) * 0.24f;
    float3 compressedGround = preSnowDiffuse * float3( 0.91f, 0.92f, 0.94f );
    float3 dynAlbedo = lerp( currentAlbedo, compressedGround, footprintDepth * thinSnowGroundLeak );
    dynAlbedo *= lerp( float3( 1.0f, 1.0f, 1.0f ), float3( 0.87f, 0.90f, 0.95f ), footprintDepth * 0.72f );
    dynAlbedo *= lerp( 1.0f, 0.96f, wallSlope );
    dynAlbedo += float3( 0.03f, 0.04f, 0.045f ) * footprintRim * (1.0f - footprintDepth);

    // Monotonic ground footprint response (0.35 visible shallow print, 0.70 deeper sand print, 1.00 max depth).
    float groundImprint = saturate( trackRG.r ) * spatialGate * groundSoftDepth;
    float3 groundAlbedo = currentAlbedo * lerp( float3( 1.0f, 1.0f, 1.0f ), float3( 0.52f, 0.50f, 0.47f ), groundImprint );
    groundAlbedo *= lerp( 1.0f, 0.74f, wallSlope );
    groundAlbedo *= (1.0f + footprintRim * 0.20f * (1.0f - footprintDepth));

    float groundWeight = (groundSoftDepth > 0.01f ? 1.0f : 0.0f) * (1.0f - dynamicMask);
    float3 result = currentAlbedo;
    result = lerp( result, groundAlbedo, groundWeight );
    result = lerp( result, dynAlbedo, dynamicMask );
    return result;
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
    float3 unusedPerturb;
    return PLS_ApplySurfaceFootprintsWithNormal(
        footprintTrackMap, linearSampler, trackOriginAndSize, trackEnabled,
        wsPosition, wsNormal, currentAlbedo, preSnowDiffuse, snowCover,
        softSurfaceType, npcMaterial, outFootprintShadow, unusedPerturb );
}

float3 PLS_GetFootprintNormalPerturbWS(
    Texture2D footprintTrackMap,
    SamplerState linearSampler,
    float3 trackOriginAndSize,
    float trackEnabled,
    float3 wsPosition,
    float3 wsNormal,
    float snowCover,
    float softSurfaceType,
    float npcMaterial )
{
    float unusedShadow;
    float3 perturbWS;
    PLS_ApplySurfaceFootprintsWithNormal(
        footprintTrackMap, linearSampler, trackOriginAndSize, trackEnabled,
        wsPosition, wsNormal, float3( 0.0f, 0.0f, 0.0f ), float3( 0.0f, 0.0f, 0.0f ), snowCover,
        softSurfaceType, npcMaterial, unusedShadow, perturbWS );
    return perturbWS;
}

float3 PLS_GetFootprintNormalPerturbVS(
    Texture2D footprintTrackMap,
    SamplerState linearSampler,
    float3 trackOriginAndSize,
    float trackEnabled,
    float3 wsPosition,
    float3 wsNormal,
    float3 normalVS,
    matrix viewMatrix,
    float snowCover,
    float softSurfaceType,
    float npcMaterial )
{
    float3 perturbWS = PLS_GetFootprintNormalPerturbWS(
        footprintTrackMap, linearSampler, trackOriginAndSize, trackEnabled,
        wsPosition, wsNormal, snowCover, softSurfaceType, npcMaterial );
    if ( dot( perturbWS, perturbWS ) <= 1e-8f )
        return normalVS;

    float3 perturbVS = mul( float4( perturbWS, 0.0f ), viewMatrix ).xyz;
    return normalize( normalVS + perturbVS );
}

void PLS_ApplyWetPointLightSurfaceWithExposure(
    float skyExposure,
    float3 wsNormal,
    float sceneWetness,
    float ssrStrength,
    float snowCover,
    float twoSidedBacklitMaterial,
    float npcMaterial,
    inout float3 diffuseColor,
    inout float specIntensity,
    inout float specPower )
{
    float wetInput = saturate( sceneWetness ) * saturate( ssrStrength ) * saturate( 1.0f - snowCover * 0.88f );
    if ( wetInput <= 0.002f || npcMaterial > 0.5f || twoSidedBacklitMaterial > 0.5f || wsNormal.y < 0.25f || skyExposure <= 0.002f )
        return;

    float upward = smoothstep( 0.25f, 0.85f, wsNormal.y );
    float wetFactor = wetInput * skyExposure * upward;
    if ( wetFactor <= 0.002f )
        return;

    // Porous darkening and crisp glossy sheen for torches/campfires/lanterns on rain-soaked stone & thin ice.
    diffuseColor *= lerp( 1.0f, 0.62f, wetFactor * (1.0f - snowCover * 0.65f) );
    specIntensity = lerp( specIntensity, max( specIntensity, 0.62f ), wetFactor );
    specPower = lerp( specPower, 136.0f, wetFactor );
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
    float wetInput = saturate( sceneWetness ) * saturate( ssrStrength ) * saturate( 1.0f - snowCover * 0.88f );
    if ( wetInput <= 0.002f || npcMaterial > 0.5f || twoSidedBacklitMaterial > 0.5f || wsNormal.y < 0.25f )
        return;

    float skyExposure = PLS_SampleRainSkyExposureFast( rainShadowmap, compSampler, rainViewProj, wsPosition, vertLighting );
    PLS_ApplyWetPointLightSurfaceWithExposure(
        skyExposure, wsNormal, sceneWetness, ssrStrength, snowCover,
        twoSidedBacklitMaterial, npcMaterial, diffuseColor, specIntensity, specPower );
}

void PLS_DecodeNpcWeather( float gb3Z, out float outNpcSnow, out float outNpcWet )
{
    float encoded = max( gb3Z, 0.0f );
    outNpcSnow = saturate( fmod( encoded, 2.0f ) / 0.99f );
    outNpcWet = saturate( floor( encoded * 0.5f + 0.01f ) / 15.0f );
}

void PLS_PrepareDeferredPointLightSurfaceEx(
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
    out float outFootprintShadow,
    out float3 outFootprintPerturbWS,
    float3 wsViewDir = float3( 0.0f, 1.0f, 0.0f ) )
{
    outFootprintShadow = 1.0f;
    outFootprintPerturbWS = float3( 0.0f, 0.0f, 0.0f );
    float softSurfaceType = 0.0f;
    float ssrStrength = saturate( gb3Z );
    if ( npcMaterial <= 0.5f && twoSidedBacklitMaterial <= 0.5f && gb3Z < -1.5f )
    {
        float absVal = -gb3Z;
        float bucket = floor( absVal * 0.5f + 0.02f );
        softSurfaceType = saturate( bucket * 0.05f );
        ssrStrength = saturate( absVal - bucket * 2.0f );
    }
    float grassBaseProximity = twoSidedBacklitMaterial > 0.5f ? saturate( gb3Z ) : 0.0f;
    float npcSnow = 0.0f;
    float npcWet = 0.0f;
    if ( npcMaterial > 0.5f )
    {
        softSurfaceType = 0.0f;
        ssrStrength = 0.0f;
        PLS_DecodeNpcWeather( gb3Z, npcSnow, npcWet );
    }

    // Sample RainShadowmap at most ONCE (5-tap fast kernel) for both snow and wetness on deferred pointlight pixels.
    float sharedExposure = 1.0f;
    if ( npcMaterial <= 0.5f )
    {
        float foliageFactor = max( saturate( vegetationMask ), saturate( twoSidedBacklitMaterial ) * 0.92f );
        bool needSnow = (snowAccumulation > 0.001f) && (wsNormal.y >= -0.18f || foliageFactor > 0.01f);
        bool needWet = (sceneWetness * ssrStrength > 0.002f) && (twoSidedBacklitMaterial <= 0.5f && vegetationMask <= 0.5f && wsNormal.y >= 0.25f);
        if ( needSnow || needWet )
        {
            sharedExposure = PLS_SampleRainSkyExposureFast( rainShadowmap, compSampler, rainViewProj, wsPosition, vertLighting );
        }
        else
        {
            sharedExposure = 0.0f;
        }
    }

    float3 preSnowDiffuse = diffuseColor;
    float snowCover = 0.0f;
    diffuseColor = PLS_ApplyWinterSnowCoverWithExposure(
        sharedExposure,
        wsPosition, wsNormal, preSnowDiffuse, snowAccumulation,
        vertLighting, vegetationMask, twoSidedBacklitMaterial, npcMaterial, snowCover, npcSnow, grassBaseProximity );
    diffuseColor = PLS_ApplySurfaceFootprintsWithNormal(
        footprintTrackMap, linearSampler,
        footprintOriginAndSize, footprintEnabled,
        wsPosition, wsNormal, diffuseColor, preSnowDiffuse,
        snowCover, softSurfaceType, npcMaterial, outFootprintShadow, outFootprintPerturbWS, wsViewDir );
    specIntensity = lerp( specIntensity, 0.22f, snowCover );
    specPower = lerp( specPower, 28.0f, snowCover );
    float fpSlopeSpec = saturate( length( outFootprintPerturbWS ) * 0.35f );
    specIntensity = lerp( specIntensity, max( specIntensity, 0.34f ), fpSlopeSpec );

    if ( npcMaterial > 0.5f )
    {
        PLS_ApplyNpcWetness( npcWet, snowCover, diffuseColor, specIntensity, specPower, wsNormal );
    }

    PLS_ApplyWetPointLightSurfaceWithExposure(
        sharedExposure,
        wsNormal, sceneWetness, ssrStrength, snowCover,
        max( twoSidedBacklitMaterial, vegetationMask ), npcMaterial,
        diffuseColor, specIntensity, specPower );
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
    float3 unusedPerturb;
    PLS_PrepareDeferredPointLightSurfaceEx(
        rainShadowmap, compSampler, rainViewProj,
        footprintTrackMap, linearSampler, footprintOriginAndSize, footprintEnabled,
        snowAccumulation, sceneWetness, wsPosition, wsNormal, vertLighting,
        vegetationMask, twoSidedBacklitMaterial, npcMaterial, gb3Z,
        diffuseColor, specIntensity, specPower, outFootprintShadow, unusedPerturb );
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

// Directional hemisphere + soft sky-wrap + subtle sky specular for shadowed/overcast daylight,
// keeping normalmaps, POM relief, and footprint walls dimensional when direct sun == 0.
float3 PLS_ComputeShadowedDaylightLighting(
    float3 diffuseColor,
    float3 shadowNormalWS,
    float3 shadowNormalVS,
    float3 mainLightDirVS,
    float4 lightColor,
    float shadowStrength,
    float sunStrength,
    float shadowAO,
    float worldAO,
    float sun,
    float spec,
    float specMod )
{
    float hemiT = saturate( shadowNormalWS.y * 0.5f + 0.5f );
    float hemiFactor = lerp( 0.84f, 1.14f, hemiT );
    float3 hemiTint = lerp( float3( 1.03f, 1.00f, 0.96f ), float3( 0.97f, 0.99f, 1.04f ), hemiT );

    float skyWrap = saturate( dot( shadowNormalVS, mainLightDirVS ) * 0.5f + 0.5f );
    float keyWrapFactor = lerp( 0.88f, 1.12f, skyWrap );

    float3 skySpecColor = lerp( float3( 0.75f, 0.80f, 0.90f ), lightColor.rgb, 0.35f ) * sunStrength;
    float shadowSpecWeight = 0.14f * (0.45f + 0.55f * hemiT);
    float3 specBare = spec * lerp( skySpecColor * shadowSpecWeight, lightColor.rgb, sun );
    float3 specColored = saturate( lerp( specBare, specBare * diffuseColor, specMod ) );

    float3 shadowBase = diffuseColor * shadowStrength * sunStrength * shadowAO * hemiFactor * keyWrapFactor * hemiTint;
    float3 litBase = diffuseColor * lightColor.rgb * lightColor.a * worldAO;
    return lerp( shadowBase, litBase, sun ) + specColored;
}

#endif // !defined(__cplusplus)

#endif // POINT_LIGHT_SHADOWS_H
