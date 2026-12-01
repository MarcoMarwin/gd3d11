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

// Static 2x2 Bayer angular phase (in turns of inter-tap spacing) breaks up spiral rings
// without introducing temporal noise when resolved by the upsample tent filter.
float GetBokehPhaseOffset( float2 pixelPos )
{
    float2 cell = floor( fmod( max( pixelPos, 0.0f ), 2.0f ) );
    float checker = fmod( cell.x + cell.y, 2.0f );
    return cell.x * 0.5f + checker * 0.25f;
}

float2 GetRotatedSpiralSample( int index, int count, float phaseOffset )
{
    float r = sqrt( ( float(index) + 0.5f ) / float(count) );
    float theta = ( float(index) + phaseOffset ) * 2.39996323f;
    float sinT, cosT;
    sincos( theta, sinT, cosT );
    return float2( r * cosT, r * sinT );
}

// Suppresses isolated subpixel fireflies (e.g. distant waterfall foam specks) against dark surroundings
// using luminance soft-compression plus inverse-luminance Karis weighting on out-of-focus background taps.
float3 StabilizeDoFSampleColor( float3 color )
{
    float lum = dot( max( color, 0.0f ), float3( 0.2126f, 0.7152f, 0.0722f ) );
    if ( lum <= 0.65f )
        return color;
    float targetLum = 0.65f + ( lum - 0.65f ) / ( 1.0f + ( lum - 0.65f ) * 1.10f );
    return color * ( targetLum / max( lum, 1e-4f ) );
}

float ComputeDoFBokehWeightBoost( float3 color, bool isSkySample )
{
    float lum = dot( max( color, 0.0f ), float3( 0.2126f, 0.7152f, 0.0722f ) );
    if ( isSkySample )
    {
        // Gently tame extreme sun glare while allowing distant blurred mountain edges to feather into sky.
        return 1.0f / ( 1.0f + max( lum - 0.55f, 0.0f ) * 0.25f );
    }
    // Karis inverse-luminance damping prevents 1-2 px distant waterfall highlights from overpowering dark foliage.
    return 1.0f / ( 1.0f + max( lum - 0.22f, 0.0f ) * 1.35f );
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
    float phaseOffset = GetBokehPhaseOffset( ( uv / max( texelSize, 1e-6f ) ) * 0.5f );

    // Fast open-sky early-out: 8 cheap depth probes skip the full spiral on open sky texels far from geometry.
    static const float2 coarseDirs[8] = {
        float2(  1.0f,  0.0f ), float2( -1.0f,  0.0f ),
        float2(  0.0f,  1.0f ), float2(  0.0f, -1.0f ),
        float2(  0.55f,  0.55f ), float2( -0.55f,  0.55f ),
        float2(  0.55f, -0.55f ), float2( -0.55f, -0.55f )
    };
    float maxCoarseDepth = 0.0f;
    [unroll]
    for ( int c = 0; c < 8; ++c )
    {
        float d = depthTex.SampleLevel( ss, uv + coarseDirs[c] * ( searchPx * 1.25f + 1.0f ) * texelSize, 0 ).r;
        maxCoarseDepth = max( maxCoarseDepth, d );
    }
    if ( maxCoarseDepth <= 1e-7f )
        return float4( skyColor, DOF_SKY_ALPHA_BASE );

    float3 colorAccum = 0.0f;
    float weightAccum = 0.0f;
    float coverageAccum = 0.0f;

    [loop]
    for ( int i = 0; i < DOF_SKY_SPILL_SAMPLES; i++ )
    {
        float2 offsetPx = GetRotatedSpiralSample( i, DOF_SKY_SPILL_SAMPLES, phaseOffset ) * searchPx;
        float2 sampleUV = uv + offsetPx * texelSize;
        float sampleDepth = depthTex.SampleLevel( ss, sampleUV, 0 ).r;
        if ( sampleDepth <= 1e-7f )
            continue;

        float sampleLinear = CameraDistanceFromDepth( sampleDepth, sampleUV );
        float sampleCoC = ComputeCoC( sampleLinear, focusDepth, sampleUV );
        if ( sampleCoC <= 0.01f )
            continue;

        float reachPx = max( min( sampleCoC * DoF_BokehRadius, DoF_MaxBlur ), 1.0f );
        float dist = length( offsetPx );
        // Match Kirides Monte-Carlo disk integration across reachPx while keeping a 1.5px soft rim.
        float reach = smoothstep( reachPx + 0.5f, max( reachPx - 1.5f, 0.0f ), dist );
        float reachAreaScale = min( ( searchPx * searchPx ) / max( reachPx * reachPx, 1.0f ), 16.0f );
        float weight = reach * smoothstep( 0.0f, 1.0f, sampleCoC ) * reachAreaScale;
        if ( weight <= 1e-4f )
            continue;

        float3 sampleColor = StabilizeDoFSampleColor( sceneTex.SampleLevel( ss, sampleUV, 0 ).rgb );
        float lumWeight = ComputeDoFBokehWeightBoost( sampleColor, false );
        colorAccum += sampleColor * ( weight * lumWeight );
        weightAccum += weight * lumWeight;
        coverageAccum += weight;
    }

    // Preserve full physical silhouette spill (50% on a straight edge, tapering across blur radius)
    // so distant mountain ridges and tree tops melt smoothly into the sharp sky.
    float coverage = saturate( coverageAccum / float(DOF_SKY_SPILL_SAMPLES) );
    float3 color = weightAccum > 1e-4f ? ( colorAccum / weightAccum ) : skyColor;
    return float4( color, DOF_SKY_ALPHA_BASE + coverage );
}

