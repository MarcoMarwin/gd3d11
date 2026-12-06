//--------------------------------------------------------------------------------------
// Rolling Snow & Sand Footprint Track Map Shaders
//--------------------------------------------------------------------------------------

cbuffer FootprintScrollCB : register( b0 )
{
    float2 FP_ScrollOffsetUV;
    float  FP_FadeFactor;
    float  FP_ClearAll;
};

cbuffer FootprintStampsCB : register( b0 )
{
    float4 FP_TrackOriginAndInvSize; // x = originX, y = originZ, z = 1 / worldSize, w = stampCount
    float4 FP_StampsPosHeading[32];  // xyz = worldPos, w = headingRadians
    float4 FP_StampsParams[32];      // x = scale, y = strength, z = packed (bit0: isRightFoot, bits1..2: profile), w = surfaceYMeters
};

Texture2D    TX_PrevTrackMap : register( t0 );
SamplerState SS_PointClamp   : register( s0 );

struct PS_SCROLL_INPUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

PS_SCROLL_INPUT VSMainScroll( uint vertexID : SV_VertexID )
{
    PS_SCROLL_INPUT output;
    float2 uv = float2( (vertexID << 1) & 2, vertexID & 2 );
    output.TexCoord = uv;
    output.Position = float4( uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f );
    return output;
}

float4 PSMainScroll( PS_SCROLL_INPUT input ) : SV_TARGET
{
    if ( FP_ClearAll > 0.5f )
        return float4( 0.0f, 0.0f, 0.0f, 0.0f );

    float2 oldUV = input.TexCoord + FP_ScrollOffsetUV;
    if ( any( oldUV < 0.0f ) || any( oldUV > 1.0f ) )
        return float4( 0.0f, 0.0f, 0.0f, 0.0f );

    float4 prev = TX_PrevTrackMap.SampleLevel( SS_PointClamp, oldUV, 0 );
    prev.r *= FP_FadeFactor;
    prev.g *= FP_FadeFactor;
    return prev;
}

struct PS_STAMP_INPUT
{
    float4 Position : SV_POSITION;
    float2 LocalUV  : TEXCOORD0;
    float4 Params   : TEXCOORD1; // x = strength, y = packedFlags, z = surfaceYMeters, w = 0
};

static const float2 kQuadCorners[4] = {
    float2( -1.0f, -1.0f ),
    float2(  1.0f, -1.0f ),
    float2( -1.0f,  1.0f ),
    float2(  1.0f,  1.0f )
};

static const float2 kProfileHalfExtents[5] = {
    float2( 13.5f, 23.0f ), // 0: Humanoid boot sole
    float2( 15.0f, 18.0f ), // 1: Quadruped paw pad + toes
    float2( 22.0f, 26.0f ), // 2: Heavy giant stomp (Troll / Golem / Dragon)
    float2( 16.5f, 23.0f ), // 3: Reptilian / avian 3-toed claw
    float2( 17.5f, 21.0f )  // 4: Arthropod / insectoid tarsal print (Giantbug / Crawler)
};

PS_STAMP_INPUT VSMainStamp( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID )
{
    float4 posHeading = FP_StampsPosHeading[instanceID];
    float4 params = FP_StampsParams[instanceID];

    float heading = posHeading.w;
    float s, c;
    sincos( heading, s, c );
    float2 forwardXZ = float2( s, c );
    float2 rightXZ = float2( c, -s );

    uint flags = (uint)round( max( params.z, 0.0f ) );
    uint profileType = min( (flags >> 1u) & 7u, 4u );
    float2 baseExtents = kProfileHalfExtents[profileType] * params.x;

    float2 localCorner = kQuadCorners[vertexID];
    float2 worldXZ = posHeading.xz + rightXZ * (localCorner.x * baseExtents.x) + forwardXZ * (localCorner.y * baseExtents.y);

    float2 uv = (worldXZ - FP_TrackOriginAndInvSize.xy) * FP_TrackOriginAndInvSize.z;

    PS_STAMP_INPUT output;
    output.Position = float4( uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f );
    output.LocalUV = localCorner;
    output.Params = float4( params.y, params.z, params.w, 0.0f );
    return output;
}

