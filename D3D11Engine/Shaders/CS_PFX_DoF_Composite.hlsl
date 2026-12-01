//--------------------------------------------------------------------------------------
// Depth of Field Composite Pass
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

RWTexture2D<float4> OutputComposite : register( u0 );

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

[numthreads(8, 8, 1)]
void CSMain( uint3 DTid : SV_DispatchThreadID )
{
    uint2 outSize;
    OutputComposite.GetDimensions( outSize.x, outSize.y );

    if ( DTid.x >= outSize.x || DTid.y >= outSize.y )
        return;

    float2 texcoord = ( float2( DTid.xy ) + 0.5f ) / float2( outSize );
    float3 sharpColor = TX_Scene.SampleLevel( SS_Linear, texcoord, 0 ).rgb;

    float focusDepth = TX_Focus.SampleLevel( SS_Linear, float2( 0.5f, 0.5f ), 0 ).r;

    float2 depthSize;
    TX_Depth.GetDimensions( depthSize.x, depthSize.y );
    float2 dtexel = 1.0f / depthSize;

    // Point-sample center depth so subpixel sky/geometry contours do not flip across the sky branch.
    float depthC = SampleCenterDepthPoint( TX_Depth, texcoord );

    // Sky: never blurred itself, only covered by the spill of nearby blurred geometry.
    if ( IsSkyDepth( depthC ) )
    {
        float4 spill = DoFUpsampleBlur( TX_Blur, SS_Linear, texcoord, true, 0.0f );
        float3 finalColor = spill.a > 0.0f ? lerp( sharpColor, spill.rgb, saturate( spill.a ) ) : sharpColor;
        OutputComposite[DTid.xy] = float4( finalColor, 1.0f );
        return;
    }

    // Geometry: sample 4 cross neighbours for depth
    float depthL = TX_Depth.SampleLevel( SS_Linear, texcoord + float2( -dtexel.x, 0.0f ), 0 ).r;
    float depthR = TX_Depth.SampleLevel( SS_Linear, texcoord + float2(  dtexel.x, 0.0f ), 0 ).r;
    float depthU = TX_Depth.SampleLevel( SS_Linear, texcoord + float2( 0.0f, -dtexel.y ), 0 ).r;
    float depthD = TX_Depth.SampleLevel( SS_Linear, texcoord + float2( 0.0f,  dtexel.y ), 0 ).r;

    // Far-field erosion: CoC decreases with depth in Reverse-Z, so the minimum far CoC
    // corresponds to the maximum raw depth (closest geometry). This prevents background blur
    // from bleeding onto in-focus foreground silhouettes (e.g. leaves, fences, character contours).
    float dMax = depthC;
    dMax = max( dMax, depthL );
    dMax = max( dMax, depthR );
    dMax = max( dMax, depthU );
    dMax = max( dMax, depthD );

    float minLinearDepth = CameraDistanceFromDepth( dMax, texcoord );
    float farMinCoC = saturate( ( minLinearDepth - focusDepth ) / DoF_FocusRange );

    // Near-field blur: Direct center evaluation without ineffective 1-pixel neighbor dilation.
    float nearCoC = ComputeNearCoCFromDepth( depthC, texcoord ) * ( 1.0f - ReflectionReceiverMask( texcoord ) );
    float compositeCoC = max( farMinCoC, nearCoC );

    // Upsample half-res blur (separating sky texels from geometry texels; alpha carries geometry confidence)
    float4 blurSample = DoFUpsampleBlur( TX_Blur, SS_Linear, texcoord, false, compositeCoC );

    float blendFactor = smoothstep( 0.0f, 1.0f, compositeCoC ) * saturate( blurSample.a );
    float3 finalColor = lerp( sharpColor, blurSample.rgb, blendFactor );
    OutputComposite[DTid.xy] = float4( finalColor, 1.0f );
}
