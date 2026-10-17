#ifndef DOF_SKY_H
#define DOF_SKY_H

// The sky is never blurred itself: its half-res texels carry only the spill of nearby blurred geometry, so
// silhouettes stay soft while stars and clouds stay sharp.
// Sky texels store alpha = DOF_SKY_ALPHA_BASE + spill coverage; geometry texels store their CoC (<= 1.0).
static const float DOF_SKY_ALPHA_BASE = 2.0f;
static const float DOF_SKY_ALPHA_MIN = 1.5f;
static const int DOF_SKY_SPILL_SAMPLES = 32;

float2 GetSpiralSample( int index, int count )
{
    float r = sqrt( ( float(index) + 0.5f ) / float(count) );
    float theta = float(index) * 2.39996323f;
    float sinT, cosT;
    sincos( theta, sinT, cosT );
    return float2( r * cosT, r * sinT );
}

// Point-sample center depth to prevent bilinear filtering between foreground
// and background from creating phantom depth at half-res silhouettes.
float SampleCenterDepthPoint( Texture2D depthTex, float2 uv )
{
    uint2 dim;
    depthTex.GetDimensions( dim.x, dim.y );
    int2 px = clamp( int2( uv * float2( dim ) ), int2( 0, 0 ), int2( dim ) - 1 );
    return depthTex.Load( int3( px, 0 ) ).r;
}

// Scatter-as-gather for a sky texel: a geometry tap counts when its own blur disc reaches this texel,
// weighted by its blend strength over its disc area. Sky taps contribute nothing.
float4 DoFSkySpill( Texture2D sceneTex, Texture2D depthTex, SamplerState ss, float2 uv, float2 texelSize,
    float3 skyColor, float focusDepth )
{
    float searchPx = max( min( DoF_BokehRadius, DoF_MaxBlur ), 1.0f );
    float3 colorAccum = 0.0f;
    float weightAccum = 0.0f;
    float boostAccum = 0.0f;

    [loop]
    for ( int i = 0; i < DOF_SKY_SPILL_SAMPLES; i++ )
    {
        float2 offsetPx = GetSpiralSample( i, DOF_SKY_SPILL_SAMPLES ) * searchPx;
        float2 sampleUV = uv + offsetPx * texelSize;
        float sampleDepth = depthTex.SampleLevel( ss, sampleUV, 0 ).r;
        if ( sampleDepth <= 1e-7f )
            continue;

        float sampleLinear = CameraDistanceFromDepth( sampleDepth, sampleUV );
        float sampleCoC = ComputeCoC( sampleLinear, focusDepth, sampleUV );
        float reachPx = max( min( sampleCoC * DoF_BokehRadius, DoF_MaxBlur ), 1.0f );
        float dist = length( offsetPx );
        // Smooth optical bokeh falloff at disc boundary instead of a 1-pixel step
        float edgeWidth = max( reachPx * 0.35f, 1.5f );
        float reach = smoothstep( reachPx, reachPx - edgeWidth, dist );
        float weight = reach * smoothstep( 0.0f, 1.0f, sampleCoC ) * ( searchPx * searchPx ) / ( reachPx * reachPx );
        if ( weight <= 0.0f )
            continue;

        float3 sampleColor = sceneTex.SampleLevel( ss, sampleUV, 0 ).rgb;
        float boost = 1.0f + dot( sampleColor, float3( 0.2126f, 0.7152f, 0.0722f ) ) * 2.0f;
        colorAccum += sampleColor * weight * boost;
        boostAccum += weight * boost;
        weightAccum += weight;
    }

    float coverage = saturate( weightAccum / float(DOF_SKY_SPILL_SAMPLES) );
    if ( weightAccum > 0.0f )
    {
        float avgBoost = boostAccum / weightAccum;
        float skyLumBoost = 1.0f + dot( skyColor, float3( 0.2126f, 0.7152f, 0.0722f ) );
        float geometryShare = coverage * avgBoost;
        float skyShare = ( 1.0f - coverage ) * skyLumBoost;
        coverage = saturate( geometryShare / max( geometryShare + skyShare, 1e-4f ) );
    }

    float3 color = boostAccum > 0.0f ? colorAccum / boostAccum : skyColor;
    return float4( color, DOF_SKY_ALPHA_BASE + coverage );
}

// Bilinear upsample of the half-res blur with seamless, continuous silhouette filtering.
// Ensures geometry blur and sky spill meet with continuous coverage and color across edges.
float4 DoFUpsampleBlur( Texture2D blurTex, SamplerState ss, float2 uv, bool skyPixel )
{
    uint2 size;
    blurTex.GetDimensions( size.x, size.y );
    float2 f = frac( uv * float2( size ) - 0.5f );

    // Gather order: x = (-0.5, 0.5), y = (0.5, 0.5), z = (0.5, -0.5), w = (-0.5, -0.5)
    float4 bilinear = float4( ( 1.0f - f.x ) * f.y, f.x * f.y, f.x * ( 1.0f - f.y ), ( 1.0f - f.x ) * ( 1.0f - f.y ) );
    float4 r = blurTex.GatherRed( ss, uv );
    float4 g = blurTex.GatherGreen( ss, uv );
    float4 b = blurTex.GatherBlue( ss, uv );
    float4 a = blurTex.GatherAlpha( ss, uv );
    float4 isSky = step( DOF_SKY_ALPHA_MIN, a );

    // Each tap has an effective blur coverage:
    // - Sky tap: its computed spill coverage in [0, 1]
    // - Geometry tap: its CoC in [0, 1] (reaches ~1.0 for out-of-focus background)
    float4 tapCoverage = lerp( saturate( a ), saturate( a - DOF_SKY_ALPHA_BASE ), isSky );

    if ( skyPixel )
    {
        // For a sky pixel near geometry silhouettes:
        // Geometry taps contribute their blurred color with full CoC coverage (the source of the spill),
        // and sky taps contribute their spilled color. Total coverage is continuous across the silhouette.
        float4 w = bilinear * max( tapCoverage, 1e-4f );
        float wSum = dot( w, 1.0f );
        float coverageSum = dot( bilinear, tapCoverage );
        float3 color = wSum > 1e-4f
            ? float3( dot( r, w ), dot( g, w ), dot( b, w ) ) / wSum
            : float3( dot( r, bilinear ), dot( g, bilinear ), dot( b, bilinear ) );
        return float4( color, coverageSum );
    }
    else
    {
        // For a geometry pixel:
        // Geometry taps have full weight 1.0. Sky taps that carry spill from this geometry
        // contribute proportionally to their spill coverage, preventing hard silhouette cutouts.
        float4 w = bilinear * lerp( 1.0f, max( tapCoverage, 1e-3f ), isSky );
        float wSum = dot( w, 1.0f );
        float3 color = float3( dot( r, w ), dot( g, w ), dot( b, w ) ) / max( wSum, 1e-4f );
        return float4( color, wSum );
    }
}

#endif
