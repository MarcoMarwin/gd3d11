/** Atmospheric scattering header */
#ifndef ATMOSPHERIC_SCATTERING_H_
#define ATMOSPHERIC_SCATTERING_H_

static const float NIGHT_BRIGHTNESS = 2.0f;

cbuffer Atmosphere : register( b1 )
{
	float AC_Kr4PI;
	float AC_Km4PI;	
	float AC_g;
	float AC_KrESun;

	float AC_KmESun;
	float AC_InnerRadius;
	float AC_OuterRadius;
	float AC_Scale;

	float3 AC_Wavelength;
	float AC_RayleighScaleDepth;


	float AC_RayleighOverScaleDepth;
	int AC_nSamples;
	float AC_fSamples;
	float AC_CameraHeight;

	float3 AC_CameraPos;
	float AC_Time;
	float3 AC_LightPos;
	float AC_SceneWettness;

	float3 AC_MoonPos;
	float AC_MoonVisibility;

	float3 AC_SpherePosition;
	float AC_RainFXWeight;

	float AC_EnableSSR;
	float AC_EnableSSS;
	float AC_SSRStrength;
	float AC_SSSIntensity;

	float AC_WaterCubemapStrength;
	float AC_EnableNightAtmosphere;
	float AC_NearNightBrightness;
	float AC_NightFogBrightness;

	float AC_NightDarkeningStart;
	float AC_NightDarkeningMax;
	float AC_NightDarkeningRange;
	float AC_SunVisibility;

	float3 AC_WorldCameraPos;
	float AC_SkyEffectsEnabled;

	float AC_EnableParticleLighting;
	float AC_ParticleLightingStrength;
	float AC_Pad3;
	// 1 = normal night fog, 0 = suppress the night-fog blend.
	float AC_NightFogEnabled;

	float3 AC_Pad5; // x = cloud overcast / pre-rain transition weight [0..1]
	float AC_Pad6; // Active smoothed snow precipitation weight [0..1]
	float3 AC_Pad7; // Footprint track map originXZ & worldSize
	float AC_Pad8;  // 1 = active footprint track map
	float3 AC_Pad9;
	float AC_Pad10;
	// 1 = dither the sky before writing the compressed R11G11B10 target.
	float AC_AtmosphereDitherEnabled;
	float AC_Pad12; // Active smoothed liquid rain weight [0..1]
	float AC_Pad13; // Progressive winter snow accumulation [0..1]
	float AC_DayRainAtmosphereStrength;

#define AC_CloudOvercastWeight AC_Pad5.x
#define AC_SnowWeight AC_Pad6
#define AC_FootprintTrackOriginAndSize AC_Pad7
#define AC_FootprintTrackEnabled AC_Pad8
#define AC_WaterSurfaceMapping float4(AC_Pad9.x, AC_Pad9.y, AC_Pad9.z, AC_Pad10)
#define AC_LiquidRainWeight AC_Pad12
#define AC_SnowAccumulation AC_Pad13
#define AC_LowCloudVisibility AC_LowCloudPad0

	float3 AC_LowCloudDayColor;
	float AC_LowCloudDensity;
	float3 AC_LowCloudRainColor;
	float AC_LowCloudScale;
	float3 AC_LowCloudNightColor;
	float AC_LowCloudSpeed;
	float AC_LowCloudHeightScale;
	float AC_LowCloudDistanceScale;
	float AC_LowCloudSunLight;
	float AC_LowCloudPad0;

	float4 AC_LightScreenPos;
	float4 AC_MoonScreenPos;
	matrix AC_RainViewProjFar;
	float4 AC_RainFarParams;
};

// The scale equation calculated by Vernier's Graphical Analysis
float AC_Escale(float fCos)
{
	float x = 1.0 - fCos;
	return AC_RayleighScaleDepth * exp(-0.00287 + x*(0.459 + x*(3.83 + x*(-6.80 + x*5.25))));
}
// Calculates the Mie phase function
float AC_getMiePhase(float fCos, float fCos2, float g, float g2)
{
	return 1.5 * ((1.0 - g2) / (2.0 + g2)) * (1.0 + fCos2) / pow(abs(1.0 + g2 - 2.0*g*fCos), 1.5);
}
// Calculates the Rayleigh phase function
float AC_getRayleighPhase(float fCos2)
{
	return 0.75 + 0.75*fCos2;
}
// Returns the near intersection point of a line and a sphere
float AC_getNearIntersection(float3 v3Pos, float3 v3Ray, float fDistance2, float fRadius2)
{
	float B = 2.0 * dot(v3Pos, v3Ray);
	float C = fDistance2 - fRadius2;
	float fDet = max(0.0, B*B - 4.0 * C);
	return 0.5 * (-B - sqrt(fDet));
}
// Returns the far intersection point of a line and a sphere
float AC_getFarIntersection(float3 v3Pos, float3 v3Ray, float fDistance2, float fRadius2)
{
	float B = 2.0 * dot(v3Pos, v3Ray);
	float C = fDistance2 - fRadius2;
	float fDet = max(0.0, B*B - 4.0 * C);
	return 0.5 * (-B + sqrt(fDet));
}

float3 GetAtmosphericSunTerm(float3 normal)
{
	return saturate(dot(normal, AC_LightPos));
}

float SmootherStep01(float x)
{
	x = saturate(x);
	return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
}

// Temporal night blend used by the regular world lighting path. Distance
// darkening, atmospheric scattering and effect-specific night floors stay in
// their respective passes.
float GetWorldNightTransitionWeight()
{
	return SmootherStep01((-AC_LightPos.y) * 5.8f)
		* saturate(AC_EnableNightAtmosphere);
}

// Original 226 translucent-effect curve. It is kept as a lower bound so the
// daytime and full-night appearance remain unchanged. The world curve may only
// add darkening where the environment has already entered night.
float GetLegacyAmbientNightWeight()
{
	return saturate((-AC_LightPos.y + 0.08f) * 2.5f)
		* saturate(AC_EnableNightAtmosphere);
}

// Shared lightweight day/night modulation for translucent scene effects.
// Particles, decals and wet surfaces therefore never become brighter than the
// world during the transition, while retaining their 226 endpoint values.
float GetAmbientNightWeight()
{
	return max(GetLegacyAmbientNightWeight(), GetWorldNightTransitionWeight());
}

float GetRainCloudTransitionWeight()
{
	float precipClouds = smoothstep(0.02f, 0.55f, saturate(AC_RainFXWeight));
	float preAndDailyClouds = smoothstep(0.03f, 0.78f, saturate(AC_CloudOvercastWeight));
	return max(precipClouds, preAndDailyClouds);
}

float GetParticleTwilightWeight()
{
	const float linearDaylight = saturate((AC_LightPos.y + 0.08f) / 0.20f);
	const float daylight = linearDaylight * linearDaylight * (3.0f - 2.0f * linearDaylight);
	const float rainMod = 1.0f - max(saturate(AC_RainFXWeight), GetRainCloudTransitionWeight());
	return 4.0f * daylight * (1.0f - daylight) * rainMod;
}

