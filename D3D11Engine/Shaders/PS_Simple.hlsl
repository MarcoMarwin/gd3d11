//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_WindowSceneDepth : register( t14 );

#ifdef WINDOW_GLASS
SamplerState SS_samMirror : register( s1 );
SamplerState SS_Cube : register( s3 );
TextureCube TX_ReflectionCube : register( t4 );
TextureCube TX_SkyCube : register( t5 );

#include <AtmosphericScattering.h>
#ifdef FP_USE_SHADOW_MASK
#undef FP_USE_SHADOW_MASK
#endif
#define FP_USE_SHADOW_MASK 0

#if WINDOW_POINT_LIGHTS
#include <include/ForwardPlusLighting.hlsl>
#else
#ifndef MAX_CSM_CASCADES
#define MAX_CSM_CASCADES 4
#endif
cbuffer FP_ScreenQuadConstantBuffer : register( b4 )
{
	float4 SQ_ProjParams;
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
	float4 SQ_CascadeAtlasRect[MAX_CSM_CASCADES];
	float4 SQ_CascadeLightDirectionWS[MAX_CSM_CASCADES];
	float4 SQ_ShadowRuntimeParams;
	float4 SQ_ShadowCascadeRuntimeParams;
	float4 SQ_ShadowCascadeSplits;
	float4 SQ_CascadeShadowResolution;
	float4 SQ_CascadeTexelSize;
	float4 SQ_ShadowAtlasSize;
};
#if SHADOW_ATLAS
Texture2D TX_ShadowmapAtlas : register( t3 );
#else
Texture2DArray TX_ShadowmapArray : register( t3 );
#endif
Texture2D TX_ShadowBlueNoise : register( t6 );
Texture2D TX_RainShadowmap : register( t7 );
SamplerComparisonState SS_Comp : register( s2 );
#include "ShadowSampling.h"
#include "include/PointLightShadows.h"
#endif
#endif

struct FFData {
	float4 textureFactor;
	float2 windowSkyParams;
	float2 padding;
};

cbuffer cbFFData : register( b0 ) {
	FFData cbFFData;
};

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float2 vTexcoord2		: TEXCOORD1;
	float4 vDiffuse			: TEXCOORD2;
	float3 vNormalVS		: TEXCOORD4;
	float3 vViewPosition	: TEXCOORD5;
	float4 vCurrClipPos     : TEXCOORD6;
	float4 vPrevClipPos     : TEXCOORD7;
	float4 vPosition		: SV_POSITION;
};

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
#ifdef WORLD_CUBEMAP_DIST
struct PS_WORLD_CUBE_OUTPUT
{
	float4 Color : SV_TARGET0;
	float Distance : SV_TARGET1;
};

PS_WORLD_CUBE_OUTPUT PSMain( PS_INPUT Input )
#else
float4 PSMain( PS_INPUT Input ) : SV_TARGET
#endif
{
	float4 color = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);

