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

    [loop]
    for (int stepIndex = 0; stepIndex < maxSteps; ++stepIndex) {
        float3 currentPosition = previousPosition + rayDirection * stepLength;
        travelled += stepLength;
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

// Hierarchical-Z Raymarching structures and definitions
static const int SSR_TRACE_UNKNOWN   = 0;
static const int SSR_TRACE_GEOMETRY  = 1;
static const int SSR_TRACE_OCCLUDED  = 2;
static const int SSR_TRACE_MISS      = 3;
static const int SSR_TRACE_OFFSCREEN = 4;
static const int SSR_TRACE_SKY       = 5;

struct SSRHierarchicalTraceResult {
    float hit;
    float2 hitUV;
    float confidence;
    float offscreenWeight;
    int status;
    float2 blockerUV;
    float blockerValid;
};

inline bool SSRCore_ClipPlane(float p0, float p1, inout float t) {
    float d = p0 - p1;
    if (abs(d) < 1e-7f) return p0 >= 0.0f;
    float hit = p0 / d;
    if (d > 0.0f) {
        if (hit < t) t = max(0.0f, hit);
        return true;
    }
    return hit <= 0.0f;
}

SSRHierarchicalTraceResult SSRCore_TraceHierarchicalRay(
    Texture2D<float> depthHierarchy,
    Texture2D depthTexture,
    float3 originWS, float3 directionWS,
    float4x4 viewProj, float2 viewportSize,
    float projectionZ, float projectionW,
    int workBudget, float startBias, float thickness, float edgeFadeWidth)
{
    SSRHierarchicalTraceResult result;
    result.hit = 0.0f;
    result.hitUV = float2(0.0f, 0.0f);
    result.confidence = 0.0f;
    result.offscreenWeight = 0.0f;
    result.status = SSR_TRACE_UNKNOWN;
    result.blockerUV = float2(0.0f, 0.0f);
    result.blockerValid = 0.0f;

    uint hierarchyWidth = 0, hierarchyHeight = 0, mipCount = 0;
    depthHierarchy.GetDimensions(0, hierarchyWidth, hierarchyHeight, mipCount);
    if (hierarchyWidth == 0 || hierarchyHeight == 0 || mipCount == 0 || workBudget <= 0)
        return result;

    float3 direction = normalize(directionWS);
    float4 h0 = mul(float4(originWS + direction * startBias, 1.0f), viewProj);
    float4 hd = mul(float4(direction, 0.0f), viewProj);
    if (h0.w <= 1e-4f || h0.z < 0.0f || h0.z > h0.w) return result;

    float rayLength = 1e7f;
    if (hd.z < -1e-8f) rayLength = min(rayLength, h0.z / -hd.z);
    if (hd.w - hd.z < -1e-8f)
        rayLength = min(rayLength, (h0.w - h0.z) / -(hd.w - hd.z));
    if (hd.w < -1e-8f) rayLength = min(rayLength, (h0.w - 1e-4f) / -hd.w);
    if (rayLength <= 1e-4f) return result;

    float4 h1 = h0 + hd * rayLength;
    float endT = 1.0f;
    if (!SSRCore_ClipPlane(h0.w - 1e-4f, h1.w - 1e-4f, endT)
        || !SSRCore_ClipPlane(h0.z, h1.z, endT)
        || !SSRCore_ClipPlane(h0.w - h0.z, h1.w - h1.z, endT)) return result;

    h1 = lerp(h0, h1, endT);
    if (h1.w <= 0.0f) return result;

    float k0 = rcp(h0.w), k1 = rcp(h1.w);
    float2 p0 = (h0.xy * k0 * float2(0.5f, -0.5f) + 0.5f) * viewportSize;
    float2 p1 = (h1.xy * k1 * float2(0.5f, -0.5f) + 0.5f) * viewportSize;
    if (any(p0 < 0.0f) || any(p0 >= viewportSize)) return result;

    float2 delta = p1 - p0;
    float z0 = h0.z * k0, z1 = h1.z * k1;
    float exitT = 1.0f;
    if (delta.x > 1e-6f) exitT = min(exitT, (viewportSize.x - p0.x) / delta.x);
    else if (delta.x < -1e-6f) exitT = min(exitT, -p0.x / delta.x);
    if (delta.y > 1e-6f) exitT = min(exitT, (viewportSize.y - p0.y) / delta.y);
    else if (delta.y < -1e-6f) exitT = min(exitT, -p0.y / delta.y);
    exitT = saturate(exitT);

    bool exitsScreen = any(p1 < 0.0f) || any(p1 >= viewportSize);
    float2 outsidePixels = max(max(-p1, p1 - viewportSize), 0.0f);
    float borderWidth = max(8.0f, min(viewportSize.x, viewportSize.y) * edgeFadeWidth);
    float borderWeight = smoothstep(0.0f, borderWidth, max(outsidePixels.x, outsidePixels.y));

    int maxMip = int(mipCount) - 1;
    int mip = min(5, maxMip);
    float t = 0.0f;

    [loop]
    for (int work = 0; work < workBudget; ++work)
    {
        float cellSize = exp2(float(mip));
        float2 position = p0 + delta * t;
        float2 grid = position / cellSize;
        int2 cell = int2(floor(grid));
        float boundaryTolerance = max(1e-6f,
            max(0.001f, max(viewportSize.x, viewportSize.y) * 2e-7f) / cellSize);
        if (abs(delta.x) > 1e-6f && abs(grid.x - round(grid.x)) < boundaryTolerance)
            cell.x = int(round(grid.x)) - (delta.x < 0.0f ? 1 : 0);
        if (abs(delta.y) > 1e-6f && abs(grid.y - round(grid.y)) < boundaryTolerance)
            cell.y = int(round(grid.y)) - (delta.y < 0.0f ? 1 : 0);

        int2 mipSize = max(int2(hierarchyWidth, hierarchyHeight) >> mip, int2(1, 1));
        if (any(cell < 0) || any(cell >= mipSize)) return result;

        float2 boundary = (float2(cell) + float2(delta.x >= 0.0f ? 1.0f : 0.0f,
            delta.y >= 0.0f ? 1.0f : 0.0f)) * cellSize;
        float tx = abs(delta.x) > 1e-6f ? (boundary.x - p0.x) / delta.x : 1e20f;
        float ty = abs(delta.y) > 1e-6f ? (boundary.y - p0.y) / delta.y : 1e20f;
        float nextT = min(exitT, min(tx, ty));
        if (nextT <= t) return result;

        float nearestDepth = depthHierarchy.Load(int3(cell, mip));
        float raw0 = lerp(z0, z1, t);
        float raw1 = lerp(z0, z1, nextT);
        bool empty = nearestDepth <= 1e-7f;
        bool inFront = min(raw0, raw1) > nearestDepth + 1e-7f;

        if (!empty && !inFront && mip > 0)
        {
            --mip;
            continue;
        }

        if (!empty && !inFront)
        {
            float denominator = nearestDepth - projectionW;
            if (abs(denominator) <= 1e-10f) return result;
            float sceneZ = projectionZ / denominator;
            float rayZ0 = rcp(lerp(k0, k1, t));
            float rayZ1 = rcp(lerp(k0, k1, nextT));
            if (sceneZ <= 0.0f) return result;
            float rayMin = min(rayZ0, rayZ1), rayMax = max(rayZ0, rayZ1);
            if (rayMin > sceneZ + thickness)
            {
                // Only this mip-0 depth-confirmed occlusion publishes a blocker.
                result.blockerUV = (float2(cell) + 0.5f) / viewportSize;
                result.blockerValid = 1.0f;
                result.status = SSR_TRACE_OCCLUDED;
                return result;
            }
            if (rayMax >= sceneZ && rayMin <= sceneZ + thickness)
            {
                float dk = k1 - k0;
                float hitT = abs(dk) > 1e-12f ? clamp((rcp(sceneZ) - k0) / dk, t, nextT) : t;
                float2 hitPixel = clamp(p0 + delta * hitT, float2(cell) + 0.001f, float2(cell) + 0.999f);
                result.hitUV = hitPixel / viewportSize;
                result.hit = 1.0f;
                result.confidence = SSRCore_CalculateEdgeFade(result.hitUV, edgeFadeWidth);
                result.status = SSR_TRACE_GEOMETRY;
                return result;
            }
        }

        t = nextT;
        if (t >= exitT)
        {
            result.status = SSR_TRACE_MISS;
            if (exitsScreen)
            {
                result.status = SSR_TRACE_OFFSCREEN;
                result.offscreenWeight = borderWeight;
            }
            else
            {
                float2 skyUV = (hd.xy / max(hd.w, 1e-8f)) * float2(0.5f, -0.5f) + 0.5f;
                if (hd.w > 1e-4f && direction.y > 0.0f && all(skyUV >= 0.0f) && all(skyUV < 1.0f))
                {
                    int2 skyPixel = int2(skyUV * viewportSize);
                    if (all(skyPixel == int2(p1)) && depthTexture.Load(int3(skyPixel, 0)).r <= 1e-7f)
                    {
                        result.status = SSR_TRACE_SKY;
                        result.hitUV = (float2(skyPixel) + 0.5f) / viewportSize;
                        result.confidence = SSRCore_CalculateEdgeFade(result.hitUV, edgeFadeWidth);
                    }
                }
            }
            return result;
        }
        mip = min(mip + 1, maxMip);
    }
    return result;
}

#endif