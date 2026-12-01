#ifndef DEPTH_RECONSTRUCTION_H
#define DEPTH_RECONSTRUCTION_H

// Reversed-Z infinite far plane helper set.
// Main camera projection writes depth ~= 1 / viewZ, so linear view-space depth
// can be reconstructed via reciprocal depth.
float LinearizeDepthReverseZInfinite( float depth )
{
    return 1.0f / max( depth, 1e-8f );
}

float2 ReconstructNdcFromTexcoord( float2 texcoord )
{
    return texcoord * float2( 2.0f, -2.0f ) + float2( -1.0f, 1.0f );
}

float3 ReconstructVSPositionFromDepthReverseZInfinite( float depth, float2 texcoord, float2 invProjXY )
{
    float linearZ = LinearizeDepthReverseZInfinite( depth );
    float2 ndc = ReconstructNdcFromTexcoord( texcoord );
    return float3( ndc * invProjXY * linearZ, linearZ );
}

float3 ReconstructVSPositionFromDepthReverseZInfinite( float depth, uint2 pixelCoord, float2 viewportSize, float2 invProjXY )
{
    float2 texcoord = (float2( pixelCoord ) + 0.5f) / viewportSize;
    return ReconstructVSPositionFromDepthReverseZInfinite( depth, texcoord, invProjXY );
}

float GR_ComputeCloudTransmission( float cloudAlpha )
{
    return lerp( 0.66f, 1.0f, 1.0f - smoothstep( 0.10f, 0.88f, saturate( cloudAlpha ) ) );
}

float3 GR_ComputeSkyMaskColor( float3 skyColor, float cloudAlpha )
{
    float3 safeSky = max( skyColor, 0.0f );
    float luma = dot( safeSky, float3( 0.2126f, 0.7152f, 0.0722f ) );
    // Isolate the bright sun disk/corona while suppressing plain blue sky so 2D radial blur
    // never smears cyan/green rainbow rings or grey washes across open sky.
    float blueExcess = saturate( (safeSky.b - max( safeSky.r, safeSky.g ) * 1.05f) * 2.5f );
    float brightSunGate = smoothstep( 0.44f, 0.96f, luma ) * (1.0f - blueExcess * 0.78f);
    float3 warmNeutralSky = float3( luma, luma * 0.93f, luma * 0.76f );
    float3 sunMaskColor = lerp( safeSky, warmNeutralSky, 0.85f ) * brightSunGate;
    sunMaskColor /= ( 1.0f + sunMaskColor * 0.35f );
    return sunMaskColor * GR_ComputeCloudTransmission( cloudAlpha );
}

float GR_LoadSkyPreservingDepth(
    Texture2D texDepth,
    float2 uv,
    uint2 depthSize )
{
    int2 maxPixel = max( int2( depthSize ) - 1, int2( 0, 0 ) );
    int2 basePixel = clamp( int2( floor( uv * float2( depthSize ) - 0.5f ) ), int2( 0, 0 ), maxPixel );
    int2 p00 = basePixel;
    int2 p10 = min( basePixel + int2( 1, 0 ), maxPixel );
    int2 p01 = min( basePixel + int2( 0, 1 ), maxPixel );
    int2 p11 = min( basePixel + int2( 1, 1 ), maxPixel );
    float d00 = texDepth.Load( int3( p00, 0 ) ).r;
    float d10 = texDepth.Load( int3( p10, 0 ) ).r;
    float d01 = texDepth.Load( int3( p01, 0 ) ).r;
    float d11 = texDepth.Load( int3( p11, 0 ) ).r;
    return min( min( d00, d10 ), min( d01, d11 ) );
}

float3 GR_EvaluateSoftSkyMask(
    Texture2D texColor,
    Texture2D texDepth,
    Texture2D texClouds,
    SamplerState ssLinear,
    float2 uv,
    float2 subTexelStep )
{
    // 3x3 tent kernel spanning the ds4 cell eliminates 1-bit alpha-foliage jitter in the downscaled god-ray mask.
    static const float2 offsets[9] = {
        float2(  0.0f,  0.0f ),
        float2(  1.0f,  0.0f ),
        float2( -1.0f,  0.0f ),
        float2(  0.0f,  1.0f ),
        float2(  0.0f, -1.0f ),
        float2(  1.0f,  1.0f ),
        float2( -1.0f,  1.0f ),
        float2(  1.0f, -1.0f ),
        float2( -1.0f, -1.0f )
    };
    static const float weights[9] = {
        0.24f,
        0.115f, 0.115f, 0.115f, 0.115f,
        0.075f, 0.075f, 0.075f, 0.075f
    };

    uint depthWidth = 0;
    uint depthHeight = 0;
    texDepth.GetDimensions( depthWidth, depthHeight );
    int2 maxDepthPixel = max( int2( depthWidth, depthHeight ) - 1, int2( 0, 0 ) );

    float3 skyColorSum = 0.0f;
    float cloudAlphaSum = 0.0f;
    float skyWeightSum = 0.0f;

    [unroll]
    for ( int i = 0; i < 9; ++i )
    {
        float2 sampleUV = saturate( uv + offsets[i] * subTexelStep );
        int2 depthPixel = clamp( int2( sampleUV * float2( depthWidth, depthHeight ) ), int2( 0, 0 ), maxDepthPixel );
        float sampleDepth = (depthWidth > 0 && depthHeight > 0)
            ? texDepth.Load( int3( depthPixel, 0 ) ).r
            : texDepth.SampleLevel( ssLinear, sampleUV, 0 ).r;
        if ( !(sampleDepth > 0.0000001f) )
        {
            skyColorSum += max( texColor.SampleLevel( ssLinear, sampleUV, 0 ).rgb, 0.0f ) * weights[i];
            cloudAlphaSum += saturate( texClouds.SampleLevel( ssLinear, sampleUV, 0 ).a ) * weights[i];
            skyWeightSum += weights[i];
        }
    }

    if ( skyWeightSum <= 0.001f )
        return 0.0f;

    return GR_ComputeSkyMaskColor( skyColorSum / skyWeightSum, cloudAlphaSum / skyWeightSum ) * skyWeightSum;
}

#endif