float EllipseDist( float2 p, float2 center, float2 radii )
{
    return length( (p - center) / radii );
}

float CapsuleDist( float2 p, float2 a, float2 b )
{
    float2 pa = p - a;
    float2 ba = b - a;
    float h = saturate( dot( pa, ba ) / max( dot( ba, ba ), 1e-5f ) );
    return length( pa - ba * h );
}

void EvaluateHumanoidBoot( float2 p, float footMirror, out float depth, out float rim )
{
    // Pronounced instep curve so left and right boots read naturally as Left/Right soles.
    p.x += footMirror * (0.10f * exp( -p.y * p.y * 5.0f ));

    float2 foreDelta = float2( p.x * 1.62f, (p.y - 0.25f) * 1.18f );
    float2 heelDelta = float2( p.x * 1.85f, (p.y + 0.36f) * 1.55f );
    float foreDist = length( foreDelta );
    float heelDist = length( heelDelta );
    float bootDist = min( foreDist, heelDist );

    // Crisp recessed arch divider between ball and heel + boot sole tread bars
    float archCut = 1.0f - 0.55f * exp( -(p.y + 0.06f) * (p.y + 0.06f) * 95.0f ) * smoothstep( -0.05f, 0.35f, p.x * footMirror );
    depth = (1.0f - smoothstep( 0.22f, 0.50f, bootDist )) * archCut;
    float tread = 0.86f + 0.14f * sin( p.y * 28.0f );
    depth *= tread;
    rim = smoothstep( 0.36f, 0.54f, bootDist ) * (1.0f - smoothstep( 0.54f, 0.80f, bootDist )) * 1.05f;
}

void EvaluateQuadrupedPaw( float2 p, out float depth, out float rim )
{
    // Central metacarpal pad + four fanned front toe pads + sharp front claw tips
    float mainPad = EllipseDist( p, float2( 0.0f, -0.22f ), float2( 0.36f, 0.30f ) );
    float dToe1 = EllipseDist( p, float2( -0.44f,  0.14f ), float2( 0.14f, 0.20f ) );
    float dToe2 = EllipseDist( p, float2( -0.16f,  0.34f ), float2( 0.15f, 0.22f ) );
    float dToe3 = EllipseDist( p, float2(  0.16f,  0.34f ), float2( 0.15f, 0.22f ) );
    float dToe4 = EllipseDist( p, float2(  0.44f,  0.14f ), float2( 0.14f, 0.20f ) );
    float pads = min( mainPad, min( min( dToe1, dToe2 ), min( dToe3, dToe4 ) ) );

    float c1 = CapsuleDist( p, float2( -0.49f, 0.34f ), float2( -0.57f, 0.50f ) ) / 0.075f;
    float c2 = CapsuleDist( p, float2( -0.18f, 0.56f ), float2( -0.20f, 0.74f ) ) / 0.075f;
    float c3 = CapsuleDist( p, float2(  0.18f, 0.56f ), float2(  0.20f, 0.74f ) ) / 0.075f;
    float c4 = CapsuleDist( p, float2(  0.49f, 0.34f ), float2(  0.57f, 0.50f ) ) / 0.075f;
    float claws = min( min( c1, c2 ), min( c3, c4 ) );

    float padDepth = (1.0f - smoothstep( 0.55f, 0.98f, pads ));
    float clawDepth = (1.0f - smoothstep( 0.45f, 0.95f, claws )) * 0.78f;
    depth = max( padDepth, clawDepth );

    float envelope = min( pads, claws * 1.15f );
    rim = smoothstep( 0.78f, 1.05f, envelope ) * (1.0f - smoothstep( 1.05f, 1.38f, envelope )) * 0.90f;
}

void EvaluateHeavyGiant( float2 p, float footMirror, out float depth, out float rim )
{
    p.x += footMirror * 0.05f * p.y;
    float body = EllipseDist( p, float2( 0.0f, -0.06f ), float2( 0.56f, 0.56f ) );
    float t1 = EllipseDist( p, float2( -0.40f, 0.44f ), float2( 0.18f, 0.22f ) );
    float t2 = EllipseDist( p, float2(  0.00f, 0.54f ), float2( 0.19f, 0.24f ) );
    float t3 = EllipseDist( p, float2(  0.40f, 0.44f ), float2( 0.18f, 0.22f ) );
    float stompDist = min( body, min( t1, min( t2, t3 ) ) );

    depth = 1.0f - smoothstep( 0.48f, 0.94f, stompDist );
    rim = smoothstep( 0.74f, 0.96f, stompDist ) * (1.0f - smoothstep( 0.96f, 1.24f, stompDist )) * 1.15f;
}