#ifdef USE_FFDATA
	// A negative factor alpha selects the transparent portion of the scoped
	// City_Window replacement. Its solid texels already ran through the lit pass.
	if (cbFFData.textureFactor.a < 0.0f)
	{
		if (color.a > (170.0f / 255.0f))
			discard;

		// Soften overly opaque authored panes but retain a firm visibility floor.
		// This keeps glass present over sky, world geometry, decals and effects
		// without making it read as a bright opaque sheet.
		color.a = max(color.a * 0.82f, 0.16f);

		if (cbFFData.windowSkyParams.y > 0.5f)
		{
			const float skyCutoff = cbFFData.windowSkyParams.x;

			// Only the actual pane pixel becomes opaque when it covers sky in the
			// lower screen third. This is screen-space by design and therefore does
			// not depend on camera pitch or on the window texture's pane layout.
			if (Input.vPosition.y >= skyCutoff)
			{
				const int2 pixelPosition = int2(Input.vPosition.xy);
				const bool coversSky = TX_WindowSceneDepth.Load(
					int3(pixelPosition, 0)).r <= 1e-7f;
				if (coversSky)
					color.a = 1.0f;
			}
		}

		// The IN and OUT meshes carry unrelated vertex lighting; IN variants can
		// even be black. Use the renderer's atmospheric lighting and reflections so
		// panes respond naturally to daylight, rain, shadows, local torches and sky.
		float3 glassTint = cbFFData.textureFactor.rgb;

#ifdef WINDOW_GLASS
		float rainFactor = saturate(max(cbFFData.padding.x, AC_LiquidRainWeight));
		float twilightFactor = saturate(cbFFData.padding.y);
		float snowWeight = saturate(max(AC_SnowAccumulation, AC_SnowWeight * 0.65f));
		float3 V = normalize(-Input.vViewPosition);
		float3 normalVS = dot(Input.vNormalVS, Input.vNormalVS) > 1e-6f
			? normalize(Input.vNormalVS) : float3(0.0f, 0.0f, -1.0f);
		if (dot(normalVS, V) < 0.0f)
			normalVS = -normalVS;

		float3 vsPosition = Input.vViewPosition;
		float3 wsPosition = mul(float4(vsPosition, 1.0f), SQ_InvView).xyz;
		float3 wsNormal = normalize(mul(float4(normalVS, 0.0f), SQ_InvView).xyz);
		float3 wsViewDir = normalize(mul(float4(V, 0.0f), SQ_InvView).xyz);

		float skyExposure = 0.50f;
		if (rainFactor > 0.001f || snowWeight > 0.001f)
		{
			float4 rainClip = mul(float4(wsPosition, 1.0f), SQ_RainViewProj);
			if (abs(rainClip.w) > 1e-5f)
			{
				rainClip.xyz /= rainClip.www;
				float2 rainUV = rainClip.xy * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);
				float inRainBounds = step(0.01f, rainUV.x) * step(rainUV.x, 0.99f)
					* step(0.01f, rainUV.y) * step(rainUV.y, 0.99f)
					* step(0.0f, rainClip.z) * step(rainClip.z, 1.0f);
				float rainSkyVis = TX_RainShadowmap.SampleCmpLevelZero(SS_Comp, saturate(rainUV), rainClip.z - 0.0015f);
				skyExposure = lerp(0.50f, rainSkyVis, inRainBounds);
			}
		}
		float rainExposed = rainFactor * skyExposure;
		float frostExposed = snowWeight * lerp(0.35f, skyExposure, 0.65f);

		// Subtle wet raindrop streaks distort grazing reflection slightly during rainfall
		float2 paneCellUV = frac(Input.vTexcoord);
		float rainStreak = sin(wsPosition.x * 0.35f + wsPosition.z * 0.35f + sin(wsPosition.y * 0.14f - AC_Time * 3.8f) * 2.5f)
			* cos(wsPosition.y * 0.22f - AC_Time * 5.2f);
		float3 perturbedNormalVS = normalize(normalVS + float3(rainStreak * 0.035f * rainExposed, 0.0f, 0.0f));
		float3 perturbedWsNormal = normalize(mul(float4(perturbedNormalVS, 0.0f), SQ_InvView).xyz);
		float3 reflWS = reflect(-wsViewDir, perturbedWsNormal);

		float shadow = 1.0f;
#if SHD_ENABLE
		if (UseRuntimeWorldShadows() && (AC_SunVisibility > 0.001f || AC_MoonVisibility > 0.001f))
		{
			float3 wsLightDirection = normalize(mul(float4(SQ_LightDirectionVS, 0.0f), SQ_InvView).xyz);
			shadow = ComputeCascadedShadowValueSoft(
				wsPosition, wsNormal, wsLightDirection, 0.0f,
				vsPosition.z, 1.0f, 0.0f, Input.vPosition.xy);
		}
