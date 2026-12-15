//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------
#include <DS_Defines.h>
#include "DepthReconstruction.h"
#include <AtmosphericScattering.h>
#include "include/PointLightShadows.h"

cbuffer DS_PointLightConstantBuffer : register( b0 )
{
	float4 PL_Color;
	
	float PL_Range;
	float3 Pl_PositionWorld;
	
	float PL_Outdoor;
	float3 Pl_PositionView;
	
	float2 PL_ViewportSize;
	float PL_IgnoreIndoorOutdoorLimit;
	float PL_ShadowSoftness;
	
	float4 PL_ProjParams; // x = 1/P._11, y = 1/P._22, z = P._43, w = P._33
	matrix PL_InvView; // Optimize out!
	
	float3 PL_LightScreenPos;
	float PL_ShadowStrength;
	uint PL_ShadowFilterMode;
	uint PL_ShadowFilterPad;
	float2 PL_JitterOffset;
	matrix PL_RainViewProj;
};

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
SamplerState SS_samMirror : register( s1 );
SamplerComparisonState SS_Comp : register( s2 );
Texture2D	TX_Diffuse : register( t0 );
Texture2D	TX_Nrm : register( t1 );
Texture2D	TX_Depth : register( t2 );
Texture2D	TX_RainShadowmap : register( t4 );
Texture2D	TX_SI_SP : register( t7 );
Texture2D	TX_FootprintTrackMap : register( t18 );
Texture2D	TX_WaterSurfaceHeight : register( t19 );

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
	float4 vPosition		: SV_POSITION;
};

float3 VSPositionFromDepth(float depth, float2 vTexCoord)
{
	return ReconstructVSPositionFromDepthReverseZInfinite( depth, vTexCoord - PL_JitterOffset, PL_ProjParams.xy ) * PL_ProjParams.z;
}

//--------------------------------------------------------------------------------------
// Blinn-Phong Lighting Reflection Model
//--------------------------------------------------------------------------------------
float CalcBlinnPhongLighting(float3 N, float3 H)
{
    return saturate(dot(N, H));
}

