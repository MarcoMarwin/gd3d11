cbuffer WaterSplashCB : register( b0 )
{
    float4x4 WS_ViewProj;
    float4 WS_CameraRight;
    float4 WS_CameraUp;
    float4 WS_SunDirAndIntensity;
    float4 WS_LightColor;
    float4 WS_PosSize[64];
    float4 WS_VelAge[64];
    float4 WS_Extra[64];
};

struct PS_SPLASH_INPUT
{
    float4 Position : SV_POSITION;
    float2 LocalUV  : TEXCOORD0;
    float4 Params   : TEXCOORD1; // x=ageNorm, y=kind (0=spray, 1=droplet), z=seed, w=alphaScale
    float2 HeightWS : TEXCOORD2; // x=worldY, y=surfaceY
};

static const float2 kQuadCorners[4] = {
    float2( -1.0f, -1.0f ),
    float2(  1.0f, -1.0f ),
    float2( -1.0f,  1.0f ),
    float2(  1.0f,  1.0f )
};

PS_SPLASH_INPUT VSMain( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID )
{
    float4 posSize = WS_PosSize[instanceID];
    float4 velAge = WS_VelAge[instanceID];
    float4 extra = WS_Extra[instanceID];

    float ageNorm = saturate( frac( velAge.w ) );
    float kind = (velAge.w >= 1.5f) ? 1.0f : 0.0f;
    float2 corner = kQuadCorners[vertexID & 3u];

    float3 rightAxis = WS_CameraRight.xyz;
    float3 upAxis = WS_CameraUp.xyz;
    float2 halfSize = float2( posSize.w, posSize.w );

    if ( kind > 0.5f )
    {
        float3 vel = velAge.xyz;
        float speed = length( vel );
        if ( speed > 25.0f )
        {
            float3 velScreenDir = vel / speed;
            float3 viewForward = normalize( cross( upAxis, rightAxis ) );
            float3 projUp = velScreenDir - viewForward * dot( velScreenDir, viewForward );
            float projLen = length( projUp );
            if ( projLen > 0.08f )
            {
                upAxis = projUp / projLen;
                rightAxis = normalize( cross( upAxis, viewForward ) );
                float stretch = lerp( 1.2f, 3.6f, saturate( speed / 480.0f ) );
                halfSize = float2( posSize.w * 0.65f, posSize.w * stretch );
            }
        }
    }
    else
    {
        float grow = lerp( 0.70f, 1.35f, ageNorm );
        halfSize *= float2( grow * 0.90f, grow * 1.15f );
    }

    float3 worldPos = posSize.xyz
        + rightAxis * (corner.x * halfSize.x)
        + upAxis * (corner.y * halfSize.y);

    PS_SPLASH_INPUT output;
    output.Position = mul( float4( worldPos, 1.0f ), WS_ViewProj );
    output.LocalUV = corner;
    output.Params = float4( ageNorm, kind, extra.x, extra.y );
    output.HeightWS = float2( worldPos.y, extra.z );
    return output;
}

float SplashHash( float2 p )
{
    return frac( sin( dot( p, float2( 127.1f, 311.7f ) ) ) * 43758.5453f );
}

float SplashNoise( float2 p )
{
    float2 i = floor( p );
    float2 f = frac( p );
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = SplashHash( i );
    float b = SplashHash( i + float2( 1.0f, 0.0f ) );
    float c = SplashHash( i + float2( 0.0f, 1.0f ) );
    float d = SplashHash( i + float2( 1.0f, 1.0f ) );
    return lerp( lerp( a, b, u.x ), lerp( c, d, u.x ), u.y );
}

float4 PSMain( PS_SPLASH_INPUT input ) : SV_TARGET
{
    float ageNorm = input.Params.x;
    float kind = input.Params.y;
    float seed = input.Params.z;
    float alphaScale = input.Params.w;

    float2 uv = input.LocalUV;
    float dist = length( uv );
    if ( dist >= 1.0f )
        discard;

    float lifeFade = smoothstep( 0.0f, 0.07f, ageNorm ) * (1.0f - smoothstep( 0.30f, 1.0f, ageNorm ));
    float surfaceFade = smoothstep( input.HeightWS.y - 3.0f, input.HeightWS.y + 4.5f, input.HeightWS.x );
    float n1 = SplashNoise( uv * float2( 5.5f, 3.2f ) + float2( seed * 17.3f, ageNorm * 2.4f ) );
    float n2 = SplashNoise( uv * float2( 11.0f, 6.4f ) + float2( seed * 31.7f, -ageNorm * 3.1f ) );
    float foamPattern = n1 * 0.62f + n2 * 0.38f;

    float alpha = 0.0f;
    if ( kind > 0.5f )
    {
        // Smooth Gaussian droplet without center-hole noise artifacts.
        float core = exp2( -(dist * dist) * 4.4f );
        float edgeBreak = lerp( 0.78f, 1.0f, foamPattern );
        alpha = core * edgeBreak * lifeFade * surfaceFade * 0.72f * alphaScale;
    }
    else
    {
        // Fine translucent spray mist rather than an opaque milky disc.
        float radialFalloff = exp2( -(dist * dist) * 2.8f );
        float wisps = smoothstep( 0.34f, 0.78f, foamPattern + radialFalloff * 0.32f );
        alpha = radialFalloff * wisps * lifeFade * surfaceFade * 0.21f * alphaScale;
    }

    if ( alpha <= 0.004f )
        discard;

    float3 sunTint = WS_LightColor.rgb * (0.65f + 0.35f * WS_SunDirAndIntensity.w);
    float3 waterSprayTint = float3( 0.76f, 0.86f, 0.94f ) * sunTint;
    float highlight = saturate( 0.76f + 0.24f * (1.0f - dist) + 0.14f * foamPattern );
    float3 splashColor = lerp( waterSprayTint, sunTint * highlight, kind * 0.55f + 0.20f );

    return float4( splashColor, saturate( alpha ) );
}
