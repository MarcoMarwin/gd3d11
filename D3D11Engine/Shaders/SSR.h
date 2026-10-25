#ifndef GD3D11_SHARED_SSR_CORE_INCLUDED
#define GD3D11_SHARED_SSR_CORE_INCLUDED

struct SSRTraceResult {
    float hit;
    float2 hitUV;
    float confidence;
    float2 edgeHitUV;
    float edgeOcclusionWeight;
};

float SSRCore_CalculateEdgeFade(float2 uv, float edgeWidth) {
    float2 edge = smoothstep(0.0f, edgeWidth, uv) * smoothstep(0.0f, edgeWidth, 1.0f - uv);
    return edge.x * edge.y;
}

bool SSRCore_ProjectWorldToUV(float3 positionWS, float4x4 viewProj, out float2 uv, out float clipW) {
    float4 projected = mul(float4(positionWS, 1.0f), viewProj);
    clipW = projected.w;
    if (projected.w <= 0.0f) {
        uv = float2(0.0f, 0.0f);
        return false;
    }
    projected.xyz /= projected.w;
    uv = projected.xy * float2(0.5f, -0.5f) + 0.5f;
    if (projected.z < 0.0f || projected.z > 1.0f) return false;
    return true;
}

float SSRCore_LoadSceneZ(Texture2D depthTexture, float2 uv, float2 viewportSize, float projectionZ, float projectionW) {
    int2 maxPixel = int2(viewportSize) - int2(1, 1);
    int2 pixel = clamp(int2(uv * viewportSize), int2(0, 0), maxPixel);
    float rawDepth = depthTexture.Load(int3(pixel, 0)).r;
    if (rawDepth <= 1e-7f) return 0.0f;
    float denominator = rawDepth - projectionW;
    if (abs(denominator) <= 1e-7f) return 0.0f;
    return projectionZ / denominator;
}

SSRTraceResult SSRCore_MissResult() {
    SSRTraceResult result;
    result.hit = 0.0f;
    result.hitUV = float2(0.0f, 0.0f);
    result.confidence = 0.0f;
    result.edgeHitUV = float2(0.0f, 0.0f);
    result.edgeOcclusionWeight = 0.0f;
    return result;
}

float SSRCore_InterleavedGradientNoise(float2 screenPos) {
    float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(screenPos, magic.xy)));
}

