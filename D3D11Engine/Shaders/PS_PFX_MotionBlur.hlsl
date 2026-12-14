#include "DepthReconstruction.h"
#include "SSR.h"

cbuffer MotionBlurConstantBuffer : register(b0)
{
    float4x4 MB_InvViewProj;
    float4x4 MB_PrevViewProj;
    float3 MB_CameraPosition;
    float MB_Intensity;

    float3 MB_HeroPosition;
    float MB_CameraMode; // 0 = 3rd-person, 1 = 1st-person, 2 = freecam

    float2 MB_Resolution;
    float2 MB_InvResolution;

    float MB_MaxBlurRadius;
    float3 MB_CameraDisplacement;
};

SamplerState SS_Linear : register(s0);
SamplerState SS_Point  : register(s1);

Texture2D TX_Scene : register(t0);
Texture2D TX_Depth : register(t1);

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay   : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float2 CalculatePixelVelocity(float2 uv, float depth, out float3 wsPos)
{
    // Reconstruct current clip position
    // Note: Reversed-Z (1.0 = near, 0.0 = far/sky)
    if (depth <= 1e-7f)
    {
        // Sky: treat as pure direction (w = 0) so only rotation applies
        // In 1st-person (MB_CameraMode == 1.0f), rotation blur is eliminated and
        // distant sky at infinity has zero translational parallax:
        if (MB_CameraMode > 0.5f && MB_CameraMode < 1.5f)
        {
            wsPos = float3(0.0f, 0.0f, 0.0f);
            return float2(0.0f, 0.0f);
        }

        float4 clip = float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, 0.0f, 1.0f);
        float4 worldDir = mul(clip, MB_InvViewProj);
        wsPos = worldDir.xyz;
        float4 prevClip = mul(worldDir, MB_PrevViewProj);
        if (abs(prevClip.w) < 1e-7f)
            return float2(0.0f, 0.0f);

        float2 prevNDC = prevClip.xy / prevClip.w;
        float2 prevUV = float2(prevNDC.x * 0.5f + 0.5f, 1.0f - (prevNDC.y * 0.5f + 0.5f));
        return (prevUV - uv);
    }
    else
    {
        float4 clip = float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, depth, 1.0f);
        float4 world = mul(clip, MB_InvViewProj);
        if (abs(world.w) < 1e-7f)
        {
            wsPos = float3(0.0f, 0.0f, 0.0f);
            return float2(0.0f, 0.0f);
        }

        wsPos = world.xyz / world.w;

        // In 1st-person (MB_CameraMode == 1.0f):
        // Pure translational velocity blur: add camera displacement in world space
        // and project with the current frame view-projection matrix (MB_PrevViewProj == currentViewProj).
        // If standing still (MB_CameraDisplacement == 0), velocity is mathematically 0.0.
        float3 reprojectPos = wsPos;
        if (MB_CameraMode > 0.5f && MB_CameraMode < 1.5f)
        {
            if (length(MB_CameraDisplacement) < 0.25f)
            {
                return float2(0.0f, 0.0f);
            }
            reprojectPos += MB_CameraDisplacement;
        }

        float4 prevClip = mul(float4(reprojectPos, 1.0f), MB_PrevViewProj);
        if (abs(prevClip.w) < 1e-7f)
            return float2(0.0f, 0.0f);

        float2 prevNDC = prevClip.xy / prevClip.w;
        float2 prevUV = float2(prevNDC.x * 0.5f + 0.5f, 1.0f - (prevNDC.y * 0.5f + 0.5f));
        return (prevUV - uv);
    }
}

