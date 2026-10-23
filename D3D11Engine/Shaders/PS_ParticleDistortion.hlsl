//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>


//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D<float> TX_DepthBuffer : register( t1 );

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
	float4 texColor = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);
	float4 color;
	bool waterParticle = false;
	bool waterfallOverlayEnabled = false;


	if (Input.vParticleLightingScale < -1.5f)
	{
		// Realistic fire particles (campfire / torch):
		// Keep authentic simulated flame coloration from the flipbook texture.
		// Never tint with Gothic's legacy reddish script color.
		color.rgb = texColor.rgb;
		color.a = texColor.a * saturate(Input.vDiffuse.a);

		// 1. Soft particles: smooth depth fade against static scene geometry
		uint depthWidth, depthHeight;
		TX_DepthBuffer.GetDimensions(depthWidth, depthHeight);
		int2 depthPixel = clamp(int2(Input.vPosition.xy), int2(0, 0), int2((int)depthWidth - 1, (int)depthHeight - 1));
		float sceneRawDepth = TX_DepthBuffer.Load(int3(depthPixel, 0));
		float sceneLinearZ = 1.0f / max(sceneRawDepth, 1e-8f);
		float particleZ = abs(Input.vViewPosition.z);
		float depthDelta = sceneLinearZ - particleZ;
		color.a *= saturate(depthDelta / 18.0f);

		// 2. Subtle HDR warm bloom core (restrained and natural, not overblown)
		float flameCore = saturate(color.r * color.g * 1.4f);
		color.rgb += float3(1.1f, 0.9f, 0.5f) * (flameCore * flameCore * 0.40f * color.a);
	}
	else
	{
		color = texColor * Input.vDiffuse;
		if (Input.vParticleLightingScale >= 0.0f)
		{
		float nightParticle = GetAmbientNightWeight();
		float rainParticle = max(saturate(AC_RainFXWeight), saturate(AC_SceneWettness));
		const bool groundFog = Input.vParticleLightingScale > 1.5f
			&& Input.vParticleLightingScale < 2.5f;
		waterParticle = Input.vParticleLightingScale >= 2.5f;
		float packedParticleTestFlags = floor(max(AC_Pad3, 0.0f) + 0.5f);
		waterfallOverlayEnabled = fmod(floor(packedParticleTestFlags / 4.0f), 2.0f) >= 1.0f;
		const float enabledStrength = saturate(
			AC_EnableParticleLighting * AC_ParticleLightingStrength);
		const float regularStrength = enabledStrength
			* saturate(Input.vParticleLightingScale);
		const float nightLightingStrength = waterParticle
			? enabledStrength : regularStrength;
		// Keep the former quarter-strength rain response independent from the
		// stronger water-particle night treatment.
		const float rainLightingStrength = waterParticle
			? enabledStrength * 0.25f : regularStrength;
		const float nightFloor = (groundFog || waterParticle) ? 0.10f : 0.28f;
		const float nightTintStrength = waterParticle ? 1.0f : 0.80f;
		color.rgb = ApplyAmbientNightTint(
			color.rgb, nightParticle * nightLightingStrength * nightTintStrength);
		if (waterParticle)
		{
			// Match the simple particle path: retain the shared cool atmosphere
			// and add a restrained steel-blue bias for overlapping water spray.
			const float waterNightTint = nightParticle * nightLightingStrength;
			color.rgb *= lerp(float3(1.0f, 1.0f, 1.0f),
				float3(0.92f, 0.96f, 1.02f), waterNightTint);
		}
		float nightDim = lerp(1.0f, nightFloor, nightParticle);
		color.rgb *= lerp(1.0f, nightDim, nightLightingStrength);
		const float waterNightAmount = saturate(nightParticle * nightLightingStrength);
		if (waterParticle && waterNightAmount > 0.0001f)
		{
			// Increase water-particle contrast, not overall brightness: keep the
			// dark midpoint fixed while separating dark spray from highlights.
			const float waterNightContrast = lerp(1.0f, 1.18f,
				waterNightAmount);
			const float waterContrastPivot = 0.06f;
			color.rgb = saturate((color.rgb - waterContrastPivot)
				* waterNightContrast + waterContrastPivot);
		}

		float rainAlpha = lerp(1.0f, 0.28f, rainParticle);
		color.a *= lerp(1.0f, rainAlpha, rainLightingStrength);
	}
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
	if (Input.vParticleLightingScale < -1.5f)
	{
		weight *= 0.35f; // Gentle atmospheric heat shimmer without harsh spiky rays
	}
	else
	{
		weight *= 2.5f; // Scale the distortion down a bit
	}
	weight *= min(1.0f, Input.vPosition.z * 8.0f);
	
	// Store the direction to the center of the uv-plane as distortion
	o.gb1 = float4(uvCenter * float2(-1,1) * weight, 0, color.a);
	return o;
}

