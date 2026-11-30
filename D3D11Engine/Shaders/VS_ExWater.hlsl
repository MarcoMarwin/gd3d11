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
float AccumulateWaterWaveOffset(inout float3 offset, float2 d, float amplitude, float2 pos, float speed, float frequency, float fade)
{
    float x = dot(d, pos) * frequency + M_WaterWaveTime * 0.001f * speed;
    float s, c;
    sincos(x, s, c);

    // Pure vertical displacement avoids pulling coarse Gothic water triangles & T-junctions apart horizontally.
    offset.y += amplitude * s * fade;
    return amplitude * c * fade;
}

float3 CalculateWaterWaveOffset(float3 pos, float minLength, const float waveSpeed, const float amplitude, float viewDistance)
{
    const float dragMult = 0.48f;

    // Continuous smooth distance fadeout of higher-frequency octaves (eliminates hard 25m/60m LOD seams on large triangles).
    const float highDetailFade = 1.0f - smoothstep(1000.0f, 2500.0f, viewDistance);
    const float midDetailFade  = 1.0f - smoothstep(2500.0f, 5500.0f, viewDistance);

    // Fixed geometric normalization across all 10 octaves (sum_{k=0..9} 0.74^k = 3.65677) so fading octaves never rescales base swells.
    const float invWsum = 1.0f / 3.65677f;

    float3 totalOffset = float3(0.0f, 0.0f, 0.0f);
    float freq = 0.6f * 0.005f;
    float speed = 2.0f;
    float iter = 0.0f;
    float weight = 1.0f;

    [loop] for (int i = 0; i < 10; i++)
    {
        float octaveFade = (i >= 5) ? highDetailFade : ((i >= 2) ? midDetailFade : 1.0f);
        if (octaveFade <= 0.0001f)
            break;

        if (freq * minLength <= 2.0f)
        {
            float2 dir;
            sincos(iter, dir.y, dir.x);
            float res = AccumulateWaterWaveOffset(
                totalOffset,
                dir,
                weight * amplitude * invWsum,
                pos.xz,
                speed * waveSpeed,
                freq,
                octaveFade);

            pos.xz += res * weight * dir * dragMult;
        }

        iter += 12.0f;
        weight *= 0.74f;
        freq *= 1.18f;
        speed *= 1.07f;
    }

    return totalOffset;
}
#endif
VS_OUTPUT VSMain( VS_INPUT Input )
{
	VS_OUTPUT Output;
	
	float3 positionWorld = Input.vPosition;
	float2 texAniMap = Input.vTex2 * M_TotalTime;
	texAniMap -= floor( texAniMap );
    
#if SHD_WATERANI
    const float waveMaxAmplitude = Input.vDiffuse.z;
    if (waveMaxAmplitude > 0.0f && M_WaterWaveTime > 0.0f)
    {
        float viewDist = length(mul(float4(positionWorld, 1.0f), frame.M_View).xyz);
        positionWorld += CalculateWaterWaveOffset(positionWorld, 0.0f, Input.vDiffuse.w * 25.5f, waveMaxAmplitude * 1275.0f, viewDist);
    }
#endif
	Output.vPosition = mul( float4(positionWorld,1), frame.M_ViewProj);
	Output.vTexcoord = Input.vTex1 + texAniMap;
	Output.vDiffuse  = Input.vDiffuse;
	Output.vNormalWS = Input.vNormal;
	Output.vWorldPosition = positionWorld;
	const float3 positionView = mul(float4(positionWorld, 1.0f), frame.M_View).xyz;
	Output.vTexcoord2.x = positionView.z;
	Output.vTexcoord2.y = length(positionView);
	
	return Output;
}