#endif

		// Preserve subtle real-glass mineral substance ("Glasansatz") so straight-on panes
		// never vanish into empty frames while staying cleanly see-through.
		float nightFactor = saturate(1.0f - AC_SunVisibility * 1.15f);
		float moonGlow = saturate(AC_MoonVisibility);
		float duskOrNight = saturate(max(twilightFactor * 0.75f, nightFactor));
		float3 glassMineralTint = lerp(float3(0.86f, 0.93f, 0.95f), float3(0.84f, 0.91f, 1.00f), frostExposed);
		float3 baseGlass = color.rgb * glassTint * glassMineralTint;
		float borderDist = min(min(paneCellUV.x, 1.0f - paneCellUV.x), min(paneCellUV.y, 1.0f - paneCellUV.y));
		float paneRimFrost = pow(1.0f - saturate(borderDist * 4.2f), 1.75f);
		float bottomSillFrost = pow(saturate(paneCellUV.y), 2.4f) * 0.65f;
		float winterFrostMask = saturate(max(paneRimFrost, bottomSillFrost) * frostExposed * 0.85f);

		float4 lightColor = SQ_LightColor;
		float sunStrength = dot(lightColor.rgb, float3(0.333f, 0.333f, 0.333f));
		bool moonLightActive = AC_MoonVisibility > AC_SunVisibility;
		float3 mainLightDir = normalize(SQ_LightDirectionVS);
		float3 H = normalize(mainLightDir + V);
		float NoV = saturate(dot(perturbedNormalVS, V));
		float fresnel = lerp(0.14f, 0.64f, pow(1.0f - NoV, 3.2f));
		fresnel = saturate(fresnel * lerp(1.0f, 1.18f, max(rainExposed, winterFrostMask * 0.5f)));

		float cloudOvercast = GetRainCloudTransitionWeight();
		float clearSkyFactor = 1.0f - saturate(max(cloudOvercast, max(rainExposed, winterFrostMask * 0.75f)));
		float NdotH = saturate(dot(perturbedNormalVS, H));
		float specExp = lerp(136.0f, 38.0f, saturate(rainExposed + winterFrostMask * 0.45f));
		float specTerm = pow(NdotH, specExp);
		float sunCoreTerm = pow(NdotH, 240.0f) * clearSkyFactor;

		float3 litGlass;
		float3 specHighlight = 0.0f;
		if (moonLightActive)
		{
			float3 nightAmbientFloor = color.rgb * glassMineralTint * lerp(float3(0.085f, 0.105f, 0.145f), float3(0.115f, 0.140f, 0.195f), moonGlow);
			litGlass = max(baseGlass * (SQ_ShadowStrength * sunStrength + float3(0.045f, 0.058f, 0.085f)), nightAmbientFloor);
			float moonDirect = saturate(dot(mainLightDir, normalVS) * 0.65f + 0.35f) * shadow * moonGlow;
			float3 moonColor = float3(0.46f, 0.60f, 1.0f);
			litGlass += max(baseGlass, color.rgb * glassMineralTint * 0.35f) * moonColor * (0.20f * moonDirect);
			specHighlight = moonColor * (specTerm * 0.26f * shadow * moonGlow * lerp(0.25f, 1.0f, clearSkyFactor));
		}
		else
		{
			float sunDirect = saturate(dot(mainLightDir, normalVS) * 0.65f + 0.35f) * shadow * saturate(AC_SunVisibility);
			litGlass = lerp(baseGlass * SQ_ShadowStrength * sunStrength, baseGlass * lightColor.rgb * lightColor.a, sunDirect);
			float3 twilightFloor = color.rgb * glassMineralTint * (twilightFactor * float3(0.14f, 0.10f, 0.07f) + nightFactor * float3(0.085f, 0.105f, 0.145f));
			litGlass = max(litGlass, twilightFloor);
			float3 sunSpecColor = lerp(lightColor.rgb, float3(1.00f, 0.72f, 0.44f), twilightFactor * 0.65f);
			float sunSpecIntensity = (specTerm * lerp(0.75f, 0.32f, rainExposed) + sunCoreTerm * lerp(1.15f, 2.25f, fresnel))
				* shadow * saturate(AC_SunVisibility) * lerp(0.18f, 1.0f, clearSkyFactor);
			specHighlight = sunSpecColor * sunSpecIntensity;
		}

		// Crystalline frost veil on cold glass borders during snow
		float frostAmbient = lerp(0.75f, 0.22f, moonLightActive ? moonGlow : (1.0f - saturate(AC_SunVisibility)));
		litGlass = lerp(litGlass, float3(0.78f, 0.85f, 0.94f) * max(sunStrength, frostAmbient * 0.65f), winterFrostMask * 0.65f);

#if WINDOW_POINT_LIGHTS
		if (FP_ClusterFarZ > 0.0f && abs(vsPosition.z) < 6000.0f)
		{
			// Keep a neutral glass reflectance floor at dusk/night so PLS_ComputeSpecMod
			// does not crush torch/lantern specular reflections on dark panes.
			float3 glassPointBase = lerp(baseGlass, color.rgb * glassMineralTint * 0.72f, duskOrNight * 0.85f);
			// Pass alpha < 0.5 so indoor candles/lights behind the window also illuminate the glass pane.
			float3 pointLightGlass = FP_ComputePointLighting(
				wsPosition, vsPosition, perturbedNormalVS,
				float4(glassPointBase, 0.0f),
				lerp(0.85f, 0.50f, rainExposed) * lerp(1.0f, 1.45f, fresnel),
				lerp(140.0f, 44.0f, rainExposed),
				Input.vPosition.xy, 0.0f, 0.0f, 0.0f,
				0.0f, 1.0f, 0.0f);
			litGlass += pointLightGlass * 0.35f;
			specHighlight += pointLightGlass * lerp(0.55f, 0.95f, fresnel);
		}
