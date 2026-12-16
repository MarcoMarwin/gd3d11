//--------------------------------------------------------------------------------------
// Terrain Phong Tessellation Domain Shader (SM 5.0)
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer TessParams : register( b2 )
{
	float  g_MaterialTessellation;
	uint   g_TessDebugFlags;
	float2 g_TessPad;
};

struct VS_TO_HS
{
	float3 vWorldPos       : WORLDPOS;
	float4 vClipPos        : CLIPPOS;
	float3 vSmoothNormalWS : SMOOTHNORMAL;
	float3 vVertexNormalWS : VERTEXNORMAL;
	float2 vTexcoord       : TEXCOORD0;
	float2 vTexcoord2      : TEXCOORD1;
	float4 vDiffuse        : TEXCOORD2;
	float  vTessWeight     : TESSWEIGHT;
};

struct HS_CONSTANT_OUTPUT
{
	float Edges[3] : SV_TessFactor;
	float Inside   : SV_InsideTessFactor;
};

struct VS_OUTPUT
{
	float2 vTexcoord      : TEXCOORD0;
	float2 vTexcoord2     : TEXCOORD1;
	float4 vDiffuse       : TEXCOORD2;
	float3 vNormalVS      : TEXCOORD4;
	float3 vViewPosition  : TEXCOORD5;
	float4 vCurrClipPos   : TEXCOORD6;
	float4 vPrevClipPos   : TEXCOORD7;
	float4 vEmissiveColor : TEXCOORD8;
	float4 vPosition      : SV_POSITION;
};

float3 SafeNormalize( float3 v )
{
	float lenSq = dot( v, v );
	return (lenSq > 1e-8f) ? (v * rsqrt( lenSq )) : float3( 0.0f, 1.0f, 0.0f );
}

[domain("tri")]
VS_OUTPUT DSMain( HS_CONSTANT_OUTPUT input, float3 bary : SV_DomainLocation, const OutputPatch<VS_TO_HS, 3> patch )
{
	VS_OUTPUT Output;

	float u = bary.x;
	float v = bary.y;
	float w = bary.z;

	float3 pLinear = u * patch[0].vWorldPos + v * patch[1].vWorldPos + w * patch[2].vWorldPos;
	float3 posWorld = pLinear;
	float3 normalWS = SafeNormalize( u * patch[0].vVertexNormalWS + v * patch[1].vVertexNormalWS + w * patch[2].vVertexNormalWS );

	if ( (g_TessDebugFlags & 2u) == 0u )
	{
		// Phong Tessellation: project pLinear onto each vertex's tangent plane using welded smooth normals
		float3 q0 = pLinear - dot( pLinear - patch[0].vWorldPos, patch[0].vSmoothNormalWS ) * patch[0].vSmoothNormalWS;
		float3 q1 = pLinear - dot( pLinear - patch[1].vWorldPos, patch[1].vSmoothNormalWS ) * patch[1].vSmoothNormalWS;
		float3 q2 = pLinear - dot( pLinear - patch[2].vWorldPos, patch[2].vSmoothNormalWS ) * patch[2].vSmoothNormalWS;
		float3 pPhong = u * q0 + v * q1 + w * q2;

		// Weight drops to 0.0 on locked architecture/crease vertices so shared boundaries stay watertight
		float weight = (u * patch[0].vTessWeight + v * patch[1].vTessWeight + w * patch[2].vTessWeight) * saturate( g_MaterialTessellation );
		float alpha = 0.75f * weight;
		posWorld = lerp( pLinear, pPhong, alpha );

		// Subtle watertight micro-relief on flat terrain patches (zeroed along locked edges/vertices)
		float microRelief = sin( pLinear.x * 0.007f ) * cos( pLinear.z * 0.007f ) * 5.0f * weight;
		float3 smoothN = SafeNormalize( u * patch[0].vSmoothNormalWS + v * patch[1].vSmoothNormalWS + w * patch[2].vSmoothNormalWS );
		posWorld += smoothN * microRelief;
		normalWS = SafeNormalize( lerp( normalWS, smoothN, weight ) );
	}

	Output.vTexcoord  = u * patch[0].vTexcoord  + v * patch[1].vTexcoord  + w * patch[2].vTexcoord;
	Output.vTexcoord2 = u * patch[0].vTexcoord2 + v * patch[1].vTexcoord2 + w * patch[2].vTexcoord2;
	Output.vDiffuse   = u * patch[0].vDiffuse   + v * patch[1].vDiffuse   + w * patch[2].vDiffuse;
	if ( (g_TessDebugFlags & 1u) != 0u )
	{
		Output.vDiffuse.rgb = lerp( Output.vDiffuse.rgb, float3( 1.0f, 0.15f, 0.85f ), 0.65f );
	}
	Output.vNormalVS     = mul( normalWS, (float3x3)frame.M_View );
	Output.vViewPosition = mul( float4(posWorld, 1.0f), frame.M_View ).xyz;
	Output.vCurrClipPos  = mul( float4(posWorld, 1.0f), frame.M_UnjitteredViewProj );
	Output.vPrevClipPos  = mul( float4(posWorld, 1.0f), frame.M_PrevViewProj );
	Output.vEmissiveColor = float4( 0.0f, 0.0f, 0.0f, 0.0f );

	if ( (g_TessDebugFlags & 4u) != 0u )
	{
		Output.vPosition = u * patch[0].vClipPos + v * patch[1].vClipPos + w * patch[2].vClipPos;
	}
	else
	{
		Output.vPosition = mul( float4(posWorld, 1.0f), frame.M_ViewProj );
	}

	return Output;
}