float4 PSMain(PS_INPUT input) : SV_TARGET
{
    float2 uv = input.vTexcoord;
    int2 pixelCoord = int2(input.vPosition.xy);

    float3 centerScene = TX_Scene.Load(int3(pixelCoord, 0)).rgb;

    // Camera Mode 2: Freecam (MARVIN F6 / detached camera):
    // Completely disable motion blur for crystal-clear navigation, debugging and screenshots:
    if (MB_CameraMode >= 1.5f)
    {
        return float4(centerScene, 1.0f);
    }

    // Camera Mode 1: First-Person standing still check (early out):
    // If camera displacement is zero or below 2.5 mm threshold (standing still or looking around with mouse),
    // immediately return crisp unblurred center scene (0% blur):
    if (MB_CameraMode > 0.5f && length(MB_CameraDisplacement) < 0.25f)
    {
        return float4(centerScene, 1.0f);
    }

    float centerDepth = TX_Depth.Load(int3(pixelCoord, 0)).r;

    float3 wsPos = float3(0.0f, 0.0f, 0.0f);
    float2 velocityUV = CalculatePixelVelocity(uv, centerDepth, wsPos);

    // Convert UV velocity to pixel displacement, scaled by intensity:
    float2 pixelVel = velocityUV * MB_Resolution * MB_Intensity;

    // Camera Mode 1: First-Person / Close Aiming:
    // Screen center / reticle is kept crystal clear (0% blur at center, smoothstep up to 100% in periphery)
    // so crosshairs and focus targets remain perfectly sharp while ground and walls streak dynamically:
    if (MB_CameraMode > 0.5f)
    {
        float centerAimDist = length((uv - 0.5f) * 2.0f);
        pixelVel *= smoothstep(0.15f, 0.75f, centerAimDist);
    }
    else
    {
        // Peripheral radial falloff: soften motion blur towards the screen center
        // while preserving full dynamic velocity at the screen edges (foveal focus)
        float2 normOffset = (uv - 0.5f) * 2.0f;
        float radialDist = length(normOffset);
        float radialFactor = lerp(0.25f, 1.0f, smoothstep(0.2f, 1.0f, radialDist));
        pixelVel *= radialFactor;

        // Automatic 3rd-person hero protection:
        // In 3rd person mode (MB_CameraMode < 0.5f), identify the player character and suppress blur
        if (centerDepth > 1e-7f)
        {
            float horizDist = length(wsPos.xz - MB_HeroPosition.xz);
            float vertDist = abs(wsPos.y - MB_HeroPosition.y);
            if (horizDist < 110.0f && vertDist < 130.0f)
            {
                // Core cylinder (75 cm radius): absolute zero motion blur for crisp hero rendering
                if (horizDist <= 75.0f)
                {
                    pixelVel = float2(0.0f, 0.0f);
                }
                else
                {
                    // Smooth transition zone (75 cm to 110 cm)
                    pixelVel *= smoothstep(75.0f, 110.0f, horizDist);
                }
            }
        }
    }

    float velLength = length(pixelVel);
    // Early out if virtually static:
    if (velLength < 0.5f)
    {
        return float4(centerScene, 1.0f);
    }

    // Clamp maximum blur radius:
    if (velLength > MB_MaxBlurRadius)
    {
        pixelVel = pixelVel * (MB_MaxBlurRadius / velLength);
        velLength = MB_MaxBlurRadius;
    }

    float2 stepUV = pixelVel * MB_InvResolution;

    // 10 samples distributed symmetrically across the shutter window:
    const int NUM_SAMPLES = 10;
    float3 accumColor = centerScene;
    float accumWeight = 1.0f;

    // Subtle interleaved gradient noise to break discrete step banding:
    float jitter = (SSRCore_InterleavedGradientNoise(float2(pixelCoord)) - 0.5f) * 0.5f;

    float heroDist = length(MB_HeroPosition - MB_CameraPosition);
    bool is3rdPerson = (MB_CameraMode < 0.5f);

    [unroll]
    for (int i = 0; i < NUM_SAMPLES; ++i)
    {
        float t = ((float(i) + 0.5f + jitter) / float(NUM_SAMPLES)) - 0.5f;
        float2 sampleUV = uv + stepUV * t;
        if (any(sampleUV < 0.0f) || any(sampleUV > 1.0f))
            continue;

        float sampleDepth = TX_Depth.SampleLevel(SS_Point, sampleUV, 0).r;
        float sampleWeight = 1.0f;

        // Targeted 3rd-person hero exclusion:
        // Background pixels moving behind the hero must not drag hero colors into the blur.
        // We selectively discard only samples that land on the stationary hero's 3D body cylinder.
        // All world objects (lanterns, cranes, roofs, trees, NPCs) blur freely and naturally into each other!
        if (is3rdPerson && sampleDepth > 1e-7f)
        {
            float sampleZ = LinearizeDepthReverseZInfinite(sampleDepth);
            if (abs(sampleZ - heroDist) < 110.0f)
            {
                float4 sClip = float4(sampleUV.x * 2.0f - 1.0f, (1.0f - sampleUV.y) * 2.0f - 1.0f, sampleDepth, 1.0f);
                float4 sWorld = mul(sClip, MB_InvViewProj);
                if (abs(sWorld.w) > 1e-7f)
                {
                    float3 sWsPos = sWorld.xyz / sWorld.w;
                    float sHorizDist = length(sWsPos.xz - MB_HeroPosition.xz);
                    float sVertDist = abs(sWsPos.y - MB_HeroPosition.y);
                    if (sHorizDist <= 80.0f && sVertDist <= 125.0f)
                    {
                        sampleWeight = 0.0f;
                    }
                }
            }
        }

        float3 sColor = TX_Scene.SampleLevel(SS_Linear, sampleUV, 0).rgb;
        accumColor += sColor * sampleWeight;
        accumWeight += sampleWeight;
    }

    float3 finalColor = accumColor / max(accumWeight, 0.001f);
    // Re-dither averaged output for R11G11B10_FLOAT (6/6/5 mantissa bits) so sky gradients stay band-free.
    float3 ditherNoise = float3(
        SSRCore_InterleavedGradientNoise(float2(pixelCoord)),
        SSRCore_InterleavedGradientNoise(float2(pixelCoord) + float2(13.0f, 37.0f)),
        SSRCore_InterleavedGradientNoise(float2(pixelCoord) + float2(41.0f, 19.0f))
    ) * 2.0f - 1.0f;
    float3 valueForExponent = max(finalColor, float3(1.0e-4f, 1.0e-4f, 1.0e-4f));
    float3 quantum = exp2(floor(log2(valueForExponent)) - float3(6.0f, 6.0f, 5.0f));
    finalColor = max(finalColor + ditherNoise * quantum * 0.5f, 0.0f);
    return float4(finalColor, 1.0f);
}
