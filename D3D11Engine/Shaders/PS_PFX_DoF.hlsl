//--------------------------------------------------------------------------------------
// Depth of Field - Half-res bokeh blur pass
// Samples full-res scene + depth, computes CoC, does 48-tap bokeh blur
// Outputs blurred color (rgb) + CoC (a) at half resolution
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

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay   : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float CameraDistanceFromDepth( float d, float2 texcoord )
{
    const float viewZ = LinearizeDepthReverseZInfinite( d );
    const float2 ndc = texcoord * 2.0f - 1.0f;
    const float2 viewXY = ndc * DoF_ProjParams.xy * viewZ;
    return length( float3( viewXY, viewZ ) );
}

float ReflectionReceiverMask( float2 texcoord )
{
    uint width, height;
    TX_WaterMask.GetDimensions( width, height );

    int2 maxPixel = int2( (int)width - 1, (int)height - 1 );
    int2 center = clamp( int2( texcoord * float2( width, height ) ), int2( 0, 0 ), maxPixel );
    int2 left = clamp( center + int2( -1, 0 ), int2( 0, 0 ), maxPixel );
    int2 right = clamp( center + int2( 1, 0 ), int2( 0, 0 ), maxPixel );
    int2 up = clamp( center + int2( 0, -1 ), int2( 0, 0 ), maxPixel );
    int2 down = clamp( center + int2( 0, 1 ), int2( 0, 0 ), maxPixel );

    float centerWaterMask = TX_WaterMask.Load( int3( center, 0 ) ).r;
    float leftWaterMask = TX_WaterMask.Load( int3( left, 0 ) ).r;
    float rightWaterMask = TX_WaterMask.Load( int3( right, 0 ) ).r;
    float upWaterMask = TX_WaterMask.Load( int3( up, 0 ) ).r;
    float downWaterMask = TX_WaterMask.Load( int3( down, 0 ) ).r;

    centerWaterMask = centerWaterMask < 0.75f ? saturate( centerWaterMask / 0.25f ) : 0.0f;
    leftWaterMask = leftWaterMask < 0.75f ? saturate( leftWaterMask / 0.25f ) : 0.0f;
    rightWaterMask = rightWaterMask < 0.75f ? saturate( rightWaterMask / 0.25f ) : 0.0f;
    upWaterMask = upWaterMask < 0.75f ? saturate( upWaterMask / 0.25f ) : 0.0f;
    downWaterMask = downWaterMask < 0.75f ? saturate( downWaterMask / 0.25f ) : 0.0f;

    float reflectionMask = max(
        centerWaterMask,
        saturate( TX_SpecularMask.Load( int3( center, 0 ) ).z ) );

    reflectionMask = max( reflectionMask, max(
        leftWaterMask,
        saturate( TX_SpecularMask.Load( int3( left, 0 ) ).z ) ) );

    reflectionMask = max( reflectionMask, max(
        rightWaterMask,
        saturate( TX_SpecularMask.Load( int3( right, 0 ) ).z ) ) );

    reflectionMask = max( reflectionMask, max(
        upWaterMask,
        saturate( TX_SpecularMask.Load( int3( up, 0 ) ).z ) ) );

    reflectionMask = max( reflectionMask, max(
        downWaterMask,
        saturate( TX_SpecularMask.Load( int3( down, 0 ) ).z ) ) );

    return reflectionMask;
}

