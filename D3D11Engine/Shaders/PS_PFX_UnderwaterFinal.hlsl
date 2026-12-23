//--------------------------------------------------------------------------------------
// Underwater Post-Process Shader for GD3D11 (Build 378 distortion + surface-matched volumetric water + daytime sun rays)
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>

#ifndef MAX_CSM_CASCADES
#define MAX_CSM_CASCADES 4
#endif

#ifndef SHADOW_ATLAS
#define SHADOW_ATLAS 0
#endif

cbuffer DS_ScreenQuadConstantBuffer : register( b2 )
{
	float4 SQ_ProjParams;
	matrix SQ_InvView;
	matrix SQ_View;

	matrix SQ_RainViewProj;

	float3 SQ_LightDirectionVS;
	float SQ_ShadowmapSize;

	float4 SQ_LightColor;
	matrix SQ_ShadowViewProj[MAX_CSM_CASCADES];

	float SQ_ShadowStrength;
	float SQ_ShadowAOStrength;
	float SQ_WorldAOStrength;
	float SQ_ShadowSoftness;

	uint SQ_FrameIndex;
	float2 SQ_JitterOffset;
	float SQ_LightSize;

	float4 SQ_CascadeAtlasRect[MAX_CSM_CASCADES];
	float4 SQ_CascadeLightDirectionWS[MAX_CSM_CASCADES];
	float4 SQ_ShadowRuntimeParams;
	float4 SQ_ShadowCascadeRuntimeParams;
	float4 SQ_ShadowCascadeSplits;
	float4 SQ_CascadeShadowResolution;
	float4 SQ_CascadeTexelSize;
	float4 SQ_ShadowAtlasSize;
};

cbuffer RefractionInfo : register( b3 )
{
	float4x4 RI_Projection;
	float2 RI_ViewportSize;
	float RI_Time;
	float RI_OceanClimate;   // -1 = Legacy river/lake, 0 = Baltic ocean, 1 = Tropical turquoise ocean

	float3 RI_CameraPosition;
	float RI_Pad2;

	float4x4 RI_ViewProj;
	float4x4 RI_InvViewProj;
};

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
SamplerState SS_samMirror : register( s1 );
SamplerComparisonState SS_Comp : register( s2 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_Distortion : register( t2 );
Texture2D	TX_Depth : register( t3 );
#if SHADOW_ATLAS
Texture2D	TX_ShadowmapAtlas : register( t4 );
#else
Texture2DArray TX_ShadowmapArray : register( t4 );
#endif

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float3 vEyeRay			: TEXCOORD1;
	float4 vPosition		: SV_POSITION;
};

float ReconstructLinearViewZ( int2 px, int2 texSize, out bool isSky )
{
	int2 clampedPx = clamp( px, int2( 0, 0 ), texSize - 1 );
	float rawDepth = TX_Depth.Load( int3( clampedPx, 0 ) ).r;
	if ( rawDepth <= 0.000001f )
	{
		isSky = true;
		return 8000.0f;
	}
	isSky = false;
	return clamp( 1.0f / max( rawDepth, 1.0e-8f ), 1.0f, 12000.0f );
}

