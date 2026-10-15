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

bool IsSkyDepth( float d )
{
    return d <= 1e-7f;
}

float ComputeNearCoC( float linearDepth )
{
    const float nearRange = max( DoF_NearBlurDistance - DoF_NearPlane, 1.0f );
    const float nearDepth = max( linearDepth, DoF_NearPlane );
    return saturate( ( DoF_NearBlurDistance - nearDepth ) / nearRange ) * DoF_NearBlurStrength;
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

    // Bilinear depth sample matches Kirides reference and provides smooth sub-pixel anti-aliasing along silhouettes
    float depthC = TX_Depth.SampleLevel( SS_Linear, texcoord, 0 ).r;

    // Sky: never blurred itself, only covered by the spill of nearby blurred geometry.
    if ( IsSkyDepth( depthC ) )
    {
        float4 spill = DoFUpsampleBlur( TX_Blur, SS_Linear, texcoord, true );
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

    // Near-field dilation: Out-of-focus foreground blur expands outward over silhouettes.
    // Close objects (player, NPCs) soften across their boundaries instead of staying cut out.
    float2 uvL = texcoord + float2( -dtexel.x, 0.0f );
    float2 uvR = texcoord + float2(  dtexel.x, 0.0f );
    float2 uvU = texcoord + float2( 0.0f, -dtexel.y );
    float2 uvD = texcoord + float2( 0.0f,  dtexel.y );

    float nearC = ComputeNearCoCFromDepth( depthC, texcoord ) * ( 1.0f - ReflectionReceiverMask( texcoord ) );
    float nearL = ComputeNearCoCFromDepth( depthL, uvL ) * ( 1.0f - ReflectionReceiverMask( uvL ) );
    float nearR = ComputeNearCoCFromDepth( depthR, uvR ) * ( 1.0f - ReflectionReceiverMask( uvR ) );
    float nearU = ComputeNearCoCFromDepth( depthU, uvU ) * ( 1.0f - ReflectionReceiverMask( uvU ) );
    float nearD = ComputeNearCoCFromDepth( depthD, uvD ) * ( 1.0f - ReflectionReceiverMask( uvD ) );

    float maxNeighbourNear = max( max( nearL, nearR ), max( nearU, nearD ) );
    float effectiveNearCoC = max( nearC, maxNeighbourNear * 0.5f );

    float compositeCoC = max( farMinCoC, effectiveNearCoC );

    // Upsample half-res blur (separating sky texels from geometry texels)
    float4 blurSample = DoFUpsampleBlur( TX_Blur, SS_Linear, texcoord, false );

    float blendFactor = smoothstep( 0.0f, 1.0f, compositeCoC );
    float3 finalColor = lerp( sharpColor, blurSample.rgb, blendFactor );
    OutputComposite[DTid.xy] = float4( finalColor, 1.0f );
}
