//--------------------------------------------------------------------------------------
// Dynamic Sky Cubemap Pixel Shader for G2D3D11
// Evaluates real-time 360-degree atmospheric sky radiance for cubemap faces
//--------------------------------------------------------------------------------------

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
    return boundsMask * textureMask * GetRainSkyVisibility();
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

float4 RenderRainCloudDeck(float3 worldPosition)
{
    float3 skyDirection = normalize(worldPosition - AC_SpherePosition);
    float horizonMask = smoothstep(0.0f, 0.085f, skyDirection.y);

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
    float3 nightCloud = lerp(float3(0.012f, 0.017f, 0.027f), float3(0.070f, 0.088f, 0.120f), structure);
    float3 cloudColor = lerp(nightCloud, dayCloud, dayWeight);
    cloudColor += float3(0.10f, 0.13f, 0.19f) * AC_MoonVisibility * structure * 0.035f;

    float opacity = saturate((0.98f + structure * 0.02f) * horizonMask);
    return float4(cloudColor, opacity);
}

float CalculateMountainCrest(float azim)
{
    float m1 = sin(azim * 2.0f + 0.5f) * 0.045f;
    float m2 = cos(azim * 5.0f - 1.2f) * 0.030f;
    float m3 = sin(azim * 11.0f + 2.1f) * 0.018f;
    float m4 = cos(azim * 23.0f - 0.7f) * 0.009f;
    float m5 = sin(azim * 47.0f + 1.8f) * 0.004f;
    float raw = m1 + m2 + m3 + m4 + m5;
    float ridge = 0.035f - abs(m2 * 0.8f + m3 * 0.6f);
    return max(raw + ridge * 0.5f + 0.015f, -0.010f);
}

float3 RenderTerrainHorizon(float3 dir, float3 skyColor, float azim)
{
    float crest = CalculateMountainCrest(azim);

    // Above the highest mountain ridge, purely sky
    if (dir.y > crest + 0.035f)
        return skyColor;

    // Mountain surface normal derived from horizontal crest derivative
    float dElev = CalculateMountainCrest(azim + 0.025f) - CalculateMountainCrest(azim - 0.025f);
    float3 mountainNormal = normalize(float3(-dir.z * dElev * 10.0f - dir.x * 0.40f, 0.82f, dir.x * dElev * 10.0f - dir.z * 0.40f));

    // Directional sunlight & moonlight
    float3 sunDir = normalize(AC_LightPos);
    float NdotL = max(dot(mountainNormal, sunDir), 0.0f);
    float3 moonDir = normalize(AC_MoonPos);
    float NdotM = max(dot(mountainNormal, moonDir), 0.0f);

    // Sun illumination with warm sunrise/sunset alpenglow
    float sunElev = saturate(AC_LightPos.y * 3.5f + 0.10f);
    float3 sunColor = lerp(float3(1.45f, 0.75f, 0.42f), float3(1.15f, 1.10f, 1.0f), smoothstep(0.05f, 0.35f, AC_LightPos.y));
    float3 directSun = sunColor * NdotL * sunElev * AC_SunVisibility;

    // Cool moonlight for night
    float3 directMoon = float3(0.08f, 0.12f, 0.18f) * NdotM * AC_MoonVisibility;

    // Ambient light from sky dome and nocturnal fog
    float3 ambientLight = skyColor * 0.32f + float3(0.03f, 0.04f, 0.05f) * AC_NightFogBrightness;

    // Multi-tier terrain albedo: Granite peaks -> pine forest slopes -> dark valley earth
    float slopeDepth = saturate((crest - dir.y) * 12.0f);
    float3 rockColor = float3(0.26f, 0.25f, 0.23f);
    float3 forestColor = float3(0.08f, 0.14f, 0.07f);
    float3 groundColor = float3(0.16f, 0.14f, 0.11f);

    float3 albedo = lerp(rockColor, forestColor, smoothstep(0.10f, 0.55f, slopeDepth));
    albedo = lerp(albedo, groundColor, smoothstep(0.55f, 1.0f, slopeDepth));

    // Total lit terrain
    float3 litTerrain = albedo * (ambientLight + directSun + directMoon);

    // Distance aerial haze / fog
    float hazeFactor = lerp(0.35f, 0.85f, saturate(AC_RainFXWeight));
    float3 fogColor = lerp(skyColor * 0.75f, float3(0.20f, 0.22f, 0.24f), saturate(AC_RainFXWeight));
    litTerrain = lerp(litTerrain, fogColor, hazeFactor * 0.45f);

    // Anti-aliased crest transition against the sky
    float crestTransition = smoothstep(crest - 0.005f, crest + 0.005f, dir.y);
    return lerp(litTerrain, skyColor, crestTransition);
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

    float4 clouds = TX_Texture0.Sample(SS_Linear, 0.5f + worldPos.xz / 200000.0f + frac(AC_Time * 0.001f));
    float4 night = TX_Texture1.Sample(SS_Linear, 0.5f + worldPos.xz / 200000.0f + frac(AC_Time * 0.0001f));
    clouds.rgb *= lerp(atmoColor, 1.0f, saturate(AC_LightPos.y));
    night.rgb = lerp(0.0f, night, saturate(-AC_LightPos.y * 4.0f));
    night.rgb *= GetRainSkyVisibility();
    float moonSkyMask = GetMoonTextureMask(worldPos);
    night.rgb *= 1.0f - moonSkyMask;
    atmoColor += night.rgb * 0.4f;
    atmoColor += ApplyMoonTexture(worldPos);

    float rainCloudWeight = GetRainCloudTransitionWeight();
    float clearCloudWeight = 1.0f - rainCloudWeight * 0.85f;

    atmoColor = lerp(atmoColor, clouds.rgb, clouds.a * 0.4f * clearCloudWeight);

    [branch]
    if (rainCloudWeight > 0.001f)
    {
        float4 rainClouds = RenderRainCloudDeck(worldPos);
        atmoColor = lerp(atmoColor, rainClouds.rgb, rainClouds.a * rainCloudWeight);
    }

    // Integrate dynamic 360-degree terrain, mountain silhouettes and grounded horizon
    float azim = atan2(dir.z, dir.x);
    float3 finalCubemapColor = RenderTerrainHorizon(dir, atmoColor, azim);

    return float4(max(finalCubemapColor, 0.0f), 1.0f);
}
