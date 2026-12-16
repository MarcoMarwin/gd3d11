//--------------------------------------------------------------------------------------
// Terrain Phong Tessellation Vertex Shader
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer Matrices_PerInstances : register( b1 )
{
	VS_ExConstantBuffer_PerInstance cbInstance;
};

cbuffer TessParams : register( b2 )
{
	float  g_MaterialTessellation;
	uint   g_TessDebugFlags;
	float2 g_TessPad;
};

struct VS_INPUT
{
	float3 vPosition     : POSITION;
	float3 vNormal       : NORMAL;
	float2 vTex1         : TEXCOORD0;
	float2 vTex2         : TEXCOORD1;
	float4 vDiffuse      : DIFFUSE;
	float3 vSmoothNormal : TEXCOORD2;
	float  vTessWeight   : TEXCOORD3;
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

float3 SafeNormalize( float3 v )
{
	float lenSq = dot( v, v );
	return (lenSq > 1e-8f) ? (v * rsqrt( lenSq )) : float3( 0.0f, 1.0f, 0.0f );
}

VS_TO_HS VSMain( VS_INPUT Input )
{
	VS_TO_HS Output;

	float3 worldPos = mul( float4(Input.vPosition, 1.0f), cbInstance.M_World ).xyz;
	Output.vWorldPos = worldPos;
	Output.vClipPos = mul( float4(worldPos, 1.0f), frame.M_ViewProj );
	Output.vVertexNormalWS = SafeNormalize( mul( Input.vNormal, (float3x3)cbInstance.M_World ) );

	if ( (g_TessDebugFlags & 8u) != 0u )
	{
		Output.vSmoothNormalWS = float3( 0.0f, 1.0f, 0.0f );
		Output.vTessWeight = 1.0f;
	}
	else
	{
		Output.vSmoothNormalWS = SafeNormalize( mul( Input.vSmoothNormal, (float3x3)cbInstance.M_World ) );
		Output.vTessWeight = Input.vTessWeight;
	}

	Output.vTexcoord = Input.vTex1;
	Output.vTexcoord2 = Input.vTex2;
	Output.vDiffuse = Input.vDiffuse;
	Output.vDiffuse.a = Input.vDiffuse.a * cbInstance.M_Color.a;

	return Output;
}

struct VS_FLAT_OUTPUT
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

VS_FLAT_OUTPUT VSMainFlat( VS_INPUT Input )
{
	VS_FLAT_OUTPUT Output;

	float3 positionWorld = mul( float4(Input.vPosition, 1.0f), cbInstance.M_World ).xyz;
	float3 normalWS = SafeNormalize( mul( Input.vNormal, (float3x3)cbInstance.M_World ) );

	Output.vTexcoord = Input.vTex1;
	Output.vTexcoord2 = Input.vTex2;
	Output.vDiffuse = Input.vDiffuse;
	Output.vDiffuse.a = Input.vDiffuse.a * cbInstance.M_Color.a;
	Output.vNormalVS = mul( normalWS, (float3x3)frame.M_View );
	Output.vViewPosition = mul( float4(positionWorld, 1.0f), frame.M_View ).xyz;
	Output.vCurrClipPos = mul( float4(positionWorld, 1.0f), frame.M_UnjitteredViewProj );
	Output.vPrevClipPos = mul( float4(positionWorld, 1.0f), frame.M_PrevViewProj );
	Output.vEmissiveColor = float4( 0.0f, 0.0f, 0.0f, 0.0f );
	Output.vPosition = mul( float4(positionWorld, 1.0f), frame.M_ViewProj );

	return Output;
}
