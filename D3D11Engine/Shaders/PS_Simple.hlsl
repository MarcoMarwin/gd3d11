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
		float rainFactor = saturate(cbFFData.padding.x);
		float3 V = normalize(-Input.vViewPosition);
		float3 normalVS = dot(Input.vNormalVS, Input.vNormalVS) > 1e-6f
			? normalize(Input.vNormalVS) : float3(0.0f, 0.0f, -1.0f);
		if (dot(normalVS, V) < 0.0f)
			normalVS = -normalVS;

		float3 vsPosition = Input.vViewPosition;
		float3 wsPosition = mul(float4(vsPosition, 1.0f), SQ_InvView).xyz;
		float3 wsNormal = normalize(mul(float4(normalVS, 0.0f), SQ_InvView).xyz);
		float3 wsViewDir = normalize(mul(float4(V, 0.0f), SQ_InvView).xyz);
		float3 reflWS = reflect(-wsViewDir, wsNormal);

		float rainExposed = 0.0f;
		if (rainFactor > 0.001f)
		{
			float4 rainClip = mul(float4(wsPosition, 1.0f), SQ_RainViewProj);
			rainClip.xyz /= rainClip.www;
			float2 rainUV = rainClip.xy * float2(0.5f, -0.5f) + float2(0.5f, 0.5f);
			float inRainBounds = step(0.01f, rainUV.x) * step(rainUV.x, 0.99f)
				* step(0.01f, rainUV.y) * step(rainUV.y, 0.99f)
				* step(0.0f, rainClip.z) * step(rainClip.z, 1.0f);
			float rainSkyVis = TX_RainShadowmap.SampleCmpLevelZero(SS_Comp, saturate(rainUV), rainClip.z - 0.0015f);
			rainExposed = rainFactor * lerp(0.50f, rainSkyVis, inRainBounds);
		}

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

		float3 baseGlass = color.rgb * glassTint;
		float4 lightColor = SQ_LightColor;
		float sunStrength = dot(lightColor.rgb, float3(0.333f, 0.333f, 0.333f));
		bool moonLightActive = AC_MoonVisibility > AC_SunVisibility;
		float3 mainLightDir = normalize(SQ_LightDirectionVS);
		float3 H = normalize(mainLightDir + V);
		float specExp = lerp(128.0f, 34.0f, rainExposed);
		float specTerm = pow(saturate(dot(normalVS, H)), specExp);

		float3 litGlass;
		float3 specHighlight = 0.0f;
		if (moonLightActive)
		{
			litGlass = baseGlass * (SQ_ShadowStrength * sunStrength + float3(0.015f, 0.020f, 0.032f));
			float moonDirect = saturate(dot(mainLightDir, normalVS) * 0.65f + 0.35f) * shadow * saturate(AC_MoonVisibility);
			float3 moonColor = float3(0.42f, 0.56f, 1.0f);
			litGlass += baseGlass * moonColor * (0.12f * moonDirect);
			specHighlight = moonColor * (specTerm * 0.14f * shadow * saturate(AC_MoonVisibility) * (1.0f - rainExposed * 0.65f));
		}
		else
		{
			float sunDirect = saturate(dot(mainLightDir, normalVS) * 0.65f + 0.35f) * shadow * saturate(AC_SunVisibility);
			litGlass = lerp(baseGlass * SQ_ShadowStrength * sunStrength, baseGlass * lightColor.rgb * lightColor.a, sunDirect);
			specHighlight = lightColor.rgb * (specTerm * lerp(0.80f, 0.30f, rainExposed) * shadow * saturate(AC_SunVisibility));
		}

#if WINDOW_POINT_LIGHTS
		if (FP_ClusterFarZ > 0.0f && abs(vsPosition.z) < 6000.0f)
		{
			litGlass += FP_ComputePointLighting(
				wsPosition, vsPosition, normalVS,
				float4(baseGlass, 1.0f),
				lerp(0.55f, 0.35f, rainExposed),
				lerp(96.0f, 32.0f, rainExposed),
				Input.vPosition.xy, 0.0f, 0.0f, 0.0f);
		}
#endif

		float skyMip = lerp(0.45f, 1.65f, rainExposed);
		float3 skyCube = max(TX_SkyCube.SampleLevel(SS_Cube, reflWS, skyMip).rgb, 0.0f);
		float skyLuma = dot(skyCube, float3(0.2126f, 0.7152f, 0.0722f));
		skyCube /= (1.0f + max(0.0f, skyLuma - 0.65f) * 0.45f);
		float3 groundHorizon = baseGlass * 0.38f + float3(0.03f, 0.035f, 0.04f) * saturate(AC_SunVisibility);
		float3 envColor = lerp(groundHorizon, skyCube, smoothstep(-0.22f, 0.14f, reflWS.y));

		float4 worldSample = TX_ReflectionCube.SampleLevel(SS_Cube, reflWS, lerp(0.35f, 1.40f, rainExposed));
		float worldAlpha = saturate(worldSample.a);
		if (worldAlpha > 0.001f)
		{
			float3 worldColor = max(worldSample.rgb, 0.0f) / worldAlpha;
			envColor = lerp(envColor, worldColor, smoothstep(0.05f, 0.72f, worldAlpha));
		}

		float NoV = saturate(dot(normalVS, V));
		float fresnel = lerp(0.06f, 0.56f, pow(1.0f - NoV, 4.0f));
		fresnel = saturate(fresnel * lerp(1.0f, 1.15f, rainExposed));

		float reflShadowAtten = lerp(0.62f, 1.0f, saturate(shadow));
		float3 reflected = envColor * reflShadowAtten;

		// Only apply fresnel reflection opacity boost if not already forced opaque by coversSky.
		if (color.a < 0.999f)
		{
			color.a = saturate(color.a + fresnel * lerp(0.22f, 0.30f, rainExposed));
		}

		color.rgb = lerp(litGlass, reflected, saturate(fresnel * 1.15f)) + specHighlight;
		color.rgb = ApplyAtmosphericScatteringGround(wsPosition, color.rgb);
#else
		// Warm amber glow during dawn / dusk (twilight transition) for non-lit FF callers.
		// The daylight fraction is recovered from the red channel (0.18 at night -> 0.78 at day).
		float daylightEst = saturate((glassTint.r - 0.18f) / 0.60f);
		float twilight = 4.0f * daylightEst * (1.0f - daylightEst);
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

