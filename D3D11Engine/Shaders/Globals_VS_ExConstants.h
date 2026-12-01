#ifndef __GLOBALS_VS_EXCONSTANTS_H
#define __GLOBALS_VS_EXCONSTANTS_H

struct VS_ExConstantBuffer_PerFrame
{
	matrix M_View;
	matrix M_InvView;
	matrix M_Proj;
	matrix M_ViewProj;
	matrix M_PrevViewProj;
	matrix M_UnjitteredViewProj;
};

struct VS_ExConstantBuffer_PerInstance {
	matrix M_World;
	float4 M_Color;
};

struct VS_ExConstantBuffer_PerInstanceNode {
	matrix M_World;
	matrix M_PrevWorld;     // Previous frame's world matrix for motion vectors
	float4 M_Color;
	float M_Fatness;
	float M_Scaling;
	float2 M_Pad1;
};

struct VS_ExConstantBuffer_PerInstanceSkeletal {
	matrix M_World;
	matrix M_PrevWorld;
	float4 PI_ModelColor;
	float PI_ModelFatness;
	float3 PI_Pad1;
};

struct RainParticleStatic
{
	float3 seed;
	float randomBrightness;
	int drawMode;
};

#if FEATURE_LEVEL_10
inline uint RainHashU32( uint x )
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

inline RainParticleStatic RainSynthesizeStaticData( uint instanceID, float radius, float height )
{
	RainParticleStatic result;
	float angle = float( instanceID ) * 2.39996323f;
	float rNorm = sqrt( ( float( RainHashU32( instanceID ^ 0x27d4eb2du ) & 0x00ffffffu ) + 0.5f ) * ( 1.0f / 16777216.0f ) );
	float yNorm = float( RainHashU32( instanceID ^ 0x165667b1u ) & 0x00ffffffu ) * ( 1.0f / 16777216.0f );
	result.seed = float3( cos( angle ) * rNorm * radius * 0.5f, yNorm * height, sin( angle ) * rNorm * radius * 0.5f );
	result.randomBrightness = float( RainHashU32( instanceID ^ 0x9e3779b9u ) & 0x00ffffffu ) * ( 1.0f / 16777216.0f );
	uint texIdx = ( RainHashU32( instanceID ^ 0x85ebca6bu ) & 7u ) + 1u;
	uint randMask = ( RainHashU32( instanceID ^ 0xc2b2ae35u ) & 0xffffu ) << 16;
	result.drawMode = int( texIdx | randMask );
	return result;
}
#endif

#endif
