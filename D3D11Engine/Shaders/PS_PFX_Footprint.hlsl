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
    if ( max( prev.r, prev.g ) <= 0.004f )
        return float4( 0.0f, 0.0f, 0.0f, 0.0f );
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

static const float2 kProfileHalfExtents[10] = {
    float2( 9.5f, 18.0f ),  // 0: Humanoid boot sole
    float2( 22.0f, 26.0f ), // 1: Heavy giant stomp (Dragon)
    float2( 15.0f, 18.0f ), // 2: Quadruped paw pad + toes
    float2( 16.0f, 23.0f ), // 3: Two-toed claw + rear spur (Scavenger / Draconian)
    float2( 16.5f, 23.0f ), // 4: Reptilian / avian 3-toed claw
    float2( 17.5f, 21.0f ), // 5: Arthropod / insectoid tarsal print (Giantbug / Crawler)
    float2( 15.0f, 22.0f ), // 6: Bare foot with five toes (Orc / Goblin / Zombie)
    float2( 11.5f, 14.5f ), // 7: Cloven hoof (Sheep / Boar)
    float2( 22.0f, 25.5f ), // 8: Huge round sole with blunt toes (Troll / Golem)
    float2( 10.5f, 19.0f )  // 9: Bony narrow skeleton foot (Skeleton)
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
    uint profileType = min( (flags >> 1u) & 15u, 9u );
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

float SmoothMin( float a, float b, float k )
{
    float h = saturate( 0.5f + 0.5f * (b - a) / max( k, 1e-4f ) );
    return lerp( b, a, h ) - k * h * (1.0f - h);
}

void EvaluateHumanoidBoot( float2 p, float footMirror, out float depth, out float rim )
{
    // Pronounced instep curve so left and right boots read naturally as Left/Right soles.
    p.x += footMirror * (0.09f * exp( -p.y * p.y * 4.5f ));

    float2 foreDelta = float2( p.x * 1.56f, (p.y - 0.24f) * 1.16f );
    float2 heelDelta = float2( p.x * 1.78f, (p.y + 0.36f) * 1.50f );
    float foreDist = length( foreDelta );
    float heelDist = length( heelDelta );
    float bootDist = SmoothMin( foreDist, heelDist, 0.16f );

    // Gentle arch saddle between ball and heel (4+ texels wide at 2cm/texel -> no pixel aliasing)
    float archSaddle = 1.0f - 0.24f * exp( -(p.y + 0.06f) * (p.y + 0.06f) * 22.0f );
    float bowl = 1.0f - smoothstep( 0.12f, 0.56f, bootDist );
    depth = pow( saturate( bowl ), 0.85f ) * archSaddle;
    rim = smoothstep( 0.38f, 0.58f, bootDist ) * (1.0f - smoothstep( 0.58f, 0.94f, bootDist )) * 0.95f;
}

void EvaluateQuadrupedPaw( float2 p, out float depth, out float rim )
{
    // Central metacarpal pad + four fanned front toe pads + soft front claw impressions
    float mainPad = EllipseDist( p, float2( 0.0f, -0.22f ), float2( 0.36f, 0.30f ) );
    float dToe1 = EllipseDist( p, float2( -0.44f,  0.14f ), float2( 0.15f, 0.21f ) );
    float dToe2 = EllipseDist( p, float2( -0.16f,  0.34f ), float2( 0.16f, 0.23f ) );
    float dToe3 = EllipseDist( p, float2(  0.16f,  0.34f ), float2( 0.16f, 0.23f ) );
    float dToe4 = EllipseDist( p, float2(  0.44f,  0.14f ), float2( 0.15f, 0.21f ) );
    float pads = SmoothMin( mainPad, min( min( dToe1, dToe2 ), min( dToe3, dToe4 ) ), 0.10f );

    float c1 = CapsuleDist( p, float2( -0.49f, 0.34f ), float2( -0.57f, 0.50f ) ) / 0.085f;
    float c2 = CapsuleDist( p, float2( -0.18f, 0.56f ), float2( -0.20f, 0.74f ) ) / 0.085f;
    float c3 = CapsuleDist( p, float2(  0.18f, 0.56f ), float2(  0.20f, 0.74f ) ) / 0.085f;
    float c4 = CapsuleDist( p, float2(  0.49f, 0.34f ), float2(  0.57f, 0.50f ) ) / 0.085f;
    float claws = min( min( c1, c2 ), min( c3, c4 ) );

    float padDepth = (1.0f - smoothstep( 0.42f, 0.98f, pads ));
    float clawDepth = (1.0f - smoothstep( 0.38f, 0.98f, claws )) * 0.72f;
    depth = max( padDepth, clawDepth );

    float envelope = min( pads, claws * 1.12f );
    rim = smoothstep( 0.74f, 1.04f, envelope ) * (1.0f - smoothstep( 1.04f, 1.42f, envelope )) * 0.88f;
}

void EvaluateHeavyGiant( float2 p, float footMirror, out float depth, out float rim )
{
    p.x += footMirror * 0.05f * p.y;
    float body = EllipseDist( p, float2( 0.0f, -0.06f ), float2( 0.56f, 0.56f ) );
    float t1 = EllipseDist( p, float2( -0.40f, 0.44f ), float2( 0.19f, 0.23f ) );
    float t2 = EllipseDist( p, float2(  0.00f, 0.54f ), float2( 0.20f, 0.25f ) );
    float t3 = EllipseDist( p, float2(  0.40f, 0.44f ), float2( 0.19f, 0.23f ) );
    float stompDist = SmoothMin( body, min( t1, min( t2, t3 ) ), 0.12f );

    depth = 1.0f - smoothstep( 0.36f, 0.96f, stompDist );
    rim = smoothstep( 0.72f, 0.96f, stompDist ) * (1.0f - smoothstep( 0.96f, 1.30f, stompDist )) * 1.05f;
}

void EvaluateThreeToedClaw( float2 p, float footMirror, out float depth, out float rim )
{
    p.x += footMirror * 0.04f;
    float heel = EllipseDist( p, float2( 0.0f, -0.34f ), float2( 0.25f, 0.27f ) );
    float midToe = CapsuleDist( p, float2( 0.0f, -0.22f ), float2( 0.0f, 0.68f ) ) / 0.17f;
    float leftToe = CapsuleDist( p, float2( -0.06f, -0.18f ), float2( -0.54f, 0.46f ) ) / 0.155f;
    float rightToe = CapsuleDist( p, float2( 0.06f, -0.18f ), float2( 0.54f, 0.46f ) ) / 0.155f;
    float backSpur = CapsuleDist( p, float2( 0.0f, -0.44f ), float2( 0.0f, -0.74f ) ) / 0.11f;

    float clawDist = SmoothMin( heel, min( min( midToe, leftToe ), min( rightToe, backSpur ) ), 0.10f );
    depth = 1.0f - smoothstep( 0.34f, 0.96f, clawDist );
    rim = smoothstep( 0.68f, 0.98f, clawDist ) * (1.0f - smoothstep( 0.98f, 1.34f, clawDist )) * 0.90f;
}

void EvaluateTwoToedClaw( float2 p, float footMirror, out float depth, out float rim )
{
    p.x += footMirror * 0.04f;
    float heel = EllipseDist( p, float2( 0.0f, -0.32f ), float2( 0.25f, 0.26f ) );
    float leftToe = CapsuleDist( p, float2( -0.05f, -0.18f ), float2( -0.44f, 0.62f ) ) / 0.175f;
    float rightToe = CapsuleDist( p, float2( 0.05f, -0.18f ), float2( 0.44f, 0.62f ) ) / 0.175f;
    float backSpur = CapsuleDist( p, float2( 0.0f, -0.42f ), float2( 0.0f, -0.74f ) ) / 0.115f;

    float clawDist = SmoothMin( heel, min( min( leftToe, rightToe ), backSpur ), 0.10f );
    depth = 1.0f - smoothstep( 0.34f, 0.96f, clawDist );
    rim = smoothstep( 0.68f, 0.98f, clawDist ) * (1.0f - smoothstep( 0.98f, 1.34f, clawDist )) * 0.90f;
}

void EvaluateArthropodPrint( float2 p, float footMirror, out float depth, out float rim )
{
    // Twin splayed chitinous tarsal prongs + narrow central drag impression (Giantbug / Minecrawler)
    p.x += footMirror * 0.04f;
    float baseJoint = EllipseDist( p, float2( 0.0f, -0.30f ), float2( 0.21f, 0.25f ) );
    float outerProng = CapsuleDist( p, float2( 0.04f, -0.24f ), float2( 0.52f, 0.44f ) ) / 0.125f;
    float innerProng = CapsuleDist( p, float2( -0.04f, -0.20f ), float2( -0.44f, 0.50f ) ) / 0.125f;
    float spurTip = CapsuleDist( p, float2( 0.0f, -0.40f ), float2( footMirror * 0.14f, -0.72f ) ) / 0.10f;

    float arthropodDist = SmoothMin( min( baseJoint, spurTip ), min( outerProng, innerProng ), 0.10f );
    depth = 1.0f - smoothstep( 0.32f, 0.95f, arthropodDist );
    rim = smoothstep( 0.66f, 0.96f, arthropodDist ) * (1.0f - smoothstep( 0.96f, 1.36f, arthropodDist )) * 0.88f;
}

void EvaluateBareFoot( float2 p, float footMirror, out float depth, out float rim )
{
    // Broad bare foot sole, heel and five arced toes (Orc / Goblin / Zombie)
    p.x *= footMirror;
    float sole = EllipseDist( p, float2( -0.04f, 0.06f ), float2( 0.44f, 0.36f ) );
    float heel = EllipseDist( p, float2( 0.0f, -0.36f ), float2( 0.30f, 0.26f ) );
    float toes = EllipseDist( p, float2( -0.36f, 0.50f ), float2( 0.16f, 0.18f ) );
    toes = min( toes, EllipseDist( p, float2( -0.10f, 0.58f ), float2( 0.12f, 0.15f ) ) );
    toes = min( toes, EllipseDist( p, float2(  0.12f, 0.54f ), float2( 0.11f, 0.14f ) ) );
    toes = min( toes, EllipseDist( p, float2(  0.30f, 0.46f ), float2( 0.10f, 0.13f ) ) );
    toes = min( toes, EllipseDist( p, float2(  0.44f, 0.34f ), float2( 0.09f, 0.12f ) ) );
    float footDist = SmoothMin( SmoothMin( sole, heel, 0.18f ), toes, 0.08f );
    depth = 1.0f - smoothstep( 0.30f, 0.94f, footDist );
    rim = smoothstep( 0.66f, 0.96f, footDist ) * (1.0f - smoothstep( 0.96f, 1.32f, footDist )) * 0.94f;
}

void EvaluateClovenHoof( float2 p, out float depth, out float rim )
{
    // Two cloven crescent halves with deeper front tips (Sheep / Boar)
    float leftHalf = EllipseDist( p, float2( -0.26f, 0.04f ), float2( 0.21f, 0.52f ) );
    float rightHalf = EllipseDist( p, float2(  0.26f, 0.04f ), float2( 0.21f, 0.52f ) );
    float hoofDist = min( leftHalf, rightHalf );
    float frontWeight = lerp( 0.72f, 1.05f, saturate( p.y * 0.65f + 0.50f ) );
    depth = saturate( (1.0f - smoothstep( 0.32f, 0.96f, hoofDist )) * frontWeight );
    rim = smoothstep( 0.68f, 0.98f, hoofDist ) * (1.0f - smoothstep( 0.98f, 1.36f, hoofDist )) * 0.96f;
}

void EvaluateRoundStomp( float2 p, out float depth, out float rim )
{
    // Huge round sole with three blunt front toes (Troll / Golem)
    float sole = EllipseDist( p, float2( 0.0f, -0.08f ), float2( 0.56f, 0.50f ) );
    float t1 = EllipseDist( p, float2( -0.34f, 0.48f ), float2( 0.19f, 0.20f ) );
    float t2 = EllipseDist( p, float2(  0.00f, 0.54f ), float2( 0.20f, 0.21f ) );
    float t3 = EllipseDist( p, float2(  0.34f, 0.48f ), float2( 0.19f, 0.20f ) );
    float roundDist = SmoothMin( sole, min( t1, min( t2, t3 ) ), 0.14f );
    depth = 1.0f - smoothstep( 0.36f, 0.95f, roundDist );
    rim = smoothstep( 0.72f, 0.98f, roundDist ) * (1.0f - smoothstep( 0.98f, 1.32f, roundDist )) * 1.08f;
}

void EvaluateBoneFoot( float2 p, float footMirror, out float depth, out float rim )
{
    // Narrow bony heel, thin midfoot and three skeletal toes (Skeleton)
    p.x *= footMirror;
    float heel = EllipseDist( p, float2( 0.0f, -0.44f ), float2( 0.22f, 0.24f ) );
    float mid = EllipseDist( p, float2( 0.0f, 0.02f ), float2( 0.24f, 0.28f ) );
    float t1 = CapsuleDist( p, float2( -0.08f, 0.14f ), float2( -0.26f, 0.64f ) ) / 0.095f;
    float t2 = CapsuleDist( p, float2(  0.00f, 0.16f ), float2(  0.02f, 0.68f ) ) / 0.095f;
    float t3 = CapsuleDist( p, float2(  0.10f, 0.14f ), float2(  0.28f, 0.58f ) ) / 0.085f;
    float boneDist = SmoothMin( SmoothMin( heel, mid, 0.16f ), min( t1, min( t2, t3 ) ), 0.10f );
    depth = 1.0f - smoothstep( 0.30f, 0.95f, boneDist );
    rim = smoothstep( 0.66f, 0.96f, boneDist ) * (1.0f - smoothstep( 0.96f, 1.34f, boneDist )) * 0.85f;
}

float4 PSMainStamp( PS_STAMP_INPUT input ) : SV_TARGET
{
    uint flags = (uint)round( max( input.Params.y, 0.0f ) );
    float footMirror = ((flags & 1u) != 0u) ? -1.0f : 1.0f;
    uint profileType = min( (flags >> 1u) & 15u, 9u );

    float depth = 0.0f;
    float rim = 0.0f;
    if ( profileType == 1u )
        EvaluateHeavyGiant( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 2u )
        EvaluateQuadrupedPaw( input.LocalUV, depth, rim );
    else if ( profileType == 3u )
        EvaluateTwoToedClaw( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 4u )
        EvaluateThreeToedClaw( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 5u )
        EvaluateArthropodPrint( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 6u )
        EvaluateBareFoot( input.LocalUV, footMirror, depth, rim );
    else if ( profileType == 7u )
        EvaluateClovenHoof( input.LocalUV, depth, rim );
    else if ( profileType == 8u )
        EvaluateRoundStomp( input.LocalUV, depth, rim );
    else if ( profileType == 9u )
        EvaluateBoneFoot( input.LocalUV, footMirror, depth, rim );
    else
        EvaluateHumanoidBoot( input.LocalUV, footMirror, depth, rim );

    float strength = saturate( input.Params.x );
    float footprintSignal = max( depth, rim );
    if ( footprintSignal <= 0.004f )
        discard;

    // Encode height in +400m offset so BlendOp = MAX combines overlapping footprints
    // while keeping fp16 quantization well within tolerance across Gothic terrain elevations (-300m..+624m).
    float encodedHeight = clamp( input.Params.z + 400.0f, 20.0f, 60000.0f );
    return float4( depth * strength, rim * strength, encodedHeight, 1.0f );
}