float3 ApplyAmbientNightTint(float3 color, float amount)
{
	const float luminance = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
	const float3 coldNightColor = luminance * float3(0.50f, 0.65f, 1.0f);
	const float3 warmSunsetColor = luminance * float3(1.05f, 0.72f, 0.42f);

	// Twilight peaks when sun is near horizon (daylight ~ 0.5)
	const float twilight = GetParticleTwilightWeight();

	const float3 nightTarget = lerp(coldNightColor, warmSunsetColor, twilight);
	return lerp(color, nightTarget, saturate(amount));
}

float4 ApplySceneParticleLightingEx(
	float4 color,
	float particleLightingScale,
	float outdoorExposure,
	float viewDistance)
{
	if (particleLightingScale < 0.0f)
		return color;

	float packedParticleTestFlags = floor(max(AC_Pad3, 0.0f) + 0.5f);
	bool disableParticleNightDimming = fmod(floor(packedParticleTestFlags / 1.0f), 2.0f) >= 1.0f;
	bool disableParticleRainAlphaReduction = fmod(floor(packedParticleTestFlags / 2.0f), 2.0f) >= 1.0f;

	float night = disableParticleNightDimming ? 0.0f : GetAmbientNightWeight();
	float twilight = disableParticleNightDimming ? 0.0f : GetParticleTwilightWeight();
	const bool groundFog = particleLightingScale > 1.5f && particleLightingScale < 2.5f;
	const bool waterParticle = particleLightingScale >= 2.5f && particleLightingScale < 3.5f;
	const bool smokeParticle = particleLightingScale >= 4.5f && particleLightingScale < 5.5f;

	const float cloudOvercast = GetRainCloudTransitionWeight();
	float overcastWeather = waterParticle
		? max(max(saturate(AC_RainFXWeight), saturate(AC_SnowWeight)), cloudOvercast)
		: max(saturate(AC_RainFXWeight), cloudOvercast * 0.65f);
	float outdoorMask = waterParticle ? max(saturate(outdoorExposure), 0.80f) : saturate(outdoorExposure);
	float outdoorWeather = overcastWeather * outdoorMask;

	const float enabledStrength = saturate(AC_EnableParticleLighting * AC_ParticleLightingStrength);
	const float regularStrength = enabledStrength * saturate(particleLightingScale);
	const float lightingStrength = waterParticle ? enabledStrength : regularStrength;

	const float nightFloor = (groundFog || waterParticle) ? 0.10f : 0.25f;
	const float nightTintStrength = waterParticle ? 1.0f : 0.80f;
	const float sceneDuskWeight = !disableParticleNightDimming
		? smoothstep(0.14f, -0.08f, AC_LightPos.y) * saturate(AC_EnableNightAtmosphere)
		: 0.0f;
	const float duskFactor = waterParticle ? 1.0f : 0.72f;
	const float tintWeight = max(night, max(twilight * 0.70f, sceneDuskWeight * 0.65f));
	color.rgb = ApplyAmbientNightTint(color.rgb, tintWeight * lightingStrength * nightTintStrength);
	if (waterParticle)
	{
		// Water keeps the shared ground-fog night tint, then receives a small
		// steel-blue bias only on clear nights so rain/snow overcast stays neutral.
		const float waterNightTint = night * lightingStrength * (1.0f - overcastWeather * 0.85f);
		color.rgb *= lerp(float3(1.0f, 1.0f, 1.0f),
			float3(0.92f, 0.96f, 1.02f), waterNightTint);
	}
	float dimWeight = max(night, sceneDuskWeight * duskFactor);
	float nightDim = lerp(1.0f, nightFloor, dimWeight);
	color.rgb *= lerp(1.0f, nightDim, lightingStrength);

	const float waterNightAmount = saturate(night * lightingStrength);
	if (waterParticle && waterNightAmount > 0.0001f)
	{
		// Increase water-particle contrast, not overall brightness: keep the
		// dark midpoint fixed while separating dark spray from highlights.
		const float waterNightContrast = lerp(1.0f, 1.18f, waterNightAmount);
		const float waterContrastPivot = 0.06f;
		color.rgb = saturate((color.rgb - waterContrastPivot)
			* waterNightContrast + waterContrastPivot);
	}

	// Outdoor overcast / rain / snow adaptation: desaturate greenish/warm particle tints,
	// blend toward the gray rain/snow atmospheric veil, and match distant mist.
	const float dayRainFactor = outdoorWeather * (1.0f - night * 0.70f) * lightingStrength;
	if (dayRainFactor > 0.0001f)
	{
		float luma = dot(color.rgb, float3(0.2126f, 0.7152f, 0.0722f));
		float desatAmount = (groundFog || smokeParticle) ? 0.74f : (waterParticle ? 0.76f : 0.30f);
		color.rgb = lerp(color.rgb, float3(luma, luma, luma), dayRainFactor * desatAmount);
		if (!waterParticle)
			color.rgb *= lerp(float3(1.0f, 1.0f, 1.0f), float3(0.91f, 0.94f, 0.99f), dayRainFactor);
		float snowShare = saturate(AC_Pad6);
		float rainDimFloor = waterParticle ? lerp(0.36f, 0.42f, snowShare) : ((groundFog || smokeParticle) ? 0.62f : 0.66f);
		color.rgb *= lerp(1.0f, rainDimFloor, dayRainFactor);

		if (groundFog || smokeParticle || waterParticle)
		{
			float3 weatherVeil = waterParticle
				? lerp(float3(0.24f, 0.25f, 0.26f), float3(0.29f, 0.31f, 0.34f), snowShare) * lerp(1.0f, 0.25f, night)
				: lerp(float3(0.36f, 0.39f, 0.42f), float3(0.46f, 0.49f, 0.54f), snowShare) * lerp(1.0f, 0.25f, night);
			float veilBlend = (groundFog || smokeParticle) ? 0.30f : 0.38f;
			float distMist = (viewDistance > 400.0f)
				? saturate((viewDistance - 400.0f) / 4500.0f) * 0.48f
				: 0.0f;
			float particleEnergy = smoothstep(0.0f, 0.08f, luma);
			color.rgb = lerp(color.rgb, weatherVeil, saturate(dayRainFactor * (veilBlend + distMist)) * particleEnergy);
		}
	}

	const float weatherAlphaWeight = disableParticleRainAlphaReduction ? 0.0f : outdoorWeather;
	if (groundFog || smokeParticle)
	{
		color.a *= 0.35f;
		float rainAlpha = lerp(1.0f, 0.64f, weatherAlphaWeight);
		color.a *= lerp(1.0f, rainAlpha, enabledStrength);
	}
	else if (waterParticle)
	{
		float rainAlpha = lerp(1.0f, 0.80f, weatherAlphaWeight);
		color.a *= lerp(1.0f, rainAlpha, enabledStrength * 0.45f);
	}

	return color;
}

float4 ApplySceneParticleLighting(float4 color, float particleLightingScale)
{
	return ApplySceneParticleLightingEx(color, particleLightingScale, 1.0f, 0.0f);
}

