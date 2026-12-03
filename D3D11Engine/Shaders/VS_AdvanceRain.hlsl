//--------------------------------------------------------------------------------------
// Simple vertex shader
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer AdvanceRainConstantBuffer : register( b1 )
{
	float3 AR_LightDirection;
	float AR_FPS;
	
	float3 AR_CameraPosition;
	float AR_Radius;
	
	float AR_Height;
	float3 AR_GlobalVelocity;
	
	int AR_MoveRainParticles;
	float3 AR_Pad1;

	float AR_SnowLandingActive;
	float3 AR_Pad2;
};

cbuffer ParticlePointShadingConstantBuffer : register( b2 )
{
	matrix AR_RainView;
	matrix AR_RainProj;
};

Texture2D<float> TX_RainShadowmap : register( t0 );
SamplerState SS_Clamp : register( s1 );

#if !FEATURE_LEVEL_10
StructuredBuffer<RainParticleStatic> StaticData : register( t1 );
#endif

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct VS_INPUT
{
	float3 vPosition	: POSITION;
	float3 vVelocity    : VELOCITY;
	uint instanceID     : SV_InstanceID;
};

struct VS_OUTPUT
{
	float3 vPosition		: POSITION;
	float3 vVelocity        : VELOCITY;
    
};



//--------------------------------------------------------------------------------------
// Vertex Shader
//--------------------------------------------------------------------------------------
VS_OUTPUT VSMain( VS_INPUT Input )
{
#if FEATURE_LEVEL_10
	RainParticleStatic staticInfo = RainSynthesizeStaticData(Input.instanceID, AR_Radius, AR_Height);
#else
	RainParticleStatic staticInfo = StaticData[Input.instanceID];
#endif

	AdvancePrecipitationParticle(
		Input.vPosition,
		Input.vVelocity,
		staticInfo,
		TX_RainShadowmap,
		SS_Clamp,
		mul(AR_RainView, AR_RainProj),
		AR_CameraPosition,
		AR_Radius,
		AR_Height,
		AR_GlobalVelocity,
		AR_FPS,
		AR_SnowLandingActive > 0.5f);

	VS_OUTPUT Output;
	Output.vPosition = Input.vPosition;
	Output.vVelocity = Input.vVelocity;
	return Output;
}
