//--------------------------------------------------------------------------------------
// Simple vertex shader
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer Matrices_PerInstances : register( b1 )
{
	float M_TotalTime;
	float M_WaterWaveTime;
	float2 M_WaterTimePadding;
};

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct VS_INPUT
{
	float3 vPosition	: POSITION;
	float3 vNormal		: NORMAL;
	float2 vTex1		: TEXCOORD0;
	float2 vTex2		: TEXCOORD1;
	float4 vDiffuse		: DIFFUSE;
};

struct VS_OUTPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float2 vTexcoord2		: TEXCOORD1;
	float4 vDiffuse			: TEXCOORD2;
	float3 vNormalWS		: TEXCOORD4;
	float3 vWorldPosition	: TEXCOORD5;
	float4 vPosition		: SV_POSITION;
};

//--------------------------------------------------------------------------------------
// Vertex Shader
//--------------------------------------------------------------------------------------
VS_OUTPUT VSMain( VS_INPUT Input )
{
	VS_OUTPUT Output;
	
	float3 positionWorld = Input.vPosition;
	float2 texAniMap = Input.vTex2 * M_TotalTime;
	texAniMap -= floor( texAniMap );
    
	Output.vPosition = mul( float4(positionWorld,1), frame.M_ViewProj);
	Output.vTexcoord = Input.vTex1 + texAniMap;
	Output.vDiffuse  = Input.vDiffuse;
	Output.vNormalWS = Input.vNormal;
	Output.vWorldPosition = positionWorld;
	Output.vTexcoord2.x = mul(float4(positionWorld,1), frame.M_View).z;
	Output.vTexcoord2.y = length(mul(float4(positionWorld,1), frame.M_View));
	
	return Output;
}

