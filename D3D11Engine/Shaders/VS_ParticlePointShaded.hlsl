//--------------------------------------------------------------------------------------
// Simple vertex shader
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer ParticlePointShadingConstantBuffer : register( b1 )
{
	matrix AR_RainView;
	matrix AR_RainProj;
};

cbuffer ParticleGSInfo : register( b2 )
{
    float3 CameraPosition;
    float PGS_RainFxWeight;
    float PGS_RainHeight;
    float PGS_Pad;
    float2 PGS_RainScale;
};

#if !FEATURE_LEVEL_10
StructuredBuffer<RainParticleStatic> StaticData : register( t1 );
#endif

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct VS_INPUT
{
    uint vertexID : SV_VertexID;
    uint instanceID : SV_InstanceID;
	float3 vPosition : POSITION;
	float3 vVelocity : VELOCITY;
};

struct VS_OUTPUT
{
    float4 vDiffuse : DIFFUSE;
    int type : TYPE;
    float2 vTexcoord : TEXCOORD0;
    float3 vNormal : NORMAL;
    float3 vWorldPosition : WORLDPOS;
    float4 vPosition : SV_POSITION;
};

SamplerComparisonState SS_Comp : register( s2 );
Texture2D TX_RainShadowmap : register( t0 );

float IsWet(float3 wsPosition, Texture2D shadowmap, SamplerComparisonState samplerState, matrix viewProj)
{
	float4 vShadowSamplingPos = mul(float4(wsPosition, 1), viewProj);
	
	float2 projectedTexCoords;
	vShadowSamplingPos.xyz /= vShadowSamplingPos.w;
    projectedTexCoords[0] = vShadowSamplingPos.x/2.0f +0.5f;
    projectedTexCoords[1] = vShadowSamplingPos.y/-2.0f +0.5f;
	
	float bias = -0.001f;
	return shadowmap.SampleCmpLevelZero( samplerState, projectedTexCoords.xy, vShadowSamplingPos.z - bias);
}

//--------------------------------------------------------------------------------------
// Vertex Shader
//--------------------------------------------------------------------------------------

static const float tu[4] = { 0.0, 1.0, 0.0, 1.0 };
static const float tv[4] = { 1.0, 1.0, 0.0, 0.0 };

static const float vr[4] = { -1.0,  1.0, -1.0, 1.0 };
static const float vu[4] = { -1.0, -1.0,  1.0, 1.0 };