float SampleSunShadowVisibility( float3 wsPos, int cascadeIndex )
{
	float4 shadowPos = mul( float4( wsPos, 1.0f ), SQ_ShadowViewProj[cascadeIndex] );
	float2 uv = shadowPos.xy * float2( 0.5f, -0.5f ) + float2( 0.5f, 0.5f );
	if ( uv.x <= 0.01f || uv.x >= 0.99f || uv.y <= 0.01f || uv.y >= 0.99f || shadowPos.z < 0.0f || shadowPos.z > 1.0f )
		return 1.0f;

	float bias = 0.0012f;
#if SHADOW_ATLAS
	float4 rect = SQ_CascadeAtlasRect[cascadeIndex];
	float2 atlasUV = uv * rect.zw + rect.xy;
	return TX_ShadowmapAtlas.SampleCmpLevelZero( SS_Comp, atlasUV, shadowPos.z - bias );
#else
	return TX_ShadowmapArray.SampleCmpLevelZero( SS_Comp, float3( uv, (float)cascadeIndex ), shadowPos.z - bias );
#endif
}

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
	float2 baseUV = saturate( Input.vTexcoord );
	float2 ndc = float2( baseUV.x * 2.0f - 1.0f, 1.0f - baseUV.y * 2.0f );
	float3 vsRay = normalize( float3( ndc.x / max( abs( RI_Projection._11 ), 1.0e-5f ), ndc.y / max( abs( RI_Projection._22 ), 1.0e-5f ), 1.0f ) );
	// Both RI_Projection and RI_InvViewProj = inv(proj * view) are uploaded untransposed,
	// so mul(RI_Projection, RI_InvViewProj) cancels proj and yields transpose(inv(view)).
	float4x4 invViewMat = mul( RI_Projection, RI_InvViewProj );
	float3 wsDirRaw = mul( float4( vsRay, 0.0f ), invViewMat ).xyz;
	float3 rayDir = wsDirRaw * rsqrt( max( dot( wsDirRaw, wsDirRaw ), 1.0e-6f ) );

	int2 depthSize = int2( 1, 1 );
	TX_Depth.GetDimensions( depthSize.x, depthSize.y );
	int2 centerPx = int2( baseUV * float2( depthSize ) );

	bool isSky = false;
	float centerViewZ = ReconstructLinearViewZ( centerPx, depthSize, isSky );
	float viewRayScale = 1.0f / max( abs( vsRay.z ), 0.15f );
	float viewDist = min( centerViewZ * viewRayScale, 12000.0f );

	// Build 378 underwater distortion with 2x2 quad depth-guard (25% subtle ripple near hero/NPCs, 100% mid/far, zero haloing)
	float refrWeight = lerp( 0.25f, 1.0f, smoothstep( 120.0f, 750.0f, viewDist ) );
	float2 distOffset = ( TX_Distortion.Sample( SS_Linear, 0.2f * baseUV + RI_Time * 0.005f ).xy * 2.0f - 1.0f ) * 0.004f
		+ ( TX_Distortion.Sample( SS_Linear, 0.1f * baseUV * float2( -0.7f, 0.8f ) + RI_Time * 0.01f ).xy * 2.0f - 1.0f ) * 0.006f;
	float2 refrUV = saturate( baseUV + distOffset * refrWeight );
	if ( refrWeight > 0.001f )
	{
		float2 refrTexel = refrUV * float2( depthSize ) - 0.5f;
		int2 q00 = int2( floor( refrTexel ) );
		bool guardHit = false;
		[unroll] for ( int oy = 0; oy <= 1; ++oy )
		{
			[unroll] for ( int ox = 0; ox <= 1; ++ox )
			{
				bool tapIsSky = false;
				float tapViewZ = ReconstructLinearViewZ( q00 + int2( ox, oy ), depthSize, tapIsSky );
				if ( tapIsSky != isSky || abs( tapViewZ - centerViewZ ) > 120.0f )
				{
					guardHit = true;
				}
			}
		}
		if ( guardHit )
		{
			refrUV = baseUV;
		}
	}
	else
	{
		refrUV = baseUV;
	}
	float3 sceneColor = TX_Texture0.Sample( SS_Linear, refrUV ).rgb;

	// Distance-based volumetric Beer-Lambert absorption & scatter matching PS_Water surface profiles:
	// 0..3.5m stays completely clear/natural; mid/far distances fade into Baltic, tropical turquoise, or legacy river/lake tones.
	float dayLight = saturate( AC_LightPos.y * 2.4f + 0.15f ) * AC_SunVisibility;
	float nightAmount = saturate( ( -AC_LightPos.y + 0.04f ) * 3.0f );
	float overcast = max( saturate( AC_RainFXWeight ), GetRainCloudTransitionWeight() );

	bool isLegacyWater = RI_OceanClimate < -0.5f;
	float climate = saturate( RI_OceanClimate );

	float3 oceanAbsorption = lerp(
		float3( 0.00055f, 0.00032f, 0.00022f ),
		float3( 0.00048f, 0.00024f, 0.00018f ),
		climate );
	float3 oceanMidDay = lerp(
		float3( 0.035f, 0.210f, 0.310f ),
		float3( 0.025f, 0.320f, 0.330f ),
		climate );
	float3 oceanDeepDay = lerp(
		float3( 0.010f, 0.065f, 0.165f ),
		float3( 0.008f, 0.095f, 0.175f ),
		climate );
	float3 oceanScatterRain = lerp(
		float3( 0.022f, 0.072f, 0.105f ),
		float3( 0.018f, 0.095f, 0.112f ),
		climate );
	float3 oceanScatterNight = lerp(
		float3( 0.005f, 0.016f, 0.036f ),
		float3( 0.005f, 0.020f, 0.038f ),
		climate );

	float3 legacyAbsorption = lerp(
		float3( 0.00048f, 0.00028f, 0.00034f ),
		float3( 0.00052f, 0.00036f, 0.00032f ),
		overcast * 0.65f );
	float3 legacyMidDay = float3( 0.040f, 0.185f, 0.165f );
	float3 legacyDeepDay = float3( 0.012f, 0.055f, 0.075f );
	float3 legacyScatterRain = float3( 0.024f, 0.052f, 0.060f );
	float3 legacyScatterNight = float3( 0.005f, 0.012f, 0.020f );

	float depthShift = smoothstep( 900.0f, 4500.0f, viewDist );
	float3 oceanScatterDay = lerp( oceanMidDay, oceanDeepDay, depthShift );
	float3 legacyScatterDay = lerp( legacyMidDay, legacyDeepDay, depthShift );

	float3 absorption = isLegacyWater ? legacyAbsorption : oceanAbsorption;
	float3 scatterDayRain = isLegacyWater
		? lerp( legacyScatterDay, legacyScatterRain, overcast * 0.85f )
		: lerp( oceanScatterDay, oceanScatterRain, overcast * 0.85f );
	float3 scatterNight = isLegacyWater ? legacyScatterNight : oceanScatterNight;
	float3 waterScatter = lerp( scatterDayRain * lerp( 0.68f, 1.12f, dayLight ), scatterNight, nightAmount );

	// Upward rays exiting through the water surface (both open sky and above-water cliffs/trees)
	// travel mostly through air, so cap their underwater optical path to keep them crisp like Legacy.
	float upwardSkyExit = isSky
		? smoothstep( 0.02f, 0.25f, rayDir.y )
		: smoothstep( 0.06f, 0.28f, rayDir.y ) * smoothstep( 900.0f, 2200.0f, viewDist );
	float effectiveDist = lerp( viewDist, min( viewDist, 550.0f ), upwardSkyExit );
	float opticalDepth = clamp( effectiveDist - 400.0f, 0.0f, 8000.0f );
	float3 transmittance = exp( -absorption * opticalDepth );
	float3 finalColor = sceneColor * transmittance + waterScatter * ( 1.0f - transmittance );

	// Daytime world-space sun rays (no rays at night), coupled to F11 Light Shafts (RI_Pad2)
	float godRayScale = max( 0.0f, RI_Pad2 );
	float sunActive = dayLight * ( 1.0f - overcast * 0.85f ) * ( 1.0f - nightAmount );

	if ( godRayScale > 0.001f && sunActive > 0.01f )
	{
		// Smoothly fade sun rays out/in when swimming into or out of mountain/terrain shadows (CSM far cascade)
		float sunShadowVis = 1.0f;
		int numCascades = (int)( SQ_ShadowCascadeRuntimeParams.x + 0.5f );
		if ( numCascades >= 1 && SQ_ShadowStrength > 0.001f )
		{
			int farCascade = clamp( numCascades - 1, 0, MAX_CSM_CASCADES - 1 );
			static const float kShadowTaps[5] = { 0.0f, 500.0f, 1000.0f, 1600.0f, 2200.0f };
			float shadowAccum = 0.0f;
			[unroll] for ( int s = 0; s < 5; ++s )
			{
				float tapDist = min( kShadowTaps[s], viewDist );
				float3 samplePos = RI_CameraPosition + rayDir * tapDist + float3( 0.0f, 60.0f, 0.0f );
				shadowAccum += SampleSunShadowVisibility( samplePos, farCascade );
			}
			sunShadowVis = smoothstep( 0.0f, 1.0f, shadowAccum * 0.20f );
		}

		if ( sunShadowVis > 0.001f )
		{
			float3 activeLightDir = AC_LightPos.xyz * rsqrt( max( dot( AC_LightPos.xyz, AC_LightPos.xyz ), 1.0e-6f ) );
			float3 shaftDir = normalize( float3( activeLightDir.x, max( activeLightDir.y, 0.08f ), activeLightDir.z ) );
			float3 upRef = abs( shaftDir.y ) < 0.99f ? float3( 0.0f, 1.0f, 0.0f ) : float3( 1.0f, 0.0f, 0.0f );
			float3 lightRight = normalize( cross( upRef, shaftDir ) );
			float3 lightUp = cross( shaftDir, lightRight );

			float2 fanCoord = float2( dot( rayDir, lightRight ), dot( rayDir, lightUp ) );
			float fanLen = length( fanCoord );
			float rayAngle = fanLen > 1.0e-4f ? atan2( fanCoord.y, fanCoord.x ) : 0.0f;
			float wWave = TX_Distortion.SampleLevel( SS_Linear, float2( rayAngle * 0.45f + RI_Time * 0.018f, fanLen * 0.35f - RI_Time * 0.012f ), 1.5f ).r;
			float rayPatternA = pow( saturate( 0.5f + 0.5f * sin( rayAngle * 11.0f + wWave * 2.4f + RI_Time * 0.35f ) ), 2.8f );
			float rayPatternB = pow( saturate( 0.5f + 0.5f * sin( rayAngle * 19.0f - wWave * 1.8f - RI_Time * 0.28f ) ), 3.4f );
			float rayStreaks = saturate( rayPatternA * 0.65f + rayPatternB * 0.55f );

			float3 wsEst = RI_CameraPosition + rayDir * viewDist;
			float depthBelowCam = max( RI_CameraPosition.y - wsEst.y, 0.0f );
			float depthLightAtten = exp( -depthBelowCam * 0.00120f );

			float centerConeFade = smoothstep( 0.04f, 0.22f, fanLen );
			float cosTheta = dot( rayDir, shaftDir );
			float coneSpread = smoothstep( -0.35f, 0.85f, cosTheta );
			float upwardCurtain = smoothstep( -0.45f, 0.12f, rayDir.y );
			float surfacePathFade = 1.0f - smoothstep( -0.02f, 0.24f, rayDir.y );
			upwardCurtain *= surfacePathFade;
			float depthVisibility = smoothstep( 120.0f, 750.0f, viewDist );

			float sunsetTint = smoothstep( 0.28f, -0.02f, AC_LightPos.y ) * ( 1.0f - nightAmount );
			float3 dayBeamTint = isLegacyWater
				? float3( 0.62f, 0.90f, 0.82f )
				: lerp( float3( 0.58f, 0.94f, 0.98f ), float3( 0.70f, 1.00f, 0.94f ), climate );
			dayBeamTint = lerp( dayBeamTint, float3( 0.98f, 0.78f, 0.52f ), sunsetTint * 0.40f );

			float shaftGain = 0.13f * sunActive * sunShadowVis * min( godRayScale, 2.0f ) * depthLightAtten;
			finalColor += dayBeamTint * ( rayStreaks * centerConeFade * coneSpread * upwardCurtain * depthVisibility * shaftGain );
		}
	}

	finalColor = ApplyR11G11B10IGNDither( max( finalColor, 0.0f ), Input.vPosition.xy );
	return float4( max( finalColor, 0.0f ), 1.0f );
}
