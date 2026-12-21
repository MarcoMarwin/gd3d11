//--------------------------------------------------------------------------------------
// Vertex shader for tessellated FFT ocean: passes water mesh vertices to OceanTess.hlsl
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

struct VS_INPUT
{
	float3 vPosition	: POSITION;
	float3 vNormal		: NORMAL;
	float2 vTex1		: TEXCOORD0;
	float2 vTex2		: TEXCOORD1;
	float4 vDiffuse		: DIFFUSE;
};

struct TessVertex
{
	float3 pos  : POSITION;
	float3 wnrm : NORMAL;
	float2 uv   : TEXCOORD0;
	float4 col  : TEXCOORD1;
};

TessVertex VSMain( VS_INPUT Input )
{
	TessVertex o;
	o.pos = Input.vPosition;
	o.wnrm = normalize( Input.vNormal );
	float2 ani = Input.vTex2 * M_TotalTime;
	ani -= floor( ani );
	o.uv = Input.vTex1 + ani;
	o.col = Input.vDiffuse;
	return o;
}