float ComputeStructuredRainCloudWeight(float rainCloudWeight, float cloudStructure)
{
	// Let thicker cloud banks fill in first during rain onset while converging cleanly to full overcast coverage.
	float weightedProgress = saturate((rainCloudWeight - (1.0f - cloudStructure) * 0.30f) / 0.70f);
	float uniformTail = smoothstep(0.75f, 1.0f, rainCloudWeight);
	return max(weightedProgress, uniformTail);
}

float3 ComputeRainCloudSunScattering(float3 skyDirection, float cloudStructure, float dayWeight)
{
	float sunElev = saturate(AC_LightPos.y * 4.0f);
	float sunVis = saturate(AC_SunVisibility);
	float rainFade = max(saturate(AC_RainFXWeight), saturate(AC_CloudOvercastWeight) * 0.75f);
	float onsetWindow = smoothstep(0.01f, 0.14f, rainFade) * (1.0f - smoothstep(0.14f, 0.60f, saturate(AC_RainFXWeight)));
	float3 sunDir = normalize(AC_LightPos);
	float sunAlign = max(0.0f, dot(skyDirection, sunDir));
	float broadGlow = (pow(sunAlign, 6.0f) * 0.16f + pow(sunAlign, 22.0f) * 0.22f) * onsetWindow;
	float sunVisCurve = sqrt(sunVis);
	float throughCloudDisc = pow(sunAlign, 800.0f) * (1.40f * sunVisCurve) + pow(sunAlign, 28.0f) * (0.35f * sunVisCurve);
	float thinCloudTransmission = lerp(1.15f, 0.45f, cloudStructure);
	float3 glowColor = lerp(float3(1.00f, 0.74f, 0.48f), float3(0.95f, 0.96f, 0.98f), saturate(AC_LightPos.y * 2.5f));
	return glowColor * (broadGlow * thinCloudTransmission + throughCloudDisc) * (sunElev * dayWeight);
}

float4 ResolveLowCloudLayer(float4 rawClouds, float3 sceneColor)
{
	float rainWeight = max(saturate(AC_RainFXWeight), saturate(AC_CloudOvercastWeight - 0.30f) / 0.70f);
	float nightTimeBlend = smoothstep(0.0f, 1.0f, saturate(-AC_LightPos.y * 4.0f)) * saturate(AC_EnableNightAtmosphere);
	// Fade out low clouds before SceneWetness activates (at 0.10 rainWeight) so both never overlap,
	// while keeping low clouds visible during dry overcast build-up until rain clouds cover the sky.
	float rainFade = 1.0f - smoothstep(0.02f, 0.10f, saturate(AC_RainFXWeight));
	float overcastFade = 1.0f - smoothstep(0.65f, 0.92f, saturate(AC_CloudOvercastWeight));
	float rainCloudVisibility = min(rainFade, overcastFade) * saturate(AC_LowCloudVisibility);
	float rainVeil = rainWeight * lerp(0.050f, 0.22f, nightTimeBlend);
	float dryNightVeil = (1.0f - rainWeight) * nightTimeBlend * 0.12f;
	float totalVeil = saturate(rainVeil + dryNightVeil);
	float cloudAlpha = saturate(rawClouds.a) * rainCloudVisibility;
	float3 cloudPremultiplied = rawClouds.rgb * rainCloudVisibility;

	if (cloudAlpha > 0.001f && totalVeil > 0.0001f)
	{
		float3 cloudColor = cloudPremultiplied / max(cloudAlpha, 0.001f);
		cloudColor = lerp(cloudColor, sceneColor,
			totalVeil * lerp(0.65f, 1.0f, nightTimeBlend));
		cloudAlpha *= 1.0f - totalVeil * lerp(0.08f, 0.22f, nightTimeBlend);
		cloudPremultiplied = cloudColor * cloudAlpha;
	}

	return float4(cloudPremultiplied, cloudAlpha);
}

#if defined(ENABLE_LOW_CLOUDS)
float LowCloudHash21(float2 p)
{
	p = frac(p * float2(123.34f, 456.21f));
	p += dot(p, p + 45.32f);
	return frac(p.x * p.y);
}

float LowCloudValueNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = frac(p);
	float2 u = f * f * (3.0f - 2.0f * f);

	float a = LowCloudHash21(i);
	float b = LowCloudHash21(i + float2(1.0f, 0.0f));
	float c = LowCloudHash21(i + float2(0.0f, 1.0f));
	float d = LowCloudHash21(i + float2(1.0f, 1.0f));

	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float ResolveWorldLowCloudBase(float baseFogHeight)
{
	return baseFogHeight;
}

Texture3D LC_NoiseTex : register( t5 );
SamplerState LC_NoiseSampler : register( s3 );

struct LowCloudColumn3D
{
    float coverage;
    float base;
    float top;
};

float LowCloudJitter3D( float2 pixel )
{
    return frac( 52.9829189f * frac( dot( pixel, float2( 0.06711056f, 0.00583715f ) ) ) );
}

float LowCloudRemap3D( float x, float a, float b, float c, float d )
{
    return c + ( x - a ) / ( b - a ) * ( d - c );
}

float3 LowCloudWind3D()
{
    return float3( 198.0f, 2.0f, -120.0f ) * AC_Time * max( 0.0f, AC_LowCloudSpeed );
}

LowCloudColumn3D LowCloudGetColumn3D( float3 p, float cloudBase, float scale, float heightScale )
{
    float3 wind = LowCloudWind3D();
    float2 xzMacro = ( p.xz + wind.xz * 0.8f ) / ( 105000.0f * scale );
    float2 xzMicro = ( p.xz + wind.xz * 0.8f ).yx / ( 68000.0f * scale ) + float2( 0.37f, 0.71f );
    float evolve = AC_Time * 0.00035f * max( 0.0f, AC_LowCloudSpeed );
    float4 a = LC_NoiseTex.SampleLevel( LC_NoiseSampler, float3( xzMacro, evolve ), 0.0f );
    float4 b = LC_NoiseTex.SampleLevel( LC_NoiseSampler, float3( xzMicro, 0.5f - evolve * 1.7f ), 0.0f );
    float macroWeather = a.g;
    float microWeather = b.g * 0.82f + a.r * 0.18f;
    float weather = lerp( macroWeather, microWeather, 0.48f );

    float amount = saturate( 0.28f * AC_LowCloudDensity );
    float threshold = lerp( 0.85f, 0.25f, amount );

    LowCloudColumn3D col;
    col.coverage = smoothstep( threshold - 0.09f, threshold + 0.17f, weather );
    float tierBlend = saturate( a.b * 0.70f + b.b * 0.30f );
    col.base = cloudBase + lerp( -4500.0f, 6500.0f, tierBlend ) * heightScale;
    // Enforce 3:1 .. 8:1 width-to-height ratio (0.125..0.333) without massive horizon rings.
    float bankWidthFactor = smoothstep( 0.24f, 0.85f, max( macroWeather, microWeather * 0.72f ) );
    float approxWidth = lerp( 12000.0f, 32000.0f, bankWidthFactor );
    float heightRatio = lerp( 0.125f, 0.333f, saturate( a.r * 0.65f + b.r * 0.35f ) );
    col.top = col.base + clamp( approxWidth * heightRatio, 1800.0f, 9500.0f ) * heightScale;
    return col;
}

