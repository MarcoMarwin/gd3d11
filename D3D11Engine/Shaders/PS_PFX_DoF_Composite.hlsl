//--------------------------------------------------------------------------------------
// Depth of Field - Full-res composite pass
// Reads full-res scene + depth, upsampled half-res bokeh blur, and focus texture
// Blends sharp and blurred based on per-pixel CoC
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
Texture2D TX_Scene : register( t0 );   // Full-res sharp scene
Texture2D TX_Blur  : register( t1 );   // Half-res bokeh (rgb=blur, a=CoC/sky spill)
Texture2D TX_Depth : register( t2 );   // Full-res hardware depth
Texture2D TX_Focus : register( t3 );   // 1x1 smoothed focus depth
Texture2D TX_WaterMask : register( t4 );
Texture2D TX_SpecularMask : register( t5 );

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
    float water = TX_WaterMask.SampleLevel( SS_Linear, texcoord, 0 ).r;
    float waterMask = water < 0.75f ? saturate( water / 0.25f ) : 0.0f;
    float spec = saturate( TX_SpecularMask.SampleLevel( SS_Linear, texcoord, 0 ).z );
    return max( waterMask, spec );
}

bool IsSkyDepth( float d )
{
    return d <= 1e-7f;
}

float ComputeNearCoC( float linearDepth )
{
    const float nearRange = max( DoF_NearBlurDistance - DoF_NearPlane, 1.0f );
    const float nearDepth = max( linearDepth, DoF_NearPlane );
    return saturate( ( DoF_NearBlurDistance - nearDepth ) / nearRange ) * ( DoF_NearBlurStrength * 0.80f );
}

float ComputeNearCoCFromDepth( float d, float2 texcoord )
{
    if ( IsSkyDepth( d ) )
        return 0.0f;
    return ComputeNearCoC( CameraDistanceFromDepth( d, texcoord ) );
}

float ComputeCoC( float linearDepth, float focusDepth, float2 texcoord )
{
    const float farCoC = saturate( ( linearDepth - focusDepth ) / DoF_FocusRange );
    const float nearCoC = ComputeNearCoC( linearDepth ) * ( 1.0f - ReflectionReceiverMask( texcoord ) );
    return max( farCoC, nearCoC );
}

#include "DoFSky.h"

float4 PSMain( PS_INPUT Input ) : SV_TARGET
{
    float3 sharpColor = TX_Scene.Sample( SS_Linear, Input.vTexcoord ).rgb;

    float focusDepth = TX_Focus.SampleLevel( SS_Linear, float2( 0.5f, 0.5f ), 0 ).r;

    float2 depthSize;
    TX_Depth.GetDimensions( depthSize.x, depthSize.y );
    float2 dtexel = 1.0f / depthSize;

    // Bilinear depth sample provides smooth sub-pixel anti-aliasing along silhouettes
    float depthC = TX_Depth.Sample( SS_Linear, Input.vTexcoord ).r;

    DoFBlurSample blur = DoFUpsampleBlur( TX_Blur, SS_Linear, Input.vTexcoord );

    // Sky: never blurred itself, only covered by the spill of nearby blurred geometry.
    if ( IsSkyDepth( depthC ) )
    {
        float3 finalColor = blur.geomCoverage > 0.0f ? lerp( sharpColor, blur.geomColor, blur.geomCoverage ) : sharpColor;
        return float4( finalColor, 1.0f );
    }

    // Geometry: sample 4 cross neighbours for depth
    float depthL = TX_Depth.Sample( SS_Linear, Input.vTexcoord + float2( -dtexel.x, 0.0f ) ).r;
    float depthR = TX_Depth.Sample( SS_Linear, Input.vTexcoord + float2(  dtexel.x, 0.0f ) ).r;
    float depthU = TX_Depth.Sample( SS_Linear, Input.vTexcoord + float2( 0.0f, -dtexel.y ) ).r;
    float depthD = TX_Depth.Sample( SS_Linear, Input.vTexcoord + float2( 0.0f,  dtexel.y ) ).r;

    // Far-field erosion: CoC decreases with depth in Reverse-Z, so the minimum far CoC
    // corresponds to the maximum raw depth (closest geometry). This prevents background blur
    // from bleeding onto in-focus foreground silhouettes (e.g. leaves, fences, character contours).
    float dMax = depthC;
    dMax = max( dMax, depthL );
    dMax = max( dMax, depthR );
    dMax = max( dMax, depthU );
    dMax = max( dMax, depthD );

    float minLinearDepth = CameraDistanceFromDepth( dMax, Input.vTexcoord );
    float farMinCoC = saturate( ( minLinearDepth - focusDepth ) / DoF_FocusRange );

    // Near-field blur: Direct center evaluation without ineffective 1-pixel neighbor dilation.
    float nearCoC = ComputeNearCoCFromDepth( depthC, Input.vTexcoord ) * ( 1.0f - ReflectionReceiverMask( Input.vTexcoord ) );
    float compositeCoC = max( farMinCoC, nearCoC );

    float blendFactor = smoothstep( 0.0f, 1.0f, compositeCoC );

    // Symmetrical silhouette blending for out-of-focus background geometry meeting the sky:
    // When out-of-focus geometry (farMinCoC > 0) touches sky texels (skyAmount > 0), the optical blur
    // blends the blurred geometry with the adjacent sky color, matching the sky-side spill transition exactly.
    float3 dofColor = blur.geomColor;
    if ( blur.skyAmount > 0.0f && farMinCoC > 0.01f )
    {
        float2 skySampleUV = Input.vTexcoord + blur.skyDir * dtexel * 2.5f;
        float3 skyColor = TX_Scene.Sample( SS_Linear, skySampleUV ).rgb;
        dofColor = lerp( skyColor, blur.geomColor, blur.geomCoverage );
    }

    float3 finalColor = lerp( sharpColor, dofColor, blendFactor );
    return float4( finalColor, 1.0f );
}
