//--------------------------------------------------------------------------------------
// Modern Underwater Post-Process Shader for GD3D11
//--------------------------------------------------------------------------------------
#include <AtmosphericScattering.h>

cbuffer RefractionInfo : register( b3 )
{
	float4x4 RI_Projection;
	float2 RI_ViewportSize;
	float RI_Time;
	float RI_OceanClimate;   // 0 = Khorinis/Baltic blue-green, 1 = AddonWorld tropical turquoise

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
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_Distortion : register( t2 );
Texture2D	TX_Depth : register( t3 );

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float3 vEyeRay			: TEXCOORD1;
	float4 vPosition		: SV_POSITION;
};

float ReconstructLinearViewZ( float2 uv )
{
	float rawDepth = TX_Depth.SampleLevel( SS_Linear, uv, 0 ).r;
	if ( rawDepth <= 0.000001f )
		return 8000.0f;
	float denom = max( rawDepth - RI_Projection._33, 1.0e-5f );
	return clamp( RI_Projection._43 / denom, 1.0f, 12000.0f );
}

//--------------------------------------------------------------------------------------
// Pixel Shader
//--------------------------------------------------------------------------------------
float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
	float2 baseUV = saturate( Input.vTexcoord );
	float2 ndc = float2( baseUV.x * 2.0f - 1.0f, 1.0f - baseUV.y * 2.0f );
	float3 vsRay = normalize( float3( ndc.x / max( abs( RI_Projection._11 ), 1.0e-5f ), ndc.y / max( abs( RI_Projection._22 ), 1.0e-5f ), 1.0f ) );
	float4 wsFar = mul( float4( ndc.x, ndc.y, 1.0f, 1.0f ), RI_InvViewProj );
	float3 wsVec = ( wsFar.xyz / max( abs( wsFar.w ), 1.0e-5f ) ) - RI_CameraPosition;
	float3 rayDir = wsVec * rsqrt( max( dot( wsVec, wsVec ), 1.0e-6f ) );
	float centerViewZ = ReconstructLinearViewZ( baseUV );
	float viewRayScale = 1.0f / max( abs( vsRay.z ), 0.15f );
	float viewDist = min( centerViewZ * viewRayScale, 12000.0f );

	// Gentle, depth-weighted underwater refraction (zero up close, soft shimmer in mid/far)
	float2 distA = TX_Distortion.SampleLevel( SS_Linear, baseUV * 0.35f + float2( RI_Time * 0.012f, RI_Time * 0.007f ), 0 ).xy * 2.0f - 1.0f;
	float2 distB = TX_Distortion.SampleLevel( SS_Linear, baseUV * 0.22f + float2( -RI_Time * 0.009f, RI_Time * 0.014f ), 0 ).xy * 2.0f - 1.0f;
	float refrWeight = smoothstep( 120.0f, 900.0f, viewDist ) * ( 1.0f - smoothstep( 3000.0f, 7500.0f, viewDist ) * 0.35f );
	float2 refrUV = saturate( baseUV + ( distA * 0.0018f + distB * 0.0014f ) * refrWeight );

	// Restrained distance turbidity blur (near hero & foreground stay crisp, far background softens)
	float blurAmount = smoothstep( 600.0f, 4500.0f, viewDist );
	float2 texelSize = 1.0f / max( RI_ViewportSize, float2( 1.0f, 1.0f ) );
	float2 blurRadius = texelSize * ( blurAmount * 1.75f );

	static const float2 kPoisson8[8] = {
		float2( -0.707f, -0.707f ),
		float2(  0.707f, -0.707f ),
		float2( -0.707f,  0.707f ),
		float2(  0.707f,  0.707f ),
		float2( -1.000f,  0.000f ),
		float2(  1.000f,  0.000f ),
		float2(  0.000f, -1.000f ),
		float2(  0.000f,  1.000f )
	};

	float4 sharpSample = TX_Texture0.SampleLevel( SS_Linear, refrUV, 0 );
	float3 sceneColor = sharpSample.rgb;
	if ( blurAmount > 0.01f )
	{
		float3 blurAccum = sharpSample.rgb;
		float weightAccum = 1.0f;
		[unroll] for ( int i = 0; i < 8; ++i )
		{
			float2 tapUV = saturate( refrUV + kPoisson8[i] * blurRadius );
			float tapViewZ = ReconstructLinearViewZ( tapUV );
			float depthWeight = saturate( 1.0f - max( centerViewZ - tapViewZ, 0.0f ) / 220.0f );
			float w = lerp( 0.15f, 1.0f, depthWeight );
			blurAccum += TX_Texture0.SampleLevel( SS_Linear, tapUV, 0 ).rgb * w;
			weightAccum += w;
		}
		sceneColor = lerp( sharpSample.rgb, blurAccum / weightAccum, blurAmount * 0.85f );
	}

	// Modern multi-zone underwater color gradient:
	// clear near -> vibrant mid-range teal/turquoise -> deep oceanic sapphire-blue in far distance
	float climate = saturate( RI_OceanClimate );
	float3 absorption = lerp(
		float3( 0.00058f, 0.00024f, 0.00016f ),
		float3( 0.00046f, 0.00016f, 0.00012f ),
		climate );

	float dayLight = saturate( AC_LightPos.y * 2.4f + 0.15f ) * AC_SunVisibility;
	float nightAmount = saturate( ( -AC_LightPos.y + 0.04f ) * 3.0f );
	float overcast = max( saturate( AC_RainFXWeight ), GetRainCloudTransitionWeight() );

	float3 midDay = lerp( float3( 0.045f, 0.145f, 0.165f ), float3( 0.030f, 0.205f, 0.185f ), climate );
	float3 deepDay = lerp( float3( 0.014f, 0.052f, 0.105f ), float3( 0.012f, 0.075f, 0.120f ), climate );
	float3 midRain = lerp( float3( 0.026f, 0.072f, 0.092f ), float3( 0.020f, 0.095f, 0.102f ), climate );
	float3 deepRain = lerp( float3( 0.010f, 0.032f, 0.058f ), float3( 0.010f, 0.042f, 0.068f ), climate );
	float3 midNight = float3( 0.006f, 0.018f, 0.036f );
	float3 deepNight = float3( 0.003f, 0.009f, 0.022f );

	float3 midScatter = lerp( lerp( midDay, midRain, overcast * 0.85f ), midNight, nightAmount );
	float3 deepScatter = lerp( lerp( deepDay, deepRain, overcast * 0.85f ), deepNight, nightAmount );
	float depthShift = smoothstep( 1000.0f, 5200.0f, viewDist );
	float lookUpSurface = smoothstep( -0.05f, 0.70f, rayDir.y );
	float3 waterScatter = lerp( midScatter, deepScatter, saturate( depthShift * ( 1.0f - lookUpSurface * 0.45f ) ) );
	waterScatter *= lerp( 0.70f, 1.12f, dayLight );

	float opticalDepth = min( viewDist, 4500.0f );
	float3 transmittance = max( exp( -absorption * opticalDepth ), float3( 0.22f, 0.25f, 0.28f ) );
	float3 finalColor = sceneColor * transmittance + waterScatter * ( 1.0f - transmittance );

	// Subtle sunlit surface glow when looking upward + shallow caustics shimmer
	float causticSun = dayLight * ( 1.0f - overcast * 0.80f ) * ( 1.0f - nightAmount );
	if ( causticSun > 0.01f )
	{
		float3 sunDir = AC_LightPos.xyz * rsqrt( max( dot( AC_LightPos.xyz, AC_LightPos.xyz ), 1.0e-6f ) );
		float sunForward = pow( saturate( dot( rayDir, sunDir ) ), 4.0f );
		finalColor += midScatter * ( sunForward * lookUpSurface * causticSun * 0.45f );

		if ( viewDist < 2400.0f )
		{
			float3 wsEst = RI_CameraPosition + rayDir * viewDist;
			float2 cUV1 = wsEst.xz * 0.0032f + float2( RI_Time * 0.035f, -RI_Time * 0.022f );
			float2 cUV2 = wsEst.xz * 0.0027f + float2( -RI_Time * 0.028f, RI_Time * 0.031f );
			float c1 = TX_Distortion.SampleLevel( SS_Linear, cUV1, 0 ).r;
			float c2 = TX_Distortion.SampleLevel( SS_Linear, cUV2, 0 ).g;
			float caustic = pow( saturate( 1.0f - abs( c1 - c2 ) * 2.8f ), 3.0f );
			float causticFade = smoothstep( 50.0f, 240.0f, viewDist ) * exp( -viewDist * 0.0010f );
			finalColor += midScatter * ( caustic * causticFade * causticSun * 0.35f );
		}
	}

	// Restrained diving-mask edge vignette
	float2 centered = baseUV * 2.0f - 1.0f;
	float vignette = 1.0f - saturate( dot( centered, centered ) * 0.11f );
	finalColor *= lerp( 1.0f, vignette, 0.70f );

	finalColor = ApplyR11G11B10IGNDither( max( finalColor, 0.0f ), Input.vPosition.xy );
	return float4( max( finalColor, 0.0f ), 1.0f );
}
