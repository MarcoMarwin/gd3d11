//--------------------------------------------------------------------------------------
// Dynamic Sky Cubemap Pixel Shader for G2D3D11
// Evaluates real-time 360-degree atmospheric sky radiance for cubemap faces
//--------------------------------------------------------------------------------------

#define ENABLE_LOW_CLOUDS 1
#include <AtmosphericScattering.h>

SamplerState SS_Linear : register( s0 );
Texture2D TX_Texture0 : register( t0 ); // Clouds
Texture2D TX_Texture1 : register( t1 ); // Night / Stars
Texture2D TX_Texture2 : register( t2 ); // Moon
Texture2D TX_RainCloud : register( t3 ); // Rain clouds

cbuffer SkyCubemapFaceBuffer : register( b0 )
{
    int FaceIndex;
    float3 FacePadding;
};

struct VS_OUTPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay   : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float3 GetCubeFaceDirection(int face, float2 uv)
{
    float u = 2.0f * uv.x - 1.0f;
    float v = 2.0f * uv.y - 1.0f;
    float3 dir = float3(0.0f, 0.0f, 0.0f);
    switch (face)
    {
        case 0: dir = float3( 1.0f, -v, -u); break; // +X
        case 1: dir = float3(-1.0f, -v,  u); break; // -X
        case 2: dir = float3( u,  1.0f,  v); break; // +Y
        case 3: dir = float3( u, -1.0f, -v); break; // -Y
        case 4: dir = float3( u, -v,  1.0f); break; // +Z
        case 5: dir = float3(-u, -v, -1.0f); break; // -Z
    }
    return normalize(dir);
}

float GetMoonTextureMask(float3 worldPosition)
{
    float3 localPosition = worldPosition - AC_SpherePosition;
    float3 skyDirection = normalize(localPosition - AC_CameraPos);
    float3 moonDirection = normalize(AC_MoonPos);

    float3 referenceUp = abs(moonDirection.y) > 0.98f
        ? float3(0.0f, 0.0f, 1.0f)
        : float3(0.0f, 1.0f, 0.0f);
    float3 moonRight = normalize(cross(referenceUp, moonDirection));
    float3 moonUp = normalize(cross(moonDirection, moonRight));

    float forward = dot(skyDirection, moonDirection);
    float2 tangentPosition = float2(
        dot(skyDirection, moonRight),
        dot(skyDirection, moonUp)) / max(0.001f, forward);

    const float moonAngularHalfSize = 0.08f;
    float2 moonUV = float2(0.5f, 0.5f) +
        tangentPosition / (moonAngularHalfSize * 2.0f);
    moonUV.y = 1.0f - moonUV.y;

    float2 inside = step(0.0f, moonUV) * step(moonUV, 1.0f);
    float boundsMask = inside.x * inside.y * step(0.0f, forward);
    float4 moonTexture = TX_Texture2.Sample(SS_Linear, saturate(moonUV));
    float moonLuminance = max(moonTexture.r, max(moonTexture.g, moonTexture.b));
    float textureMask = smoothstep(0.005f, 0.03f, moonLuminance);
    float horizonMask = smoothstep(-0.01f, 0.03f, skyDirection.y);
    return boundsMask * textureMask * GetRainSkyVisibility() * horizonMask;
}

float3 ApplyMoonTexture(float3 worldPosition)
{
    float3 localPosition = worldPosition - AC_SpherePosition;
    float3 skyDirection = normalize(localPosition - AC_CameraPos);
    float3 moonDirection = normalize(AC_MoonPos);

    float3 referenceUp = abs(moonDirection.y) > 0.98f
        ? float3(0.0f, 0.0f, 1.0f)
        : float3(0.0f, 1.0f, 0.0f);
    float3 moonRight = normalize(cross(referenceUp, moonDirection));
    float3 moonUp = normalize(cross(moonDirection, moonRight));

    float forward = dot(skyDirection, moonDirection);
    float2 tangentPosition = float2(
        dot(skyDirection, moonRight),
        dot(skyDirection, moonUp)) / max(0.001f, forward);

    const float moonAngularHalfSize = 0.08f;
    float2 moonUV = float2(0.5f, 0.5f) +
        tangentPosition / (moonAngularHalfSize * 2.0f);
    moonUV.y = 1.0f - moonUV.y;

    float2 inside = step(0.0f, moonUV) * step(moonUV, 1.0f);
    float boundsMask = inside.x * inside.y * step(0.0f, forward);
    float4 moonTexture = TX_Texture2.Sample(SS_Linear, saturate(moonUV));
    return moonTexture.rgb * boundsMask * GetRainSkyVisibility();
}

