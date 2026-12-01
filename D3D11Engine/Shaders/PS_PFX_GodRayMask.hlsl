//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------
#include "DepthReconstruction.h"

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
SamplerState SS_samMirror : register( s1 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_Depth : register( t1 );
Texture2D	TX_LowClouds : register( t2 );

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float3 vEyeRay			: TEXCOORD1;
	float4 vPosition		: SV_POSITION;
};

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
	uint depthWidth = 0;
	uint depthHeight = 0;
	TX_Depth.GetDimensions(depthWidth, depthHeight);
	float2 subTexelStep = (depthWidth > 0 && depthHeight > 0)
		? (1.36f / float2(depthWidth, depthHeight))
		: float2(0.001f, 0.001f);
	float3 skyMask = GR_EvaluateSoftSkyMask(TX_Texture0, TX_Depth, TX_LowClouds, SS_Linear, Input.vTexcoord, subTexelStep);
	return float4(skyMask, (skyMask.r + skyMask.g + skyMask.b > 0.0001f) ? 1.0f : 0.0f);
}

