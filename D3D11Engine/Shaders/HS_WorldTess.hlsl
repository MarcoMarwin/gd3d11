//--------------------------------------------------------------------------------------
// Terrain Phong Tessellation Hull Shader (SM 5.0)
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

// Symmetric in (a, b) so shared edges between adjacent triangles always compute
// the exact same tessellation factor (prevents T-junctions).
float ComputeEdgeTessFactor( VS_TO_HS a, VS_TO_HS b, float3 camPos )
{
	float edgeWeight = min( a.vTessWeight, b.vTessWeight ) * saturate( g_MaterialTessellation );
	if ( edgeWeight <= 0.001f )
		return 1.0f;

	float3 edgeMid = 0.5f * (a.vWorldPos + b.vWorldPos);
	float dist = distance( edgeMid, camPos );

	// Adaptive LOD: 4x near (0..80m), ~2.5x mid-far mountains (80..250m), smoothly dropping to 1x at 550m+
	float lod = (dist < 25000.0f)
		? lerp( 4.0f, 2.5f, saturate( (dist - 8000.0f) / 17000.0f ) )
		: lerp( 2.5f, 1.0f, saturate( (dist - 25000.0f) / 30000.0f ) );
	return lerp( 1.0f, lod, edgeWeight );
}

HS_CONSTANT_OUTPUT HSConstants( InputPatch<VS_TO_HS, 3> patch, uint PatchID : SV_PrimitiveID )
{
	HS_CONSTANT_OUTPUT Output;

	if ( (g_TessDebugFlags & 2u) != 0u )
	{
		Output.Edges[0] = 1.0f;
		Output.Edges[1] = 1.0f;
		Output.Edges[2] = 1.0f;
		Output.Inside = 1.0f;
		return Output;
	}

	float3 camPos = mul( float4(0.0f, 0.0f, 0.0f, 1.0f), frame.M_InvView ).xyz;

	// SV_TessFactor[0] = edge opposite CP 0 (between CP 1 and CP 2)
	// SV_TessFactor[1] = edge opposite CP 1 (between CP 2 and CP 0)
	// SV_TessFactor[2] = edge opposite CP 2 (between CP 0 and CP 1)
	Output.Edges[0] = ComputeEdgeTessFactor( patch[1], patch[2], camPos );
	Output.Edges[1] = ComputeEdgeTessFactor( patch[2], patch[0], camPos );
	Output.Edges[2] = ComputeEdgeTessFactor( patch[0], patch[1], camPos );
	Output.Inside = (Output.Edges[0] + Output.Edges[1] + Output.Edges[2]) * (1.0f / 3.0f);

	return Output;
}

[domain("tri")]
[partitioning("fractional_odd")]
#ifdef TESS_CCW
[outputtopology("triangle_ccw")]
#else
[outputtopology("triangle_cw")]
#endif
[outputcontrolpoints(3)]
[patchconstantfunc("HSConstants")]
[maxtessfactor(4.0)]
VS_TO_HS HSMain( InputPatch<VS_TO_HS, 3> patch, uint i : SV_OutputControlPointID, uint PatchID : SV_PrimitiveID )
{
	return patch[i];
}
