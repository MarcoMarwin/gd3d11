#ifndef GD3D11_SHARED_SSR_CORE_INCLUDED
#define GD3D11_SHARED_SSR_CORE_INCLUDED

struct SSRTraceResult {
    float hit;
    float2 hitUV;
    float confidence;
    float2 skyUV;
    float skyWeight;
    float2 edgeHitUV;
    float edgeOcclusionWeight;
    float isOffScreen;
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
    result.skyUV = float2(0.0f, 0.0f);
    result.skyWeight = 0.0f;
    result.edgeHitUV = float2(0.0f, 0.0f);
    result.edgeOcclusionWeight = 0.0f;
    result.isOffScreen = 0.0f;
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
    float jitterStrength = 0.0f)
{
    SSRTraceResult result = SSRCore_MissResult();
    float3 rayDirection = normalize(directionWS);
    float stepLength = maxDistance / max((float)maxSteps, 1.0f);

    float startOffset = startBias;
    if (jitterStrength > 0.001f) {
        float3 seedPosition = originWS + rayDirection * startBias;
        float2 seedUV;
        float seedClipW;
        if (!SSRCore_ProjectWorldToUV(seedPosition, viewProj, seedUV, seedClipW)) { result.isOffScreen = 1.0f; return result; }
        if (any(seedUV < 0.0f) || any(seedUV > 1.0f)) { result.isOffScreen = 1.0f; return result; }

        float jitter = SSRCore_InterleavedGradientNoise(seedUV * viewportSize);
        startOffset += jitter * (stepLength * 0.95f) * saturate(jitterStrength);
    }

    float3 previousPosition = originWS + rayDirection * startOffset;
    float2 previousUV;
    float previousClipW;
    if (!SSRCore_ProjectWorldToUV(previousPosition, viewProj, previousUV, previousClipW)) { result.isOffScreen = 1.0f; return result; }
    if (any(previousUV < 0.0f) || any(previousUV > 1.0f)) { result.isOffScreen = 1.0f; return result; }

    float previousSceneZ = SSRCore_LoadSceneZ(depthTexture, previousUV, viewportSize, projectionZ, projectionW);
    float previousDelta = -1.0f;
    float travelled = startOffset;
    float stepThickness = max(thickness, stepLength * 0.85f);

    [loop]
    for (int stepIndex = 0; stepIndex < maxSteps; ++stepIndex) {
        float3 currentPosition = previousPosition + rayDirection * stepLength;
        travelled += stepLength;
        float2 currentUV;
        float currentClipW;
        if (!SSRCore_ProjectWorldToUV(currentPosition, viewProj, currentUV, currentClipW)) {
            if (result.edgeOcclusionWeight <= 0.001f) { result.isOffScreen = 1.0f; }
            return result;
        }
        if (any(currentUV < 0.0f) || any(currentUV > 1.0f)) {
            if (result.edgeOcclusionWeight <= 0.001f) { result.isOffScreen = 1.0f; }
            return result;
        }

        float screenEdgeWeight = SSRCore_CalculateEdgeFade(currentUV, edgeFadeWidth);
        float currentSceneZ = SSRCore_LoadSceneZ(depthTexture, currentUV, viewportSize, projectionZ, projectionW);
        if (currentSceneZ <= 1e-7f) {
            if (result.edgeOcclusionWeight <= 0.001f) {
                result.skyUV = currentUV;
                result.skyWeight = screenEdgeWeight;
            }
            previousPosition = currentPosition;
            previousDelta = -1.0f;
            previousSceneZ = 0.0f;
            previousClipW = currentClipW;
            continue;
        }

        float currentDelta = currentClipW - currentSceneZ;
        if (previousDelta < 0.0f && currentDelta >= 0.0f) {
            float minSegmentZ = min(previousClipW, currentClipW);
            if (currentSceneZ >= minSegmentZ - stepThickness) {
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

                if (refinedGap < thickness) {
                    float edgeFade = SSRCore_CalculateEdgeFade(refinedUV, edgeFadeWidth);
                    float distanceFade = saturate(1.0f - travelled / maxDistance);
                    float contactFade = saturate((thickness - refinedGap) / max(thickness * 0.40f, 1.0f));
                    contactFade = smoothstep(0.0f, 1.0f, contactFade);
                    result.hit = 1.0f;
                    result.hitUV = refinedUV;
                    result.confidence = saturate(edgeFade * distanceFade * contactFade);
                    return result;
                }
            }
            if (result.edgeOcclusionWeight <= 0.001f && previousSceneZ > 1e-7f) {
                result.edgeHitUV = currentUV;
                result.edgeOcclusionWeight = screenEdgeWeight * saturate(1.0f - travelled / maxDistance);
            }
        }
        previousPosition = currentPosition;
        previousDelta = currentDelta;
        previousSceneZ = currentSceneZ;
        previousClipW = currentClipW;
    }
    return result;
}