float LowCloudShape3D( float3 p, LowCloudColumn3D col, float scale, float heightScale, out float h )
{
    h = saturate( ( p.y - col.base ) / max( col.top - col.base, 1.0f ) );
    float density = 0.0f;
    [branch] if ( col.coverage > 0.001f && p.y > col.base && p.y < col.top )
    {
        float3 q = ( p + LowCloudWind3D() ) / ( 21000.0f * scale );
        q.y *= 1.35f / heightScale;
        float4 n = LC_NoiseTex.SampleLevel( LC_NoiseSampler, q, 0.0f );
        float shape = saturate( LowCloudRemap3D( n.r, n.b - 1.0f, 1.0f, 0.0f, 1.0f ) );
        shape *= smoothstep( 0.0f, 0.20f, h ) * ( 1.0f - smoothstep( 0.45f, 1.0f, h ) );
        density = saturate( LowCloudRemap3D( shape, 1.0f - col.coverage, 1.0f, 0.0f, 1.0f ) ) * col.coverage;
    }
    return density;
}

float LowCloudErode3D( float density, float3 p, float h, float scale )
{
    float4 n = LC_NoiseTex.SampleLevel( LC_NoiseSampler, ( p + LowCloudWind3D() * 1.6f ) / ( 5600.0f * scale ) + float3( 0.0f, h * 0.15f, 0.0f ), 0.0f );
    float detail = n.b * 0.6f + n.a * 0.4f;
    detail = lerp( 1.0f - detail, detail, saturate( h * 5.0f ) );
    return saturate( LowCloudRemap3D( density, detail * lerp( 0.32f, 0.28f, smoothstep( 0.0f, 0.30f, h ) ), 1.0f, 0.0f, 1.0f ) );
}

float LowCloudHG3D( float cosTheta, float g )
{
    float g2 = g * g;
    return ( 1.0f - g2 ) / pow( max( 1.0f + g2 - 2.0f * g * cosTheta, 1e-4f ), 1.5f );
}

float3 LowCloudPhase3D( float cosTheta )
{
    float3 phase;
    float k = 1.0f;
    [unroll] for ( int o = 0; o < 3; ++o )
    {
        phase[o] = lerp( LowCloudHG3D( cosTheta, -0.25f * k ), LowCloudHG3D( cosTheta, 0.65f * k ), 0.55f );
        k *= 0.5f;
    }
    return phase;
}

float LowCloudLightDepth3D( float3 p, float3 lightDir, LowCloudColumn3D col, float scale, float heightScale, float densityScale )
{
    static const float offsets[4] = { 0.04f, 0.14f, 0.32f, 0.68f };
    static const float widths[4] = { 0.08f, 0.12f, 0.24f, 0.48f };
    float rayLength = 6400.0f * heightScale;
    float depth = 0.0f;
    [unroll] for ( int i = 0; i < 4; ++i )
    {
        float h;
        depth += LowCloudShape3D( p + lightDir * ( offsets[i] * rayLength ), col, scale, heightScale, h ) * widths[i];
    }
    return depth * rayLength * 0.00050f * densityScale;
}

float LowCloudLightEnergy3D( float lightDepth, float3 phase )
{
    float energy = 0.0f;
    float a = 1.0f;
    float k = 1.0f;
    [unroll] for ( int o = 0; o < 3; ++o )
    {
        energy += a * exp( -k * lightDepth ) * phase[o];
        a *= 0.5f;
        k *= 0.5f;
    }
    return energy;
}

