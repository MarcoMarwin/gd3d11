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

float LowCloudFbm(float2 p)
{
	float n = LowCloudValueNoise(p) * 0.58f;
	n += LowCloudValueNoise(p * 2.07f + 19.17f) * 0.28f;
	n += LowCloudValueNoise(p * 4.13f + 7.31f) * 0.14f;
	return n;
}

float LowCloudHash31(float3 p)
{
	p = frac(p * 0.1031f);
	p += dot(p, p.yzx + 33.33f);
	return frac((p.x + p.y) * p.z);
}

float LowCloudValueNoise3(float3 p)
{
	float3 i = floor(p);
	float3 f = frac(p);
	float3 u = f * f * (3.0f - 2.0f * f);

	float n000 = LowCloudHash31(i + float3(0.0f, 0.0f, 0.0f));
	float n100 = LowCloudHash31(i + float3(1.0f, 0.0f, 0.0f));
	float n010 = LowCloudHash31(i + float3(0.0f, 1.0f, 0.0f));
	float n110 = LowCloudHash31(i + float3(1.0f, 1.0f, 0.0f));
	float n001 = LowCloudHash31(i + float3(0.0f, 0.0f, 1.0f));
	float n101 = LowCloudHash31(i + float3(1.0f, 0.0f, 1.0f));
	float n011 = LowCloudHash31(i + float3(0.0f, 1.0f, 1.0f));
	float n111 = LowCloudHash31(i + float3(1.0f, 1.0f, 1.0f));

	float nx00 = lerp(n000, n100, u.x);
	float nx10 = lerp(n010, n110, u.x);
	float nx01 = lerp(n001, n101, u.x);
	float nx11 = lerp(n011, n111, u.x);
	float nxy0 = lerp(nx00, nx10, u.y);
	float nxy1 = lerp(nx01, nx11, u.y);
	return lerp(nxy0, nxy1, u.z);
}

float LowCloudFbm3(float3 p)
{
	float n = LowCloudValueNoise3(p) * 0.62f;
	n += LowCloudValueNoise3(p * 2.03f + 17.11f) * 0.28f;
	n += LowCloudValueNoise3(p * 4.01f + 61.73f) * 0.10f;
	return n;
}

float ResolveWorldLowCloudBase(float baseFogHeight)
{
	return baseFogHeight;
}

void GetWorldLowCloudLight(out float3 lightDir, out float lightWeight)
{
	float sunWeight = saturate(AC_SunVisibility) * smoothstep(0.04f, 0.42f, AC_LightPos.y);
	float moonWeight = saturate(AC_MoonVisibility) * saturate(AC_EnableNightAtmosphere) * smoothstep(0.02f, 0.34f, AC_MoonPos.y) * 0.34f;
	float useMoon = step(sunWeight, moonWeight);
	float3 sunDir = normalize(lerp(float3(-0.25f, 0.72f, 0.18f), AC_LightPos, saturate(abs(AC_LightPos.y) + 0.12f)));
	float3 moonDir = normalize(lerp(float3(0.22f, 0.64f, -0.28f), AC_MoonPos, saturate(abs(AC_MoonPos.y) + 0.12f)));
	lightDir = normalize(lerp(sunDir, moonDir, useMoon));
	lightWeight = max(sunWeight, moonWeight);
}

float EvaluateLowCloudMacro(float3 worldPosition, float cloudScale, float invCloudScale, float3 wind, out float3 outWarpedWorld)
{
	float2 warpP = (worldPosition.xz + wind.xz * 34.0f) * (0.000040f * invCloudScale);
	float warpX = LowCloudValueNoise(warpP + float2(13.1f, 41.9f)) * 2.0f - 1.0f;
	float warpZ = LowCloudValueNoise(warpP + float2(57.7f, 8.2f)) * 2.0f - 1.0f;
	float3 warp = float3(warpX, (warpX + warpZ) * 0.5f, warpZ);
	outWarpedWorld = worldPosition + warp * float3(14800.0f, 3600.0f, 14800.0f) * cloudScale;

	return LowCloudFbm((outWarpedWorld.xz + wind.xz * 50.0f + float2(outWarpedWorld.y * 0.14f, -outWarpedWorld.y * 0.10f)) * (0.000024f * invCloudScale));
}