SSRTraceResult SSRCore_TraceWorldRay(
    Texture2D depthTexture,
    float3 originWS, float3 directionWS,
    float4x4 viewProj, float2 viewportSize,
    float projectionZ, float projectionW,
    float maxDistance, int maxSteps, int refineSteps,
    float startBias, float thickness, float edgeFadeWidth,
    float jitterStrength = 0.0f,
    bool quadraticSteps = false)
{
    SSRTraceResult result = SSRCore_MissResult();
    float3 rayDirection = normalize(directionWS);
    float stepLength = maxDistance / max((float)maxSteps, 1.0f);

    float startOffset = startBias;
    if (jitterStrength > 0.001f) {
        float3 seedPosition = originWS + rayDirection * startBias;
        float2 seedUV;
        float seedClipW;
        if (!SSRCore_ProjectWorldToUV(seedPosition, viewProj, seedUV, seedClipW)) return result;
        if (any(seedUV < 0.0f) || any(seedUV > 1.0f)) return result;

        float jitter = SSRCore_InterleavedGradientNoise(seedUV * viewportSize);
        startOffset += jitter * (stepLength * 0.95f) * saturate(jitterStrength);
    }

    float3 previousPosition = originWS + rayDirection * startOffset;
    float2 previousUV;
    float previousClipW;
    if (!SSRCore_ProjectWorldToUV(previousPosition, viewProj, previousUV, previousClipW)) return result;
    if (any(previousUV < 0.0f) || any(previousUV > 1.0f)) return result;

    float previousSceneZ = SSRCore_LoadSceneZ(depthTexture, previousUV, viewportSize, projectionZ, projectionW);
    float previousDelta = previousSceneZ > 0.0f ? previousClipW - previousSceneZ : -1.0f;
    float travelled = startOffset;
    float stepThickness = max(thickness, stepLength * 0.85f);

    if (previousSceneZ > 0.0f && previousDelta >= 0.0f) {
        if (previousDelta < stepThickness) {
            result.edgeHitUV = previousUV;
            result.edgeOcclusionWeight = 1.0f;
            if (previousDelta < thickness) {
                result.hit = 1.0f;
                result.hitUV = previousUV;
                result.confidence = 1.0f;
                return result;
            }
        } else {
            previousDelta = -1.0f;
        }
    }

    [loop]
    for (int stepIndex = 0; stepIndex < maxSteps; ++stepIndex) {
        float s = (float)(stepIndex + 1) / max((float)maxSteps, 1.0f);
        float nextTravelled = quadraticSteps
            ? (startOffset + maxDistance * s * s)
            : (travelled + stepLength);
        float currentStepSize = nextTravelled - travelled;
        float3 currentPosition = originWS + rayDirection * nextTravelled;
        travelled = nextTravelled;
        stepThickness = max(thickness, currentStepSize * 0.85f);
        float2 currentUV;
        float currentClipW;
        if (!SSRCore_ProjectWorldToUV(currentPosition, viewProj, currentUV, currentClipW)) return result;
        if (any(currentUV < 0.0f) || any(currentUV > 1.0f)) return result;

        float screenEdgeWeight = SSRCore_CalculateEdgeFade(currentUV, edgeFadeWidth);
        float currentSceneZ = SSRCore_LoadSceneZ(depthTexture, currentUV, viewportSize, projectionZ, projectionW);
        if (currentSceneZ <= 1e-7f) {
            previousPosition = currentPosition;
            previousDelta = -1.0f;
            previousSceneZ = 0.0f;
            previousClipW = currentClipW;
            continue;
        }

        float minSegmentZ = min(previousClipW, currentClipW);
        if (currentSceneZ < minSegmentZ - stepThickness) {
            // Foreground silhouette (e.g. thin ropes, player hands, railing close to camera):
            // Ray is far behind this object in 3D space, so do not let it block ray marching or set occlusion.
            previousPosition = currentPosition;
            previousClipW = currentClipW;
            continue;
        }

        float currentDelta = currentClipW - currentSceneZ;
        if (previousDelta < 0.0f && currentDelta >= 0.0f) {
            float3 refinementLow = previousPosition;
            float3 refinementHigh = currentPosition;
            float2 refinedUV = currentUV;
            float refinedGap = currentDelta;

                [unroll]
                for (int refinementStep = 0; refinementStep < refineSteps; ++refinementStep) {
                    float3 refinementPosition = (refinementLow + refinementHigh) * 0.5f;
                    float2 refinementUV;
                    float refinementClipW;
                    if (!SSRCore_ProjectWorldToUV(refinementPosition, viewProj, refinementUV, refinementClipW)) {
                        refinementHigh = refinementPosition;
                        continue;
                    }
                    if (any(refinementUV < 0.0f) || any(refinementUV > 1.0f)) {
                        refinementHigh = refinementPosition;
                        continue;
                    }
                    float refinementSceneZ = SSRCore_LoadSceneZ(depthTexture, refinementUV, viewportSize, projectionZ, projectionW);
                    if (refinementSceneZ <= 1e-7f) {
                        refinementLow = refinementPosition;
                        continue;
                    }
                    float refinementGap = refinementClipW - refinementSceneZ;
                    if (refinementGap >= 0.0f) {
                        refinementHigh = refinementPosition;
                        refinedUV = refinementUV;
                        refinedGap = refinementGap;
                    } else {
                        refinementLow = refinementPosition;
                    }
                }

            float hitThreshold = max(thickness, currentStepSize * 0.35f);
            if (refinedGap < hitThreshold) {
                float edgeFade = SSRCore_CalculateEdgeFade(refinedUV, edgeFadeWidth);
                float distanceFade = saturate(1.0f - travelled / maxDistance);
                float contactFade = saturate((hitThreshold - refinedGap) / max(hitThreshold * 0.40f, 1.0f));
                contactFade = smoothstep(0.0f, 1.0f, contactFade);
                result.hit = 1.0f;
                result.hitUV = refinedUV;
                result.confidence = saturate(edgeFade * distanceFade * contactFade);
                return result;
            }
            if (result.edgeOcclusionWeight <= 0.001f && previousSceneZ > 1e-7f) {
                result.edgeHitUV = refinedUV;
                result.edgeOcclusionWeight = screenEdgeWeight * saturate(1.0f - travelled / maxDistance);
                break;
            }
        }
        previousPosition = currentPosition;
        previousDelta = currentDelta;
        previousSceneZ = currentSceneZ;
        previousClipW = currentClipW;
    }
    return result;
}

