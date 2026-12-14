//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------
#include <DS_Defines.h>
#include "DepthReconstruction.h"

#include <AtmosphericScattering.h>
// NW_MISC_OILLAMP_02 emission helpers. Kept local so shader deployment needs
// no additional include file.
float OilLampBrightnessMask(float3 diffuseColor)
{
    const float luminance = dot(diffuseColor, float3(0.2126f, 0.7152f, 0.0722f));
    return smoothstep(0.32f, 0.82f, luminance);
}

float3 DecodeOilLampLightColor(float encoded)
{
    const uint paletteIndex = min((uint)round(saturate(encoded) * (255.0f / 32.0f)), 7u);
    if (paletteIndex == 1u) return float3(237.0f, 211.0f, 165.0f) * (1.0f / 255.0f);
    if (paletteIndex == 2u) return float3(255.0f,  64.0f,  32.0f) * (1.0f / 255.0f);
    if (paletteIndex == 3u) return float3(237.0f, 211.0f, 165.0f) * (1.0f / 255.0f);
    if (paletteIndex == 4u) return float3( 64.0f, 255.0f,  80.0f) * (1.0f / 255.0f);
    if (paletteIndex == 5u) return float3( 48.0f, 220.0f, 255.0f) * (1.0f / 255.0f);
    if (paletteIndex == 6u) return float3( 64.0f, 105.0f, 255.0f) * (1.0f / 255.0f);
    if (paletteIndex == 7u) return float3(190.0f,  64.0f, 255.0f) * (1.0f / 255.0f);
    return 0.0f;
}

float3 ComputeOilLampEmission(float3 diffuseColor, float3 linkedLightColor)
{
    const float3 linearLightColor = pow(saturate(linkedLightColor), 2.2f);
    return linearLightColor * OilLampBrightnessMask(diffuseColor) * 1.10f;
}

#ifndef MAX_CSM_CASCADES
#define MAX_CSM_CASCADES 4
#endif

cbuffer DS_ScreenQuadConstantBuffer : register(b0)
{
    float4 SQ_ProjParams; // x = 1/P._11, y = 1/P._22, z = P._43, w = P._33
    matrix SQ_InvView;
    matrix SQ_View;

    matrix SQ_RainViewProj;

    float3 SQ_LightDirectionVS;
    float SQ_ShadowmapSize;

    float4 SQ_LightColor;
    matrix SQ_ShadowViewProj[MAX_CSM_CASCADES];

    float SQ_ShadowStrength;
    float SQ_ShadowAOStrength;
    float SQ_WorldAOStrength;
    float SQ_ShadowSoftness;

    uint SQ_FrameIndex;
    float2 SQ_JitterOffset;
    float SQ_LightSize;

    // Cascade atlas UV rect (xy = offset, zw = scale); unused for texture arrays.
    float4 SQ_CascadeAtlasRect[MAX_CSM_CASCADES];
    float4 SQ_CascadeLightDirectionWS[MAX_CSM_CASCADES];
    float4 SQ_ShadowRuntimeParams;
    float4 SQ_ShadowCascadeRuntimeParams;
    float4 SQ_ShadowCascadeSplits;
    float4 SQ_CascadeShadowResolution;
    float4 SQ_CascadeTexelSize;
    float4 SQ_ShadowAtlasSize;
};

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register(s0);
SamplerState SS_samMirror : register(s1);
SamplerComparisonState SS_Comp : register(s2);
Texture2D TX_Diffuse : register(t0);
Texture2D TX_Nrm : register(t1);
Texture2D TX_Depth : register(t2);
#if SHADOW_ATLAS
Texture2D TX_ShadowmapAtlas : register(t3);
#else
Texture2DArray TX_ShadowmapArray : register(t3);
#endif
Texture2D TX_RainShadowmap : register(t4);
Texture2D TX_SI_SP : register(t7);
Texture2D TX_ShadowBlueNoise : register(t8);
Texture2D TX_FootprintTrackMap : register(t18);
Texture2D TX_WaterSurfaceHeight : register(t19);