#endif

		float skyMip = lerp(0.35f, 1.55f, saturate(rainExposed + winterFrostMask * 0.35f));
		float3 skyCube = max(TX_SkyCube.SampleLevel(SS_Cube, reflWS, skyMip).rgb, 0.0f);
		float skyLuma = dot(skyCube, float3(0.2126f, 0.7152f, 0.0722f));
		skyCube /= (1.0f + max(0.0f, skyLuma - 0.65f) * 0.42f);
		skyCube *= lerp(1.0f, 1.35f, duskOrNight * 0.75f);
		float3 groundHorizon = baseGlass * 0.44f
			+ lerp(float3(0.024f, 0.030f, 0.044f), float3(0.035f, 0.040f, 0.048f), saturate(AC_SunVisibility))
			+ twilightFactor * float3(0.045f, 0.028f, 0.015f);
		float3 envColor = lerp(groundHorizon, skyCube, smoothstep(-0.22f, 0.14f, reflWS.y));
		envColor = lerp(envColor, envColor * float3(1.12f, 0.86f, 0.66f), twilightFactor * 0.55f);

		float4 worldSample = TX_ReflectionCube.SampleLevel(SS_Cube, reflWS, lerp(0.25f, 1.35f, rainExposed));
		float worldAlpha = saturate(worldSample.a);
		if (worldAlpha > 0.001f)
		{
			float3 worldColor = max(worldSample.rgb, 0.0f) / worldAlpha;
			envColor = lerp(envColor, worldColor, smoothstep(0.05f, 0.72f, worldAlpha));
		}

		float reflShadowAtten = lerp(0.66f, 1.0f, saturate(shadow));
		float3 reflected = envColor * reflShadowAtten;

		// Ensure genuine glass body & edge substance stays perceptible at every angle (no invisible cutouts),
		// while preserving transparent clarity into interiors.
		if (color.a < 0.999f)
		{
			float minGlassOpacity = lerp(0.24f, 0.30f, saturate(rainExposed * 0.75f + frostExposed * 0.5f)) + duskOrNight * 0.035f;
			float glassBodyAlpha = max(color.a, minGlassOpacity) + paneRimFrost * 0.06f + winterFrostMask * 0.22f;
			color.a = saturate(glassBodyAlpha + fresnel * lerp(0.32f, 0.42f, rainExposed));
		}

		color.rgb = lerp(litGlass, reflected, saturate(fresnel * 1.12f)) + specHighlight;
		color.rgb = ApplyAtmosphericScatteringGround(wsPosition, color.rgb);
#else
		// Warm amber glow during dawn / dusk (twilight transition) for non-lit FF callers.
		// The daylight fraction is recovered from the red channel (0.18 at night -> 0.78 at day).
		float daylightEst = saturate((glassTint.r - 0.18f) / 0.60f);
		float twilight = min(4.0f * daylightEst * (1.0f - daylightEst), saturate(cbFFData.padding.y));
		float currentWarmth = glassTint.r / max(glassTint.b, 0.01f);
		if (twilight > 0.001f && currentWarmth < 1.35f)
		{
			const float3 sunsetTint = float3(1.10f, 0.72f, 0.38f);
			const float warmFactor = twilight * 0.75f;
			glassTint.r = lerp(glassTint.r, sunsetTint.r * (glassTint.r * 1.15f), warmFactor);
			glassTint.g = lerp(glassTint.g, sunsetTint.g * (glassTint.g * 1.05f), warmFactor);
			glassTint.b = lerp(glassTint.b, sunsetTint.b * (glassTint.b * 0.75f), warmFactor);
		}

		color.rgb *= glassTint;
#endif
#ifdef WORLD_CUBEMAP_DIST
		PS_WORLD_CUBE_OUTPUT glassOut;
		glassOut.Color = color;
		glassOut.Distance = length(Input.vViewPosition);
		return glassOut;
#else
		return color;
#endif
	}
	else if (cbFFData.padding.x > 0.5f)
	{
		// Dynamic Cubemap geometry pass: alpha-test only when requested via padding.y
		if (cbFFData.padding.y > 0.5f)
			clip(color.a - 0.5f);
	}
#endif

	color *= Input.vDiffuse;
#ifdef USE_FFDATA
	color *= cbFFData.textureFactor;
	// Encode geometry occupancy (alpha = 1.0) vs cleared sky void (alpha = 0.0)
	if (cbFFData.padding.x > 0.5f)
		color.a = 1.0f;
#endif
#ifdef WORLD_CUBEMAP_DIST
	PS_WORLD_CUBE_OUTPUT worldOut;
	worldOut.Color = color;
	worldOut.Distance = length(Input.vViewPosition);
	return worldOut;
#else
	return color;
#endif
}

