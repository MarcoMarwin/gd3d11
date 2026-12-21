#include <AtmosphericScattering.h>

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register(s0);
SamplerState SS_samMirror : register(s1);
Texture2D	TX_Texture0 : register(t0);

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
float4 PSMain(PS_INPUT Input) : SV_TARGET
{
	float4 colour = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);

	// Keep foam readable while night, dusk/dawn, overcast, active rain, and active snow adapt it to the scene.
	float night = saturate((-AC_LightPos.y + 0.08f) * 2.5f);
	float foamDusk = smoothstep(0.14f, -0.08f, AC_LightPos.y) * saturate(AC_EnableNightAtmosphere);
	float snowShare = saturate(AC_SnowWeight);
	float activePrecip = saturate(max(AC_RainFXWeight, snowShare));
	float weatherOvercast = smoothstep(0.0f, 1.0f, saturate(max(activePrecip, max(GetRainCloudTransitionWeight(), saturate(AC_SceneWettness) * 0.5f))));
	float daylight = saturate(AC_LightPos.y * 1.25f + 0.25f);
	float foamLight = lerp(max(0.18f, daylight * 0.75f), 0.16f, max(night, foamDusk));
	foamLight *= lerp(1.0f, lerp(0.34f, 0.40f, snowShare), weatherOvercast * (1.0f - night));
	float3 dayTint = lerp(float3(1.0f, 1.0f, 1.0f), lerp(float3(0.86f, 0.88f, 0.90f), float3(0.90f, 0.93f, 0.97f), snowShare), weatherOvercast);
	float3 foamTint = lerp(dayTint, float3(0.55f, 0.66f, 0.86f), night);
	colour *= float4(foamTint * foamLight, 0.80f);

	// Blend distant foam into rain/snow mist so it does not glow through weather fog.
	float viewDist = length(Input.vViewPosition);
	if (weatherOvercast > 0.001f && viewDist > 400.0f)
	{
		float3 weatherVeil = lerp(float3(0.24f, 0.25f, 0.26f), float3(0.29f, 0.31f, 0.34f), snowShare) * lerp(1.0f, 0.25f, night);
		float distMist = saturate((viewDist - 400.0f) / 4500.0f) * 0.54f * weatherOvercast * (1.0f - night * 0.70f);
		colour.rgb = lerp(colour.rgb, weatherVeil, distMist);
	}
	return colour;
}