float4 ComputeWorldLowCloudVolumeWithSteps(float3 cameraWorld, float3 endWorld, float cameraDistance, float skyPixel, float baseFogHeight, float3 fogColorMod, float nightTimeBlend, int requestedCloudSteps, float2 screenPixel = float2(0.0f, 0.0f))
{
    if (AC_LowCloudDensity <= 0.001f)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float3 ray = endWorld - cameraWorld;
    float rayDistance = max(length(ray), 1.0f);
    float3 rayDir = ray / rayDistance;
    float cloudBase = ResolveWorldLowCloudBase(baseFogHeight);
    float scale = max(0.35f, AC_LowCloudScale);
    float heightScale = max(0.35f, AC_LowCloudHeightScale);
    float distanceScale = max(0.45f, AC_LowCloudDistanceScale);

    float layerMin = cloudBase - 8500.0f * heightScale;
    float layerMax = cloudBase + 32000.0f * heightScale;
    float startDistance = 13500.0f * distanceScale;
    float marchDistance = lerp(min(cameraDistance, 105000.0f), 84000.0f, skyPixel) * distanceScale;

    float skyHorizonWeight = lerp(0.12f, 1.0f, 1.0f - SmootherStep01(saturate((rayDir.y - 0.20f) / 0.52f)));
    float skyHorizonFill = skyPixel * (1.0f - SmootherStep01(saturate((abs(rayDir.y) - 0.008f) / 0.125f)));
    float nightHorizonClearance = lerp(1.0f, SmootherStep01(saturate((rayDir.y - 0.085f) / 0.220f)), nightTimeBlend * skyPixel);

    // Intersect the ray with the cloud slab when looking upward/downward, keeping distant horizon rays open
    // so clouds curve down to meet the ocean horizon smoothly.
    if (abs(rayDir.y) > 0.035f && skyHorizonFill < 0.001f)
    {
        float t0 = (layerMin - cameraWorld.y) / rayDir.y;
        float t1 = (layerMax - cameraWorld.y) / rayDir.y;
        startDistance = max(startDistance, min(t0, t1) - 3600.0f * heightScale);
        marchDistance = min(marchDistance, max(t0, t1) + 5200.0f * heightScale);
    }
    if (skyHorizonWeight <= 0.001f || nightHorizonClearance <= 0.001f || marchDistance <= startDistance + 200.0f)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float dayWeight = saturate(AC_LightPos.y * 2.4f + 0.22f);
    float overcastCoverage = saturate((AC_CloudOvercastWeight - 0.30f) / 0.70f);
    float rainCoverWeight = saturate(max(saturate(AC_RainFXWeight), overcastCoverage));
    float overcastDarken = saturate((AC_CloudOvercastWeight - 0.22f) / 0.40f);
    float rainWeight = saturate(max(saturate(AC_RainFXWeight), overcastDarken) * lerp(max(0.0f, AC_DayRainAtmosphereStrength), 1.0f, saturate((-AC_LightPos.y) * 10.0f)));

    // Keep our dry sun-disk corridor consistent across sky and distant tree silhouettes.
    float drySunClear = saturate(AC_SunVisibility)
        * smoothstep(-0.02f, 0.14f, AC_LightPos.y)
        * (1.0f - smoothstep(0.18f, 0.62f, rainCoverWeight))
        * (1.0f - nightTimeBlend);
    float sunClearMul = 1.0f;
    if (drySunClear > 0.001f)
    {
        float sunDot = dot(rayDir, normalize(AC_LightPos));
        if (sunDot > 0.90f)
        {
            float sunEdgeJitter = (LowCloudValueNoise(
                rayDir.xz * 7.5f + float2(AC_Time * 0.015f, -AC_Time * 0.010f) * max(0.0f, AC_LowCloudSpeed)) - 0.5f) * 0.032f;
            sunClearMul = 1.0f - smoothstep(0.942f, 0.986f, sunDot + sunEdgeJitter) * drySunClear;
            if (sunClearMul <= 0.001f)
            {
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }

    float3 dayLitClear = lerp(fogColorMod * 0.70f, float3(0.78f, 0.79f, 0.76f), 0.70f) * max(AC_LowCloudDayColor, float3(0.0f, 0.0f, 0.0f));
    float3 dayShadowClear = lerp(fogColorMod * 0.38f, float3(0.38f, 0.40f, 0.40f), 0.68f) * max(AC_LowCloudDayColor, float3(0.0f, 0.0f, 0.0f));
    float3 dayLitRain = lerp(fogColorMod * 0.58f, float3(0.54f, 0.55f, 0.54f), 0.72f) * max(AC_LowCloudRainColor, float3(0.0f, 0.0f, 0.0f));
    float3 dayShadowRain = lerp(fogColorMod * 0.27f, float3(0.21f, 0.23f, 0.24f), 0.80f) * max(AC_LowCloudRainColor, float3(0.0f, 0.0f, 0.0f));
    float3 dayLit = lerp(dayLitClear, dayLitRain, rainWeight);
    float3 dayShadow = lerp(dayShadowClear, dayShadowRain, rainWeight);
    float sunsetWarmth = smoothstep(0.28f, -0.02f, AC_LightPos.y)
        * smoothstep(-0.10f, 0.04f, AC_LightPos.y)
        * (1.0f - rainWeight * 0.75f)
        * saturate(AC_SunVisibility);
    dayLit = lerp(dayLit, float3(1.00f, 0.64f, 0.38f), sunsetWarmth * 0.74f);
    dayShadow = lerp(dayShadow, float3(0.46f, 0.36f, 0.46f), sunsetWarmth * 0.70f);
    float3 nightLit = float3(0.055f, 0.072f, 0.102f) * max(AC_LowCloudNightColor, float3(0.0f, 0.0f, 0.0f));
    float3 nightShadow = float3(0.024f, 0.034f, 0.050f) * max(AC_LowCloudNightColor, float3(0.0f, 0.0f, 0.0f));
    float3 litColor = lerp(nightLit, dayLit, dayWeight);
    float3 shadowColor = lerp(nightShadow, dayShadow, dayWeight);

    float3 ambientBottom = pow(max(shadowColor, 0.0f), 2.2f) * 0.85f;
    float3 ambientTop = pow(max(lerp(shadowColor, litColor, lerp(0.35f, 0.85f, rainCoverWeight)), 0.0f), 2.2f);
    float3 hazeColor = pow(max(lerp(shadowColor, litColor, 0.50f), 0.0f), 2.2f);

    float3 rawSunDir = normalize(lerp(float3(-0.25f, 0.72f, 0.18f), AC_LightPos, saturate(abs(AC_LightPos.y) + 0.12f)));
    float3 lightRayDir = normalize(float3(rawSunDir.x, max(rawSunDir.y, 0.03f), rawSunDir.z));
    float sunDim = lerp(1.0f, 0.45f, rainWeight);
    float sunIntensity = saturate(AC_SunVisibility) * smoothstep(-0.03f, 0.08f, AC_LightPos.y) * max(0.0f, AC_LowCloudSunLight) * sunDim;
    float3 sunTint = lerp(float3(1.00f, 0.48f, 0.22f), float3(1.00f, 0.94f, 0.82f), smoothstep(0.0f, 0.35f, AC_LightPos.y));
    sunTint = lerp(sunTint, float3(1.00f, 0.62f, 0.32f), sunsetWarmth * 0.65f);
    float3 lightColor = pow(max(sunTint, 0.0f), 2.2f) * max(AC_LowCloudDayColor, 0.0f) * sunIntensity;
    bool lightOn = sunIntensity > 0.001f;

    float cosTheta = dot(rayDir, rawSunDir);
    float powderStrength = 0.75f * saturate(0.5f - 0.5f * cosTheta);
    float3 phase = LowCloudPhase3D(cosTheta);

    float nearFadeStart = 16500.0f * distanceScale;
    float nearFadeEnd = 30000.0f * distanceScale;
    float farFadeStart = lerp(96000.0f, 74000.0f, skyPixel) * distanceScale;
    float farFadeEnd = lerp(128000.0f, 98000.0f, skyPixel) * distanceScale;
    float densityScale = sqrt(max(0.0f, AC_LowCloudDensity));

    float usableDistance = max(marchDistance - startDistance, 1.0f);
    const int MAX_STEPS = 24;
    int steps = clamp(requestedCloudSteps, 1, MAX_STEPS);
    float stepLength = usableDistance / (float)steps;
    float jitter = LowCloudJitter3D(screenPixel);

    float transmittance = 1.0f;
    float3 scattering = 0.0f;
    float accumulatedAlpha = 0.0f;

    [loop]
    for (int i = 0; i < MAX_STEPS; ++i)
    {
        if (i >= steps) break;
        float sampleDistance = startDistance + ((float)i + 0.32f + jitter * 0.36f) * stepLength;
        float distanceFade = smoothstep(nearFadeStart, nearFadeEnd, sampleDistance)
                           * (1.0f - smoothstep(farFadeStart, farFadeEnd, sampleDistance));
        float fade = distanceFade * skyHorizonWeight * nightHorizonClearance * sunClearMul;
        if (fade <= 0.001f) continue;

        float3 sampleWorld = cameraWorld + rayDir * sampleDistance;
        // Perspective/Earth curvature drop toward the horizon (for both sky and distant mountain valleys).
        float horizonDist = max(sampleDistance - 16000.0f * distanceScale, 0.0f) / (68000.0f * distanceScale);
        float horizonDrop = horizonDist * horizonDist * 4200.0f * heightScale * lerp(0.50f, 1.0f, saturate(skyPixel));
        float3 cloudSamplePos = float3(sampleWorld.x, sampleWorld.y + horizonDrop, sampleWorld.z);

        LowCloudColumn3D col = LowCloudGetColumn3D(cloudSamplePos, cloudBase, scale, heightScale);
        float h;
        float shape = LowCloudShape3D(cloudSamplePos, col, scale, heightScale, h);
        if (shape <= 0.0f) continue;
        float density = LowCloudErode3D(shape, cloudSamplePos, h, scale) * densityScale;
        if (density <= 0.0f) continue;

        float3 sampleLight = lerp(ambientBottom, ambientTop, smoothstep(0.0f, 0.9f, h));
        [branch] if (lightOn)
        {
            float lightDepth = LowCloudLightDepth3D(cloudSamplePos, lightRayDir, col, scale, heightScale, densityScale);
            float powder = lerp(1.0f, 1.0f - exp(-density * 6.0f), powderStrength);
            sampleLight += lightColor * LowCloudLightEnergy3D(lightDepth, phase) * powder * 0.45f;
        }
        sampleLight = lerp(sampleLight, hazeColor, 0.35f * smoothstep(0.25f, 0.9f, sampleDistance / farFadeEnd));

        float sampleAlpha = 1.0f - exp(-density * fade * 0.00038f * stepLength);
        float weight = sampleAlpha * transmittance;
        scattering += sampleLight * weight;
        accumulatedAlpha += weight;
        transmittance *= 1.0f - sampleAlpha;
        if (transmittance <= 0.003f) break;
    }

    accumulatedAlpha = saturate(accumulatedAlpha);
    float3 color = pow(max(scattering / max(accumulatedAlpha, 0.001f), 0.0f), 1.0f / 2.2f);
    return float4(saturate(color), accumulatedAlpha);
}
float4 ComputeWorldLowCloudVolume(float3 cameraWorld, float3 endWorld, float cameraDistance, float skyPixel, float baseFogHeight, float3 fogColorMod, float nightTimeBlend)
{
    return ComputeWorldLowCloudVolumeWithSteps(
        cameraWorld, endWorld, cameraDistance, skyPixel,
        baseFogHeight, fogColorMod, nightTimeBlend, 12);
}
float ComputeWorldLowCloudShadow(float3 worldPosition, float baseFogHeight, float nightTimeBlend)
{
	return 0.0f;
}

float ComputeWorldLowCloudGlobalShadow(float baseFogHeight, float nightTimeBlend)
{
	return 0.0f;
}
#endif // ENABLE_LOW_CLOUDS

float GetNightWeight()
{
	return GetWorldNightTransitionWeight();
}


float GetRainSkyVisibility()
{
	float skyCloudDensity = max(saturate(AC_RainFXWeight), saturate(AC_CloudOvercastWeight - 0.30f) / 0.70f);
	float rainOcclusion = smoothstep(0.05f, 0.65f, skyCloudDensity);
	return 1.0f - rainOcclusion;
}

float GetNightDistanceFade(float3 worldPosition)
{
	float cameraDistance = length(worldPosition - AC_WorldCameraPos);
	float deepNightProgress = SmootherStep01((-AC_LightPos.y - 0.04f) * 8.0f);
	float baseStart = max(0.0f, AC_NightDarkeningStart);
	float baseRange = max(1000.0f, AC_NightDarkeningRange);
	// Ease start/range gently during dusk so the midground does not snap black abruptly,
	// while converging back to exact Build 313 night values once full night sets in.
	float nightFadeStart = lerp(max(baseStart, 2600.0f), baseStart, deepNightProgress);
	float nightFadeEnd = nightFadeStart + lerp(max(baseRange, 18000.0f), baseRange, deepNightProgress);
	float nightDistanceBlend = SmootherStep01((cameraDistance - nightFadeStart) / max(1.0f, nightFadeEnd - nightFadeStart));
	return nightDistanceBlend * GetNightWeight();
}

float3 ApplyNightDistanceDarkening(float3 worldPosition, float3 color)
{
	float nightDistanceFade = GetNightDistanceFade(worldPosition);
	float3 farNightColor = float3(0.0012f, 0.0016f, 0.0035f);
	float baseNightDarkening = saturate(AC_NightDarkeningMax);
	float extraNightDarkening = saturate(AC_NightDarkeningMax - 1.0f);
	color = lerp(color, farNightColor, nightDistanceFade * baseNightDarkening);
	return lerp(color, float3(0.0f, 0.0f, 0.0f), nightDistanceFade * extraNightDarkening);
}

float3 ApplyAtmosphericScatteringGround(float3 worldPosition, float3 in_color, bool applyNightshade=true, bool applyDistanceDarkening=true)
{
	float3 camPos = AC_CameraPos;
	float3 v3Pos = worldPosition - AC_SpherePosition;
	float3 v3Ray = v3Pos - camPos;

	float nightWeight = GetNightWeight();
		
	float innerRadius = AC_InnerRadius;
				
	const int iSamples = 4;
	const int fSamples = iSamples;
				
	// Get the ray from the camera to the vertex, and its length (which is the far point of the ray passing through the atmosphere)
	float fFar = length(v3Ray);
	v3Ray /= fFar;

	// Calculate the ray's starting position, then calculate its scattering offset
	float3 v3Start = camPos;
	float fDepth = exp((innerRadius - AC_CameraHeight) / AC_RayleighScaleDepth);
	float fCameraAngle = max(1.0f, dot(-v3Ray, v3Pos) / length(v3Pos));
	float fLightAngle = dot(AC_LightPos, v3Pos) / length(v3Pos);
	float fCameraScale = AC_Escale(fCameraAngle);
	float fLightScale = AC_Escale(fLightAngle);
	float fCameraOffset = fDepth*fCameraScale;
	float fTemp = (fLightScale + fCameraScale);

	// Initialize the scattering loop variables
	float fSampleLength = fFar / fSamples;
	float fScaledLength = fSampleLength * AC_Scale;
	float3 v3SampleRay = v3Ray * fSampleLength;
	float3 v3SamplePoint = v3Start + v3SampleRay * 0.5;

	float3 vInvWavelength = 1.0f / pow(AC_Wavelength, 4.0f);
	
	// Now loop through the sample rays
	float3 v3FrontColor = float3(0.0, 0.0, 0.0);
	float3 v3Attenuate;
	for(int i=0; i<iSamples; i++)
	{
		float fHeight = length(v3SamplePoint);
		float fDepth = exp(AC_RayleighOverScaleDepth * (innerRadius - fHeight));
		float fScatter = fDepth*fTemp - fCameraOffset;
		v3Attenuate = exp(-fScatter * (vInvWavelength * AC_Kr4PI + AC_Km4PI));
		v3FrontColor += v3Attenuate * (fDepth * fScaledLength);
		v3SamplePoint += v3SampleRay;
	}
	// Rain scattering attenuation
	float rainCloudCover = max(saturate(AC_RainFXWeight), GetRainCloudTransitionWeight());
	float cloudFade = GetRainCloudTransitionWeight();
	
	// Finally, scale the Mie and Rayleigh colors and set up the varying variables for the pixel shader.
	float3 c0 = v3FrontColor * (vInvWavelength * AC_KrESun + AC_KmESun);
	// Fade residual daytime scattering only at night and only toward the far-distance boundary.
	float nightDistanceFade = GetNightDistanceFade(worldPosition);
	c0 *= 1.0f - nightDistanceFade;
	float3 c1 = v3Attenuate;
	if (rainCloudCover > 0.001f)
	{
		// Under overcast rain/snow clouds, replace bright blue Rayleigh haze with a cool-grey
		// daytime cloud haze (~52% overcast/rain, ~62% snow) while removing horizon sunrise/sunset color bias from c1.
		float c0Luma = dot(c0, float3(0.2126f, 0.7152f, 0.0722f));
		float overcastHazeStrength = lerp(0.52f, 0.62f, saturate(AC_Pad6));
		float3 overcastHaze = float3(c0Luma, c0Luma, c0Luma) * float3(0.95f, 0.97f, 1.00f) * (overcastHazeStrength * (1.0f - nightWeight));
		c0 = lerp(c0, overcastHaze, cloudFade);

		// Preserve exact day-to-night transmittance luminance.
		float c1Luma = dot(c1, float3(0.2126f, 0.7152f, 0.0722f));
		c1 = lerp(c1, float3(c1Luma, c1Luma, c1Luma), rainCloudCover);
	}
	
	float3 dayColor = c0 + in_color * c1;
	float nearNightBrightness = max(0.0f, AC_NearNightBrightness);
	float3 nightColor = float3(0.095f,0.115f,0.255f) * NIGHT_BRIGHTNESS * nearNightBrightness;
	float moonWeight = saturate((-AC_LightPos.y - 0.08f) * 1.7f);
	float midtone = saturate(dot(in_color, float3(0.299f, 0.587f, 0.114f)) * 0.95f + 0.04f);
	float3 moonColor = float3(0.018f, 0.026f, 0.052f) * moonWeight * midtone * nearNightBrightness;
	float3 outColor;

	if(applyNightshade)
		outColor = dayColor + in_color * nightColor * nightWeight + moonColor;
	else
		outColor = dayColor + nightColor * nightWeight + moonColor;

	return applyDistanceDarkening ? ApplyNightDistanceDarkening(worldPosition, outColor) : outColor;
}

float3 ApplyAtmosphericScatteringSkyInternal(float3 worldPosition, float includeSunProfile)
{
	float3 camPos = AC_CameraPos;
	float3 vPos = (worldPosition) - AC_SpherePosition;
	float3 vRay = vPos - camPos;
				
	float fFar = length(vRay);
	vRay /= fFar;

	// Seamless lower-hemisphere atmosphere:
	// Prevent subterranean ray penetration from causing optical extinction to collapse to black.
	// Below the visual horizon, evaluate scattering at the horizon direction so the lower dome
	// naturally preserves the sky blue at midday, golden-orange at dawn/dusk, and black at night.
	float dayFactor = saturate(AC_LightPos.y * 3.5f);
	float horizonY = lerp(-0.085f, 0.008f, dayFactor);
	float effectiveSunProfile = includeSunProfile * smoothstep(horizonY, horizonY + 0.03f, vRay.y);

	if (vRay.y < horizonY)
	{
		vRay = normalize(float3(vRay.x, horizonY, vRay.z));
		float B = 2.0f * dot(camPos, vRay);
		float C = dot(camPos, camPos) - AC_OuterRadius * AC_OuterRadius;
		float det = max(0.0f, B * B - 4.0f * C);
		fFar = 0.5f * (-B + sqrt(det));
	}

	// Calculate the closest intersection of the ray with the outer atmosphere (which is the near point of the ray passing through the atmosphere)
	float fNear = AC_getNearIntersection(camPos, vRay, AC_CameraHeight * AC_CameraHeight, AC_OuterRadius * AC_OuterRadius);

	// Calculate the ray's starting position, then calculate its scattering offset
	float3 vStart = camPos;

	float fHeight = length(vStart);
	float fDepth = exp(AC_RayleighOverScaleDepth * (AC_InnerRadius - AC_CameraHeight));
	float fStartAngle = dot(vRay, vStart) / fHeight;
	float fStartOffset = fDepth*AC_Escale(fStartAngle);
	
	// Initialize the scattering loop variables
	float fSampleLength = fFar / AC_fSamples;
	float fScaledLength = fSampleLength * AC_Scale;
	float3 vSampleRay = vRay * fSampleLength;
	float3 vSamplePoint = vStart + vSampleRay * 0.5;
	
	float3 vInvWavelength = 1.0f / pow(AC_Wavelength, 4.0f);
	
	// Now loop through the sample rays
	float3 vFrontColor = float3(0.0, 0.0, 0.0);
	for(int i=0; i<AC_nSamples; i++)
	{
		float fHeight = length(vSamplePoint);
		float fDepth = exp(AC_RayleighOverScaleDepth * (AC_InnerRadius - fHeight));
		float fLightAngle = dot(AC_LightPos, vSamplePoint) / fHeight;
		float fCameraAngle = dot(vRay, vSamplePoint) / fHeight;
		float fScatter = (fStartOffset + fDepth*(AC_Escale(fLightAngle) - AC_Escale(fCameraAngle)));
		
		float3 vAttenuate = exp(-fScatter * (vInvWavelength * AC_Kr4PI + AC_Km4PI));
		
		vFrontColor += vAttenuate * (fDepth * fScaledLength);
		vSamplePoint += vSampleRay;
	}
	
	float yCLip = saturate(1.0f - pow(max(0.0f, 1.0f - vPos.y), 20.0f));
	
	// Finally, scale the Mie and Rayleigh colors and set up the varying variables for the pixel shader
	float3 c0 = vFrontColor * (vInvWavelength * AC_KrESun);
	// Keep the Mie/sun profile independent of weather; rain opacity is applied after phase evaluation.
	float3 c1 = vFrontColor * AC_KmESun;
	
	
	
	float3 vDirection = -vRay;
	
	float fCos = dot(AC_LightPos, vDirection);
	
	float fCos2 = fCos*fCos;

	float3 rayleighColor = AC_getRayleighPhase(fCos2) * c0;
	float3 fixedSunProfile = AC_getMiePhase(fCos, fCos2, AC_g, AC_g * AC_g) * c1 * 2.0f;
	float3 sunDirNorm = normalize(AC_LightPos);
	float clearSky = GetRainSkyVisibility();
	float cloudBlock = max(saturate(AC_RainFXWeight), GetRainCloudTransitionWeight());
	float sunSoften = smoothstep(0.22f, 0.78f, cloudBlock);
	float horizonDiscFade = smoothstep(-0.045f, 0.01f, sunDirNorm.y);
	float rainSunOpacity = max(1.0f - smoothstep(0.20f, 0.78f, cloudBlock), saturate(AC_SunVisibility)) * horizonDiscFade;
	// Compress the HDR Mie center spike only once the cloud deck actually thickens over the sky,
	// keeping the sun bright while blue sky is visible around it during both cloud onset and retreat.
	float3 softenedSunProfile = fixedSunProfile / (1.0f + fixedSunProfile * (sunSoften * 2.5f));
	float eveningSunset = saturate(AC_RainFarParams.y);
	float3 color = rayleighColor + softenedSunProfile * rainSunOpacity * saturate(effectiveSunProfile);

	// Realistic directional sunrise/sunset sky coloration:
	// Soft golden-peach at sunrise, rich deep red-orange at sunset (Screen 3),
	// while the opposite sky remains cool twilight blue instead of showing false backscatter red.
	float twilightWindow = smoothstep(-0.14f, 0.01f, sunDirNorm.y) * (1.0f - smoothstep(0.06f, 0.30f, sunDirNorm.y));
	if (twilightWindow > 0.001f)
	{
		float3 skyDir = -vDirection;
		float sunForward = dot(skyDir, sunDirNorm);
		float skyHorizMask = 1.0f - smoothstep(-0.02f, lerp(0.36f, 0.54f, eveningSunset), max(skyDir.y, 0.0f));
		float lowBand = 1.0f - smoothstep(0.0f, 0.18f, max(skyDir.y, 0.0f));
		float sunSide = smoothstep(-0.32f, 0.65f, sunForward);
		float antiSun = smoothstep(0.10f, -0.78f, sunForward);

		// Cool down symmetric red backscatter on the anti-solar side into slate-blue twilight.
		float skyLuma = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
		float3 antiSolarCoolTone = float3(skyLuma * 0.56f, skyLuma * 0.78f, max(color.b * 1.15f, skyLuma * 1.28f));
		color = lerp(color, antiSolarCoolTone, antiSun * twilightWindow * (0.55f + 0.30f * skyHorizMask));

		// Replace pale horizon blue with soft peach-gold at sunrise and deep red-orange at sunset.
		float sunsetCore = smoothstep(0.10f, 0.94f, sunForward);
		float3 horizonRed = lerp(float3(0.40f, 0.16f, 0.05f), float3(0.44f, 0.055f, 0.008f), eveningSunset);
		float3 midAmber = lerp(float3(0.42f, 0.26f, 0.10f), float3(0.46f, 0.145f, 0.018f), eveningSunset);
		float3 coreTint = lerp(float3(0.48f, 0.32f, 0.12f), float3(0.54f, 0.19f, 0.024f), eveningSunset);
		float3 sunsetBandColor = lerp(midAmber, horizonRed, lowBand);
		sunsetBandColor = lerp(sunsetBandColor, coreTint, sunsetCore * 0.65f);

		float horizonReplace = saturate(sunSide * skyHorizMask * twilightWindow * clearSky * lerp(0.56f, 0.84f, eveningSunset));
		color = lerp(color, sunsetBandColor, horizonReplace);
		color += lerp(float3(0.16f, 0.10f, 0.03f), float3(0.32f, 0.085f, 0.010f), eveningSunset) * (sunsetCore * skyHorizMask * twilightWindow * clearSky);
	}

	return color;
}


// Water SSR variant: no rendered sun profile. Moon.dds is only composed by
// the normal sky pass and is therefore not part of this atmosphere result.
float3 ApplyAtmosphericScatteringSkyWithoutCelestialBodies(float3 worldPosition)
{
    return ApplyAtmosphericScatteringSkyInternal(worldPosition, 0.0f);
}

float3 ApplyAtmosphericScatteringSky(float3 worldPosition)
{
    return ApplyAtmosphericScatteringSkyInternal(worldPosition, 1.0f);
}


float3 ApplyAtmosphericScatteringOuter(float3 worldPosition)
{
	float3 camPos = AC_CameraPos;
	float3 vPos = (worldPosition) - AC_SpherePosition;
	float3 vRay = vPos - camPos;
				
	float fFar = length(vRay);
	vRay /= fFar;
	
	// Calculate the closest intersection of the ray with the outer atmosphere (which is the near point of the ray passing through the atmosphere)
	float fNear = AC_getNearIntersection(camPos, vRay, AC_CameraHeight * AC_CameraHeight, AC_OuterRadius * AC_OuterRadius);

	// Calculate the ray's starting position, then calculate its scattering offset
	float3 vStart = camPos + vRay * fNear;
	fFar -= fNear;

	float fStartAngle = dot(vRay, vStart) / AC_OuterRadius;
	float fStartDepth = exp(-1.0 / AC_RayleighScaleDepth);
	float fStartOffset = fStartDepth*AC_Escale(fStartAngle);
	
	// Initialize the scattering loop variables
	float fSampleLength = fFar / AC_fSamples;
	float fScaledLength = fSampleLength * AC_Scale;
	float3 vSampleRay = vRay * fSampleLength;
	float3 vSamplePoint = vStart + vSampleRay * 0.5;
	
	float3 vInvWavelength = 1.0f / pow(AC_Wavelength, 4.0f);
	
	// Now loop through the sample rays
	float3 vFrontColor = float3(0.0, 0.0, 0.0);
	for(int i=0; i<AC_nSamples; i++)
	{
		float fHeight = length(vSamplePoint);
		float fDepth = exp(AC_RayleighOverScaleDepth * (AC_InnerRadius - fHeight));
		float fLightAngle = dot(AC_LightPos, vSamplePoint) / fHeight;
		float fCameraAngle = dot(vRay, vSamplePoint) / fHeight;
		float fScatter = (fStartOffset + fDepth*(AC_Escale(fLightAngle) - AC_Escale(fCameraAngle)));
		
		float3 vAttenuate = exp(-fScatter * (vInvWavelength * AC_Kr4PI + AC_Km4PI));
		
		vFrontColor += vAttenuate * (fDepth * fScaledLength);
		vSamplePoint += vSampleRay;
	}
	
	// Finally, scale the Mie and Rayleigh colors and set up the varying variables for the pixel shader
	float3 c0 = vFrontColor * (vInvWavelength * AC_KrESun) * 2.0f;
	
	float3 c1 = vFrontColor * AC_KmESun;	
	float3 vDirection = camPos - vPos;
	
	float fCos = dot(AC_LightPos, vDirection) / length(vDirection);
	
	float fCos2 = fCos*fCos;

	float3 color = AC_getRayleighPhase(fCos2) * c0 + AC_getMiePhase(fCos, fCos2, AC_g, AC_g * AC_g)* c1;
	
	return color;
}

// 3-channel IGN dithering in the R11G11B10_FLOAT quantum (6/6/5 mantissa bits)
// to prevent visible color banding when writing smooth gradients to the compressed backbuffer.
float3 ApplyR11G11B10IGNDither(float3 color, float2 pixelPos, float3 minBlendQuantum = float3(0.0f, 0.0f, 0.0f))
{
	if (AC_AtmosphereDitherEnabled <= 0.5f)
		return color;

	float3 ditherMagic = float3(0.06711056f, 0.00583715f, 52.9829189f);
	float2 p0 = pixelPos;
	float2 p1 = p0 + float2(13.0f, 37.0f);
	float2 p2 = p0 + float2(41.0f, 19.0f);
	float3 ditherNoise = float3(
		frac(ditherMagic.z * frac(dot(p0, ditherMagic.xy))),
		frac(ditherMagic.z * frac(dot(p1, ditherMagic.xy))),
		frac(ditherMagic.z * frac(dot(p2, ditherMagic.xy)))
	) * 2.0f - 1.0f;
	float3 valueForExponent = max(color, float3(1.0e-4f, 1.0e-4f, 1.0e-4f));
	float3 quantum = exp2(floor(log2(valueForExponent)) - float3(6.0f, 6.0f, 5.0f));
	float3 stepSize = max(quantum * 0.5f, minBlendQuantum);
	return max(color + ditherNoise * stepSize, 0.0f);
}

#endif
