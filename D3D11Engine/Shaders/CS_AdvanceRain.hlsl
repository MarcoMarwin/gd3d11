#include "Globals_VS_ExConstants.h"

cbuffer AdvanceRainConstantBuffer : register( b0 )
{
	float3 AR_LightDirection;
	float AR_FPS;
	
	float3 AR_CameraPosition;
	float AR_Radius;
	
	float AR_Height;
	float3 AR_GlobalVelocity;
	
	uint AR_MoveRainParticles;
	float3 AR_Pad1;

	float AR_SnowLandingActive;
	float3 AR_Pad2;
};

cbuffer ParticlePointShadingConstantBuffer : register( b1 )
{
	matrix AR_RainView;
	matrix AR_RainProj;
};

RWByteAddressBuffer mutableBuf : register( u0 );

StructuredBuffer<RainParticleStatic> staticBuf : register( t0 );
Texture2D<float> TX_RainShadowmap : register( t1 );
SamplerState SS_Clamp : register( s1 );

[numthreads(128, 1, 1)]
void CSMain( uint3 dispatchThreadID : SV_DispatchThreadID )
{
    if (dispatchThreadID.x >= AR_MoveRainParticles)
        return;
	
    uint dynamicOffset = dispatchThreadID.x * 24;
    float3 vertexPosition = asfloat(mutableBuf.Load3(dynamicOffset));
    float3 vertexVelocity = asfloat(mutableBuf.Load3(dynamicOffset + 12));

    AdvancePrecipitationParticle(
        vertexPosition,
        vertexVelocity,
        staticBuf[dispatchThreadID.x],
        TX_RainShadowmap,
        SS_Clamp,
        mul(AR_RainView, AR_RainProj),
        AR_CameraPosition,
        AR_Radius,
        AR_Height,
        AR_GlobalVelocity,
        AR_FPS,
        AR_SnowLandingActive > 0.5f);
	
    mutableBuf.Store3(dynamicOffset, asuint(vertexPosition));
    mutableBuf.Store3(dynamicOffset + 12, asuint(vertexVelocity));
}
