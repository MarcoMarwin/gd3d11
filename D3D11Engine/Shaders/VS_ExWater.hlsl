//--------------------------------------------------------------------------------------
// Simple vertex shader
//--------------------------------------------------------------------------------------

#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer Matrices_PerInstances : register( b1 )
{
	float M_TotalTime;
	float M_WaterWaveTime;
	float2 M_WaterTimePadding;
};

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct VS_INPUT
{
	float3 vPosition	: POSITION;
	float3 vNormal		: NORMAL;
	float2 vTex1		: TEXCOORD0;
	float2 vTex2		: TEXCOORD1;
	float4 vDiffuse		: DIFFUSE;
};

struct VS_OUTPUT
{
	float2 vTexcoord		: TEXCOORD0;
	float2 vTexcoord2		: TEXCOORD1;
	float4 vDiffuse			: TEXCOORD2;
	float3 vNormalWS		: TEXCOORD4;
	float3 vWorldPosition	: TEXCOORD5;
	float4 vPosition		: SV_POSITION;
};

//--------------------------------------------------------------------------------------
// Vertex Shader
//--------------------------------------------------------------------------------------
#if SHD_WATERANI
struct Wave
{
    float3 offset;
    float3 normal;
    float3 binormal;
    float3 tangent;
};

float gerWave(inout Wave w, float2 d, float amplitude, float2 pos, float speed, float frequency)
{
    float x = dot(d, pos) * frequency + M_WaterWaveTime * 0.001 * speed;
    float a = amplitude;

    w.binormal += float3(
        -d.x * d.y * (a * sin(x)),
               d.y * (a * cos(x)),
        -d.y * d.y * (a * sin(x))
        ) * frequency;
    w.tangent += float3(
        -d.x * d.x * (a * sin(x)),
        +d.x * (a * cos(x)),
        -d.x * d.y * (a * sin(x))
        ) * frequency;
    w.offset += float3(d.x * (a * cos(x)),
                         (a * sin(x)),
                   d.y * (a * cos(x)));
    return a * cos(x);
}

Wave wave(float3 pos, float minLength, const float waveSpeed, const float amplitude, float viewDistance)
{
    const float dragMult = 0.48f;

    // Distanz-LOD für maximale Performance-Schonung:
    // Nahbereich (< 25m): 10 Iterationen für maximale Detailtiefe.
    // Mittelbereich (25m - 60m): 5 Iterationen.
    // Fernbereich (> 60m): 2 Iterationen für langwellige Dünung.
    int iterations = 10;
    if (viewDistance > 6000.0f)
        iterations = 2;
    else if (viewDistance > 2500.0f)
        iterations = 5;

    float wx = 1.0f;
    float wsum = 0.0f;
    [loop] for (int j = 0; j < iterations; j++)
    {
        wsum += wx;
        wx *= 0.8f;
    }

    Wave w;
    w.offset = float3(0.0f, 0.0f, 0.0f);
    w.normal = float3(0.0f, 1.0f, 0.0f);
    w.tangent = float3(1.0f, 0.0f, 0.0f);
    w.binormal = float3(0.0f, 0.0f, 1.0f);

    float freq = 0.6f * 0.005f;
    float speed = 2.0f;
    float iter = 0.0f;
    float weight = 1.0f;

    [loop] for (int i = 0; i < iterations; i++)
    {
        if (freq * minLength > 2.0f)
            continue;

        float2 dir = float2(cos(iter), sin(iter));
        float res = gerWave(w, dir, weight * amplitude / max(wsum, 0.0001f), pos.xz, speed * waveSpeed, freq);

        pos.xz += res * weight * dir * dragMult;

        iter += 12.0f;
        weight *= 0.8f;
        freq *= 1.18f;
        speed *= 1.07f;
    }

    w.normal = normalize(cross(w.binormal, w.tangent));
    return w;
}
#endif
VS_OUTPUT VSMain( VS_INPUT Input )
{
	VS_OUTPUT Output;
	
	float3 positionWorld = Input.vPosition;
	float2 texAniMap = Input.vTex2 * M_TotalTime;
	texAniMap -= floor( texAniMap );
    
    float3 finalNormalWS = Input.vNormal;
#if SHD_WATERANI
    const float waveMaxAmplitude = Input.vDiffuse.z;
    if (waveMaxAmplitude > 0 && M_WaterWaveTime > 0.0f)
    {
        float viewDist = length(mul(float4(positionWorld, 1), frame.M_View));
        Wave w = wave(positionWorld, 0.0f, Input.vDiffuse.w * 25.5f, waveMaxAmplitude * 1275.0f, viewDist);
        positionWorld += w.offset;
        finalNormalWS = w.normal;
    }
#endif
	Output.vPosition = mul( float4(positionWorld,1), frame.M_ViewProj);
	Output.vTexcoord = Input.vTex1 + texAniMap;
	Output.vDiffuse  = Input.vDiffuse;
    Output.vNormalWS = finalNormalWS;
	Output.vWorldPosition = positionWorld;
	Output.vTexcoord2.x = mul(float4(positionWorld,1), frame.M_View).z;
	Output.vTexcoord2.y = length(mul(float4(positionWorld,1), frame.M_View));
	
	return Output;
}

