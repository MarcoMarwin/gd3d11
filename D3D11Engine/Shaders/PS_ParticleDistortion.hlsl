//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>


//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
SamplerComparisonState SS_Comp : register( s2 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_RainShadowmap : register( t4 );
cbuffer ParticleWeatherShadow : register( b2 ) {
	matrix PW_RainViewProj;
	float PW_HasRainShadowmap;
	float3 PW_Pad;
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
    float vParticleLightingScale : TEXCOORD8;
	float4 vPosition		: SV_POSITION;
};

struct PS_OUTPUT
{
	float4 gb0 : SV_TARGET0;
	float4 gb1 : SV_TARGET1;
};

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
PS_OUTPUT PSMain( PS_INPUT Input )
{
	float4 color = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);
	color *= Input.vDiffuse;
	const bool waterParticle = Input.vParticleLightingScale >= 2.5f
		&& Input.vParticleLightingScale < 3.5f;
	float packedParticleTestFlags = floor(max(AC_Pad3, 0.0f) + 0.5f);
	const bool waterfallOverlayEnabled = fmod(floor(packedParticleTestFlags / 4.0f), 2.0f) >= 1.0f;

	float outdoorExposure = 1.0f;
	if (PW_HasRainShadowmap > 0.5f && AC_RainFXWeight > 0.001f)
	{
		float4 rainPos = mul(float4(Input.vNormalVS, 1.0f), PW_RainViewProj);
		if (abs(rainPos.w) > 1.0e-5f)
		{
			float3 rainNDC = rainPos.xyz / rainPos.w;
			float2 rainUV = rainNDC.xy * float2(0.5f, -0.5f) + 0.5f;
			if (rainUV.x > 0.002f && rainUV.x < 0.998f && rainUV.y > 0.002f && rainUV.y < 0.998f && rainNDC.z > 0.0f && rainNDC.z < 1.0f)
			{
				outdoorExposure = TX_RainShadowmap.SampleCmpLevelZero(SS_Comp, rainUV, rainNDC.z - 0.0005f);
			}
		}
	}
	color = ApplySceneParticleLightingEx(color, Input.vParticleLightingScale, outdoorExposure, length(Input.vViewPosition));

	const bool alphaTestParticle = Input.vParticleLightingScale >= 3.5f && Input.vParticleLightingScale < 4.5f;
	if (alphaTestParticle)
	{
		clip(color.a - 0.20f);
		color.a = saturate((color.a - 0.20f) / 0.30f);
	}
	
	PS_OUTPUT o;
	// Waterfall particles are composited later in a full-precision overlay.
	// Keep their distortion contribution here, but do not write their color
	// into the compressed scene particle buffer.
	o.gb0 = waterfallOverlayEnabled && waterParticle
		? float4(0.0f, 0.0f, 0.0f, 0.0f)
		: color;
	
	// Center the UV
	float2 uvCenter = Input.vTexcoord2 - 0.5f;
	float weight = dot(color.rgb, float3(0.333f, 0.333f, 0.333f)) * pow(color.a, 1/4.0f);
	weight *= 2.5f; // Scale the distortion down a bit
	weight *= min(1.0f, Input.vPosition.z * 8.0f);
	
	// Store the direction to the center of the uv-plane as distortion
	o.gb1 = float4(uvCenter * float2(-1,1) * weight, 0, color.a);
	return o;
}