float ComputeNearCoC( float linearDepth )
{
    const float nearRange = max( DoF_NearBlurDistance - DoF_NearPlane, 1.0f );
    const float nearDepth = max( linearDepth, DoF_NearPlane );
    return saturate( ( DoF_NearBlurDistance - nearDepth ) / nearRange ) * DoF_NearBlurStrength;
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

static const int SAMPLE_COUNT = 48;

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    // Texel size of the full-res scene for sampling offsets
    float2 sceneSize;
    TX_Scene.GetDimensions( sceneSize.x, sceneSize.y );
    float2 texelSize = 1.0f / sceneSize;

    float focusDepth = TX_Focus.SampleLevel( SS_Linear, float2( 0.5f, 0.5f ), 0 ).r;

    // Point-sample center depth to prevent phantom depth from bilinear filtering at half-res silhouettes
    float centerDepth = SampleCenterDepthPoint( TX_Depth, Input.vTexcoord );
    float3 centerColor = TX_Scene.Sample( SS_Linear, Input.vTexcoord ).rgb;

    if ( IsSkyDepth( centerDepth ) )
        return DoFSkySpill( TX_Scene, TX_Depth, SS_Linear, Input.vTexcoord, texelSize, centerColor, focusDepth );

    float centerLinear = CameraDistanceFromDepth( centerDepth, Input.vTexcoord );
    float centerCoC = ComputeCoC( centerLinear, focusDepth, Input.vTexcoord );

    // Early out: pass through sharp pixel
    if ( centerCoC < 0.01f )
        return float4( centerColor, 0.0f );

    const float nearCoC = ComputeNearCoC( centerLinear ) * ( 1.0f - ReflectionReceiverMask( Input.vTexcoord ) );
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
        float2 offset = GetSpiralSample( i, GAUSS_SAMPLE_COUNT );
        float2 sampleUV = Input.vTexcoord + offset * blurRadius * texelSize;

        float3 sampleColor = TX_Scene.Sample( SS_Linear, sampleUV ).rgb;
        float sampleDepth = TX_Depth.Sample( SS_Linear, sampleUV ).r;

        float r2 = dot( offset, offset );
        float weight = exp( -r2 * 3.0f );

        colorAccum += sampleColor * weight;
        weightAccum += weight;
    }
#else
    // --- Bokeh spiral blur (48 taps) ---
    float centerLum = dot( centerColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
    float3 colorAccum = centerColor * ( 1.0f + centerLum * 2.0f );
    float weightAccum = 1.0f + centerLum * 2.0f;

    [unroll]
    for ( int i = 0; i < SAMPLE_COUNT; i++ )
    {
        float2 offset = GetSpiralSample( i, SAMPLE_COUNT );
        float2 sampleUV = Input.vTexcoord + offset * blurRadius * texelSize;

        float3 sampleColor = TX_Scene.Sample( SS_Linear, sampleUV ).rgb;
        float sampleDepth = TX_Depth.Sample( SS_Linear, sampleUV ).r;
        const bool isSkySample = IsSkyDepth( sampleDepth );
        float sampleLinear = isSkySample ? 1e6f : CameraDistanceFromDepth( sampleDepth, sampleUV );
        float sampleCoC = isSkySample ? 1.0f : ComputeCoC( sampleLinear, focusDepth, sampleUV );

        float weight = ( sampleCoC >= length( offset ) * centerCoC ) ? 1.0f : sampleCoC;

        // Asymmetric foreground rejection: prevent sharp/in-focus foreground samples
        // from leaking into background blur. However, out-of-focus near blur is allowed
        // to bleed into neighboring texels (sampleNearCoC > 0) to avoid hard cutout edges.
        float sampleNearCoC = ComputeNearCoC( sampleLinear ) * ( 1.0f - ReflectionReceiverMask( sampleUV ) );
        float depthMargin = max( centerLinear * 0.05f, 5.0f );
        float foregroundReject = saturate( ( sampleLinear - centerLinear + depthMargin ) / depthMargin );
        foregroundReject = max( foregroundReject, sampleNearCoC );
        weight *= foregroundReject;

        float luminance = dot( sampleColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
        float boost = isSkySample ? ( 1.0f + min( luminance, 1.0f ) ) : ( 1.0f + luminance * 2.0f );
        weight *= boost;

        colorAccum += sampleColor * weight;
        weightAccum += weight;
    }
#endif

    colorAccum /= max( weightAccum, 0.001f );

    // Store blurred color + CoC for the full-res composite
    return float4( colorAccum, centerCoC );
}