float ComputeWorldLowCloudDensity(float3 worldPosition, float baseFogHeight, float skyPixel)
{
	if (AC_LowCloudDensity <= 0.001f)
		return 0.0f;

	float cloudBase = ResolveWorldLowCloudBase(baseFogHeight);
	float cloudHeightScale = max(0.35f, AC_LowCloudHeightScale);
	// Early out outside the absolute vertical cloud envelope before evaluating any noise hashes.
	if (worldPosition.y <= cloudBase - 3050.0f * cloudHeightScale
		|| worldPosition.y >= cloudBase + 24900.0f * cloudHeightScale)
	{
		return 0.0f;
	}

	float cloudScale = max(0.35f, AC_LowCloudScale);
	float invCloudScale = 1.0f / cloudScale;
	float cloudSpeed = max(0.0f, AC_LowCloudSpeed);
	float3 wind = float3(AC_Time * 3.8f, AC_Time * 0.04f, -AC_Time * 2.3f) * cloudSpeed;
	float2 macroXZ = (worldPosition.xz + wind.xz * 52.0f + float2(worldPosition.y * 0.12f, -worldPosition.y * 0.09f)) * (0.000026f * invCloudScale);
	float3 warpedWorld = worldPosition;
	float macro = EvaluateLowCloudMacro(worldPosition, cloudScale, invCloudScale, wind, warpedWorld);
	// Since body is in [0, 1], islands = smoothstep(0.43, 0.73, macro + body * 0.18) is strictly 0 when macro <= 0.25.
	if (macro <= 0.249f)
		return 0.0f;

	float body = LowCloudFbm3((warpedWorld + wind * 30.0f) * float3(0.000104f, 0.000118f, 0.000104f) * invCloudScale + float3(19.3f, 4.7f, 71.1f));
	float islands = smoothstep(0.43f, 0.73f, macro + body * 0.18f);
	if (islands <= 0.001f)
		return 0.0f;

	float2 tornCoord = (warpedWorld.xz + wind.xz * 16.0f + float2(warpedWorld.y * 0.24f, -warpedWorld.y * 0.18f)) * (0.000190f * invCloudScale) + float2(43.0f, 5.0f);
	float torn = LowCloudValueNoise(tornCoord) * 0.68f + LowCloudValueNoise(tornCoord * 2.07f + 19.17f) * 0.32f;
	float topNoise = LowCloudValueNoise(macroXZ * 1.08f + float2(77.0f, 23.0f));
	float baseNoise = LowCloudValueNoise(macroXZ * 0.82f + float2(12.0f, 6.0f));
	float broadGaps = smoothstep(0.50f, 0.82f, LowCloudValueNoise(macroXZ * 1.72f + float2(31.0f, 91.0f)) + torn * 0.12f);

	float bodyCore = smoothstep(0.42f, 0.72f, body * 0.78f + macro * 0.36f - torn * 0.14f);
	float brokenBody = islands * lerp(bodyCore, bodyCore * 0.24f, broadGaps * 0.74f);
	float cloudBody = SmootherStep01(brokenBody);
	// Crisp wispy edge erosion along cloud fringes to avoid soft half-res blobs
	float edgeErosion = smoothstep(0.24f, 0.78f, torn * 0.76f + (1.0f - body) * 0.24f);
	cloudBody = saturate((cloudBody - edgeErosion * 0.42f * (1.0f - cloudBody * 0.62f)) * 1.14f);

	float islandHeightScale = lerp(0.32f, 1.0f, smoothstep(0.10f, 0.75f, islands));
	float localBase = cloudBase + (lerp(500.0f, 2300.0f, baseNoise) - broadGaps * 900.0f) * cloudHeightScale;
	float localTop = localBase + (lerp(6800.0f, 13600.0f, topNoise) + islands * 2200.0f + cloudBody * 1600.0f - broadGaps * 1800.0f) * cloudHeightScale * islandHeightScale;
	float lowCenter = localBase + (2400.0f + (baseNoise - 0.5f) * 800.0f) * cloudHeightScale * islandHeightScale;
	float highCenter = lerp(localBase + 4600.0f * cloudHeightScale * islandHeightScale, localTop - 2200.0f * cloudHeightScale * islandHeightScale, saturate(islands * 0.86f + bodyCore * 0.22f));

	float lowerCore = 1.0f - smoothstep(1400.0f * cloudHeightScale * islandHeightScale, 4800.0f * cloudHeightScale * islandHeightScale, abs(worldPosition.y - lowCenter));
	float lowerSkirt = 1.0f - smoothstep(3000.0f * cloudHeightScale * islandHeightScale, 8800.0f * cloudHeightScale * islandHeightScale, abs(worldPosition.y - (localBase + 2400.0f * cloudHeightScale * islandHeightScale)));
	float highBank = 1.0f - smoothstep(2500.0f * cloudHeightScale * islandHeightScale, 7800.0f * cloudHeightScale * islandHeightScale, abs(worldPosition.y - highCenter));
	float bottomFeatherScale = lerp(0.55f, 1.0f, islandHeightScale);
	float regularBottomFade = smoothstep(localBase - 1100.0f * cloudHeightScale * bottomFeatherScale, localBase + 2100.0f * cloudHeightScale * bottomFeatherScale, worldPosition.y);
	float skyBottomFade = smoothstep(localBase - 2200.0f * cloudHeightScale * bottomFeatherScale, localBase + 3600.0f * cloudHeightScale * bottomFeatherScale, worldPosition.y);
	float bottomFade = lerp(regularBottomFade, skyBottomFade, saturate(skyPixel));
	float topFeather = lerp(2600.0f, 5400.0f, topNoise) * cloudHeightScale * lerp(0.55f, 1.0f, islandHeightScale);
	float topFade = 1.0f - smoothstep(localTop - topFeather, localTop + topFeather * 0.85f, worldPosition.y);
	float verticalBand = saturate(lowerCore * 1.14f + lowerSkirt * 0.40f + highBank * 0.50f) * bottomFade * topFade;

	return saturate(verticalBand * cloudBody * 1.42f * max(0.0f, AC_LowCloudDensity));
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
    float cloudHeightScale = max(0.35f, AC_LowCloudHeightScale);
    float cloudDistanceScale = max(0.45f, AC_LowCloudDistanceScale);
    float nearCloudFadeStart = lerp(14000.0f, 1200.0f, skyPixel) * cloudDistanceScale;
    float nearCloudFadeEnd = lerp(26000.0f, 5500.0f, skyPixel) * cloudDistanceScale;
    float wispNearFadeStart = lerp(8500.0f, 1200.0f, skyPixel) * cloudDistanceScale;
    float wispNearFadeEnd = lerp(17500.0f, 5500.0f, skyPixel) * cloudDistanceScale;
    float farCloudFadeStart = 58000.0f * cloudDistanceScale;
    float farCloudFadeEnd = 86000.0f * cloudDistanceScale;

    float marchDistance = lerp(min(cameraDistance, 88000.0f), 88000.0f, skyPixel) * cloudDistanceScale;
    float minStartDistance = min(nearCloudFadeStart, wispNearFadeStart);
    float skyHorizonWeight = lerp(1.0f, lerp(0.12f, 1.0f, 1.0f - SmootherStep01(saturate((rayDir.y - 0.20f) / 0.52f))), skyPixel);

    // Night horizon mask
    float nightHorizonMask = nightTimeBlend * skyPixel;
    float nightHorizonClearance = lerp(
        1.0f,
        SmootherStep01(saturate((rayDir.y - 0.085f) / 0.220f)),
        nightHorizonMask);

    if (skyHorizonWeight <= 0.001f || nightHorizonClearance <= 0.001f || marchDistance <= minStartDistance + 200.0f)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float dayWeight = saturate(AC_LightPos.y * 2.4f + 0.22f);
    float overcastCoverage = saturate((AC_CloudOvercastWeight - 0.30f) / 0.70f);
    float rainCoverWeight = saturate(max(saturate(AC_RainFXWeight), overcastCoverage));
    float overcastDarken = saturate((AC_CloudOvercastWeight - 0.22f) / 0.40f);
    float rainWeight = saturate(max(saturate(AC_RainFXWeight), overcastDarken) * lerp(max(0.0f, AC_DayRainAtmosphereStrength), 1.0f, saturate((-AC_LightPos.y) * 10.0f)));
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
    float3 nightLit = float3(0.035f, 0.044f, 0.060f) * max(AC_LowCloudNightColor, float3(0.0f, 0.0f, 0.0f));
    float3 nightShadow = float3(0.012f, 0.018f, 0.028f) * max(AC_LowCloudNightColor, float3(0.0f, 0.0f, 0.0f));

    float3 lightDir = normalize(lerp(float3(-0.25f, 0.72f, 0.18f), AC_LightPos, saturate(abs(AC_LightPos.y) + 0.12f)));

    float3 litColor = lerp(nightLit, dayLit, dayWeight);
    float3 shadowColor = lerp(nightShadow, dayShadow, dayWeight);
    float viewSunForward = pow(saturate(dot(rayDir, lightDir) * 0.5f + 0.5f), 4.0f);

    // Clear an organic noise-feathered corridor around the dry sun disk/corona so dawn/sunset
    // light shafts shine unobstructed while rainy/snowy overcast clouds remain closed.
    float drySunClear = saturate(AC_SunVisibility)
        * smoothstep(-0.02f, 0.14f, AC_LightPos.y)
        * (1.0f - smoothstep(0.18f, 0.62f, rainCoverWeight))
        * (1.0f - nightTimeBlend)
        * saturate(skyPixel);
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

    // 4-layer stacked clouds: layer 0 provides airy low wisps in front of distant mountains/cliffs,
    // while layers 1..3 form a cohesive, slightly domain-warped 3D cloud body with lit tops and shadowed bases.
    float cloudScale = max(0.35f, AC_LowCloudScale);
    float invCloudScale = 1.0f / cloudScale;
    float cloudSpeed = max(0.0f, AC_LowCloudSpeed);
    float2 windXZ = float2(AC_Time * 3.8f, -AC_Time * 2.3f) * cloudSpeed * 52.0f;
    float absDirY = abs(rayDir.y);
    float horizonFade = smoothstep(0.010f, 0.110f, absDirY);
    if (rayDir.y <= 0.0f)
    {
        horizonFade *= saturate(skyPixel);
    }
    if (horizonFade <= 0.001f)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    float2 sunOffsetXZ = lightDir.xz * (850.0f * invCloudScale);

    float transmittance = 1.0f;
    float3 scattering = 0.0f;
    float accumulatedAlpha = 0.0f;

    [unroll]
    for (int layerIdx = 0; layerIdx < 4; ++layerIdx)
    {
        if (transmittance <= 0.02f)
        {
            break;
        }

        const bool isWispLayer = (layerIdx == 0);
        float heightOffset = isWispLayer ? 1050.0f : ((layerIdx == 1) ? 2000.0f : ((layerIdx == 2) ? 3250.0f : 4650.0f));
        float shapeBias = isWispLayer ? -0.08f : ((layerIdx == 1) ? -0.02f : ((layerIdx == 2) ? 0.03f : -0.06f));
        float layerHeight = cloudBase + heightOffset * cloudHeightScale;
        float dirDeltaY = layerHeight - cameraWorld.y;
        if (dirDeltaY * rayDir.y <= 0.0f)
        {
            continue;
        }
        float verticalFadeMin = (isWispLayer ? 250.0f : 500.0f) * cloudHeightScale;
        float verticalFadeMax = (isWispLayer ? 800.0f : 1800.0f) * cloudHeightScale;
        float verticalFade = smoothstep(verticalFadeMin, verticalFadeMax, abs(dirDeltaY));
        if (verticalFade <= 0.001f)
        {
            continue;
        }
        float tHit = dirDeltaY / rayDir.y;
        float activeNearStart = isWispLayer ? wispNearFadeStart : nearCloudFadeStart;
        float activeNearEnd = isWispLayer ? wispNearFadeEnd : nearCloudFadeEnd;
        if (tHit <= activeNearStart || tHit >= marchDistance)
        {
            continue;
        }

        float distMask = smoothstep(activeNearStart, activeNearEnd, tHit)
            * (1.0f - smoothstep(farCloudFadeStart, farCloudFadeEnd, tHit))
            * smoothstep(0.0f, 2200.0f, marchDistance - tHit)
            * horizonFade
            * verticalFade;
        if (distMask <= 0.001f)
        {
            continue;
        }

        float3 hitWorld = cameraWorld + rayDir * tHit;
        float2 layerShift = isWispLayer ? float2(-520.0f, 380.0f) : ((layerIdx == 1) ? float2(0.0f, 0.0f) : ((layerIdx == 2) ? float2(340.0f, -260.0f) : float2(-310.0f, 420.0f)));
        float2 baseXZ = (hitWorld.xz + windXZ * (isWispLayer ? 1.15f : 1.0f) + layerShift) * invCloudScale;
        float rotCos = isWispLayer ? 0.966f : ((layerIdx == 1) ? 1.0f : ((layerIdx == 2) ? 0.927f : 0.891f));
        float rotSin = isWispLayer ? 0.259f : ((layerIdx == 1) ? 0.0f : ((layerIdx == 2) ? 0.375f : -0.454f));
        float layerScale = isWispLayer ? 1.0f : ((layerIdx == 1) ? 1.0f : ((layerIdx == 2) ? 1.06f : 0.94f));
        float2 pXZ = float2(
            baseXZ.x * rotCos - baseXZ.y * rotSin,
            baseXZ.x * rotSin + baseXZ.y * rotCos) * layerScale;
        float2 layerSunOffsetXZ = float2(
            sunOffsetXZ.x * rotCos - sunOffsetXZ.y * rotSin,
            sunOffsetXZ.x * rotSin + sunOffsetXZ.y * rotCos) * layerScale;
        if (!isWispLayer && layerIdx >= 2)
        {
            float warp = LowCloudValueNoise(pXZ * 0.000032f + float2(11.7f, 23.4f)) - 0.5f;
            pXZ += float2(warp, -warp * 0.7f) * (1200.0f * (float)(layerIdx - 1));
        }

        float macroFreq1 = isWispLayer ? 0.000082f : 0.000048f;
        float macroFreq2 = isWispLayer ? 0.000175f : 0.000110f;
        float macro = LowCloudValueNoise(pXZ * macroFreq1) * 0.65f
            + LowCloudValueNoise(pXZ * macroFreq2 + float2(17.3f, 9.1f)) * 0.35f;
        // Detail noise adds up to +0.12, so skip only below threshold - 0.12 to keep silhouette edges at 0.0
        float skipThreshold = isWispLayer ? 0.42f : 0.30f;
        if (macro + shapeBias <= skipThreshold)
        {
            continue;
        }

        float detail = LowCloudValueNoise(pXZ * (isWispLayer ? 0.000320f : 0.000240f) + float2(43.1f, 5.7f));
        float density = smoothstep(isWispLayer ? 0.54f : 0.42f, isWispLayer ? 0.86f : 0.80f, macro + shapeBias + (detail - 0.5f) * 0.24f)
            * distMask
            * skyHorizonWeight
            * nightHorizonClearance
            * sunClearMul
            * max(0.0f, AC_LowCloudDensity);
        if (density <= 0.002f)
        {
            continue;
        }

        float sunMacro = LowCloudValueNoise((pXZ + layerSunOffsetXZ) * macroFreq1);
        float sunLit = saturate((macro - sunMacro) * 3.4f + 0.52f);
        float layerHeightT = isWispLayer ? 0.22f : ((float)(layerIdx - 1) * 0.5f);
        float baseShadowMin = lerp(0.24f, 0.30f, rainWeight);
        float selfShadow = saturate(lerp(baseShadowMin, 1.00f, layerHeightT) * lerp(0.62f, 1.18f, sunLit) * (1.0f - saturate(density * 0.28f)));
        float3 cloudColor = lerp(shadowColor, litColor, selfShadow);

        float sunHorizonFactor = saturate(lightDir.y * 1.35f + sunsetWarmth * 0.85f);
        float layerTopWeight = lerp(0.32f, 1.0f, layerHeightT);
        float sunTopLight = layerTopWeight * dayWeight * sunHorizonFactor * selfShadow * lerp(1.0f, 0.45f, rainWeight) * max(0.0f, AC_LowCloudSunLight);
        float3 sunRimColor = lerp(float3(0.165f, 0.166f, 0.150f), float3(0.44f, 0.25f, 0.12f), sunsetWarmth);
        float rimScatter = (1.0f - saturate(density * 0.55f)) * pow(saturate(dot(rayDir, lightDir) * 0.5f + 0.5f), 5.0f);
        cloudColor += sunRimColor * sunTopLight * lerp(0.38f, 0.96f, viewSunForward);
        cloudColor += float3(0.40f, 0.22f, 0.09f) * sunsetWarmth * rimScatter * selfShadow;

        float baseOpacity = isWispLayer ? (0.42f * lerp(1.0f, 0.55f, nightTimeBlend)) : ((layerIdx == 2) ? 0.82f : ((layerIdx == 1) ? 0.74f : 0.66f));
        float layerAlpha = saturate(density * baseOpacity * lerp(0.76f, 0.94f, dayWeight) * lerp(1.0f, 0.92f, nightTimeBlend));
        float weight = layerAlpha * transmittance;
        scattering += cloudColor * weight;
        accumulatedAlpha += weight;
        transmittance *= 1.0f - layerAlpha;
    }

    accumulatedAlpha = saturate(accumulatedAlpha * 1.04f);
    return float4(saturate(scattering / max(accumulatedAlpha, 0.001f)), accumulatedAlpha);
}
float4 ComputeWorldLowCloudVolume(float3 cameraWorld, float3 endWorld, float cameraDistance, float skyPixel, float baseFogHeight, float3 fogColorMod, float nightTimeBlend)
{
    return ComputeWorldLowCloudVolumeWithSteps(
        cameraWorld, endWorld, cameraDistance, skyPixel,
        baseFogHeight, fogColorMod, nightTimeBlend, 6);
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