#include "ShadowSampling.h"
#include "include/PointLightShadows.h"


//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
    float2 vTexCoord : TEXCOORD0;
    float3 vEyeRay : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float3 VSPositionFromDepth(float depth, float2 vTexCoord)
{
    return ReconstructVSPositionFromDepthReverseZInfinite( depth, vTexCoord - SQ_JitterOffset, SQ_ProjParams.xy ) * SQ_ProjParams.z;
}

//--------------------------------------------------------------------------------------
// Blinn-Phong Lighting Reflection Model
//--------------------------------------------------------------------------------------
float CalcBlinnPhongLighting(float3 N, float3 H)
{
    return saturate(dot(N, H));
}


//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
float4 PSMain(PS_INPUT Input) : SV_TARGET
{
	// Get screen UV
    float2 uv = Input.vTexCoord;

	// Look up the diffuse color
    float4 diffuse = TX_Diffuse.Sample(SS_Linear, uv);
    float vertLighting = diffuse.a;

	// Sample depth first to detect sky pixels (reversed-Z: sky has depth == 0.0)
    float expDepth = TX_Depth.Sample(SS_Linear, uv).r;
    if (!(expDepth > 0.0f))
        // Sky pixel - no geometry was written, just return the diffuse (sky) color
        return float4(diffuse.rgb, 1);

	// Get the second GBuffer
    float2 gb2 = TX_Nrm.Sample(SS_Linear, uv).xy;

	// Decode the view-space normal from octahedral R16G16_SNORM
    float3 normal = DecodeNormalGBuffer(gb2);

	// Get specular parameters
    float4 gb3 = TX_SI_SP.Sample(SS_Linear, uv);
    float twoSidedBacklitMaterial = gb3.x < -2.0f ? 1.0f : 0.0f;
    float npcMaterial = (gb3.x < -0.5f && gb3.x >= -2.0f) ? 1.0f : 0.0f;
    float specIntensity = twoSidedBacklitMaterial > 0.5f ? max(-gb3.x - 3.0f, 0.0f)
        : (npcMaterial > 0.5f ? max(-gb3.x - 1.0f, 0.0f) : gb3.x);
    float alphaTestedMaterial = gb3.y < 0.0f ? 1.0f : 0.0f;
    float vegetationMaterial = alphaTestedMaterial * (1.0f - npcMaterial);
    float specPower = alphaTestedMaterial > 0.5f ? max(-gb3.y - 1.0f, 1.0f) : gb3.y;
	float vegetationMask = PLS_ComputeBacklitVegetationMask(diffuse.rgb, vegetationMaterial, twoSidedBacklitMaterial);
	float vegetationReceiverMask = max(vegetationMask, alphaTestedMaterial * twoSidedBacklitMaterial);

	// Reconstruct VS World Position from depth
    float3 vsPosition = VSPositionFromDepth(expDepth, uv);
    float3 wsPosition = mul(float4(vsPosition, 1), SQ_InvView).xyz;
    float3 wsNormal = normalize(mul(float4(normal, 0.0f), SQ_InvView).xyz);
    float3 V = normalize(-vsPosition);

	float shadow = vertLighting;
#if SHD_ENABLE
	if (UseRuntimeWorldShadows())
	{
		// CSM: Use soft cascaded shadow map with configurable softness
        if (AC_SunVisibility > 0.001f || AC_MoonVisibility > 0.001f) // sample the single active sun or moon shadow map
		{
			float3 wsLightDirection = normalize(mul(float4(SQ_LightDirectionVS, 0.0f), SQ_InvView).xyz);
			// Rotate the taps from the screen position.
			shadow = ComputeCascadedShadowValueSoft(
				wsPosition, wsNormal, wsLightDirection, vegetationReceiverMask,
				vsPosition.z, vertLighting, 0.0f, Input.vPosition.xy);
		} else {
            // Night-time sky ambient:
            // saturate(wsNormal.y) restricts the value to [0, 1].
            // Facing up = 1, Facing sides/down = 0.
            shadow = saturate(wsNormal.y) * vertLighting;
		}
	}
#endif

    // Progressive winter snow cover (outdoor surfaces, crops/grass, and RainShadowmap-driven NPCs/monsters)
    float softSurfaceType = (npcMaterial > 0.5f || twoSidedBacklitMaterial > 0.5f) ? 0.0f : (gb3.z < -2.5f ? 2.0f : (gb3.z < -0.5f ? 1.0f : 0.0f));
    float grassBaseProximity = twoSidedBacklitMaterial > 0.5f ? saturate(gb3.z) : 0.0f;
    float npcSnow = 0.0f;
    float npcWet = 0.0f;
    if (npcMaterial > 0.5f)
    {
        PLS_DecodeNpcWeather(gb3.z, npcSnow, npcWet);
    }
    float3 preSnowDiffuse = diffuse.rgb;
    float effectiveSnowAccumulation = AC_SnowAccumulation * ((npcMaterial <= 0.5f)
        ? PLS_GetWaterSurfaceSnowFactor( TX_WaterSurfaceHeight, AC_WaterSurfaceMapping, wsPosition ) : 1.0f);
    float snowCover = 0.0f;
    diffuse.rgb = PLS_ApplyWinterSnowCover(
        TX_RainShadowmap, SS_Comp, SQ_RainViewProj,
        wsPosition, wsNormal, preSnowDiffuse, effectiveSnowAccumulation,
        vertLighting, vegetationMask, twoSidedBacklitMaterial, npcMaterial, snowCover, npcSnow, grassBaseProximity );
    float footprintShadow = 1.0f;
    float3 fpPerturbWS = float3(0.0f, 0.0f, 0.0f);
    float3 wsViewDir = normalize(mul(float4(V, 0.0f), SQ_InvView).xyz);
    diffuse.rgb = PLS_ApplySurfaceFootprintsWithNormal(
        TX_FootprintTrackMap, SS_Linear,
        AC_FootprintTrackOriginAndSize, AC_FootprintTrackEnabled,
        wsPosition, wsNormal, diffuse.rgb, preSnowDiffuse,
        snowCover, softSurfaceType, npcMaterial, footprintShadow, fpPerturbWS, wsViewDir );
    specIntensity = lerp(specIntensity, 0.22f, snowCover);
    specPower = lerp(specPower, 28.0f, snowCover);
    float fpSlopeStrength = saturate(length(fpPerturbWS) * 0.75f);
    specIntensity = lerp(specIntensity, max(specIntensity, 0.34f), saturate(length(fpPerturbWS) * 0.35f));
    if (npcMaterial > 0.5f)
    {
        PLS_ApplyNpcWetness(npcWet, snowCover, diffuse.rgb, specIntensity, specPower, wsNormal);
    }

    // Compute specular lighting
    float grassSnowCollarMask = PLS_GetGrassSnowCollarMask(snowCover, twoSidedBacklitMaterial, grassBaseProximity);
    float3 snowNormalVS = PLS_GetGrassSnowLightingNormalVS(wsPosition, normal, SQ_View, snowCover, grassSnowCollarMask);
    if (dot(fpPerturbWS, fpPerturbWS) > 1e-8f)
    {
        snowNormalVS = normalize(snowNormalVS + mul(float4(fpPerturbWS, 0.0f), SQ_View).xyz);
    }
    float3 H = normalize(SQ_LightDirectionVS + V);
    float spec = CalcBlinnPhongLighting(snowNormalVS, H);
    float specMod = pow(dot(float3(0.333f, 0.333f, 0.333f), diffuse.rgb), 2);

    float4 lightColor = SQ_LightColor;

    // Apply sunlight
    float sunStrength = dot(lightColor.rgb, float3(0.333f, 0.333f, 0.333f));

	float vl = saturate(vertLighting * 2);
	float vertAO = lerp(vl * vl, 1.0f, 0.5f);

    bool moonLightActive = AC_MoonVisibility > AC_SunVisibility;
    float mainLightVisibility = moonLightActive
        ? saturate(AC_MoonVisibility)
        : saturate(AC_SunVisibility);
    float3 mainLightDir = normalize(SQ_LightDirectionVS);
    float backlitFoliageWeight = twoSidedBacklitMaterial * (1.0f - grassSnowCollarMask * 0.92f);
    float directNoL = PLS_ComputeThinBacklitNdl(mainLightDir, snowNormalVS, backlitFoliageWeight * AC_EnableSSS);
    float frontDirect = PLS_ComputeSnowDirectNdl(mainLightDir, snowNormalVS, saturate(dot(mainLightDir, snowNormalVS)), snowCover * (1.0f - fpSlopeStrength * 0.85f));
    float backTransmissionDirect = max(directNoL - frontDirect, 0.0f) * saturate(backlitFoliageWeight * AC_EnableSSS);
    float sun = saturate((frontDirect + backTransmissionDirect) * shadow) * mainLightVisibility * lerp(1.0f, footprintShadow, 0.30f);
    spec = pow(spec, specPower) * specIntensity * lerp(1.0f, footprintShadow, 0.45f);

    float snowVertAO = lerp(vertLighting, max(vertLighting, 0.72f), grassSnowCollarMask * 0.78f);
    float shadowAO = lerp(1.0f, snowVertAO, lerp(SQ_ShadowAOStrength, SQ_ShadowAOStrength * 0.72f, snowCover)) * lerp(1.0f, footprintShadow, 0.22f);
    float worldAO = lerp(1.0f, snowVertAO, lerp(SQ_WorldAOStrength, SQ_WorldAOStrength * 0.72f, snowCover)) * lerp(1.0f, footprintShadow, 0.22f);

    float3 litPixel;
    if (moonLightActive)
    {
        // Keep the exact pre-moon night base. Moonlight is additive only, so
        // its shadow can remove that tiny contribution but never darken the night.
        litPixel = diffuse.rgb * SQ_ShadowStrength * sunStrength * shadowAO;

        // Indirect night illumination is not removed by a direct moon or
        // point-light shadow. Keep a restrained floor so indoor materials and
        // downward-facing geometry do not collapse to black.
        const float3 coldNightAmbient = float3(0.34f, 0.40f, 0.52f);
        const float3 warmTwilightAmbient = float3(0.52f, 0.40f, 0.32f);
        // Twilight afterglow fades as sun dips deeper below horizon (-0.02 to -0.18) and disappears under overcast rain/snow clouds
        const float twilightGlow = smoothstep(-0.18f, -0.02f, AC_LightPos.y)
            * (1.0f - max(saturate(AC_RainFXWeight), GetRainCloudTransitionWeight()));
        const float3 nightAmbientColor = lerp(coldNightAmbient, warmTwilightAmbient, twilightGlow);
        litPixel += diffuse.rgb * nightAmbientColor * 0.035f * worldAO;

        const float moonLightStrength = 0.14f;
        float moonDirect = sun;
        float3 moonColor = float3(0.42f, 0.56f, 1.0f);
        litPixel += diffuse.rgb * moonColor * moonLightStrength * moonDirect * worldAO;
        litPixel += spec * moonColor * (moonLightStrength * 0.25f) * moonDirect;
    }
    else
    {
        float3 specBare = spec * lightColor.rgb * sun;
        float3 specColored = saturate(
            lerp(specBare, specBare * diffuse.rgb, specMod));
        // Overcast & twilight hemisphere lighting: when clouds or horizon sun angle remove direct CSM shadows,
        // preserve 3D relief outdoors via sky/ground normal shading without darkening interiors.
        float outdoorSkyMask = smoothstep(0.18f, 0.55f, vertLighting);
        float cloudCover = max(saturate(AC_RainFXWeight), GetRainCloudTransitionWeight());
        float noDirectSun = (1.0f - mainLightVisibility) * outdoorSkyMask;
        float overcastHemiWeight = noDirectSun * smoothstep(0.08f, 0.65f, cloudCover) * saturate(AC_LightPos.y * 4.0f + 0.15f);
        float twilightClear = (1.0f - smoothstep(0.15f, 0.75f, cloudCover)) * smoothstep(-0.18f, 0.12f, AC_LightPos.y);
        float twilightHemiWeight = noDirectSun * twilightClear;
        float envHemiWeight = saturate(overcastHemiWeight + twilightHemiWeight);

        float hemi = saturate(wsNormal.y * 0.5f + 0.5f);
        float hemiGain = lerp(1.0f, lerp(0.58f, 1.24f, pow(hemi, 1.15f)), envHemiWeight);

        float3 overcastTint = lerp(float3(1.03f, 0.99f, 0.94f), float3(0.95f, 0.98f, 1.04f), hemi);
        float2 sunXZ = AC_LightPos.xz;
        float sunXZLen = length(sunXZ);
        float2 sunHorizDir = (sunXZLen > 1.0e-4f) ? (sunXZ / sunXZLen) : float2(0.0f, 1.0f);
        float sunHorizAlign = saturate(dot(wsNormal.xz, sunHorizDir) * 0.5f + 0.5f);
        float3 twilightBase = lerp(float3(0.86f, 0.91f, 1.06f), float3(0.92f, 0.95f, 1.05f), hemi);
        float3 twilightWarm = float3(1.14f, 0.93f, 0.76f);
        float horizonMask = (1.0f - abs(wsNormal.y) * 0.45f) * sunHorizAlign;
        float3 twilightTint = lerp(twilightBase, twilightWarm, horizonMask * 0.65f);

        float3 envTint = float3(1.0f, 1.0f, 1.0f);
        float totalHemiW = overcastHemiWeight + twilightHemiWeight;
        if (totalHemiW > 1.0e-4f)
        {
            float3 combinedTint = (overcastTint * overcastHemiWeight + twilightTint * twilightHemiWeight) / totalHemiW;
            envTint = lerp(float3(1.0f, 1.0f, 1.0f), combinedTint, envHemiWeight);
        }

        float envShadowAO = pow(max(shadowAO, 1.0e-4f), lerp(1.0f, 1.24f, envHemiWeight));
        // Subtle backlit silhouette contrast when looking toward a clear daytime sun:
        // deepens unlit shadow faces slightly while keeping sunlit rims and foliage SSS bright.
        float backlitViewCone = smoothstep(0.45f, 0.96f, dot(-wsViewDir, normalize(AC_LightPos)));
        float backlitClearSun = saturate(AC_SunVisibility) * (1.0f - smoothstep(0.10f, 0.65f, cloudCover)) * saturate(AC_LightPos.y * 4.0f);
        float backlitSilhouette = backlitViewCone * backlitClearSun * outdoorSkyMask * lerp(0.18f, 0.10f, snowCover);
        float3 shadowBase = diffuse.rgb * SQ_ShadowStrength * sunStrength * envShadowAO * (hemiGain * envTint) * (1.0f - backlitSilhouette);
        litPixel = lerp(
            shadowBase,
            diffuse.rgb * lightColor.rgb * lightColor.a * worldAO,
            sun) + specColored;
    }

	float sssSunWeight = saturate((AC_LightPos.y + 0.08f) * 3.0f) * AC_SunVisibility * GetRainSkyVisibility();
	float sssMoonWeight = AC_MoonVisibility * 0.12f;
	float sssLightWeight = max(sssSunWeight, sssMoonWeight) * (1.0f - grassSnowCollarMask * 0.88f);
	float3 sssLightColor = moonLightActive ? float3(0.42f, 0.56f, 1.0f) : lightColor.rgb;
	float materialBacklitMask = max(vegetationMask, twoSidedBacklitMaterial);
	if (AC_EnableSSS > 0.5f && sssLightWeight > 0.001f && materialBacklitMask > 0.001f) {
		float sssShadow = lerp(0.28f, 1.0f, saturate(shadow));
		float sssVertexGate = lerp(0.25f, 1.0f, saturate(vertLighting * 1.5f));
		float sss = PLS_ComputeBacklitTransmissionWeight(
			mainLightDir, normal, V, sssShadow * sssVertexGate,
			vegetationMask, twoSidedBacklitMaterial,
			AC_EnableSSS, AC_SSSIntensity, 2.4f * sssLightWeight);
        float3 transmissionLighting = diffuse.rgb * sssLightColor * sss;
		float3 additiveLighting = litPixel + transmissionLighting;
		float3 boundedExceptionLighting = max(litPixel + transmissionLighting * 0.35f, transmissionLighting);
		litPixel = lerp(additiveLighting, boundedExceptionLighting, saturate(twoSidedBacklitMaterial));
	}

    float f = 1.0f - saturate(dot(normal, V));
    // float fresnel = pow(f, 10.0f);
	// use optimized pow alternative
	float f2 = f*f;
	float f4 = f2*f2;
	float f8 = f4*f4;
	float fresnel = f8*f2;
	float snowFresnelDamp = 1.0f - saturate(snowCover);
    litPixel += lerp(fresnel * litPixel * 0.5f * snowFresnelDamp, 0.0f, sun);

	litPixel = PLS_ApplySunlitFoliageSheen(
		litPixel, diffuse.rgb, normal, V, wsNormal, lightColor.rgb,
		shadow, vegetationMask * (1.0f - grassSnowCollarMask * 0.90f), vertLighting,
		AC_LightPos.y, AC_SunVisibility, GetRainSkyVisibility(),
		AC_SSSIntensity, moonLightActive);
	litPixel = PLS_ApplyRainVegetationWetness(
		litPixel, normal, V, wsNormal, vegetationReceiverMask,
		AC_SceneWettness, AC_LightPos.y, saturate(vertLighting * 1.4f));
	litPixel = PLS_ApplyNpcRainSheen(
		litPixel, preSnowDiffuse, normal, V, wsNormal, wsViewDir, wsPosition,
		npcMaterial, npcWet, snowCover, lightColor.rgb, AC_LightPos.y, vertLighting);
	litPixel = PLS_ApplySnowSparkle(
		litPixel, wsPosition, length(vsPosition), V, normal, snowCover,
		sun, moonLightActive ? float3(0.42f, 0.56f, 1.0f) : lightColor.rgb);

	// Atmospheric scattering affects reflected surface lighting, not light
	// emitted by the lamp itself.
	litPixel = ApplyAtmosphericScatteringGround(wsPosition, litPixel.rgb);

	// NW_MISC_OILLAMP_02 restores the linked point-light palette ID from gb3.w.
	// VOB/NPC pixels use -(1 + palette) so the water pass can exclude them;
	// decode that transient sign encoding back to the original palette here.
	// A VOB without an unambiguous enabled light writes zero and stays non-emissive.
	// Oil-lamp pixels are sparse, so skip palette decoding and mask evaluation
	// for the rest of this full-screen deferred pass.
	float oilLampPaletteCode = gb3.w > 0.0f ? gb3.w : max(-gb3.w - 1.0f, 0.0f);
	[branch]
	if (oilLampPaletteCode > 0.0f)
		litPixel += ComputeOilLampEmission(diffuse.rgb, DecodeOilLampLightColor(oilLampPaletteCode));


    return float4(litPixel.rgb, 1);

}