float4 RenderRainCloudDeck(float3 worldPosition, float rainCloudWeight)
{
    // Build 306 exact upper-hemisphere rain cloud projection:
    float3 skyDirection = normalize(worldPosition - AC_SpherePosition);
    float2 wind = float2(0.00028f, 0.00014f) * AC_Time;
    float2 parallax = AC_WorldCameraPos.xz * 0.0000012f;
    float2 cloudUV = skyDirection.xz * 1.55f + wind + parallax + float2(0.17f, 0.43f);
    float3 sample0 = TX_RainCloud.Sample(SS_Linear, cloudUV).rgb;
    float luma = dot(sample0, float3(0.2126f, 0.7152f, 0.0722f));
    float structure = smoothstep(0.18f, 0.62f, luma);

    float2 lightPlane = normalize(AC_LightPos.xz + float2(0.001f, 0.001f));
    float shiftedLuma = dot(
        TX_RainCloud.Sample(SS_Linear, cloudUV + lightPlane * 0.030f).rgb,
        float3(0.2126f, 0.7152f, 0.0722f));
    float relief = saturate(0.58f + (luma - shiftedLuma) * 2.2f);

    float dayWeight = saturate(AC_LightPos.y * 4.0f + 0.10f);
    float3 dayCloud = lerp(float3(0.24f, 0.25f, 0.25f), float3(0.46f, 0.47f, 0.47f), structure) * lerp(0.88f, 1.06f, relief);
    dayCloud += ComputeRainCloudSunScattering(skyDirection, structure, dayWeight);
    // Naechtliche Wolkendecke: Aufgehellt fuer natuerliche naechtliche Himmelsleuchtkraft (Mond-/Nachtatmosphaere),
    // damit in Pfuetzen-Reflexionen ein klarer Kontrast zwischen hellem Nachthimmel und dunkler Geometrie entsteht:
    float3 nightCloud = lerp(float3(0.048f, 0.068f, 0.105f), float3(0.145f, 0.180f, 0.255f), structure);
    float3 cloudColor = lerp(nightCloud, dayCloud, dayWeight);
    cloudColor += float3(0.12f, 0.16f, 0.25f) * AC_MoonVisibility * (0.35f + structure * 0.65f);

    // Soft transition into neutral grey rain haze towards the horizon:
    float3 cameraViewDir = normalize(worldPosition - AC_SpherePosition - AC_CameraPos);
    float3 dayHaze = float3(0.31f, 0.32f, 0.33f);
    float3 nightHaze = float3(0.075f, 0.095f, 0.140f);
    float3 rainHaze = lerp(nightHaze, dayHaze, dayWeight);
    rainHaze += float3(0.10f, 0.14f, 0.22f) * AC_MoonVisibility * 0.035f;

    float horizonHazeBlend = 1.0f - smoothstep(0.00f, 0.08f, cameraViewDir.y);
    cloudColor = lerp(cloudColor, rainHaze, horizonHazeBlend);

    float structuredWeight = ComputeStructuredRainCloudWeight(rainCloudWeight, structure);
    float opacity = saturate(0.98f + structure * 0.02f) * structuredWeight;
    return float4(cloudColor, opacity);
}