SSRTraceResult SSRCore_TraceWorldRayEx(
    Texture2D depthTexture,
    Texture2D materialTexture,
    float3 originWS, float3 directionWS,
    float4x4 viewProj, float2 viewportSize,
    float projectionZ, float projectionW,
    float maxDistance, int maxSteps, int refineSteps,
    float startBias, float thickness, float edgeFadeWidth,
    float jitterStrength = 0.0f,
    bool quadraticSteps = false)
{
    SSRTraceResult result = SSRCore_MissResult();
    float3 rayDirection = normalize(directionWS);
    float stepLength = maxDistance / max((float)maxSteps, 1.0f);

    float startOffset = startBias;
    if (jitterStrength > 0.001f) {
        float3 seedPosition = originWS + rayDirection * startBias;
        float2 seedUV;
        float seedClipW;
        if (!SSRCore_ProjectWorldToUV(seedPosition, viewProj, seedUV, seedClipW)) return result;
        if (any(seedUV < 0.0f) || any(seedUV > 1.0f)) return result;

        float jitter = SSRCore_InterleavedGradientNoise(seedUV * viewportSize);
        startOffset += jitter * (stepLength * 0.95f) * saturate(jitterStrength);
    }

    float3 previousPosition = originWS + rayDirection * startOffset;
    float2 previousUV;
    float previousClipW;
    if (!SSRCore_ProjectWorldToUV(previousPosition, viewProj, previousUV, previousClipW)) return result;
    if (any(previousUV < 0.0f) || any(previousUV > 1.0f)) return result;

    float previousSceneZ = SSRCore_LoadSceneZ(depthTexture, previousUV, viewportSize, projectionZ, projectionW);
    float previousDelta = previousSceneZ > 0.0f ? previousClipW - previousSceneZ : -1.0f;
    float travelled = startOffset;
    float stepThickness = max(thickness, stepLength * 0.85f);

    int2 maxPixel = int2(viewportSize) - int2(1, 1);

    if (previousSceneZ > 0.0f && previousDelta >= 0.0f) {
        int2 prevPixel = clamp(int2(previousUV * viewportSize), int2(0, 0), maxPixel);
        bool isPrevActor = materialTexture.Load(int3(prevPixel, 0)).w < 0.0f;
        if (!isPrevActor && previousDelta < stepThickness) {
            result.edgeHitUV = previousUV;
            result.edgeOcclusionWeight = 1.0f;
            if (previousDelta < thickness) {
                result.hit = 1.0f;
                result.hitUV = previousUV;
                result.confidence = 1.0f;
                return result;
            }
        } else {
            previousDelta = -1.0f;
        }
    }

    [loop]
    for (int stepIndex = 0; stepIndex < maxSteps; ++stepIndex) {
        float s = (float)(stepIndex + 1) / max((float)maxSteps, 1.0f);
        float nextTravelled = quadraticSteps
            ? (startOffset + maxDistance * s * s)
            : (travelled + stepLength);
        float currentStepSize = nextTravelled - travelled;
        float3 currentPosition = originWS + rayDirection * nextTravelled;
        travelled = nextTravelled;
        stepThickness = max(thickness, currentStepSize * 0.85f);
        float2 currentUV;
        float currentClipW;
        if (!SSRCore_ProjectWorldToUV(currentPosition, viewProj, currentUV, currentClipW)) return result;
        if (any(currentUV < 0.0f) || any(currentUV > 1.0f)) return result;

        float screenEdgeWeight = SSRCore_CalculateEdgeFade(currentUV, edgeFadeWidth);
        float currentSceneZ = SSRCore_LoadSceneZ(depthTexture, currentUV, viewportSize, projectionZ, projectionW);
        if (currentSceneZ <= 1e-7f) {
            previousPosition = currentPosition;
            previousDelta = -1.0f;
            previousSceneZ = 0.0f;
            previousClipW = currentClipW;
            continue;
        }

        // Test if the current pixel belongs to a dynamic actor (hero / NPC) in the foreground
        int2 actorPixel = clamp(int2(currentUV * viewportSize), int2(0, 0), maxPixel);
        bool isActorPixel = materialTexture.Load(int3(actorPixel, 0)).w < 0.0f;

        float minSegmentZ = min(previousClipW, currentClipW);
        if (isActorPixel && currentSceneZ < minSegmentZ) {
            // Foreground dynamic actor: the ray is behind or passing the character in 3D,
            // so do not falsely hit the camera-facing silhouette or create phantom reflections.
            previousPosition = currentPosition;
            previousClipW = currentClipW;
            continue;
        }

        if (currentSceneZ < minSegmentZ - stepThickness) {
            // Foreground silhouette (e.g. thin ropes, player hands, railing close to camera):
            // Ray is far behind this object in 3D space, so do not let it block ray marching or set occlusion.
            previousPosition = currentPosition;
            previousClipW = currentClipW;
            continue;
        }

        float currentDelta = currentClipW - currentSceneZ;
        if (previousDelta < 0.0f && currentDelta >= 0.0f) {
            float3 refinementLow = previousPosition;
            float3 refinementHigh = currentPosition;
            float2 refinedUV = currentUV;
            float refinedGap = currentDelta;

            [unroll]
            for (int refinementStep = 0; refinementStep < refineSteps; ++refinementStep) {
                float3 refinementPosition = (refinementLow + refinementHigh) * 0.5f;
                float2 refinementUV;
                float refinementClipW;
                if (!SSRCore_ProjectWorldToUV(refinementPosition, viewProj, refinementUV, refinementClipW)) {
                    refinementHigh = refinementPosition;
                    continue;
                }
                if (any(refinementUV < 0.0f) || any(refinementUV > 1.0f)) {
                    refinementHigh = refinementPosition;
                    continue;
                }
                float refinementSceneZ = SSRCore_LoadSceneZ(depthTexture, refinementUV, viewportSize, projectionZ, projectionW);
                if (refinementSceneZ <= 1e-7f) {
                    refinementLow = refinementPosition;
                    continue;
                }
                float refinementGap = refinementClipW - refinementSceneZ;
                if (refinementGap >= 0.0f) {
                    refinementHigh = refinementPosition;
                    refinedUV = refinementUV;
                    refinedGap = refinementGap;
                } else {
                    refinementLow = refinementPosition;
                }
            }

            float hitThreshold = max(thickness, currentStepSize * 0.35f);
            if (refinedGap < hitThreshold) {
                int2 refinedPixel = clamp(int2(refinedUV * viewportSize), int2(0, 0), maxPixel);
                if (materialTexture.Load(int3(refinedPixel, 0)).w < 0.0f) {
                    // Refined hit landed on an actor silhouette: discard false hit
                    result.hit = 0.0f;
                    result.confidence = 0.0f;
                    return result;
                }

                float edgeFade = SSRCore_CalculateEdgeFade(refinedUV, edgeFadeWidth);
                float distanceFade = saturate(1.0f - travelled / maxDistance);
                float contactFade = saturate((hitThreshold - refinedGap) / max(hitThreshold * 0.40f, 1.0f));
                contactFade = smoothstep(0.0f, 1.0f, contactFade);
                result.hit = 1.0f;
                result.hitUV = refinedUV;
                result.confidence = saturate(edgeFade * distanceFade * contactFade);
                return result;
            }
            if (result.edgeOcclusionWeight <= 0.001f && previousSceneZ > 1e-7f) {
                result.edgeHitUV = refinedUV;
                result.edgeOcclusionWeight = screenEdgeWeight * saturate(1.0f - travelled / maxDistance);
                break;
            }
        }
        previousPosition = currentPosition;
        previousDelta = currentDelta;
        previousSceneZ = currentSceneZ;
        previousClipW = currentClipW;
    }
    return result;
}

#endif