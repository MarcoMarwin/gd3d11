//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>


//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
Texture2D	TX_Texture0 : register( t0 );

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
// Thermal Blackbody Color Function
//--------------------------------------------------------------------------------------
float3 EvaluateBlackbodyThermal( float d )
{
	// Natural combustion thermal spectrum:
	// d ~ 0.00 - 0.15: Cooling soot and dark ember boundary
	// d ~ 0.15 - 0.45: Deep radiant amber orange (800K - 1100K)
	// d ~ 0.45 - 0.75: Vibrant warm gold / luminous flame mantle (1200K - 1500K)
	// d ~ 0.75 - 1.00: Incandescent ivory / white-hot combustion core (>1700K)
	const float3 c0 = float3( 0.42f, 0.08f, 0.01f ); // Soot fringe
	const float3 c1 = float3( 0.88f, 0.32f, 0.04f ); // Deep amber
	const float3 c2 = float3( 1.00f, 0.70f, 0.12f ); // Radiant gold
	const float3 c3 = float3( 1.00f, 0.91f, 0.48f ); // Warm sun
	const float3 c4 = float3( 1.00f, 0.98f, 0.88f ); // White-hot core

	float3 col;
	if ( d < 0.15f )
		col = lerp( c0, c1, d / 0.15f );
	else if ( d < 0.45f )
		col = lerp( c1, c2, (d - 0.15f) / 0.30f );
	else if ( d < 0.75f )
		col = lerp( c2, c3, (d - 0.45f) / 0.30f );
	else
		col = lerp( c3, c4, (d - 0.75f) / 0.25f );

	return col;
}

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
PS_OUTPUT PSMain( PS_INPUT Input )
{
	PS_OUTPUT o;

	// Enhanced procedural flame path for native PFX fire particles
	if ( Input.vParticleLightingScale < -1.5f )
	{
		const float time = AC_Time;
		const float2 baseUV = Input.vTexcoord;

		// Anchor flame at base (uv.y ~ 1.0), allow lively curling towards the top (uv.y ~ 0.0)
		const float flameHeight = saturate( 1.0f - baseUV.y );
		const float sideTaper = saturate( baseUV.x * (1.0f - baseUV.x) * 4.0f );

		// Multi-speed rising harmonic waves (simulating turbulent buoyant convective vortices)
		const float risingSpeed = 2.8f;
		const float2 flowP1 = baseUV * float2( 3.6f, 2.8f ) + float2( 0.0f, -time * risingSpeed );
		const float2 flowP2 = baseUV * float2( 6.8f, 5.2f ) + float2( 0.0f, -time * (risingSpeed * 1.6f) );

		const float wave1 = sin( flowP1.x * 3.1f + flowP1.y * 2.3f + time * 1.4f );
		const float wave2 = cos( flowP1.x * 4.8f - flowP1.y * 3.7f - time * 1.9f );
		const float wave3 = sin( flowP2.x * 3.5f + flowP2.y * 2.9f + time * 2.2f );
		const float wave4 = cos( flowP2.x * 5.7f - flowP2.y * 4.3f - time * 3.1f );

		const float2 flowCurl = float2(
			wave1 * 0.50f + wave2 * 0.30f + wave3 * 0.20f,
			wave2 * 0.40f - wave1 * 0.35f + wave4 * 0.25f
		);

		// Scale amplitude: gentle anchoring at base, dynamic licking towards top
		const float curlAmount = lerp( 0.012f, 0.052f, flameHeight * flameHeight ) * sideTaper;
		const float2 flameUV = baseUV + flowCurl * curlAmount;

		// Sample native particle flame texture with flowing coordinates
		const float4 sampledTex = TX_Texture0.Sample( SS_Linear, flameUV );

		// Combine texture luminance and alpha density
		const float sampleLum = dot( sampledTex.rgb, float3( 0.299f, 0.587f, 0.114f ) );
		const float rawDensity = saturate( max( sampleLum, sampledTex.a ) );

		// Flame tongue silhouette shaping & edge erosion:
		// Breaks up round billboard sprite edges into dynamic flickering flame tongues
		const float erodeW1 = sin( flameUV.x * 12.0f + flameUV.y * 9.0f - time * 6.5f ) * 0.5f + 0.5f;
		const float erodeW2 = cos( flameUV.x * 20.0f - flameUV.y * 15.0f - time * 9.8f ) * 0.5f + 0.5f;
		const float tonguePattern = erodeW1 * 0.62f + erodeW2 * 0.38f;

		// Erode edges near the top, while keeping the fuel base and hot core solid
		const float erosionWeight = pow( flameHeight, 1.3f ) * 0.28f;
		const float erodedDensity = saturate( (rawDensity - erosionWeight * (1.0f - tonguePattern)) / max( 0.01f, 1.0f - erosionWeight * 0.65f ) );

		// Evaluate Blackbody thermal gradient
		float3 flameRgb = EvaluateBlackbodyThermal( erodedDensity );

		// Tint preservation for magic/modded flames (e.g. blue icefire, green poison fire)
		const float3 diffColor = saturate( Input.vDiffuse.rgb );
		const float maxC = max( diffColor.r, max( diffColor.g, diffColor.b ) );
		const bool isCustomFlame = (diffColor.b > diffColor.r * 1.15f) || (diffColor.g > diffColor.r * 1.25f);
		if ( isCustomFlame && maxC > 0.01f )
		{
			const float3 tintHue = diffColor / maxC;
			const float thermalLum = dot( flameRgb, float3( 0.299f, 0.587f, 0.114f ) );
			const float3 magicCore = lerp( tintHue, float3( 1.0f, 1.0f, 1.0f ), smoothstep( 0.6f, 1.0f, erodedDensity ) );
			flameRgb = magicCore * thermalLum * 1.2f;
		}

		// Incandescent core HDR boost:
		// Core region gets elevated intensity (>1.0) so the bloom filter extracts the luminous interior
		const float coreIntensity = smoothstep( 0.50f, 0.92f, erodedDensity );
		flameRgb *= (1.0f + coreIntensity * 0.75f);
		flameRgb *= (maxC > 0.001f) ? maxC : 1.0f;

		// Sub-linear alpha curve (anti-blowout):
		// Faint outer sprite fringes have low opacity, while dense tongues and core are solid
		const float flameAlpha = pow( erodedDensity, 1.25f ) * saturate( Input.vDiffuse.a );
		o.gb0 = float4( flameRgb, flameAlpha );

		// Convective upward heat shimmer in distortion buffer (o.gb1)
		// Simulates buoyant hot air rising and horizontal wavy Schlieren ripples
		const float heatPhase = flameUV.y * 26.0f - time * 13.0f;
		const float rippleX = sin( heatPhase + flameUV.x * 11.0f ) * 0.6f + cos( heatPhase * 1.5f - flameUV.x * 16.0f ) * 0.4f;
		const float2 convectiveDir = float2( rippleX * 0.40f, -0.85f );

		float heatWeight = erodedDensity * pow( saturate( Input.vDiffuse.a ), 0.5f );
		heatWeight *= 0.040f;
		heatWeight *= min( 1.0f, Input.vPosition.z * 8.0f );

		o.gb1 = float4( convectiveDir * heatWeight, 0.0f, flameAlpha );
		return o;
	}

	float4 color = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);
	color *= Input.vDiffuse;
	bool waterParticle = false;
	bool waterfallOverlayEnabled = false;

	if (Input.vParticleLightingScale >= 0.0f)
	{
		float packedParticleTestFlags = floor(max(AC_Pad3, 0.0f) + 0.5f);
		bool disableParticleNightDimming = fmod(floor(packedParticleTestFlags / 1.0f), 2.0f) >= 1.0f;
		bool disableParticleRainAlphaReduction = fmod(floor(packedParticleTestFlags / 2.0f), 2.0f) >= 1.0f;
		float nightParticle = disableParticleNightDimming ? 0.0f : GetAmbientNightWeight();
		float rainParticle = disableParticleRainAlphaReduction ? 0.0f : max(saturate(AC_RainFXWeight), saturate(AC_SceneWettness));
		waterfallOverlayEnabled = fmod(floor(packedParticleTestFlags / 4.0f), 2.0f) >= 1.0f;
		const bool groundFog = Input.vParticleLightingScale > 1.5f
			&& Input.vParticleLightingScale < 2.5f;
		waterParticle = Input.vParticleLightingScale >= 2.5f
			&& Input.vParticleLightingScale < 3.5f;
		const bool smokeParticle = Input.vParticleLightingScale >= 4.5f
			&& Input.vParticleLightingScale < 5.5f;
		const float enabledStrength = saturate(
			AC_EnableParticleLighting * AC_ParticleLightingStrength);
		const float regularStrength = enabledStrength
			* saturate(Input.vParticleLightingScale);
		const float nightLightingStrength = waterParticle
			? enabledStrength : regularStrength;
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

		if (smokeParticle || groundFog)
		{
			float rainAlpha = lerp(1.0f, 0.28f, rainParticle);
			color.a *= lerp(1.0f, rainAlpha, enabledStrength);
		}
		else if (waterParticle)
		{
			float rainAlpha = lerp(1.0f, 0.28f, rainParticle);
			color.a *= lerp(1.0f, rainAlpha, enabledStrength * 0.25f);
		}
	}

	const bool alphaTestParticle = Input.vParticleLightingScale >= 3.5f && Input.vParticleLightingScale < 4.5f;
	if (alphaTestParticle)
	{
		clip(color.a - 0.20f);
		color.a = saturate((color.a - 0.20f) / 0.30f);
	}
	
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
