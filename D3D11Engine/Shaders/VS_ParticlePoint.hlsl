//--------------------------------------------------------------------------------------
// Simple vertex shader
//--------------------------------------------------------------------------------------
#include "Globals_VS_ExConstants.h"

cbuffer Matrices_PerFrame : register( b0 )
{
	VS_ExConstantBuffer_PerFrame frame;
};

cbuffer ParticleGSInfo : register( b2 )
{
    float3 CameraPosition;
    float PGS_RainFxWeight;
    float PGS_RainHeight;
    float PGS_Pad;
    float2 PGS_RainScale;
};

//--------------------------------------------------------------------------------------
// Input / Output structures
//--------------------------------------------------------------------------------------
struct VS_INPUT
{
    uint vertexID : SV_VertexID;
	float3 vPosition : POSITION;
	float4 vDiffuse : DIFFUSE;
    float3 vSize : SIZE;
    unsigned int type : TYPE;
    float3 vVelocity : VELOCITY;
    float vParticleLightingScale : LIGHTINGSCALE;
};

struct VS_OUTPUT
{
    float2 vTexcoord : TEXCOORD0;
    float2 vTexcoord2 : TEXCOORD1;
    float4 vDiffuse : TEXCOORD2;
    float3 vNormalVS : TEXCOORD4;
    float3 vViewPosition : TEXCOORD5;
	float4 vCurrClipPos     : TEXCOORD6;
	float4 vPrevClipPos     : TEXCOORD7;
    float vParticleLightingScale : TEXCOORD8;
    float4 vPosition : SV_POSITION;
};

//--------------------------------------------------------------------------------------
// Vertex Shader
//--------------------------------------------------------------------------------------

static const float tu[4] = { 0.0, 1.0, 0.0, 1.0 };
static const float tv[4] = { 1.0, 1.0, 0.0, 0.0 };

static const float vr[4] = { -1.0,  1.0, -1.0, 1.0 };
static const float vu[4] = { -1.0, -1.0,  1.0, 1.0 };

VS_OUTPUT VSMain( VS_INPUT Input )
{
    float3 planeNormal = Input.vPosition - CameraPosition;
    planeNormal = normalize(-planeNormal);
    
    float3 position = Input.vPosition;
    float3 upVector;
    float3 rightVector;
    
    int visIsQuadPoly = int(step(10.0, float(Input.type)));
    int visOrientation = Input.type - (10 * visIsQuadPoly);
    const bool isSolidFlakeParticle = abs(Input.vParticleLightingScale - 4.0f) < 0.5f;
    if (isSolidFlakeParticle)
    {
        visOrientation = 0;
    }
    float sizeScale = 1.0;
    float3 camRightWS = normalize(mul(float4(1.0f, 0.0f, 0.0f, 0.0f), frame.M_InvView).xyz);
    if (visOrientation == 2)
    {
        rightVector = Input.vSize;
        upVector = Input.vVelocity;
    }
    else if (visOrientation == 3)
    {
        float velSq = dot(Input.vVelocity, Input.vVelocity);
        if (velSq > 1.0e-16f)
        {
            float3 velYPos = normalize(Input.vVelocity);
            float3 velXPos = cross(planeNormal, velYPos);
            float lenSqX = dot(velXPos, velXPos);
            velXPos = lenSqX > 1.0e-12f ? normalize(velXPos) : camRightWS;

            rightVector = velXPos * Input.vSize.x * sizeScale;
            upVector = velYPos * Input.vSize.y * sizeScale;
        }
        else
        {
            rightVector = float3(0.0f, 0.0f, 0.0f);
            upVector = float3(0.0f, 0.0f, 0.0f);
        }
    }
    else if (visOrientation == 1)
    {
        float velSq = dot(Input.vVelocity, Input.vVelocity);
        if (velSq > 1.0e-16f)
        {
            float3 velYPos = normalize(Input.vVelocity);
            float3 velXPos = cross(planeNormal, velYPos);
            float lenSqX = dot(velXPos, velXPos);
            velXPos = lenSqX > 1.0e-12f ? normalize(velXPos) : camRightWS;
            velYPos = normalize(cross(planeNormal, velXPos));

            rightVector = velXPos * Input.vSize.x * sizeScale;
            upVector = velYPos * Input.vSize.y * sizeScale;
        }
        else
        {
            rightVector = float3(0.0f, 0.0f, 0.0f);
            upVector = float3(0.0f, 0.0f, 0.0f);
        }
    }
    else
    {
        upVector = float3(0.0f, 1.0f, 0.0f);
        float3 right = cross(planeNormal, upVector);
        float lenSqRight = dot(right, right);
        rightVector = lenSqRight > 1.0e-12f ? normalize(right) : camRightWS;
        upVector = normalize(cross(planeNormal, rightVector));
        
        rightVector = rightVector * Input.vSize.x * sizeScale;
        upVector = upVector * Input.vSize.y * sizeScale;
    }
    
    position += rightVector * vr[Input.vertexID];
    position += upVector * vu[Input.vertexID];
    
    VS_OUTPUT Output = (VS_OUTPUT)0;
    Output.vPosition = mul(float4(position, 1.0f), frame.M_ViewProj);
    Output.vViewPosition = mul(float4(position, 1.0f), frame.M_View).xyz;
    Output.vDiffuse = float4(Input.vDiffuse.rgb, pow(Input.vDiffuse.a, 2.2f));
    float2 baseTexcoord = float2(tu[Input.vertexID], tv[Input.vertexID]);
    Output.vTexcoord = baseTexcoord;
    Output.vNormalVS = position;
    Output.vTexcoord2 = baseTexcoord;
    Output.vParticleLightingScale = Input.vParticleLightingScale;
	return Output;
}
