//--------------------------------------------------------------------------------------
// World/VOB-Pixelshader for G2D3D11 by Degenerated
//--------------------------------------------------------------------------------------

#include <AtmosphericScattering.h>


//--------------------------------------------------------------------------------------
// Textures and Samplers
//--------------------------------------------------------------------------------------
SamplerState SS_Linear : register( s0 );
SamplerState SS_samMirror : register( s1 );
Texture2D	TX_Texture0 : register( t0 );
Texture2D	TX_Texture1 : register( t1 );
Texture2D	TX_Texture2 : register( t2 );
Texture2D	TX_RainCloud : register( t3 );
Texture2D	TX_AtmosphereBlueNoise : register( t4 );


//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct PS_INPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float2 vTexcoord2		: TEXCOORD1;
	float4 vDiffuse			: TEXCOORD2;
	float3 vNormalVS		: TEXCOORD4;
	float3 vWorldPosition	: TEXCOORD5;
	float4 vPosition		: SV_POSITION;
};

//--------------------------------------------------------------------------------------
float GetMoonTextureMask(float3 worldPosition)
{
    float3 localPosition = worldPosition - AC_SpherePosition;
    float3 skyDirection = normalize(localPosition - AC_CameraPos);
    float3 moonDirection = normalize(AC_MoonPos);

    float3 referenceUp = abs(moonDirection.y) > 0.98f
        ? float3(0.0f, 0.0f, 1.0f)
        : float3(0.0f, 1.0f, 0.0f);
    float3 moonRight = normalize(cross(referenceUp, moonDirection));
    float3 moonUp = normalize(cross(moonDirection, moonRight));

    float forward = dot(skyDirection, moonDirection);
    float2 tangentPosition = float2(
        dot(skyDirection, moonRight),
        dot(skyDirection, moonUp)) / max(0.001f, forward);

    const float moonAngularHalfSize = 0.08f;
    float2 moonUV = float2(0.5f, 0.5f) +
        tangentPosition / (moonAngularHalfSize * 2.0f);
    moonUV.y = 1.0f - moonUV.y;

    float2 inside = step(0.0f, moonUV) * step(moonUV, 1.0f);
    float boundsMask = inside.x * inside.y * step(0.0f, forward);
    float4 moonTexture = TX_Texture2.Sample(SS_Linear, saturate(moonUV));
    float moonLuminance = max(moonTexture.r, max(moonTexture.g, moonTexture.b));
    float textureMask = smoothstep(0.005f, 0.03f, moonLuminance);
    float horizonMask = smoothstep(-0.01f, 0.03f, skyDirection.y);
    return boundsMask * textureMask * GetRainSkyVisibility() * horizonMask;
}

float3 ApplyMoonTexture(float3 worldPosition)
{
    float3 localPosition = worldPosition - AC_SpherePosition;
    float3 skyDirection = normalize(localPosition - AC_CameraPos);
    float3 moonDirection = normalize(AC_MoonPos);

    float3 referenceUp = abs(moonDirection.y) > 0.98f
        ? float3(0.0f, 0.0f, 1.0f)
        : float3(0.0f, 1.0f, 0.0f);
    float3 moonRight = normalize(cross(referenceUp, moonDirection));
    float3 moonUp = normalize(cross(moonDirection, moonRight));

    float forward = dot(skyDirection, moonDirection);
    float2 tangentPosition = float2(
        dot(skyDirection, moonRight),
        dot(skyDirection, moonUp)) / max(0.001f, forward);

    const float moonAngularHalfSize = 0.08f;
    float2 moonUV = float2(0.5f, 0.5f) +
        tangentPosition / (moonAngularHalfSize * 2.0f);
    moonUV.y = 1.0f - moonUV.y;

    float2 inside = step(0.0f, moonUV) * step(moonUV, 1.0f);
    float boundsMask = inside.x * inside.y * step(0.0f, forward);
    float4 moonTexture = TX_Texture2.Sample(SS_Linear, saturate(moonUV));
    float moonLuminance = max(moonTexture.r, max(moonTexture.g, moonTexture.b));
    float textureMask = smoothstep(0.005f, 0.03f, moonLuminance);
    float moonMask = GetMoonTextureMask(worldPosition);
    return moonTexture.rgb * moonMask;
}

