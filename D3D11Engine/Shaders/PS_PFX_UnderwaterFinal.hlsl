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
	float centerViewZ = ReconstructLinearViewZ( baseUV );
	float viewRayScale = 1.0f / max( abs( normalize( Input.vEyeRay ).z ), 0.15f );
	float viewDist = min( centerViewZ * viewRayScale, 12000.0f );

	// Subtle, depth-weighted underwater refraction (sharp up close, gentle shimmer mid-range)
	float2 distA = TX_Distortion.SampleLevel( SS_Linear, baseUV * 0.35f + float2( RI_Time * 0.012f, RI_Time * 0.007f ), 0 ).xy * 2.0f - 1.0f;
	float2 distB = TX_Distortion.SampleLevel( SS_Linear, baseUV * 0.22f + float2( -RI_Time * 0.009f, RI_Time * 0.014f ), 0 ).xy * 2.0f - 1.0f;
	float refrWeight = smoothstep( 80.0f, 700.0f, viewDist ) * ( 1.0f - smoothstep( 2500.0f, 7000.0f, viewDist ) * 0.35f );
	float2 refrUV = saturate( baseUV + ( distA * 0.0022f + distB * 0.0018f ) * refrWeight );

	// Depth-based turbidity blur (near objects stay razor-sharp, distant background blurs naturally)
	float blurAmount = smoothstep( 280.0f, 2400.0f, viewDist );
	float2 texelSize = 1.0f / max( RI_ViewportSize, float2( 1.0f, 1.0f ) );
	float2 blurRadius = texelSize * ( blurAmount * 3.25f );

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
			// Prevent sharp foreground hero/objects from bleeding out into distant background
			float depthWeight = saturate( 1.0f - max( centerViewZ - tapViewZ, 0.0f ) / 180.0f );
			float w = lerp( 0.15f, 1.0f, depthWeight );
			blurAccum += TX_Texture0.SampleLevel( SS_Linear, tapUV, 0 ).rgb * w;
			weightAccum += w;
		}
		sceneColor = lerp( sharpSample.rgb, blurAccum / weightAccum, blurAmount * 0.90f );
	}

	// Beer-Lambert underwater absorption & scattering tuned to world water climate + time of day
	float climate = saturate( RI_OceanClimate );
	float3 absorption = lerp(
		float3( 0.00195f, 0.00095f, 0.00068f ),   // Khorinis Baltic cool blue-green
		float3( 0.00165f, 0.00065f, 0.00050f ),   // AddonWorld tropical emerald-turquoise
		climate );

	float dayLight = saturate( AC_LightPos.y * 2.4f + 0.15f ) * AC_SunVisibility;
	float nightAmount = saturate( ( -AC_LightPos.y + 0.04f ) * 3.0f );
	float overcast = max( saturate( AC_RainFXWeight ), GetRainCloudTransitionWeight() );

	float3 scatterDay = lerp(
		float3( 0.042f, 0.098f, 0.112f ),
		float3( 0.028f, 0.148f, 0.132f ),
		climate );
	float3 scatterRain = lerp(
		float3( 0.024f, 0.056f, 0.072f ),
		float3( 0.018f, 0.076f, 0.080f ),
		climate );
	float3 scatterNight = float3( 0.005f, 0.013f, 0.026f );

	float3 waterScatter = lerp( lerp( scatterDay, scatterRain, overcast * 0.85f ), scatterNight, nightAmount );
	waterScatter *= lerp( 0.65f, 1.08f, dayLight );

	float opticalDepth = min( viewDist, 2600.0f );
	float3 transmittance = exp( -absorption * opticalDepth );
	float3 finalColor = sceneColor * transmittance + waterScatter * ( 1.0f - transmittance );

	// Subtle sunlit caustics shimmer on shallow/mid underwater geometry
	float causticSun = dayLight * ( 1.0f - overcast * 0.80f ) * ( 1.0f - nightAmount );
	if ( causticSun > 0.01f && viewDist < 2200.0f )
	{
		float3 wsEst = RI_CameraPosition + normalize( Input.vEyeRay ) * viewDist;
		float2 cUV1 = wsEst.xz * 0.0032f + float2( RI_Time * 0.035f, -RI_Time * 0.022f );
		float2 cUV2 = wsEst.xz * 0.0027f + float2( -RI_Time * 0.028f, RI_Time * 0.031f );
		float c1 = TX_Distortion.SampleLevel( SS_Linear, cUV1, 0 ).r;
		float c2 = TX_Distortion.SampleLevel( SS_Linear, cUV2, 0 ).g;
		float caustic = pow( saturate( 1.0f - abs( c1 - c2 ) * 2.8f ), 3.0f );
		float causticFade = smoothstep( 40.0f, 220.0f, viewDist ) * exp( -viewDist * 0.0011f );
		finalColor += waterScatter * ( caustic * causticFade * causticSun * 0.42f );
	}

	// Restrained diving-mask edge vignette
	float2 centered = baseUV * 2.0f - 1.0f;
	float vignette = 1.0f - saturate( dot( centered, centered ) * 0.14f );
	finalColor *= lerp( 1.0f, vignette, 0.75f );

	return float4( max( finalColor, 0.0f ), 1.0f );
}