// Material-aware tracer for WetGroundSSR:
// Detects static geometry occluders (walls, buildings, cliffs) and immediately terminates
// the ray to physically prevent sky or cubemap leaks behind screen geometry.
// For dynamic actors (hero, NPCs), rays continue marching into the open sky.
SSRTraceResult SSRCore_TraceWorldRay(
    Texture2D depthTexture,
    Texture2D materialTexture,
    float3 originWS, float3 directionWS,
    float4x4 viewProj, float2 viewportSize,
    float projectionZ, float projectionW,
    float maxDistance, int maxSteps, int refineSteps,
    float startBias, float thickness, float edgeFadeWidth,
    float jitterStrength = 0.0f)
{
    SSRTraceResult result = SSRCore_MissResult();
    float3 rayDirection = normalize(directionWS);
    float stepLength = maxDistance / max((float)maxSteps, 1.0f);

    float startOffset = startBias;
    if (jitterStrength > 0.001f) {
        float3 seedPosition = originWS + rayDirection * startBias;
        float2 seedUV;
        float seedClipW;
        if (!SSRCore_ProjectWorldToUV(seedPosition, viewProj, seedUV, seedClipW)) { result.isOffScreen = 1.0f; return result; }
        if (any(seedUV < 0.0f) || any(seedUV > 1.0f)) { result.isOffScreen = 1.0f; return result; }

        float jitter = SSRCore_InterleavedGradientNoise(seedUV * viewportSize);
        startOffset += jitter * (stepLength * 0.95f) * saturate(jitterStrength);
    }

    float3 previousPosition = originWS + rayDirection * startOffset;
    float2 previousUV;
    float previousClipW;
    if (!SSRCore_ProjectWorldToUV(previousPosition, viewProj, previousUV, previousClipW)) { result.isOffScreen = 1.0f; return result; }
    if (any(previousUV < 0.0f) || any(previousUV > 1.0f)) { result.isOffScreen = 1.0f; return result; }

    // Start in open space above ground: previousDelta MUST start negative!
    float previousDelta = -1.0f;
    float travelled = startOffset;
    float stepThickness = max(thickness, stepLength * 0.85f);

    [loop]
    for (int stepIndex = 0; stepIndex < maxSteps; ++stepIndex) {
        float3 currentPosition = previousPosition + rayDirection * stepLength;
        travelled += stepLength;
        float2 currentUV;
        float currentClipW;
        if (!SSRCore_ProjectWorldToUV(currentPosition, viewProj, currentUV, currentClipW)) {
            if (result.edgeOcclusionWeight <= 0.001f) { result.isOffScreen = 1.0f; }
            return result;
        }
        if (any(currentUV < 0.0f) || any(currentUV > 1.0f)) {
            if (result.edgeOcclusionWeight <= 0.001f) { result.isOffScreen = 1.0f; }
            return result;
        }

        float screenEdgeWeight = SSRCore_CalculateEdgeFade(currentUV, edgeFadeWidth);
        float currentSceneZ = SSRCore_LoadSceneZ(depthTexture, currentUV, viewportSize, projectionZ, projectionW);
        if (currentSceneZ <= 1e-7f) {
            // Ray reached true sky. If we already had an in-screen static occlusion, sky is blocked!
            if (result.edgeOcclusionWeight <= 0.001f) {
                result.skyUV = currentUV;
                result.skyWeight = screenEdgeWeight;
            }
            previousPosition = currentPosition;
            previousDelta = -1.0f;
            previousClipW = currentClipW;
            continue;
        }

        float currentDelta = currentClipW - currentSceneZ;
        if (previousDelta < 0.0f && currentDelta >= 0.0f) {
            float minSegmentZ = min(previousClipW, currentClipW);
            if (currentSceneZ >= minSegmentZ - stepThickness) {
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

                int2 hitPixel = clamp(int2(refinedUV * viewportSize), int2(0, 0), int2(viewportSize) - 1);
                bool objectHit = materialTexture.Load(int3(hitPixel, 0)).w < 0.0f;
                float effectiveHitThickness = objectHit ? max(thickness, 95.0f) : max(thickness, stepLength * 0.65f);
                if (refinedGap < effectiveHitThickness) {
                    float edgeFade = SSRCore_CalculateEdgeFade(refinedUV, edgeFadeWidth);
                    float distanceFade = saturate(1.0f - travelled / maxDistance);
                    float contactFade = saturate((effectiveHitThickness - refinedGap) / max(effectiveHitThickness * 0.40f, 1.0f));
                    contactFade = smoothstep(0.0f, 1.0f, contactFade);
                    result.hit = 1.0f;
                    result.hitUV = refinedUV;
                    result.confidence = saturate(edgeFade * distanceFade * contactFade);
                    return result;
                }
            }

            // Ray penetrated behind an on-screen object:
            int2 occluderPixel = clamp(int2(currentUV * viewportSize), int2(0, 0), int2(viewportSize) - 1);
            bool isActorOccluder = materialTexture.Load(int3(occluderPixel, 0)).w < 0.0f;
            if (!isActorOccluder) {
                // Statische Geometrieverdeckung (Wand, Haus, Dach, Klippe):
                // Ein Strahl kann nicht durch massive Wände dringen!
                // Nur wenn der Strahl bereits vom Boden abgehoben hat (nicht die Pfütze selbst auf Schritt 0-1 abbrechen):
                if (stepIndex > 1 || travelled > 180.0f) {
                    result.edgeHitUV = currentUV;
                    result.edgeOcclusionWeight = 1.0f;
                    result.isOffScreen = 0.0f;
                    result.skyWeight = 0.0f;
                    return result;
                }
            }
            // Für dynamische Akteure (Held, NPCs) Strahl weiterlaufen lassen,
            // damit der offene Himmel dahinter nicht ausgeschnitten wird:
            previousPosition = currentPosition;
            previousDelta = -1.0f;
            previousClipW = currentClipW;
            continue;
        }
        previousPosition = currentPosition;
        previousDelta = currentDelta;
        previousClipW = currentClipW;
    }
    return result;
}
#endif