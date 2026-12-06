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

inline void AdvancePrecipitationParticle(
	inout float3 vertexPosition,
	inout float3 vertexVelocity,
	RainParticleStatic staticInfo,
	Texture2D<float> rainShadowmap,
	SamplerState clampSampler,
	matrix rainViewProj,
	float3 cameraPosition,
	float radius,
	float height,
	float3 globalVelocity,
	float fps,
	bool isSnowActive )
{
	float safeFps = max( fps, 1.0f );
	float dt = 1.0f / safeFps;
	bool isDwelling = ( vertexVelocity.y >= 99.5f );

	if ( isDwelling )
	{
		if ( !isSnowActive )
		{
			vertexPosition = staticInfo.seed + cameraPosition;
			vertexVelocity = float3( 0.0f, globalVelocity.y / safeFps, 0.0f );
			return;
		}

		float dwellAge = ( vertexVelocity.y - 100.0f ) + dt;
		float dwellDuration = max( vertexVelocity.z, 0.8f );
		float2 camDelta = vertexPosition.xz - cameraPosition.xz;
		if ( dwellAge >= dwellDuration
			|| dot( camDelta, camDelta ) > ( radius * 0.65f ) * ( radius * 0.65f )
			|| vertexPosition.y <= cameraPosition.y - height )
		{
			vertexPosition = staticInfo.seed + cameraPosition;
			vertexVelocity = float3( 0.0f, globalVelocity.y / safeFps, 0.0f );
		}
		else
		{
			vertexVelocity.y = 100.0f + dwellAge;
		}
		return;
	}

	float3 prevPos = vertexPosition;
	vertexVelocity = vertexVelocity.xyz / safeFps + globalVelocity.xyz / safeFps;
	vertexPosition.xyz += vertexVelocity;
	if ( isSnowActive )
	{
		// Gentle per-flake horizontal turbulence/flutter so snow drifts naturally rather than falling rigidly.
		float flakePhase = frac( staticInfo.randomBrightness * 31.73f ) * 6.2831853f + float( uint( staticInfo.drawMode ) & 255u ) * 0.41f;
		float flutterT = vertexPosition.y * 0.011f + flakePhase;
		float2 flutterVel = float2(
			sin( flutterT ) * 28.0f + cos( flutterT * 1.73f + flakePhase ) * 14.0f,
			cos( flutterT * 0.87f + flakePhase ) * 24.0f );
		vertexPosition.xz += flutterVel * dt;
	}
	if ( vertexPosition.y <= cameraPosition.y - height )
	{
		vertexPosition = staticInfo.seed + cameraPosition;
		return;
	}

	if ( isSnowActive )
	{
		float4 prevClip = mul( float4( prevPos, 1.0f ), rainViewProj );
		float4 nextClip = mul( float4( vertexPosition, 1.0f ), rainViewProj );
		prevClip.xyz /= prevClip.w;
		nextClip.xyz /= nextClip.w;
		float2 uv = nextClip.xy * float2( 0.5f, -0.5f ) + float2( 0.5f, 0.5f );
		if ( uv.x > 0.02f && uv.x < 0.98f && uv.y > 0.02f && uv.y < 0.98f
			&& nextClip.z > 0.0f && nextClip.z < 1.0f )
		{
			float surfaceDepth = rainShadowmap.SampleLevel( clampSampler, uv, 0 ).r;
			if ( surfaceDepth < 0.9999f && prevClip.z <= surfaceDepth + 0.00015f && nextClip.z >= surfaceDepth )
			{
				float tHit = saturate( ( surfaceDepth - prevClip.z ) / max( nextClip.z - prevClip.z, 1e-6f ) );
				vertexPosition = lerp( prevPos, vertexPosition, tHit ) + float3( 0.0f, 4.8f, 0.0f );
				float landAngle = frac( staticInfo.randomBrightness * 19.37f ) * 6.2831853f;
				float dwellDuration = lerp( 1.35f, 2.95f, staticInfo.randomBrightness );
				vertexVelocity = float3( landAngle, 100.0f, dwellDuration );
			}
		}
	}
}

#endif
