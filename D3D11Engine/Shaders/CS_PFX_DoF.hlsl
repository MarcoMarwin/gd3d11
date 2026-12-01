//--------------------------------------------------------------------------------------
// Depth of Field Blur Pass
//--------------------------------------------------------------------------------------

#include "DepthReconstruction.h"

cbuffer DepthOfFieldConstantBuffer : register( b0 )
{
    float DoF_FocusDistance;
    float DoF_FocusRange;
    float DoF_BokehRadius;
    float DoF_MaxBlur;

    float4 DoF_ProjParams;
    float DoF_NearPlane;
    float DoF_FarPlane;
    float DoF_NearBlurDistance;
    float DoF_NearBlurStrength;
};

SamplerState SS_Linear : register( s0 );
Texture2D TX_Scene : register( t0 );   // Full-res scene color
Texture2D TX_Depth : register( t1 );   // Full-res hardware depth
Texture2D TX_Focus : register( t2 );   // 1x1 R32_FLOAT smoothed focus depth
Texture2D TX_WaterMask : register( t3 );
Texture2D TX_SpecularMask : register( t4 );

RWTexture2D<float4> OutputBlur : register( u0 ); // Half-res output

float CameraDistanceFromDepth( float d, float2 texcoord )
{
    const float viewZ = LinearizeDepthReverseZInfinite( d );
    const float2 ndc = texcoord * 2.0f - 1.0f;
    const float2 viewXY = ndc * DoF_ProjParams.xy * viewZ;
    return length( float3( viewXY, viewZ ) );
}

float ReflectionReceiverMask( float2 texcoord )
{
    float water = TX_WaterMask.SampleLevel( SS_Linear, texcoord, 0 ).r;
    float waterMask = water < 0.75f ? saturate( water / 0.25f ) : 0.0f;
    float spec = saturate( TX_SpecularMask.SampleLevel( SS_Linear, texcoord, 0 ).z );
    return max( waterMask, spec );
}

float ComputeNearCoC( float linearDepth )
{
    const float nearRange = max( DoF_NearBlurDistance - DoF_NearPlane, 1.0f );
    const float nearDepth = max( linearDepth, DoF_NearPlane );
    return saturate( ( DoF_NearBlurDistance - nearDepth ) / nearRange ) * ( DoF_NearBlurStrength * 0.80f );
}

float ComputeSampleCoC( float linearDepth, float focusDepth )
{
    const float farCoC = saturate( ( linearDepth - focusDepth ) / DoF_FocusRange );
    const float nearCoC = ComputeNearCoC( linearDepth );
    return max( farCoC, nearCoC );
}

float ComputeCoC( float linearDepth, float focusDepth, float2 texcoord )
{
    const float farCoC = saturate( ( linearDepth - focusDepth ) / DoF_FocusRange );
    const float nearCoC = ComputeNearCoC( linearDepth ) * ( 1.0f - ReflectionReceiverMask( texcoord ) );
    return max( farCoC, nearCoC );
}

bool IsSkyDepth( float depth )
{
    return depth <= 1e-7f;
}

#include "DoFSky.h"

static const int SAMPLE_COUNT = 32;