// Bilinear upsample of the half-res blur that keeps sky and geometry texels apart.
// For a sky pixel, .a is the blend factor (spill coverage); geometry pixels use only .rgb and blend by their CoC.
float4 DoFUpsampleBlur( Texture2D blurTex, SamplerState ss, float2 uv, bool skyPixel, float blurSmoothness )
{
    float2 size;
    blurTex.GetDimensions( size.x, size.y );
    float2 f = frac( uv * size - 0.5f );

    // Gather order: x = (-0.5, 0.5), y = (0.5, 0.5), z = (0.5, -0.5), w = (-0.5, -0.5)
    float4 bilinear = float4( ( 1.0f - f.x ) * f.y, f.x * f.y, f.x * ( 1.0f - f.y ), ( 1.0f - f.x ) * ( 1.0f - f.y ) );
#if FEATURE_LEVEL_10
    float2 texelCoord = floor( uv * size - 0.5f ) + 0.5f;
    float2 invSize = 1.0f / size;
    float4 s0 = blurTex.SampleLevel( ss, ( texelCoord + float2( 0.0f, 1.0f ) ) * invSize, 0 );
    float4 s1 = blurTex.SampleLevel( ss, ( texelCoord + float2( 1.0f, 1.0f ) ) * invSize, 0 );
    float4 s2 = blurTex.SampleLevel( ss, ( texelCoord + float2( 1.0f, 0.0f ) ) * invSize, 0 );
    float4 s3 = blurTex.SampleLevel( ss, texelCoord * invSize, 0 );
    float4 r = float4( s0.r, s1.r, s2.r, s3.r );
    float4 g = float4( s0.g, s1.g, s2.g, s3.g );
    float4 b = float4( s0.b, s1.b, s2.b, s3.b );
    float4 a = float4( s0.a, s1.a, s2.a, s3.a );
#else
    float4 r = blurTex.GatherRed( ss, uv );
    float4 g = blurTex.GatherGreen( ss, uv );
    float4 b = blurTex.GatherBlue( ss, uv );
    float4 a = blurTex.GatherAlpha( ss, uv );
#endif
    float4 isSky = step( DOF_SKY_ALPHA_MIN, a );

    if ( skyPixel )
    {
        float4 w = bilinear * lerp( smoothstep( 0.0f, 1.0f, saturate( a ) ), a - DOF_SKY_ALPHA_BASE, isSky );
        float wSum = dot( w, 1.0f );
        if ( wSum <= 1e-4f )
            return float4( 0.0f, 0.0f, 0.0f, 0.0f );
        return float4( float3( dot( r, w ), dot( g, w ), dot( b, w ) ) / wSum, wSum );
    }

    // Geometry pixel: average only true geometry texels so thin pine needles / twigs bordered by
    // sky texels never pull DoFSkySpill's unblended dark-geometry color across them.
    float4 wGeo = bilinear * ( 1.0f - isSky );
    float geomWeightSum = dot( wGeo, 1.0f );
    float geomTrust = saturate( geomWeightSum * 2.5f );
    if ( geomWeightSum <= 1e-4f )
        return float4( 0.0f, 0.0f, 0.0f, 0.0f );
    return float4( float3( dot( r, wGeo ), dot( g, wGeo ), dot( b, wGeo ) ) / geomWeightSum, geomTrust );
}