VS_OUTPUT VSMain( VS_INPUT Input )
{
#if FEATURE_LEVEL_10
	RainParticleStatic staticInfo = RainSynthesizeStaticData(Input.instanceID, 1.0f, PGS_RainHeight);
#else
	RainParticleStatic staticInfo = StaticData[Input.instanceID];
#endif

	bool isLanded = (Input.vVelocity.y >= 99.5f);
	bool isSnowPass = (PGS_Pad > 0.5f);
	float snowAccumulation = isSnowPass ? saturate(PGS_Pad - 1.0f) : 0.0f;
	float surfaceVisScale = lerp(1.18f, 0.62f, smoothstep(0.18f, 0.78f, snowAccumulation));
	if (isLanded && !isSnowPass)
	{
		VS_OUTPUT discarded = (VS_OUTPUT)0;
		discarded.vPosition = float4(0.0f, 0.0f, 0.0f, -1.0f);
		return discarded;
	}

	// Landed flakes were already verified sky-exposed upon landing; skip negative-bias IsWet check
	// that sits 20cm above the RainShadowmap surface and would otherwise cull them.
    float wet = isLanded ? 1.0f : IsWet(Input.vPosition.xyz, TX_RainShadowmap, SS_Comp, mul(AR_RainView, AR_RainProj));
	
    float3 planeNormal = Input.vPosition - CameraPosition;
    planeNormal = normalize(-planeNormal);
    
    float3 upVector;
    float3 rightVector;
    float landScale = 1.0f;
    float landFade = 1.0f;
    float flakeScale = 1.0f;
    float nearCameraFade = 1.0f;

    if (isSnowPass)
    {
        float sizeRand = frac(sin(float(Input.instanceID) * 12.9898f + staticInfo.randomBrightness * 78.233f) * 43758.5453f);
        flakeScale = lerp(0.78f, 1.24f, sizeRand);
        float camDist = length(Input.vPosition - CameraPosition);
        nearCameraFade = isLanded ? smoothstep(15.0f, 45.0f, camDist) : smoothstep(25.0f, 95.0f, camDist);
        if (!isLanded)
        {
            float distBlur = smoothstep(350.0f, 1450.0f, camDist);
            flakeScale *= lerp(1.0f, 1.80f, distBlur);
        }
    }

    if (isLanded)
    {
        float dwellAge = Input.vVelocity.y - 100.0f;
        float dwellDuration = max(Input.vVelocity.z, 0.8f);
        float dwellProgress = saturate(dwellAge / dwellDuration);
        landFade = smoothstep(0.0f, 0.08f, dwellProgress)
            * (1.0f - smoothstep(0.62f, 1.0f, dwellProgress))
            * surfaceVisScale;
        landScale = lerp(0.78f, 0.48f, dwellProgress);

        float s, c;
        sincos(Input.vVelocity.x, s, c);
        float3 refAxis = abs(planeNormal.y) > 0.98f ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
        float3 camRight = normalize(cross(refAxis, planeNormal));
        float3 camUp = normalize(cross(planeNormal, camRight));
        rightVector = normalize(lerp(float3(c, 0.0f, s), camRight, 0.30f));
        upVector = normalize(lerp(float3(-s, 0.0f, c), camUp, 0.34f));
    }
    else
    {
        // Construct up and right vectors safely even when looking nearly vertical
        upVector = normalize(Input.vVelocity);
        float3 rawRight = cross(planeNormal, upVector);
        rightVector = dot(rawRight, rawRight) > 1e-6f ? normalize(rawRight) : float3(1.0f, 0.0f, 0.0f);
         
        // Construct better up-vector   
        upVector = normalize(cross(planeNormal, rightVector));
    }
    
	// Scale vectors
    rightVector *= PGS_RainScale.x * landScale * flakeScale;
    upVector *= PGS_RainScale.y * landScale * flakeScale;
    
	// Scale intensity
    float particleBrightness = isLanded ? lerp(0.55f, 1.0f, staticInfo.randomBrightness) : staticInfo.randomBrightness;
    float brightness = particleBrightness * wet * landFade * nearCameraFade;
    
    float3 position = Input.vPosition;
    position += rightVector * vr[Input.vertexID];
    position += upVector * vu[Input.vertexID];
    
    VS_OUTPUT Output = (VS_OUTPUT)0;
    Output.vPosition = mul(float4(position, 1.0f), frame.M_ViewProj);
    Output.vTexcoord = float2(tu[Input.vertexID], tv[Input.vertexID]);
    Output.type = staticInfo.drawMode;
    Output.vDiffuse = float4(isLanded ? 1.0f : 0.0f, 0.0f, 0.0f, brightness);
    Output.vNormal = planeNormal;
    Output.vWorldPosition = position;
    
    float rand = (staticInfo.drawMode >> 16 & 0xFFFF);
    float densityFraction = isSnowPass
        ? (isLanded
            ? pow(saturate(PGS_RainFxWeight), 0.72f) * 0.99f
            : pow(saturate(PGS_RainFxWeight), 1.12f) * 0.98f)
        : pow(saturate(PGS_RainFxWeight), 1.65f) * 0.82f;
    if (rand > densityFraction * 0xFFFF)
        Output.vPosition = float4(0.0f, 0.0f, 0.0f, -1.0f);
    
    return Output;
}