[numthreads(8, 8, 1)]
void CSMain( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outSize;
    OutputBlur.GetDimensions( outSize.x, outSize.y );

    if ( DTid.x >= outSize.x || DTid.y >= outSize.y )
        return;

    float2 texcoord = ( float2( DTid.xy ) + 0.5f ) / float2( outSize );

    // Texel size of the full-res scene for sampling offsets
    float2 sceneSize;
    TX_Scene.GetDimensions( sceneSize.x, sceneSize.y );
    float2 texelSize = 1.0f / sceneSize;
    float phaseOffset = GetBokehPhaseOffset( float2( DTid.xy ) );

    float focusDepth = TX_Focus.SampleLevel( SS_Linear, float2( 0.5f, 0.5f ), 0 ).r;

    // Point-sample center depth to prevent phantom depth from bilinear filtering at half-res silhouettes
    float centerDepth = SampleCenterDepthPoint( TX_Depth, texcoord );
    float3 centerColor = TX_Scene.SampleLevel( SS_Linear, texcoord, 0 ).rgb;

    if ( IsSkyDepth( centerDepth ) )
    {
        OutputBlur[DTid.xy] = DoFSkySpill( TX_Scene, TX_Depth, SS_Linear, texcoord, texelSize, centerColor, focusDepth );
        return;
    }

    float centerLinear = CameraDistanceFromDepth( centerDepth, texcoord );
    float centerCoC = ComputeCoC( centerLinear, focusDepth, texcoord );

    // Early out: pass through sharp pixel
    if ( centerCoC < 0.01f )
    {
        OutputBlur[DTid.xy] = float4( centerColor, 0.0f );
        return;
    }

    const float nearCoC = ComputeNearCoC( centerLinear ) * ( 1.0f - ReflectionReceiverMask( texcoord ) );
    const float nearBlurRadius = 3.5f;
    const float nearMaxBlur = 5.25f;
    float blurRadius = nearCoC > 0.001f
        ? min( nearCoC * nearBlurRadius, nearMaxBlur )
        : min( centerCoC * DoF_BokehRadius, DoF_MaxBlur );

#ifdef DOF_GAUSS_BLUR
    // --- Simple Gaussian blur (16 taps) ---
    static const int GAUSS_SAMPLE_COUNT = 16;

    float3 colorAccum = centerColor;
    float weightAccum = 1.0f;

    [unroll]
    for ( int i = 0; i < GAUSS_SAMPLE_COUNT; i++ )
    {
        float2 offset = GetRotatedSpiralSample( i, GAUSS_SAMPLE_COUNT, phaseOffset );
        float2 sampleUV = texcoord + offset * blurRadius * texelSize;

        float3 sampleColor = StabilizeDoFSampleColor( TX_Scene.SampleLevel( SS_Linear, sampleUV, 0 ).rgb );

        float r2 = dot( offset, offset );
        float weight = exp( -r2 * 3.0f );

        colorAccum += sampleColor * weight;
        weightAccum += weight;
    }
#else
    // --- Bokeh spiral blur (32 Bayer-phased taps with Karis firefly suppression) ---
    float3 stabilizedCenter = StabilizeDoFSampleColor( centerColor );
    float centerBoost = ComputeDoFBokehWeightBoost( stabilizedCenter, false );
    float3 colorAccum = stabilizedCenter * centerBoost;
    float weightAccum = centerBoost;

    [unroll]
    for ( int i = 0; i < SAMPLE_COUNT; i++ )
    {
        float2 offset = GetRotatedSpiralSample( i, SAMPLE_COUNT, phaseOffset );
        float2 sampleUV = texcoord + offset * blurRadius * texelSize;

        float sampleDepth = TX_Depth.SampleLevel( SS_Linear, sampleUV, 0 ).r;
        const bool isSkySample = IsSkyDepth( sampleDepth );
        float sampleLinear = isSkySample ? 1e6f : CameraDistanceFromDepth( sampleDepth, sampleUV );
        float sampleCoC = isSkySample ? 1.0f : ComputeSampleCoC( sampleLinear, focusDepth );

        float weight = ( sampleCoC >= length( offset ) * centerCoC ) ? 1.0f : sampleCoC;

        // Asymmetric rejection for sharp in-focus foreground only: equally blurred distant foliage
        // (e.g. trees in front of distant waterfalls) blends naturally instead of isolating bright specks.
        float depthMargin = max( centerLinear * 0.05f, 5.0f );
        float rawReject = saturate( ( sampleLinear - centerLinear + depthMargin ) / depthMargin );
        float foregroundInFocus = 1.0f - smoothstep( 0.08f, 0.50f, sampleCoC );
        weight *= lerp( 1.0f, rawReject, foregroundInFocus );
        if ( weight > 1e-4f )
        {
            float3 sampleColor = StabilizeDoFSampleColor( TX_Scene.SampleLevel( SS_Linear, sampleUV, 0 ).rgb );
            float boost = ComputeDoFBokehWeightBoost( sampleColor, isSkySample );
            weight *= boost;

            colorAccum += sampleColor * weight;
            weightAccum += weight;
        }
    }
#endif

    colorAccum /= max( weightAccum, 0.001f );

    OutputBlur[DTid.xy] = float4( colorAccum, centerCoC );
}
