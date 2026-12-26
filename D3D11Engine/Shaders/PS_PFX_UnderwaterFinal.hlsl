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

	float RI_WaterSurfaceY;
	float3 RI_Pad3;
};

cbuffer OceanWaterlineCB : register( b4 )
{
	float4 UWO_Camera;     // xyz = camera world pos, w = timeSeconds
	float4 UWO_Tile;       // cascade tile lengths (m)
	float4 UWO_ShoreMap;   // xy = minXZ, zw = invSize
	float4 UWO_Params;     // x = active (1 = GPU per-pixel waterline), y = texels, z = unitsPerMetre, w = drift
	float4 UWO_WaveParams; // x = waveStrength, y = swellScale, z = stormBoost, w = baseWaterY
};

//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
SamplerState SS_samMirror : register( s1 );
SamplerComparisonState SS_Comp : register( s2 );
SamplerState SS_OceanWrap : register( s3 );
SamplerState SS_OceanClamp : register( s4 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_Distortion : register( t2 );
Texture2D	TX_Depth : register( t3 );
#if SHADOW_ATLAS
Texture2D	TX_ShadowmapAtlas : register( t4 );
#else
Texture2DArray TX_ShadowmapArray : register( t4 );
#endif
Texture2DArray<float4> TX_OceanDisp : register( t5 );
Texture2D TX_ShoreField : register( t6 );

#define OceanTile UWO_Tile
#define OceanTexels UWO_Params.y
#define OceanUnitsPerMetre UWO_Params.z
#define OceanFetchDisp(c, uv, lod) TX_OceanDisp.SampleLevel(SS_OceanWrap, float3(uv, (float)(c)), lod)
#define OceanFetchDeriv(c, uv, lod) float4(0.0f, 0.0f, 0.0f, 0.0f)
#include <include/OceanSurface.hlsl>

float4 SampleWaterlineShoreField( float2 xz )
{
	float2 uv = ( xz - UWO_ShoreMap.xy ) * UWO_ShoreMap.zw;
	if ( UWO_ShoreMap.z <= 0.0f || UWO_ShoreMap.w <= 0.0f || any( uv < 0.0f ) || any( uv > 1.0f ) )
		return float4( 30000.0f, 5000.0f, 0.0f, 0.0f );
	float4 field = TX_ShoreField.SampleLevel( SS_OceanClamp, uv, 0.0f );
	float2 edgeDist = min( uv, 1.0f - uv );
	float borderFade = smoothstep( 0.0f, 0.03f, min( edgeDist.x, edgeDist.y ) );
	field.x = lerp( 30000.0f, field.x, borderFade );
	field.y = lerp( 5000.0f, field.y, borderFade );
	field.zw *= borderFade;
	return field;
}

float ComputeWaterlineShoreSwellHeight( float2 xz, float4 field, float timeSec )
{
	float shoreDist = field.x;
	float shoreDepth = field.y;
	float coherence = saturate( length( field.zw ) * 1.25f );
	if ( coherence <= 0.001f || shoreDist > 2600.0f || shoreDepth > 420.0f )
		return 0.0f;

	float refractedDist = shoreDist - dot( xz, float2( -0.70710678f, 0.70710678f ) ) * 0.28f;
	float phase = refractedDist / 900.0f + timeSec / 7.0f;
	float cycle = frac( phase );
	float waveRise = sin( cycle * 6.2831853f ) * 0.5f + 0.5f;
	float shallowMask = smoothstep( 10.0f, 75.0f, shoreDepth ) * ( 1.0f - smoothstep( 160.0f, 420.0f, shoreDepth ) );
	float distMask = 1.0f - smoothstep( 1400.0f, 2600.0f, shoreDist );
	return ( waveRise - 0.35f ) * 16.0f * shallowMask * distMask * coherence;
}

// Evaluates exact GPU ocean wave height matching OceanTess.hlsl (1x ShoreField + 1-step inversion of disp.xz * 0.55f).
float EvaluateOceanWaterlineY( float2 worldXZ )
{
	float waveScale = saturate( UWO_WaveParams.x ) * lerp( 1.0f, 1.12f, saturate( UWO_WaveParams.z ) );
	float2 restXZ = worldXZ;
	float3 disp = 0.0f;
	float4 field = SampleWaterlineShoreField( worldXZ );
	float2 weights = OceanShoreWeights( field.y, field.x );
	if ( waveScale > 0.001f && ( weights.x > 0.001f || weights.y > 0.001f ) )
	{
		disp = OceanEvaluateOffset( restXZ, 2.20f, weights, UWO_Params.w ) * waveScale;
		restXZ = worldXZ - disp.xz * 0.55f;
		disp = OceanEvaluateOffset( restXZ, 2.20f, weights, UWO_Params.w ) * waveScale;
		float crestRef = 60.0f;
		if ( disp.y > 0.0f )
			disp.y = pow( saturate( disp.y / crestRef ), 1.45f ) * crestRef + max( disp.y - crestRef, 0.0f );
		else
			disp.y *= 0.25f;
	}
	float swellY = ( UWO_ShoreMap.z > 0.0f && UWO_WaveParams.y > 0.001f )
		? ComputeWaterlineShoreSwellHeight( worldXZ, field, UWO_Camera.w ) * UWO_WaveParams.y
		: 0.0f;
	return UWO_WaveParams.w + disp.y + swellY;
}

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

float3 Hash33( float3 p )
{
	p = frac( p * float3( 0.1031f, 0.1030f, 0.0973f ) );
	p += dot( p, p.yxz + 33.33f );
	return frac( ( p.xxy + p.yxx ) * p.zyx );
}

// Procedural 2D caustic web with organic domain-warping (larger, non-repeating arcs)
float EvaluateCausticWeb( float2 xz, float timeSec )
{
	float2 warp = float2(
		sin( xz.y * 0.0041f + timeSec * 0.22f ) * 110.0f + cos( xz.x * 0.0029f - timeSec * 0.17f ) * 75.0f,
		cos( xz.x * 0.0037f - timeSec * 0.20f ) * 110.0f + sin( xz.y * 0.0031f + timeSec * 0.19f ) * 75.0f );
	float2 wXZ = xz + warp;

	float2 p1 = wXZ * 0.0095f + float2( timeSec * 0.28f, -timeSec * 0.19f );
	float2 p2 = wXZ * 0.0128f * float2( -0.82f, 0.57f ) + float2( -timeSec * 0.23f, timeSec * 0.30f );

	float w1 = sin( p1.x + sin( p1.y * 1.3f + timeSec * 0.5f ) ) * cos( p1.y + cos( p1.x * 1.1f - timeSec * 0.4f ) );
	float w2 = sin( p2.x + cos( p2.y * 1.2f - timeSec * 0.4f ) ) * cos( p2.y + sin( p2.x * 1.4f + timeSec * 0.6f ) );
	float ridge1 = 1.0f - abs( w1 );
	float ridge2 = 1.0f - abs( w2 );
	return smoothstep( 0.28f, 0.85f, ridge1 * ridge2 );
}

// 5-layer near-field sweetspot of organic, slightly elongated 3D suspended particles
float EvaluateUnderwaterParticles( float3 camPos, float3 rayDir, float viewDist, float maxParticleY, float timeSec )
{
	static const float kLayerDepths[5] = { 70.0f, 115.0f, 165.0f, 225.0f, 300.0f };
	static const float kCellSize = 42.0f;
	float3 upRef = abs( rayDir.y ) < 0.99f ? float3( 0.0f, 1.0f, 0.0f ) : float3( 1.0f, 0.0f, 0.0f );
	float3 pRight = normalize( cross( upRef, rayDir ) );
	float3 pUp = cross( rayDir, pRight );
	float accum = 0.0f;

	[unroll] for ( int i = 0; i < 5; ++i )
	{
		float d = kLayerDepths[i];
		if ( d >= viewDist )
		{
			continue;
		}
		float3 samplePos = camPos + rayDir * d;
		// Slow upward/lateral current drift in world space before cell lookup
		float3 flowPos = samplePos + float3( -timeSec * 2.5f, -timeSec * 3.0f, timeSec * 1.8f );
		float3 cell = floor( flowPos / kCellSize );
		float3 h = Hash33( cell + float3( (float)i * 17.3f, 7.1f, 29.7f ) );
		float densityThreshold = lerp( 0.24f, 0.10f, (float)i / 4.0f );
		if ( h.x < densityThreshold )
		{
			continue;
		}

		float3 jitter = lerp( 0.22f, 0.78f, Hash33( cell + 13.7f ) );
		float3 worldOffset = float3(
			sin( timeSec * 0.45f + h.y * 6.2831f ) * 3.5f,
			cos( timeSec * 0.35f + h.z * 6.2831f ) * 2.5f,
			sin( timeSec * 0.40f + h.x * 6.2831f ) * 3.5f );
		float3 p = ( cell + jitter ) * kCellSize - float3( -timeSec * 2.5f, -timeSec * 3.0f, timeSec * 1.8f ) + worldOffset;

		float t = dot( p - camPos, rayDir );
		if ( t <= 42.0f || t >= min( viewDist, 380.0f ) || p.y >= maxParticleY )
		{
			continue;
		}

		float3 perp = ( camPos + rayDir * t ) - p;
		float2 local2D = float2( dot( perp, pRight ), dot( perp, pUp ) );
		float s, c;
		sincos( h.y * 6.283185f + timeSec * 0.25f, s, c );
		float2 rot2D = float2( local2D.x * c - local2D.y * s, local2D.x * s + local2D.y * c );
		rot2D *= float2( lerp( 0.72f, 1.38f, h.z ), lerp( 1.42f, 0.74f, h.z ) );

		float perpDist = length( rot2D );
		float radius = lerp( 0.44f, 0.94f, h.y ) * ( 1.0f + t * 0.0009f );
		float spot = pow( 1.0f - smoothstep( radius * 0.14f, radius, perpDist ), 1.6f );
		float distFade = smoothstep( 42.0f, 85.0f, t ) * ( 1.0f - smoothstep( 260.0f, 375.0f, t ) );
		accum += spot * distFade * lerp( 0.45f, 1.0f, h.z );
	}
	return saturate( accum );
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

	// World-space surface reconstruction & derivatives outside non-uniform branches for clean caustics
	float3 wsPos = RI_CameraPosition + rayDir * viewDist;
	float3 dPdx = ddx( wsPos );
	float3 dPdy = ddy( wsPos );
	float3 crossN = cross( dPdy, dPdx );
	float surfUp = abs( crossN.y ) * rsqrt( max( dot( crossN, crossN ), 1.0e-8f ) );

	// Exact per-pixel split waterline at the hardware near plane (NearClip = 1.0 in GothicAPI::GetProjectionMatrix)
	// when the camera is inside the ocean wave transition band.
	float effectiveWaterY = RI_WaterSurfaceY;
	float pixelWaterDepth = 1000.0f;
	if ( UWO_Params.x > 0.5f )
	{
		float3 nearPos = RI_CameraPosition + rayDir * viewRayScale;
		effectiveWaterY = EvaluateOceanWaterlineY( nearPos.xz );
		pixelWaterDepth = effectiveWaterY - nearPos.y;
	}
	float edgeAA = max( fwidth( pixelWaterDepth ), 0.08f );
	float underwaterMask = ( UWO_Params.x > 0.5f )
		? smoothstep( -edgeAA, edgeAA, pixelWaterDepth )
		: 1.0f;

	float3 sharpScene = float3( 0.0f, 0.0f, 0.0f );
	if ( underwaterMask < 0.999f )
	{
		sharpScene = TX_Texture0.SampleLevel( SS_Linear, baseUV, 0.0f ).rgb;
	}
	if ( underwaterMask <= 0.001f )
	{
		return float4( max( sharpScene, 0.0f ), 1.0f );
	}

	// Build 378 underwater distortion with 2x2 quad depth-guard (25% subtle ripple near hero/NPCs, 100% mid/far, zero haloing).
	// Taper distortion right along the 1-2 px meniscus seam so air pixels never bleed across the waterline.
	float seamDistortFade = ( UWO_Params.x > 0.5f ) ? smoothstep( 0.85f, 1.0f, underwaterMask ) : 1.0f;
	float refrWeight = lerp( 0.25f, 1.0f, smoothstep( 120.0f, 750.0f, viewDist ) ) * seamDistortFade;
	float2 distOffset = ( TX_Distortion.SampleLevel( SS_Linear, 0.2f * baseUV + RI_Time * 0.005f, 0.0f ).xy * 2.0f - 1.0f ) * 0.004f
		+ ( TX_Distortion.SampleLevel( SS_Linear, 0.1f * baseUV * float2( -0.7f, 0.8f ) + RI_Time * 0.01f, 0.0f ).xy * 2.0f - 1.0f ) * 0.006f;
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
	float3 sceneColor = TX_Texture0.SampleLevel( SS_Linear, refrUV, 0.0f ).rgb;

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

	float camDepth = ( UWO_Params.x > 0.5f )
		? max( effectiveWaterY - RI_CameraPosition.y, max( pixelWaterDepth, 0.0f ) )
		: max( effectiveWaterY - RI_CameraPosition.y, 0.0f );
	float surfaceEntryFade = ( UWO_Params.x > 0.5f )
		? smoothstep( 0.0f, 1.5f, max( pixelWaterDepth, 0.0f ) )
		: smoothstep( 0.0f, 2.0f, camDepth );

	// Upward rays exiting through the water surface (both open sky and above-water cliffs/trees)
	// travel mostly through air, so cap their underwater optical path to keep them crisp like Legacy.
	float upwardSkyExit = isSky
		? smoothstep( 0.02f, 0.25f, rayDir.y )
		: smoothstep( 0.06f, 0.28f, rayDir.y ) * smoothstep( 900.0f, 2200.0f, viewDist );
	float effectiveDist = lerp( viewDist, min( viewDist, 450.0f ), upwardSkyExit );
	float opticalDepth = clamp( effectiveDist - 60.0f, 0.0f, 8000.0f );
	float3 transmittance = lerp( float3( 1.0f, 1.0f, 1.0f ), exp( -absorption * opticalDepth ), surfaceEntryFade );
	float3 finalColor = sceneColor * transmittance + waterScatter * ( 1.0f - transmittance );

	// Daytime world-space sun rays + physically coupled caustics (no rays at night), coupled to F11 Light Shafts (RI_Pad2)
	float godRayScale = max( 0.0f, RI_Pad2 );
	float sunActive = dayLight * ( 1.0f - overcast * 0.85f ) * ( 1.0f - nightAmount );

	if ( sunActive > 0.01f )
	{
		float3 activeLightDir = AC_LightPos.xyz * rsqrt( max( dot( AC_LightPos.xyz, AC_LightPos.xyz ), 1.0e-6f ) );

		// Smoothly fade sun rays out/in when swimming into or out of mountain/terrain shadows (CSM far cascade)
		float rayShadowVis = 1.0f;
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
			rayShadowVis = smoothstep( 0.0f, 1.0f, shadowAccum * 0.20f );
		}

		float underwaterRayDist = ( rayDir.y > 0.001f ) ? min( viewDist, camDepth / rayDir.y ) : viewDist;

		// Physically coupled underwater caustics on upward-facing submerged seabed/rocks (never on water surface, sky, or shadows)
		float belowSurfaceFade = 1.0f - smoothstep( 0.02f, 0.14f, rayDir.y );
		if ( !isSky && viewDist < 2800.0f && belowSurfaceFade > 0.01f )
		{
			float surfaceShadowVis = 1.0f;
			if ( numCascades >= 1 && SQ_ShadowStrength > 0.001f )
			{
				int farCascade = clamp( numCascades - 1, 0, MAX_CSM_CASCADES - 1 );
				float3 sBase = wsPos + float3( 0.0f, 20.0f, 0.0f );
				float sAccum = SampleSunShadowVisibility( sBase + float3( -18.0f, 0.0f, -18.0f ), farCascade )
					+ SampleSunShadowVisibility( sBase + float3(  18.0f, 0.0f, -18.0f ), farCascade )
					+ SampleSunShadowVisibility( sBase + float3( -18.0f, 0.0f,  18.0f ), farCascade )
					+ SampleSunShadowVisibility( sBase + float3(  18.0f, 0.0f,  18.0f ), farCascade );
				surfaceShadowVis = sAccum * 0.25f;
			}

			if ( surfaceShadowVis > 0.01f )
			{
				float2 sunProjXZ = wsPos.xz - activeLightDir.xz * ( max( effectiveWaterY - wsPos.y, 0.0f ) * 0.35f );
				float causticWeb = EvaluateCausticWeb( sunProjXZ, RI_Time );

				float causticUpMask = lerp( 0.45f, 1.0f, smoothstep( 0.25f, 0.80f, surfUp ) );
				float causticDistFade = smoothstep( 60.0f, 180.0f, viewDist ) * ( 1.0f - smoothstep( 1100.0f, 2800.0f, viewDist ) );
				float causticDepthAtten = exp( -max( effectiveWaterY - wsPos.y, 0.0f ) * 0.00025f );
				float causticStrength = causticWeb * causticUpMask * causticDistFade * causticDepthAtten * surfaceShadowVis * sunActive * belowSurfaceFade;

				float3 causticTint = isLegacyWater
					? float3( 0.72f, 0.96f, 0.88f )
					: lerp( float3( 0.68f, 0.95f, 1.00f ), float3( 0.76f, 1.00f, 0.95f ), climate );
				finalColor += finalColor * ( causticTint * causticStrength * 0.52f ) + causticTint * ( causticStrength * 0.045f );
			}
		}

		if ( godRayScale > 0.001f && rayShadowVis > 0.001f )
		{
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

			float depthBelowSurface = max( effectiveWaterY - wsPos.y, 0.0f );
			float depthLightAtten = exp( -depthBelowSurface * 0.00075f ) * exp( -camDepth * 0.00045f );

			float centerConeFade = smoothstep( 0.04f, 0.22f, fanLen );
			float cosTheta = dot( rayDir, shaftDir );
			float coneSpread = smoothstep( -0.35f, 0.85f, cosTheta );
			float upwardCurtain = smoothstep( -0.45f, 0.12f, rayDir.y );
			float surfacePathFade = 1.0f - smoothstep( 0.02f, 0.32f, rayDir.y );
			upwardCurtain *= surfacePathFade;
			float depthVisibility = smoothstep( 120.0f, 850.0f, underwaterRayDist );
			float shallowVolumeScale = lerp( 0.35f, 1.0f, smoothstep( 10.0f, 140.0f, camDepth + max( -rayDir.y, 0.0f ) * 200.0f ) );
			depthVisibility *= shallowVolumeScale;

			float sunsetTint = ( 1.0f - smoothstep( -0.02f, 0.28f, AC_LightPos.y ) ) * ( 1.0f - nightAmount );
			float3 dayBeamTint = isLegacyWater
				? float3( 0.62f, 0.90f, 0.82f )
				: lerp( float3( 0.58f, 0.94f, 0.98f ), float3( 0.70f, 1.00f, 0.94f ), climate );
			dayBeamTint = lerp( dayBeamTint, float3( 0.98f, 0.78f, 0.52f ), sunsetTint * 0.40f );

			float shaftGain = 0.13f * sunActive * rayShadowVis * min( godRayScale, 2.0f ) * depthLightAtten * surfaceEntryFade;
			float beamMask = rayStreaks * centerConeFade * coneSpread * upwardCurtain * depthVisibility;
			finalColor += dayBeamTint * ( beamMask * shaftGain );
		}
	}

	// Authentic, distance-increasing 3D suspended particles in the water volume (depth-occluded, softly lit)
	if ( upwardSkyExit < 0.85f )
	{
		float maxParticleY = RI_CameraPosition.y + max( effectiveWaterY - RI_CameraPosition.y, 120.0f );
		float particleMask = EvaluateUnderwaterParticles( RI_CameraPosition, rayDir, viewDist, maxParticleY, RI_Time );
		if ( particleMask > 0.001f )
		{
			float particleLight = lerp( 0.105f, 0.185f, dayLight * ( 1.0f - overcast * 0.55f ) );
			float3 particleTint = lerp( waterScatter * 2.4f + float3( 0.065f, 0.095f, 0.125f ), float3( 0.45f, 0.76f, 0.86f ), dayLight * 0.55f );
			finalColor += particleTint * ( particleMask * particleLight * ( 1.0f - upwardSkyExit ) );
		}
	}

	finalColor = ApplyR11G11B10IGNDither( max( finalColor, 0.0f ), Input.vPosition.xy );
	float3 outputColor = ( underwaterMask < 0.999f )
		? lerp( sharpScene, finalColor, underwaterMask )
		: finalColor;
	return float4( max( outputColor, 0.0f ), 1.0f );
}