// Subpixel geometry fallback shared by PS/CS DoF Composite: runs only when an out-of-focus
// geometry pixel (e.g. 1-2 px tree twigs against sky) loses half-res geometry coverage.
float3 DoFResolveGeometryComposite(
    Texture2D sceneTex,
    Texture2D blurTex,
    Texture2D depthTex,
    SamplerState ss,
    float2 uv,
    float2 sceneTexelSize,
    float2 pixelPos,
    float3 sharpColor,
    float focusDepth,
    float centerDepth,
    float compositeCoC,
    float nearCoC )
{
    float4 blurSample = DoFUpsampleBlur( blurTex, ss, uv, false, compositeCoC );
    float3 resolvedBlur = blurSample.rgb;
    float resolvedWeight = smoothstep( 0.0f, 1.0f, compositeCoC ) * saturate( blurSample.a );

    [branch]
    if ( compositeCoC > 0.02f && blurSample.a < 0.99f )
    {
        float centerLinear = CameraDistanceFromDepth( centerDepth, uv );
        float blurRadius = nearCoC > 0.001f
            ? min( nearCoC * 3.5f, 5.25f )
            : min( compositeCoC * DoF_BokehRadius, DoF_MaxBlur );
        float phaseOffset = GetBokehPhaseOffset( pixelPos );

        float3 stabilizedCenter = StabilizeDoFSampleColor( sharpColor );
        float centerBoost = ComputeDoFBokehWeightBoost( stabilizedCenter, false );
        float3 colorAccum = stabilizedCenter * ( centerBoost * 0.25f );
        float weightAccum = centerBoost * 0.25f;

        static const int SUBPIXEL_FALLBACK_TAPS = 8;
        [unroll]
        for ( int i = 0; i < SUBPIXEL_FALLBACK_TAPS; ++i )
        {
            float2 offset = GetRotatedSpiralSample( i, SUBPIXEL_FALLBACK_TAPS, phaseOffset );
            float2 sampleUV = uv + offset * blurRadius * sceneTexelSize;

            float sampleDepth = depthTex.SampleLevel( ss, sampleUV, 0 ).r;
            bool isSkySample = IsSkyDepth( sampleDepth );
            float sampleLinear = isSkySample ? 1e6f : CameraDistanceFromDepth( sampleDepth, sampleUV );
            float sampleCoC = isSkySample ? 1.0f : ComputeCoC( sampleLinear, focusDepth, sampleUV );

            float depthMargin = max( centerLinear * 0.05f, 5.0f );
            float rawReject = saturate( ( sampleLinear - centerLinear + depthMargin ) / depthMargin );
            float foregroundInFocus = 1.0f - smoothstep( 0.08f, 0.50f, sampleCoC );
            float weight = lerp( 1.0f, rawReject, foregroundInFocus );
            if ( weight > 1e-4f )
            {
                float3 sampleColor = StabilizeDoFSampleColor( sceneTex.SampleLevel( ss, sampleUV, 0 ).rgb );
                weight *= ComputeDoFBokehWeightBoost( sampleColor, isSkySample );
                colorAccum += sampleColor * weight;
                weightAccum += weight;
            }
        }

        float3 subpixelBlur = colorAccum / max( weightAccum, 0.001f );
        resolvedBlur = lerp( subpixelBlur, blurSample.rgb, saturate( blurSample.a ) );
        resolvedWeight = smoothstep( 0.0f, 1.0f, compositeCoC );
    }

    return lerp( sharpColor, resolvedBlur, resolvedWeight );
}

#endif
