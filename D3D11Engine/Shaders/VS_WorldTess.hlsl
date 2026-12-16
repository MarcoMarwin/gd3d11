//--------------------------------------------------------------------------------------
// Terrain Phong Tessellation Vertex Shader
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerInstances : register( b1 )
{
	VS_ExConstantBuffer_PerInstance cbInstance;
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

	Output.vWorldPos = mul( float4(Input.vPosition, 1.0f), cbInstance.M_World ).xyz;
	Output.vVertexNormalWS = SafeNormalize( mul( Input.vNormal, (float3x3)cbInstance.M_World ) );
	Output.vSmoothNormalWS = SafeNormalize( mul( Input.vSmoothNormal, (float3x3)cbInstance.M_World ) );
	Output.vTexcoord = Input.vTex1;
	Output.vTexcoord2 = Input.vTex2;
	Output.vDiffuse = Input.vDiffuse;
	Output.vDiffuse.a = Input.vDiffuse.a * cbInstance.M_Color.a;
	Output.vTessWeight = Input.vTessWeight;

	return Output;
}