void EvaluateThreeToedClaw( float2 p, float footMirror, out float depth, out float rim )
{
    p.x += footMirror * 0.04f;
    float heel = EllipseDist( p, float2( 0.0f, -0.34f ), float2( 0.24f, 0.26f ) );
    float midToe = CapsuleDist( p, float2( 0.0f, -0.22f ), float2( 0.0f, 0.68f ) ) / 0.16f;
    float leftToe = CapsuleDist( p, float2( -0.06f, -0.18f ), float2( -0.54f, 0.46f ) ) / 0.145f;
    float rightToe = CapsuleDist( p, float2( 0.06f, -0.18f ), float2( 0.54f, 0.46f ) ) / 0.145f;
    float backSpur = CapsuleDist( p, float2( 0.0f, -0.44f ), float2( 0.0f, -0.74f ) ) / 0.10f;

    float clawDist = min( heel, min( min( midToe, leftToe ), min( rightToe, backSpur ) ) );
    depth = 1.0f - smoothstep( 0.42f, 0.94f, clawDist );
    rim = smoothstep( 0.70f, 0.98f, clawDist ) * (1.0f - smoothstep( 0.98f, 1.30f, clawDist )) * 0.92f;
}

void EvaluateArthropodPrint( float2 p, float footMirror, out float depth, out float rim )
{
    // Twin splayed chitinous tarsal prongs + narrow central drag impression (Giantbug / Minecrawler)
    p.x += footMirror * 0.04f;
    float baseJoint = EllipseDist( p, float2( 0.0f, -0.30f ), float2( 0.20f, 0.24f ) );
    float outerProng = CapsuleDist( p, float2( 0.04f, -0.24f ), float2( 0.52f, 0.44f ) ) / 0.115f;
    float innerProng = CapsuleDist( p, float2( -0.04f, -0.20f ), float2( -0.44f, 0.50f ) ) / 0.115f;
    float spurTip = CapsuleDist( p, float2( 0.0f, -0.40f ), float2( footMirror * 0.14f, -0.72f ) ) / 0.09f;

    float arthropodDist = min( min( baseJoint, spurTip ), min( outerProng, innerProng ) );
    depth = 1.0f - smoothstep( 0.40f, 0.92f, arthropodDist );
    rim = smoothstep( 0.68f, 0.96f, arthropodDist ) * (1.0f - smoothstep( 0.96f, 1.32f, arthropodDist )) * 0.90f;
}

float4 PSMainStamp( PS_STAMP_INPUT input ) : SV_TARGET
{
    uint flags = (uint)round( max( input.Params.y, 0.0f ) );
    float footMirror = ((flags & 1u) != 0u) ? -1.0f : 1.0f;
    uint profileType = min( (flags >> 1u) & 7u, 4u );

    float depth = 0.0f;
    float rim = 0.0f;
    if ( profileType == 1u )
        EvaluateQuadrupedPaw( input.LocalUV, depth, rim );
    else if ( profileType == 2u )
        EvaluateHeavyGiant( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 3u )
        EvaluateThreeToedClaw( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 4u )
        EvaluateArthropodPrint( input.LocalUV, footMirror, depth, rim );
    else
        EvaluateHumanoidBoot( input.LocalUV, footMirror, depth, rim );

    float strength = saturate( input.Params.x );
    float footprintSignal = max( depth, rim );
    if ( footprintSignal <= 0.01f )
        discard;

    // Encode height in +400m offset so BlendOp = MAX combines overlapping footprints
    // while keeping fp16 quantization well within tolerance across Gothic terrain elevations (-300m..+624m).
    float encodedHeight = clamp( input.Params.z + 400.0f, 20.0f, 60000.0f );
    return float4( depth * strength, rim * strength, encodedHeight, 1.0f );
}
