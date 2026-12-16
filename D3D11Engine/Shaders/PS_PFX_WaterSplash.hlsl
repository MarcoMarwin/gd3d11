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
    float4 Params   : TEXCOORD1; // x=ageNorm, y=kind (0=crown, 1=droplet), z=seed, w=alphaScale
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
                float stretch = lerp( 1.0f, 2.35f, saturate( speed / 520.0f ) );
                halfSize = float2( posSize.w * 0.68f, posSize.w * stretch );
            }
        }
    }
    else
    {
        float grow = lerp( 0.55f, 1.85f, ageNorm );
        halfSize *= grow;
    }

    float3 worldPos = posSize.xyz
        + rightAxis * (corner.x * halfSize.x)
        + upAxis * (corner.y * halfSize.y);

    PS_SPLASH_INPUT output;
    output.Position = mul( float4( worldPos, 1.0f ), WS_ViewProj );
    output.LocalUV = corner;
    output.Params = float4( ageNorm, kind, extra.x, extra.y );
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

    float lifeFade = smoothstep( 0.0f, 0.08f, ageNorm ) * (1.0f - smoothstep( 0.35f, 1.0f, ageNorm ));
    float n1 = SplashNoise( uv * 2.8f + float2( seed * 17.3f, ageNorm * 2.4f ) );
    float n2 = SplashNoise( uv * 5.6f + float2( seed * 31.7f, -ageNorm * 3.1f ) );
    float foamPattern = n1 * 0.65f + n2 * 0.35f;

    float alpha = 0.0f;
    if ( kind > 0.5f )
    {
        float core = 1.0f - smoothstep( 0.15f, 0.92f, dist );
        float breakup = smoothstep( 0.22f, 0.78f, foamPattern + (1.0f - dist) * 0.48f );
        alpha = core * breakup * lifeFade * 0.82f * alphaScale;
    }
    else
    {
        float rim = smoothstep( 0.28f, 0.96f, 1.0f - dist );
        float mist = smoothstep( 0.28f, 0.78f, foamPattern + rim * 0.45f );
        alpha = rim * mist * lifeFade * 0.54f * alphaScale;
    }

    if ( alpha <= 0.004f )
        discard;

    float3 sunTint = WS_LightColor.rgb * (0.65f + 0.35f * WS_SunDirAndIntensity.w);
    float highlight = saturate( 0.72f + 0.28f * (1.0f - dist) + 0.18f * foamPattern );
    float3 splashColor = sunTint * highlight;

    return float4( splashColor, saturate( alpha ) );
}