float4 RenderRainCloudDeck(float3 worldPosition, float rainCloudWeight)
{
	// Build 306 exact upper-hemisphere rain cloud projection:
	float3 skyDirection = normalize(worldPosition - AC_SpherePosition);
	float2 wind = float2(0.00028f, 0.00014f) * AC_Time;
	float2 parallax = AC_WorldCameraPos.xz * 0.0000012f;
	float2 cloudUV = skyDirection.xz * 1.55f + wind + parallax + float2(0.17f, 0.43f);
	float2 detailUV = float2(
		dot(cloudUV, float2(0.80f, -0.60f)),
		dot(cloudUV, float2(0.60f,  0.80f))) * 3.15f + wind * 1.4f + float2(0.37f, 0.71f);
	float3 detailSample = TX_RainCloud.Sample(SS_Linear, detailUV).rgb;
	float detailLuma = dot(detailSample, float3(0.2126f, 0.7152f, 0.0722f));
	float2 smoothUV = cloudUV + (detailSample.rg - 0.5f) * 0.012f;
	float3 sample0 = TX_RainCloud.Sample(SS_Linear, smoothUV).rgb;
	float luma = lerp(dot(sample0, float3(0.2126f, 0.7152f, 0.0722f)), detailLuma, 0.20f);
	float structure = smoothstep(0.18f, 0.62f, luma);

	float2 lightPlane = normalize(AC_LightPos.xz + float2(0.001f, 0.001f));
	float shiftedLuma = dot(
		TX_RainCloud.Sample(SS_Linear, smoothUV + lightPlane * 0.030f).rgb,
		float3(0.2126f, 0.7152f, 0.0722f));
	float relief = saturate(0.58f + (luma - shiftedLuma) * 2.2f);

	float3 cameraViewDir = normalize(worldPosition - AC_SpherePosition - AC_CameraPos);
	float dayWeight = saturate(AC_LightPos.y * 4.0f + 0.10f);
	float3 dayCloud = lerp(float3(0.24f, 0.25f, 0.25f), float3(0.46f, 0.47f, 0.47f), structure) * lerp(0.88f, 1.06f, relief);
	dayCloud += ComputeRainCloudSunScattering(cameraViewDir, structure, dayWeight);
	float3 nightCloud = lerp(float3(0.012f, 0.017f, 0.027f), float3(0.070f, 0.088f, 0.120f), structure);
	float3 cloudColor = lerp(nightCloud, dayCloud, dayWeight);
	float moonAlign = max(0.0f, dot(cameraViewDir, normalize(AC_MoonPos)));
	float moonThrough = (pow(moonAlign, 260.0f) * 0.48f + pow(moonAlign, 36.0f) * 0.10f) * lerp(1.15f, 0.45f, structure);
	cloudColor += float3(0.10f, 0.13f, 0.19f) * AC_MoonVisibility * (structure * 0.035f + moonThrough);

	// Soft transition into neutral grey rain haze towards the horizon:
	// In the upper hemisphere (cameraViewDir.y > 0.08), the look is 100% pure Build 306.
	// Near the horizon, cloud detail softly merges into distance fog without blue sky leaking.
	float3 dayHaze = float3(0.31f, 0.32f, 0.33f);
	float3 nightHaze = float3(0.025f, 0.035f, 0.050f);
	float3 rainHaze = lerp(nightHaze, dayHaze, dayWeight);
	rainHaze += float3(0.08f, 0.11f, 0.16f) * AC_MoonVisibility * 0.025f;

	float horizonHazeBlend = (1.0f - smoothstep(-0.22f, -0.04f, cameraViewDir.y))
		* smoothstep(0.32f, 0.88f, rainCloudWeight);
	cloudColor = lerp(cloudColor, rainHaze, horizonHazeBlend);

	float structuredWeight = ComputeStructuredRainCloudWeight(rainCloudWeight, structure);
	float opacity = saturate(0.98f + structure * 0.02f) * structuredWeight;
	return float4(cloudColor, opacity);
}

