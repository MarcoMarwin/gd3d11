//--------------------------------------------------------------------------------------
// Ghost NPC Buffer
//--------------------------------------------------------------------------------------
cbuffer GhostAlphaInfo : register( b0 )
{
	float2 GA_ViewportSize;
    float GA_Alpha;
    float GA_LightingScale;
    float3 GA_LightingTint;
    float GA_ReactiveFactor;
};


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
	float4 vPosition		: SV_POSITION;
};

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
struct PS_OUTPUT
{
    float4 color : SV_TARGET0;
    float4 reactiveMask : SV_TARGET1;
};

PS_OUTPUT PSMain( PS_INPUT Input )
{
	float4 color = TX_Texture0.Sample(SS_Linear, Input.vTexcoord);
    float lightingScale = max(GA_LightingScale, 0.0f);

    PS_OUTPUT output;
    output.color = float4(color.rgb * lightingScale * GA_LightingTint, color.a * GA_Alpha);

    // FSR 3 reactive mask for animated textures and candle flames:
    // Isolate visible flame pixels and cleanly zero out transparent/black borders
    // so FSR 3 can smoothly anti-alias the background without rectangular quad artifacts.
    float flameBrightness = max(color.r, max(color.g, color.b));
    float flameAlpha = color.a * GA_Alpha;
    float visibleContribution = flameBrightness * flameAlpha;
    float flameMask = smoothstep(0.04f, 0.25f, visibleContribution);
    float reactive = flameMask * GA_ReactiveFactor;
    output.reactiveMask = float4(reactive, reactive, reactive, 1.0f);

    return output;
}
