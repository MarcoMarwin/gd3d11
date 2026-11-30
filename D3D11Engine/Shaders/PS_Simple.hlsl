//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_WindowSceneDepth : register( t14 );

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
		// even be black. Use the renderer's day/night glass factor so the same
		// authored pane remains visible from either side.
		float3 glassTint = cbFFData.textureFactor.rgb;

		// Warm amber glow during dawn / dusk (twilight transition).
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