float GetShadow(float2 uv)
{
	// Get light direction
	float2 lightDir = PL_LightScreenPos.xy - uv;
	float distance = length(lightDir);
	lightDir /= distance; // Normalize the direction
	
	// Calculate ray steps size
	const int numSteps = 100;
	float stepSize = distance / numSteps;
	
	//float depthLight = TX_Depth.Sample(SS_Linear, PL_LightScreenPos).r;
	float depthTarget = TX_Depth.Sample(SS_Linear, uv).r;
	
	float dx = ddx(uv.xy);
	float dy = ddy(uv.xy);
	
	float2 ray = PL_LightScreenPos.xy;
	for(int i=0;i<numSteps;i++)
	{
		ray += lightDir * stepSize;
		
		float depthRay = TX_Depth.SampleGrad(SS_Linear,ray, dx, dy);
		
		if(depthRay < PL_LightScreenPos.z)
			return 0;
	}
	
	return 1;
}

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
	// Get screen UV
	float2 uv = Input.vPosition.xy / PL_ViewportSize;
	
	// Reject sky and out-of-range pixels before reading G-buffer or sampling snow/footprints.
	float expDepth = TX_Depth.SampleLevel(SS_Linear, uv, 0).r;
	if (!(expDepth > 0.0f))
		return float4(0, 0, 0, 0);
	float3 vsPosition = VSPositionFromDepth(expDepth, uv);
	float3 lightDir = Pl_PositionView - vsPosition;
	float distSq = dot(lightDir, lightDir);
	if (distSq >= PL_Range * PL_Range || distSq <= 1e-8f)
		return float4(0, 0, 0, 0);
	float distance = sqrt(distSq);
	lightDir /= distance;

	// Look up GBuffer with explicit mip 0 so early-out above creates no gradient flow-control hazard.
	float4 diffuse = TX_Diffuse.SampleLevel(SS_Linear, uv, 0);
	float2 gb2 = TX_Nrm.SampleLevel(SS_Linear, uv, 0).xy;
	float3 normal = DecodeNormalGBuffer(gb2);
	float4 gb3 = TX_SI_SP.SampleLevel(SS_Linear, uv, 0);
	float twoSidedBacklitMaterial = gb3.x < -2.0f ? 1.0f : 0.0f;
	float npcMaterial = (gb3.x < -0.5f && gb3.x >= -2.0f) ? 1.0f : 0.0f;
	float specIntensity = twoSidedBacklitMaterial > 0.5f ? max(-gb3.x - 3.0f, 0.0f)
        : (gb3.x < -0.5f ? max(-gb3.x - 1.0f, 0.0f) : gb3.x);
	float alphaTestedMaterial = gb3.y < 0.0f ? 1.0f : 0.0f;
	float vegetationBacklitMask = PLS_ComputeBacklitVegetationMask(diffuse.rgb, alphaTestedMaterial, twoSidedBacklitMaterial);
	float specPower = alphaTestedMaterial > 0.5f ? max(-gb3.y - 1.0f, 1.0f) : gb3.y;
	
	float3 wsPosition = mul(float4(vsPosition, 1), PL_InvView).xyz;
	float3 wsNormal = normalize(mul(float4(normal, 0), PL_InvView).xyz);

	float footprintShadow = 1.0f;
	float3 fpPerturbWS = float3(0, 0, 0);
	float3 V = normalize(-vsPosition);
	float3 wsViewDir = normalize(mul(float4(V, 0.0f), PL_InvView).xyz);
	float npcWaterSnowFactor = (npcMaterial > 0.5f && fmod( max( gb3.z, 0.0f ), 2.0f ) > 0.002f)
		? PLS_GetWaterSurfaceSnowFactor( TX_WaterSurfaceHeight, AC_WaterSurfaceMapping, wsPosition, true )
		: 1.0f;
	float effectiveSnowAccumulation = (npcMaterial <= 0.5f && AC_SnowAccumulation > 0.001f)
		? (AC_SnowAccumulation * PLS_GetWaterSurfaceSnowFactor( TX_WaterSurfaceHeight, AC_WaterSurfaceMapping, wsPosition, false ))
		: AC_SnowAccumulation;
	PLS_PrepareDeferredPointLightSurfaceEx(
		TX_RainShadowmap, SS_Comp, PL_RainViewProj,
		TX_FootprintTrackMap, SS_Linear,
		AC_FootprintTrackOriginAndSize, AC_FootprintTrackEnabled,
		effectiveSnowAccumulation, AC_SceneWettness,
		wsPosition, wsNormal, diffuse.a, vegetationBacklitMask, twoSidedBacklitMaterial, npcMaterial, gb3.z,
		diffuse.rgb, specIntensity, specPower, footprintShadow, fpPerturbWS, wsViewDir, npcWaterSnowFactor);
	if (dot(fpPerturbWS, fpPerturbWS) > 1e-8f) {
		normal = normalize(normal + mul(float4(fpPerturbWS, 0.0f), transpose(PL_InvView)).xyz);
		wsNormal = normalize(wsNormal + fpPerturbWS);
	}
	
	// Do some simple NdL-Lighting
	float ndl = PLS_ComputePointLightNdlBacklit(lightDir, normal, Pl_PositionWorld, wsPosition, wsNormal, twoSidedBacklitMaterial, AC_EnableSSS)
		* lerp(1.0f, footprintShadow, 0.35f);
	
	// Compute range falloff
	float falloff = PLS_ComputeRangeFalloff(distance, PL_Range);
	//float falloff = saturate(1.0f / (pow(distance / PL_Range * 2, 2)));
	
	// Compute specular lighting
	float3 H = normalize(lightDir + V);
	float spec = PLS_CalcBlinnPhongLighting(normal, H) * lerp(1.0f, footprintShadow, 0.45f);
	float specMod = PLS_ComputeSpecMod(diffuse.rgb);
	
	// Blend this with the light color, world diffuse and specular term.
	float3 lighting = PLS_ComputePointLightLightingBacklit(
		diffuse.rgb, PL_Color.rgb, ndl, falloff, spec, specIntensity, specPower, specMod,
		lightDir, normal, V, vegetationBacklitMask, twoSidedBacklitMaterial,
		AC_EnableSSS, AC_SSSIntensity, 0.42f);
	
	// Keep indoor light from leaking into outdoor pixels.
	float indoorPixel = diffuse.a < 0.5f ? 1.0f : 0.0f;
	float indoorBoundary = saturate(PL_Outdoor + (1.0f - PL_Outdoor) * indoorPixel);
	lighting *= lerp(indoorBoundary, 1.0f, saturate(PL_IgnoreIndoorOutdoorLimit));

	return float4(saturate(lighting),1);
}