float3 RenderAtmosphericHorizon(float3 dir, float3 skyColor)
{
    // Natural atmospheric horizon & grounded fog transition:
    // Below the horizon (dir.y < 0), smoothly blend the sky horizon glow
    // into a grounded haze/ambient tone without artificial procedural mountain ridges.
    // The real 3D world geometry (terrain, cliffs, mountains, trees, houses) is rendered
    // in Stage 2 directly on top with depth testing.
    float horizonGlow = smoothstep(-0.15f, 0.05f, dir.y);
    float3 groundAmbient = skyColor * 0.45f + float3(0.015f, 0.020f, 0.025f) * AC_NightFogBrightness;

    // During rain, dense fog merges the horizon seamlessly
    float rainHaze = saturate(AC_RainFXWeight);
    float3 fogColor = lerp(skyColor * 0.70f, float3(0.18f, 0.20f, 0.22f), rainHaze);
    groundAmbient = lerp(groundAmbient, fogColor, rainHaze * 0.65f);

    return lerp(groundAmbient, skyColor, horizonGlow);
}

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
    float3 dir = GetCubeFaceDirection(FaceIndex, input.vTexcoord);

    // Water and puddle reflections bounce upwards into the sky. For cubemap
    // directions that dip towards or below the horizon (wave troughs, steep angles),
    // clamp the elevation smoothly so we sample the horizon glow rather than the
    // subterranean black void.
    float skyY = max(dir.y, 0.003f);
    float3 skyDir = normalize(float3(dir.x, skyY, dir.z));

    // Analytically intersect the view ray from camera position with the outer
    // atmosphere sphere (radius AC_OuterRadius).
    // In Gothic's atmosphere model, the camera is at AC_CameraPos (0, 820000, 0)
    // relative to AC_SpherePosition (center of the earth).
    float B = 2.0f * dot(AC_CameraPos, skyDir);
    float C = dot(AC_CameraPos, AC_CameraPos) - AC_OuterRadius * AC_OuterRadius;
    float det = max(0.0f, B * B - 4.0f * C);
    float tFar = 0.5f * (-B + sqrt(det));

    float3 spherePoint = AC_CameraPos + skyDir * tFar;
    float3 worldPos = AC_SpherePosition + spherePoint;

    float3 atmoColor = ApplyAtmosphericScatteringSky(worldPos) * 2.0f;

    float cubemapHorizonMask = smoothstep(0.0f, 0.06f, dir.y);
    float starHorizonMask = smoothstep(0.0f, 0.05f, dir.y);

    float4 clouds = TX_Texture0.Sample(SS_Linear, 0.5f + worldPos.xz / 200000.0f + frac(AC_Time * 0.001f));
    float4 night = TX_Texture1.Sample(SS_Linear, 0.5f + worldPos.xz / 200000.0f + frac(AC_Time * 0.0001f));
    clouds.rgb *= lerp(atmoColor, 1.0f, saturate(AC_LightPos.y));
    night.rgb = lerp(0.0f, night.rgb, saturate(-AC_LightPos.y * 4.0f));
    night.rgb *= GetRainSkyVisibility() * starHorizonMask;
    float moonSkyMask = GetMoonTextureMask(worldPos);
    night.rgb *= 1.0f - moonSkyMask;
    atmoColor += night.rgb * 0.4f;
    atmoColor += ApplyMoonTexture(worldPos);

    float rainCloudWeight = GetRainCloudTransitionWeight();
    float clearCloudWeight = 1.0f - rainCloudWeight * 0.85f;

    atmoColor = lerp(atmoColor, clouds.rgb, clouds.a * 0.4f * clearCloudWeight * cubemapHorizonMask);

    [branch]
    if (AC_Pad12 > 0.5f && AC_LowCloudDensity > 0.001f && AC_RainFXWeight < 0.58f && dir.y > -0.02f)
    {
        float nightTimeBlend = smoothstep(0.0f, 1.0f, saturate(-AC_LightPos.y * 4.0f))
            * saturate(AC_EnableNightAtmosphere);
        float4 lowClouds = ComputeWorldLowCloudVolumeWithSteps(
            AC_WorldCameraPos,
            AC_WorldCameraPos + skyDir * 100000.0f,
            100000.0f,
            1.0f,
            AC_LowCloudPad0,
            float3(0.78f, 0.78f, 0.78f),
            nightTimeBlend,
            6);
        lowClouds = ResolveLowCloudLayer(lowClouds, atmoColor);
        float worldFogCloudVisibility = 1.0f - smoothstep(0.08f, 0.55f, saturate(AC_Pad13));
        float cloudHorizonFade = smoothstep(-0.02f, 0.06f, dir.y);
        float lowCloudFade = worldFogCloudVisibility * cloudHorizonFade;
        atmoColor = atmoColor * (1.0f - lowClouds.a * lowCloudFade) + lowClouds.rgb * lowCloudFade;
    }

    [branch]
    if (rainCloudWeight > 0.001f)
    {
        float4 rainClouds = RenderRainCloudDeck(worldPos, rainCloudWeight);
        atmoColor = lerp(atmoColor, rainClouds.rgb, rainClouds.a);
    }

    // Natural atmospheric horizon transition for Stage 1 sky dome
    float3 finalCubemapColor = RenderAtmosphericHorizon(dir, atmoColor);

    return float4(max(finalCubemapColor, 0.0f), 1.0f);
}