// R11G11B10_FLOAT has only 6/6/5 mantissa bits. Smooth sky and sun gradients
// can therefore quantize into visible bands before the later presentation pass.
// Dither across the full dynamic range by the format's value-dependent quantum
// using three-channel spatial blue noise so adjacent pixels cover missing
// representable values without banding.
float3 ApplyCompressedSkyDither(float3 color, float2 pixelPosition)
{
    if (AC_AtmosphereDitherEnabled > 0.5f)
    {
        uint2 noiseCoord = uint2(max(pixelPosition, 0.0f)) & uint2(511u, 511u);
        float3 noise = TX_AtmosphereBlueNoise.Load(int3(noiseCoord, 0)).rgb * 2.0f - 1.0f;
        float3 valueForExponent = max(color, float3(1.0e-4f, 1.0e-4f, 1.0e-4f));
        float3 quantum = exp2(floor(log2(valueForExponent)) - float3(6.0f, 6.0f, 5.0f));
        return saturate(color + noise * quantum * 0.5f);
    }
    return color;
}
// Pixel Shader
//--------------------------------------------------------------------------------------
float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
	float3 atmoColor = ApplyAtmosphericScatteringSky(Input.vWorldPosition) * 2.0f;
	float3 cameraViewDir = normalize(Input.vWorldPosition - AC_SpherePosition - AC_CameraPos);
	float clearHorizonMask = smoothstep(0.0f, 0.06f, cameraViewDir.y);
	float starHorizonMask = smoothstep(0.0f, 0.05f, cameraViewDir.y);
	
	float4 clouds = TX_Texture0.Sample(SS_Linear, 0.5f + Input.vWorldPosition.xz / 200000.0f + frac(AC_Time * 0.001f));
	float4 night = TX_Texture1.Sample(SS_Linear, 0.5f + Input.vWorldPosition.xz / 200000.0f + frac(AC_Time * 0.0001f));
	clouds.rgb *= lerp(atmoColor, 1.0f, saturate(AC_LightPos.y));
	night.rgb = lerp(0.0f, night.rgb, saturate(-AC_LightPos.y * 4.0f)); // Make sure stars are only visible at night
	night.rgb *= GetRainSkyVisibility() * starHorizonMask; // Dense rain clouds and horizon mask occlude stars.
	float moonSkyMask = GetMoonTextureMask(Input.vWorldPosition);
	night.rgb *= 1.0f - moonSkyMask;
	// Apply stars before the moon; the moon mask prevents stars from leaking through the lunar disk.
	atmoColor += night.rgb * 0.4f;
	atmoColor += ApplyMoonTexture(Input.vWorldPosition);

	float rainCloudWeight = GetRainCloudTransitionWeight();
	float clearCloudWeight = 1.0f - rainCloudWeight * 0.85f;

	atmoColor = lerp(atmoColor, clouds.rgb, clouds.a * 0.4f * clearCloudWeight * clearHorizonMask);

	[branch]
	if (rainCloudWeight > 0.001f)
	{
		float4 rainClouds = RenderRainCloudDeck(Input.vWorldPosition, rainCloudWeight);
		atmoColor = lerp(atmoColor, rainClouds.rgb, rainClouds.a);
	}
	
	// Keep the atmosphere input range compatible with the pre-HDR sky path.
	atmoColor = ApplyCompressedSkyDither(saturate(atmoColor), Input.vPosition.xy);
	return float4(atmoColor,1);
}
